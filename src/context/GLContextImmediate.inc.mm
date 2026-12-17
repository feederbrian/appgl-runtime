// This file is textually included by GLContext.mm. Do not compile it directly.
// It contains GLContext immediate-mode method definitions split out for navigation only.

#if defined(APPGL_GLCONTEXT_IMMEDIATE_MODE)
// Phase 8X Group 4d follow-up¹⁷ — immediate-mode entry points.
//
// See the block comment in GLContext.h alongside the declarations for
// the rationale. These five methods form a small state machine that
// captures `{position, color, texcoord}` tuples between glBegin/glEnd
// and drains them to a built-in Metal pipeline on glEnd. State lives
// in `impl_->immediate`. `currentColor` / `currentTexcoord` are
// per-vertex registers updated by glColor*/glTexCoord* without
// emitting a vertex; only glVertex* pushes into the capture vector.

#ifndef GL_CLAMP
#define GL_CLAMP 0x2900
#endif
#ifndef GL_MAX_ATTRIB_STACK_DEPTH
#define GL_MAX_ATTRIB_STACK_DEPTH 0x0D35
#endif
#ifndef GL_LINE_STIPPLE
#define GL_LINE_STIPPLE 0x0B24
#endif
#ifndef GL_ADD
#define GL_ADD 0x0104
#endif
// EXT_texture_sRGB's S3TC tokens are not in the generated enum header; the
// context's other fragments name them with the same guarded definitions.
#ifndef GL_COMPRESSED_SRGB_S3TC_DXT1_EXT
#define GL_COMPRESSED_SRGB_S3TC_DXT1_EXT 0x8C4C
#endif
#ifndef GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT 0x8C4D
#endif
#ifndef GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT 0x8C4E
#endif
#ifndef GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT 0x8C4F
#endif

namespace {

constexpr std::uint32_t kAppGLImmediateTextureBaseAlpha = 1u;
constexpr std::uint32_t kAppGLImmediateTextureBaseLuminance = 2u;
constexpr std::uint32_t kAppGLImmediateTextureBaseLuminanceAlpha = 3u;
constexpr std::uint32_t kAppGLImmediateTextureBaseIntensity = 4u;
constexpr std::uint32_t kAppGLImmediateTextureBaseRGB = 5u;
constexpr std::uint32_t kAppGLImmediateTextureBaseRGBA = 6u;

// ATI_envmap_bumpmap: the texture units that take a bump map
// (BUMP_TEX_UNITS_ATI), TEXTURE0 and TEXTURE1: the units whose texture
// environments the fixed-function draws apply (GL_MAX_TEXTURE_UNITS is 2).
constexpr GLuint kAppGLBumpTextureUnits = 2u;

// GL 4.6 compatibility section 21.6: the enables of the ENABLE_BIT group
// (the "enable" attribute of the state tables) that the context keeps one
// value of. DEPTH_CLAMP follows its two planes. The texture enables of each
// unit, the scissor test of each viewport and the blend enable of each draw
// buffer are saved by index (kAppGLAttribTextureEnableCaps over the
// kAppGLAttribTextureUnits units glEnablei addresses).
constexpr GLenum kAppGLAttribEnableCaps[] = {
    GL_ALPHA_TEST, GL_COLOR_LOGIC_OP, GL_COLOR_MATERIAL,
    GL_COLOR_SUM, GL_CULL_FACE, GL_DEPTH_BOUNDS_TEST_EXT,
    GL_DEPTH_CLAMP_NEAR_AMD, GL_DEPTH_CLAMP_FAR_AMD, GL_DEPTH_TEST, GL_DITHER,
    GL_FOG, GL_FRAMEBUFFER_SRGB, GL_LIGHTING, GL_LINE_SMOOTH, GL_LINE_STIPPLE,
    GL_MULTISAMPLE, GL_NORMALIZE, GL_POINT_SMOOTH, GL_POINT_SPRITE,
    GL_POLYGON_OFFSET_FILL, GL_POLYGON_OFFSET_LINE, GL_POLYGON_OFFSET_POINT,
    GL_POLYGON_SMOOTH, GL_POLYGON_STIPPLE, GL_PROGRAM_POINT_SIZE,
    GL_RESCALE_NORMAL, GL_SAMPLE_ALPHA_TO_COVERAGE, GL_SAMPLE_ALPHA_TO_ONE,
    GL_SAMPLE_COVERAGE, GL_SAMPLE_SHADING, GL_STENCIL_TEST,
    GL_VERTEX_PROGRAM_TWO_SIDE,
};
// The lights and the clip planes of the group, LIGHT0 + i and
// CLIP_DISTANCE0 + i.
constexpr GLenum kAppGLAttribIndexedEnableCount = 8u;
constexpr GLenum kAppGLAttribTextureEnableCaps[] = {
    GL_TEXTURE_1D, GL_TEXTURE_2D, GL_TEXTURE_3D, GL_TEXTURE_CUBE_MAP,
    GL_TEXTURE_RECTANGLE, GL_TEXTURE_GEN_S, GL_TEXTURE_GEN_T,
    GL_TEXTURE_GEN_R, GL_TEXTURE_GEN_Q,
};
constexpr GLuint kAppGLAttribTextureUnits = 144u;
constexpr std::size_t kAppGLAttribTextureEnableCapCount =
    sizeof(kAppGLAttribTextureEnableCaps) / sizeof(kAppGLAttribTextureEnableCaps[0]);

GLuint legacyTexCoordClientArrayUnit(GLuint unit) {
    return unit < MatrixStateMirror::kMaxTextureUnits ? unit : 0u;
}

std::size_t appglLegacyClientArrayComponentSize(GLenum type) {
    switch (type) {
        case GL_BYTE:
        case GL_UNSIGNED_BYTE:
            return 1;
        case GL_SHORT:
        case GL_UNSIGNED_SHORT:
        case GL_HALF_FLOAT:
            return 2;
        case GL_INT:
        case GL_UNSIGNED_INT:
        case GL_FLOAT:
        // VertexAttribPointer's FIXED (GL 4.6 core section 10.3.2): the
        // fixed-function arrays refuse it, so only a generic array holds it.
        case GL_FIXED:
            return 4;
        case GL_DOUBLE:
            return 8;
        default:
            return 0;
    }
}

// The packed vertex types: one 32-bit word holds all four components.
bool appglLegacyClientArrayTypeIsPacked(GLenum type) {
    return type == GL_INT_2_10_10_10_REV ||
           type == GL_UNSIGNED_INT_2_10_10_10_REV;
}

// BGRA as the size of an array (GL 4.6 core section 10.3.2, compatibility
// section 10.3.3): four values per element, the first, second, third and
// fourth taken from the third, second, first and fourth in memory; in a
// packed word x is in bits 20-29 and z in bits 0-9 (table 10.5).
bool appglVertexArraySizeIsBgra(GLint size) {
    return size == static_cast<GLint>(GL_BGRA);
}

// The number of values one array element holds: its size, four for BGRA.
GLint appglVertexArrayComponentCount(GLint size) {
    return appglVertexArraySizeIsBgra(size) ? 4 : size;
}

// Bytes one array element occupies: a packed word, or `componentCount`
// components of `type`. Zero for a type the reader cannot decode. The
// packed float type of a generic array (UNSIGNED_INT_10F_11F_11F_REV, GL 4.6
// core section 10.3.2) is one word as well.
std::size_t appglLegacyClientArrayElementSize(GLenum type,
                                              GLint componentCount) {
    if (appglLegacyClientArrayTypeIsPacked(type) ||
        type == GL_UNSIGNED_INT_10F_11F_11F_REV) {
        return sizeof(GLuint);
    }
    return static_cast<std::size_t>(std::max<GLint>(
               appglVertexArrayComponentCount(componentCount), 0)) *
        appglLegacyClientArrayComponentSize(type);
}

bool appglLegacyClientArrayTypeConvertibleToFloat(GLenum type) {
    return appglLegacyClientArrayTypeIsPacked(type) ||
        type == GL_UNSIGNED_INT_10F_11F_11F_REV ||
        appglLegacyClientArrayComponentSize(type) != 0;
}

// GL 4.6 compatibility section 10.3.3 and table 10.4: VertexPointer takes
// two to four values an element of SHORT, INT, HALF_FLOAT, FLOAT, DOUBLE or
// a packed type, each converted to floating point. Whether the conventional
// vertex array is one the program and copy routes can read: enabled, with
// storage (a pointer or a buffer) and such a type and size.
template <typename LegacyArray>
static bool appglLegacyVertexArrayReadable(const LegacyArray& array) {
    return array.enabled &&
        (array.pointer != nullptr || array.bufferName != 0) &&
        appglLegacyClientArrayTypeConvertibleToFloat(array.type) &&
        array.size >= 2 && array.size <= 4;
}

// GL 4.6 compatibility section 10.3.3 and table 10.4: the texture coordinate,
// normal and fog coordinate arrays take every type their commands accept,
// each element converted to floating point. Whether such an array is one the
// program routes can read: enabled, with storage (a pointer or a buffer) and
// such a type and size.
template <typename LegacyArray>
static bool appglLegacyConventionalArrayReadable(const LegacyArray& array) {
    return array.enabled &&
        (array.pointer != nullptr || array.bufferName != 0) &&
        appglLegacyClientArrayTypeConvertibleToFloat(array.type) &&
        array.size >= 1 && array.size <= 4;
}

template <typename T>
T appglReadUnalignedScalar(const std::uint8_t* ptr) {
    T value{};
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

float appglLegacyClientArrayComponentAsFloat(const std::uint8_t* ptr,
                                             GLenum type,
                                             bool normalized) {
    switch (type) {
        case GL_BYTE: {
            const auto value = appglReadUnalignedScalar<GLbyte>(ptr);
            if (!normalized) {
                return static_cast<float>(value);
            }
            return std::max(-1.0f, static_cast<float>(value) / 127.0f);
        }
        case GL_UNSIGNED_BYTE: {
            const auto value = appglReadUnalignedScalar<GLubyte>(ptr);
            return normalized
                ? static_cast<float>(value) / 255.0f
                : static_cast<float>(value);
        }
        case GL_SHORT: {
            const auto value = appglReadUnalignedScalar<GLshort>(ptr);
            if (!normalized) {
                return static_cast<float>(value);
            }
            return std::max(-1.0f, static_cast<float>(value) / 32767.0f);
        }
        case GL_UNSIGNED_SHORT: {
            const auto value = appglReadUnalignedScalar<GLushort>(ptr);
            return normalized
                ? static_cast<float>(value) / 65535.0f
                : static_cast<float>(value);
        }
        case GL_INT: {
            const auto value = appglReadUnalignedScalar<GLint>(ptr);
            if (!normalized) {
                return static_cast<float>(value);
            }
            return std::max(
                -1.0f,
                static_cast<float>(static_cast<double>(value) / 2147483647.0));
        }
        case GL_UNSIGNED_INT: {
            const auto value = appglReadUnalignedScalar<GLuint>(ptr);
            return normalized
                ? static_cast<float>(
                      static_cast<double>(value) / 4294967295.0)
                : static_cast<float>(value);
        }
        case GL_HALF_FLOAT:
            return halfToFloat(appglReadUnalignedScalar<std::uint16_t>(ptr));
        // GL 4.6 core table 2.2 and section 10.3.2: fixed is a signed two's
        // complement 16.16 scaled integer, a floating-point type whose
        // normalized flag is ignored.
        case GL_FIXED:
            return static_cast<float>(
                static_cast<double>(appglReadUnalignedScalar<GLint>(ptr)) /
                65536.0);
        case GL_FLOAT:
            return appglReadUnalignedScalar<GLfloat>(ptr);
        case GL_DOUBLE:
            return static_cast<float>(appglReadUnalignedScalar<GLdouble>(ptr));
        default:
            return 0.0f;
    }
}

bool appglLegacyClientArrayReadFloatVector(const std::uint8_t* base,
                                           std::size_t availableBytes,
                                           GLuint sourceIndex,
                                           std::size_t stride,
                                           GLint componentCount,
                                           GLenum type,
                                           bool normalizeIntegral,
                                           const float defaults[4],
                                           float out[4]) {
    const std::size_t componentSize =
        appglLegacyClientArrayComponentSize(type);
    const std::size_t need =
        appglLegacyClientArrayElementSize(type, componentCount);
    const bool bgra = appglVertexArraySizeIsBgra(componentCount);
    componentCount = appglVertexArrayComponentCount(componentCount);
    if (base == nullptr || need == 0 || componentCount < 1 ||
        componentCount > 4) {
        return false;
    }
    if (stride != 0 &&
        sourceIndex >
            std::numeric_limits<std::size_t>::max() / stride) {
        return false;
    }
    const std::size_t offset = static_cast<std::size_t>(sourceIndex) * stride;
    if (offset > availableBytes || need > availableBytes - offset) {
        return false;
    }
    for (std::size_t component = 0; component < 4; ++component) {
        out[component] = defaults[component];
    }
    if (type == GL_UNSIGNED_INT_10F_11F_11F_REV) {
        // Two 11-bit and one 10-bit unsigned float in one word (GL 4.6 core
        // sections 10.3.2 and 2.3.4.3-2.3.4.4): x in bits 0-10, y in 11-21,
        // z in 22-31; never normalized. The array takes the first
        // `componentCount` of the three.
        double unpacked[3] = {};
        unpackUF_10F11F11F_REV(appglReadUnalignedScalar<GLuint>(base + offset),
                               unpacked[0], unpacked[1], unpacked[2]);
        for (GLint component = 0; component < componentCount && component < 3;
             ++component) {
            out[component] = static_cast<float>(unpacked[component]);
        }
        return true;
    }
    if (appglLegacyClientArrayTypeIsPacked(type)) {
        // x is in bits 0-9, y in 10-19, z in 20-29 and w in 30-31. The word
        // always unpacks to four values; the array takes the first
        // `componentCount` of them.
        GLfloat unpacked[4] = {};
        GLContext::unpackPacked2101010(
            type, appglReadUnalignedScalar<GLuint>(base + offset),
            normalizeIntegral, unpacked);
        for (GLint component = 0; component < componentCount; ++component) {
            out[component] = unpacked[component];
        }
        // BGRA: the first value is the third of the element, the third
        // the first.
        if (bgra) {
            std::swap(out[0], out[2]);
        }
        return true;
    }
    for (GLint component = 0; component < componentCount; ++component) {
        out[component] = appglLegacyClientArrayComponentAsFloat(
            base + offset +
                static_cast<std::size_t>(component) * componentSize,
            type,
            normalizeIntegral && type != GL_FLOAT && type != GL_DOUBLE);
    }
    if (bgra) {
        std::swap(out[0], out[2]);
    }
    return true;
}

float appglClipControlWindowY(GLenum clipOrigin,
                              GLfloat viewportY,
                              GLsizei viewportHeight,
                              float ndcY) {
    const float normalizedY = clipOrigin == GL_UPPER_LEFT
        ? (1.0f - ndcY) * 0.5f
        : (ndcY + 1.0f) * 0.5f;
    return static_cast<float>(viewportY) +
        normalizedY * static_cast<float>(viewportHeight);
}

// GL 4.6 compatibility section 14.6.1, equation 14.8: whether a polygon of
// `count` vertices is front-facing. The sign of its area in window
// coordinates decides, reversed under FrontFace(CW); a polygon whose area
// is not positive is back-facing. The viewport transformation scales x and
// y by the viewport's positive width and height, and under the upper-left
// clip origin y is negated twice (the y_d of section 13.7 and the f of
// equation 14.8), so the sign is that of the area of the normalized device
// coordinates x_c / w_c, y_c / w_c. `clipMatrix` takes a vertex's
// coordinates (`positionAt(i)`, four floats) to its clip coordinates. A
// polygon with a vertex at w_c <= 0 is drawn only where it lies in front of
// the eye (section 13.7): the orientation of that part is the sign of the
// determinants of its fan's triangles in (x_c, y_c, w_c), which equal the
// area above times w_c of each vertex where every w_c is positive.
template <typename PositionAt>
bool appglPolygonFrontFacing(const Matrix4& clipMatrix,
                             GLenum frontFace,
                             std::size_t count,
                             PositionAt positionAt) {
    if (count < 3) {
        return false;
    }
    auto clipAt = [&](std::size_t index) {
        const float* p = positionAt(index);
        static constexpr int kRows[3] = {0, 1, 3};
        std::array<double, 3> clip{};
        for (int k = 0; k < 3; ++k) {
            const int row = kRows[k];
            clip[static_cast<std::size_t>(k)] =
                static_cast<double>(clipMatrix.m[0 * 4 + row]) * p[0] +
                static_cast<double>(clipMatrix.m[1 * 4 + row]) * p[1] +
                static_cast<double>(clipMatrix.m[2 * 4 + row]) * p[2] +
                static_cast<double>(clipMatrix.m[3 * 4 + row]) * p[3];
        }
        return clip;
    };
    const std::array<double, 3> first = clipAt(0);
    std::array<double, 3> previous = first;
    bool inFrontOfEye = first[2] > 0.0;
    double deviceArea = 0.0;
    double fanDeterminant = 0.0;
    for (std::size_t i = 1; i <= count; ++i) {
        const std::array<double, 3> current = i < count ? clipAt(i) : first;
        if (!(current[2] > 0.0)) {
            inFrontOfEye = false;
        }
        if (inFrontOfEye) {
            deviceArea += (previous[0] / previous[2]) * (current[1] / current[2]) -
                          (current[0] / current[2]) * (previous[1] / previous[2]);
        }
        if (i >= 2 && i < count) {
            fanDeterminant +=
                first[0] * (previous[1] * current[2] - previous[2] * current[1]) -
                first[1] * (previous[0] * current[2] - previous[2] * current[0]) +
                first[2] * (previous[0] * current[1] - previous[1] * current[0]);
        }
        previous = current;
    }
    const double area = inFrontOfEye ? deviceArea : fanDeterminant;
    return frontFace == GL_CW ? area < 0.0 : area > 0.0;
}

// The formats of base internal format DEPTH_COMPONENT or DEPTH_STENCIL:
// a fixed-function lookup of such a texture follows DEPTH_TEXTURE_MODE,
// TEXTURE_COMPARE_MODE and TEXTURE_COMPARE_FUNC (GL 4.6 compatibility
// section 8.23.1).
bool appglImmediateTextureFormatIsDepth(GLenum internalFormat) {
    switch (internalFormat) {
        case GL_DEPTH_COMPONENT:
        case GL_DEPTH_COMPONENT16:
        case GL_DEPTH_COMPONENT24:
        case GL_DEPTH_COMPONENT32:
        case GL_DEPTH_COMPONENT32F:
        case GL_DEPTH_STENCIL:
        case GL_DEPTH24_STENCIL8:
        case GL_DEPTH32F_STENCIL8:
            return true;
        default:
            return false;
    }
}

// The formats of base internal format DEPTH_STENCIL.
bool appglImmediateTextureFormatIsDepthStencil(GLenum internalFormat) {
    return internalFormat == GL_DEPTH_STENCIL ||
           internalFormat == GL_DEPTH24_STENCIL8 ||
           internalFormat == GL_DEPTH32F_STENCIL8;
}

// A DEPTH_STENCIL texture whose DEPTH_STENCIL_TEXTURE_MODE is
// STENCIL_INDEX returns its stencil indices (section 8.23.1: r = St), and
// no comparison is made. The indices are integers, which the texture
// functions here do not apply: such a lookup takes no texture function
// and compares nothing.
bool appglImmediateTextureReadsStencilIndex(GLenum internalFormat,
                                            const GLTextureParameters& params) {
    return appglImmediateTextureFormatIsDepthStencil(internalFormat) &&
           params.depthStencilTextureMode == GL_STENCIL_INDEX;
}

// Section 8.23.1: "If the texture's internal format indicates a
// fixed-point depth texture, then Dt and Dref are clamped to the range
// [0, 1]; otherwise no clamping is performed."
bool appglImmediateTextureDepthIsFixedPoint(GLenum internalFormat) {
    return internalFormat != GL_DEPTH_COMPONENT32F &&
           internalFormat != GL_DEPTH32F_STENCIL8;
}

// The comparison function of a fixed-function lookup (GL 4.6
// compatibility section 8.23.1): TEXTURE_COMPARE_FUNC while the texture's
// base internal format is DEPTH_COMPONENT, or DEPTH_STENCIL with its
// depth read (DEPTH_STENCIL_TEXTURE_MODE DEPTH_COMPONENT), and
// TEXTURE_COMPARE_MODE is COMPARE_REF_TO_TEXTURE, else 0. `params` is the
// lookup's state: the bound sampler object's where one is bound (section
// 8.2).
GLenum appglImmediateTextureCompareFunc(GLenum internalFormat,
                                        const GLTextureParameters& params) {
    if (!appglImmediateTextureFormatIsDepth(internalFormat) ||
        appglImmediateTextureReadsStencilIndex(internalFormat, params) ||
        params.compareMode != GL_COMPARE_REF_TO_TEXTURE) {
        return 0;
    }
    return static_cast<GLenum>(params.compareFunc);
}

std::uint32_t appglImmediateDepthTextureBaseClass(GLint depthTextureMode) {
    switch (depthTextureMode) {
        case GL_ALPHA:
            return kAppGLImmediateTextureBaseAlpha;
        case GL_INTENSITY:
            return kAppGLImmediateTextureBaseIntensity;
        case GL_RED:
            return kAppGLImmediateTextureBaseRGB;
        case GL_LUMINANCE:
        default:
            return kAppGLImmediateTextureBaseLuminance;
    }
}

std::uint32_t appglImmediateTextureBaseClass(
    GLenum internalFormat,
    const GLTextureParameters* params = nullptr
) {
    if (appglImmediateTextureFormatIsDepth(internalFormat)) {
        if (params != nullptr &&
            appglImmediateTextureReadsStencilIndex(internalFormat, *params)) {
            return 0u;
        }
        return appglImmediateDepthTextureBaseClass(
            params != nullptr ? params->depthTextureMode : GL_LUMINANCE);
    }
    switch (internalFormat) {
        // The texture functions of the LUMINANCE and LUMINANCE_ALPHA base
        // formats apply to LATC1, and to LATC2 and 3DC.
        case GL_COMPRESSED_LUMINANCE_LATC1_EXT:
        case GL_COMPRESSED_SIGNED_LUMINANCE_LATC1_EXT:
            return kAppGLImmediateTextureBaseLuminance;
        case GL_COMPRESSED_LUMINANCE_ALPHA_LATC2_EXT:
        case GL_COMPRESSED_SIGNED_LUMINANCE_ALPHA_LATC2_EXT:
        case GL_COMPRESSED_LUMINANCE_ALPHA_3DC_ATI:
            return kAppGLImmediateTextureBaseLuminanceAlpha;
        case GL_ALPHA:
        case GL_ALPHA4:
        case GL_ALPHA8:
        case GL_ALPHA12:
        case GL_ALPHA16:
        case GL_ALPHA16F_ARB:
        case GL_ALPHA32F_ARB:
        case GL_COMPRESSED_ALPHA:
        // EXT_texture_snorm's signed alpha, luminance, luminance-alpha and
        // intensity formats have these base internal formats (the
        // extension's table of sized formats gives them alpha, luminance,
        // luminance and alpha, and intensity bits), so the texture
        // functions of GL 4.6 compatibility tables 16.1 to 16.3 apply to
        // them as to the unsigned rows. A format missing from this switch
        // loses its texture environment: the draw modulates instead.
        case GL_ALPHA_SNORM:
        case GL_ALPHA8_SNORM:
        case GL_ALPHA16_SNORM:
            return kAppGLImmediateTextureBaseAlpha;
        case GL_LUMINANCE:
        case GL_LUMINANCE4:
        case GL_LUMINANCE8:
        case GL_LUMINANCE12:
        case GL_LUMINANCE16:
        case GL_LUMINANCE16F_ARB:
        case GL_LUMINANCE32F_ARB:
        case GL_SLUMINANCE:
        case GL_SLUMINANCE8:
        case GL_COMPRESSED_LUMINANCE:
        case GL_LUMINANCE_SNORM:
        case GL_LUMINANCE8_SNORM:
        case GL_LUMINANCE16_SNORM:
            return kAppGLImmediateTextureBaseLuminance;
        case GL_LUMINANCE_ALPHA:
        case GL_LUMINANCE4_ALPHA4:
        case GL_LUMINANCE6_ALPHA2:
        case GL_LUMINANCE8_ALPHA8:
        case GL_LUMINANCE12_ALPHA4:
        case GL_LUMINANCE12_ALPHA12:
        case GL_LUMINANCE16_ALPHA16:
        case GL_LUMINANCE_ALPHA16F_ARB:
        case GL_LUMINANCE_ALPHA32F_ARB:
        case GL_SLUMINANCE_ALPHA:
        case GL_SLUMINANCE8_ALPHA8:
        case GL_COMPRESSED_LUMINANCE_ALPHA:
        case GL_LUMINANCE_ALPHA_SNORM:
        case GL_LUMINANCE8_ALPHA8_SNORM:
        case GL_LUMINANCE16_ALPHA16_SNORM:
            return kAppGLImmediateTextureBaseLuminanceAlpha;
        case GL_INTENSITY:
        case GL_INTENSITY4:
        case GL_INTENSITY8:
        case GL_INTENSITY12:
        case GL_INTENSITY16:
        case GL_INTENSITY16F_ARB:
        case GL_INTENSITY32F_ARB:
        case GL_COMPRESSED_INTENSITY:
        case GL_INTENSITY_SNORM:
        case GL_INTENSITY8_SNORM:
        case GL_INTENSITY16_SNORM:
            return kAppGLImmediateTextureBaseIntensity;
        // ARB_texture_rg's RED and RG base formats. GL treats them as RGB for
        // texture-environment purposes -- green and blue read 0, alpha reads 1
        // -- so they belong in this group.
        //
        // Their absence was not a mis-classification, it was a GATE: callers
        // test `baseClass != 0` before copying ANY texture-env state into the
        // draw, so a RED/RG texture silently lost GL_TEXTURE_ENV_MODE and the
        // shader fell through to a hard-coded MODULATE. That surfaced as two
        // unrelated-looking failures -- a wrong alpha on R16F mipmaps, and
        // black where green was expected on a swizzle test -- which are the
        // same fallback hitting the alpha channel and the colour channels.
        //
        // Integer R/RG are deliberately NOT added: they do not go through the
        // fixed-function texture-environment path.
        //
        // RGTC1 and RGTC2 have the RED and RG base formats, and the BPTC
        // float formats the RGB base format.
        case GL_COMPRESSED_RED_RGTC1:
        case GL_COMPRESSED_SIGNED_RED_RGTC1:
        case GL_COMPRESSED_RG_RGTC2:
        case GL_COMPRESSED_SIGNED_RG_RGTC2:
        case GL_COMPRESSED_RGB_BPTC_SIGNED_FLOAT:
        case GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT:
            return kAppGLImmediateTextureBaseRGB;
        // The BPTC unorm formats have the RGBA base format.
        case GL_COMPRESSED_RGBA_BPTC_UNORM:
        case GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM:
            return kAppGLImmediateTextureBaseRGBA;
        case GL_RED:
        case GL_R8:
        // The unsized signed spellings are base internal formats of
        // EXT_texture_snorm and take the class of their sized members.
        case GL_RED_SNORM:
        case GL_R8_SNORM:
        case GL_R16:
        case GL_R16_SNORM:
        case GL_R16F:
        case GL_R32F:
        case GL_RG:
        case GL_RG8:
        case GL_RG_SNORM:
        case GL_RG8_SNORM:
        case GL_RG16:
        case GL_RG16_SNORM:
        case GL_RG16F:
        case GL_RG32F:
        case GL_RGB:
        case GL_R3_G3_B2:
        case GL_RGB4:
        case GL_RGB5:
        case GL_RGB8:
        case GL_RGB10:
        case GL_RGB12:
        case GL_RGB16:
        case GL_RGB565:
        case GL_RGB_SNORM:
        case GL_RGB8_SNORM:
        case GL_RGB16_SNORM:
        case GL_RGB16F:
        case GL_RGB32F:
        case GL_SRGB:
        case GL_SRGB8:
        case GL_SR8_EXT:
        case GL_SRG8_EXT:
            return kAppGLImmediateTextureBaseRGB;
        case GL_RGBA:
        case GL_RGBA2:
        case GL_RGBA4:
        case GL_RGB5_A1:
        case GL_RGBA8:
        case GL_RGB10_A2:
        case GL_RGBA12:
        case GL_RGBA16:
        case GL_RGBA_SNORM:
        case GL_RGBA8_SNORM:
        case GL_RGBA16_SNORM:
        case GL_RGBA16F:
        case GL_RGBA32F:
        case GL_SRGB_ALPHA:
        case GL_SRGB8_ALPHA8:
            return kAppGLImmediateTextureBaseRGBA;
        default:
            break;
    }
    // The block-compressed colour formats and the two packed float formats
    // take the texture functions of their base internal format (GL 4.6
    // compatibility tables 8.12 and 8.14; EXT_texture_compression_s3tc and
    // EXT_texture_sRGB for the S3TC rows): RGB or RGBA. They were missing
    // from the switch above, which returned 0 for them, and the callers'
    // `baseClass != 0` gate then copied no texture-environment state into
    // the draw: REPLACE, DECAL, BLEND, ADD and COMBINE all fell to the
    // hard-coded MODULATE. The LATC, RGTC and BPTC formats are listed with
    // the commits that bring them in. (The RGB arm comes last so that the
    // text of this switch does not repeat the end of the one above.)
    switch (internalFormat) {
        case GL_COMPRESSED_RGBA:
        case GL_COMPRESSED_SRGB_ALPHA:
        case GL_COMPRESSED_RGBA_S3TC_DXT1_EXT:
        case GL_COMPRESSED_RGBA_S3TC_DXT3_EXT:
        case GL_COMPRESSED_RGBA_S3TC_DXT5_EXT:
        case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT:
        case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT:
        case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT:
        case GL_COMPRESSED_RGB8_PUNCHTHROUGH_ALPHA1_ETC2:
        case GL_COMPRESSED_SRGB8_PUNCHTHROUGH_ALPHA1_ETC2:
        case GL_COMPRESSED_RGBA8_ETC2_EAC:
        case GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC:
            return kAppGLImmediateTextureBaseRGBA;
        case GL_COMPRESSED_RED:
        case GL_COMPRESSED_RG:
        case GL_COMPRESSED_RGB:
        case GL_COMPRESSED_SRGB:
        case GL_COMPRESSED_RGB_S3TC_DXT1_EXT:
        case GL_COMPRESSED_SRGB_S3TC_DXT1_EXT:
        case GL_COMPRESSED_RGB8_ETC2:
        case GL_COMPRESSED_SRGB8_ETC2:
        case GL_COMPRESSED_R11_EAC:
        case GL_COMPRESSED_SIGNED_R11_EAC:
        case GL_COMPRESSED_RG11_EAC:
        case GL_COMPRESSED_SIGNED_RG11_EAC:
        case GL_R11F_G11F_B10F:
        case GL_RGB9_E5:
            return kAppGLImmediateTextureBaseRGB;
        // 3DFX_texture_compression_FXT1, while the extension is offered.
        case GL_COMPRESSED_RGBA_FXT1_3DFX:
            return fxt1FormatsActive() ? kAppGLImmediateTextureBaseRGBA : 0u;
        case GL_COMPRESSED_RGB_FXT1_3DFX:
            return fxt1FormatsActive() ? kAppGLImmediateTextureBaseRGB : 0u;
        default:
            return 0u;
    }
}

GLfloat appglImmediateTextureComponent(
    const std::array<GLfloat, 4>& color,
    GLint component
) {
    switch (component) {
        case GL_RED: return color[0];
        case GL_GREEN: return color[1];
        case GL_BLUE: return color[2];
        case GL_ALPHA: return color[3];
        case GL_ZERO: return 0.0f;
        case GL_ONE: return 1.0f;
        default: return color[0];
    }
}

std::array<GLfloat, 4> appglImmediateBaseBorderColor(
    GLenum internalFormat,
    const std::array<GLfloat, 4>& border
) {
    switch (internalFormat) {
        // The border colour is taken as a colour of the texture's base format:
        // LUMINANCE for LATC1, LUMINANCE_ALPHA for LATC2 and 3DC.
        case GL_COMPRESSED_LUMINANCE_LATC1_EXT:
        case GL_COMPRESSED_SIGNED_LUMINANCE_LATC1_EXT:
            return {border[0], border[0], border[0], 1.0f};
        case GL_COMPRESSED_LUMINANCE_ALPHA_LATC2_EXT:
        case GL_COMPRESSED_SIGNED_LUMINANCE_ALPHA_LATC2_EXT:
        case GL_COMPRESSED_LUMINANCE_ALPHA_3DC_ATI:
            return {border[0], border[0], border[0], border[3]};
        case GL_ALPHA:
        case GL_ALPHA4:
        case GL_ALPHA8:
        case GL_ALPHA12:
        case GL_ALPHA16:
        case GL_ALPHA16F_ARB:
        case GL_ALPHA32F_ARB:
        // GL 4.6 compatibility section 8.14.2: the border values are taken
        // as an RGBA colour matched to the internal format as in table
        // 8.18, so the signed alpha, luminance, luminance-alpha and
        // intensity formats of EXT_texture_snorm expand the border like
        // their unsigned namesakes.
        case GL_ALPHA_SNORM:
        case GL_ALPHA8_SNORM:
        case GL_ALPHA16_SNORM:
            return {0.0f, 0.0f, 0.0f, border[3]};
        case GL_LUMINANCE_SNORM:
        case GL_LUMINANCE8_SNORM:
        case GL_LUMINANCE16_SNORM:
        case GL_LUMINANCE:
        case GL_LUMINANCE4:
        case GL_LUMINANCE8:
        case GL_LUMINANCE12:
        case GL_LUMINANCE16:
        case GL_LUMINANCE16F_ARB:
        case GL_LUMINANCE32F_ARB:
        // The sRGB luminance formats have the LUMINANCE and LUMINANCE_ALPHA
        // base formats (EXT_texture_sRGB), so their border colour takes the
        // same components as the linear ones.
        case GL_SLUMINANCE:
        case GL_SLUMINANCE8:
            return {border[0], border[0], border[0], 1.0f};
        case GL_LUMINANCE_ALPHA_SNORM:
        case GL_LUMINANCE8_ALPHA8_SNORM:
        case GL_LUMINANCE16_ALPHA16_SNORM:
        case GL_LUMINANCE_ALPHA:
        case GL_LUMINANCE4_ALPHA4:
        case GL_LUMINANCE6_ALPHA2:
        case GL_LUMINANCE8_ALPHA8:
        case GL_LUMINANCE12_ALPHA4:
        case GL_LUMINANCE12_ALPHA12:
        case GL_LUMINANCE16_ALPHA16:
        case GL_LUMINANCE_ALPHA16F_ARB:
        case GL_LUMINANCE_ALPHA32F_ARB:
        case GL_SLUMINANCE_ALPHA:
        case GL_SLUMINANCE8_ALPHA8:
            return {border[0], border[0], border[0], border[3]};
        case GL_INTENSITY:
        case GL_INTENSITY4:
        case GL_INTENSITY8:
        case GL_INTENSITY12:
        case GL_INTENSITY16:
        case GL_INTENSITY16F_ARB:
        case GL_INTENSITY32F_ARB:
        case GL_INTENSITY_SNORM:
        case GL_INTENSITY8_SNORM:
        case GL_INTENSITY16_SNORM:
            return {border[0], border[0], border[0], border[0]};
        case GL_RED:
        case GL_R8:
        case GL_R16:
        case GL_R16F:
        case GL_R32F:
        case GL_RED_SNORM:
        case GL_R8_SNORM:
        case GL_R16_SNORM:
        case GL_SR8_EXT:
            return {border[0], 0.0f, 0.0f, 1.0f};
        case GL_RG:
        case GL_RG8:
        case GL_RG16:
        case GL_RG16F:
        case GL_RG32F:
        case GL_RG_SNORM:
        case GL_RG8_SNORM:
        case GL_RG16_SNORM:
        case GL_SRG8_EXT:
            return {border[0], border[1], 0.0f, 1.0f};
        default:
            break;
    }
    // The border colour is taken as a colour of the texture's base format:
    // RED for RGTC1, RG for RGTC2, RGB for the BPTC float formats.
    switch (internalFormat) {
        case GL_COMPRESSED_RED_RGTC1:
        case GL_COMPRESSED_SIGNED_RED_RGTC1:
            return {border[0], 0.0f, 0.0f, 1.0f};
        case GL_COMPRESSED_RG_RGTC2:
        case GL_COMPRESSED_SIGNED_RG_RGTC2:
            return {border[0], border[1], 0.0f, 1.0f};
        case GL_COMPRESSED_RGB_BPTC_SIGNED_FLOAT:
        case GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT:
            return {border[0], border[1], border[2], 1.0f};
        default:
            break;
    }
    if (isDepthFormat(internalFormat)) {
        return {border[0], border[0], border[0], 1.0f};
    }
    if (isRGBFamilyWithoutAlpha(internalFormat)) {
        return {border[0], border[1], border[2], 1.0f};
    }
    return border;
}

std::array<GLfloat, 4> appglImmediateResolvedBorderColor(
    GLenum internalFormat,
    const GLTextureParameters& params
) {
    const std::array<GLfloat, 4> base =
        appglImmediateBaseBorderColor(internalFormat, params.borderColor);
    return {
        appglImmediateTextureComponent(base, params.swizzle[0]),
        appglImmediateTextureComponent(base, params.swizzle[1]),
        appglImmediateTextureComponent(base, params.swizzle[2]),
        appglImmediateTextureComponent(base, params.swizzle[3]),
    };
}

std::uint8_t appglImmediateMultiplyByte(std::uint8_t a, std::uint8_t b) {
    return static_cast<std::uint8_t>(
        (static_cast<unsigned>(a) * static_cast<unsigned>(b) + 127u) / 255u);
}

std::uint8_t appglImmediateBlendByte(std::uint8_t a, std::uint8_t b, std::uint8_t factor) {
    return static_cast<std::uint8_t>(
        (static_cast<unsigned>(a) * static_cast<unsigned>(255u - factor) +
         static_cast<unsigned>(b) * static_cast<unsigned>(factor) + 127u) / 255u);
}

std::uint8_t appglImmediateAddByte(std::uint8_t a, std::uint8_t b) {
    return static_cast<std::uint8_t>(
        std::min<unsigned>(255u, static_cast<unsigned>(a) + static_cast<unsigned>(b)));
}

std::uint8_t appglImmediateFloatToByte(GLfloat value) {
    return static_cast<std::uint8_t>(
        std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
}

std::uint8_t appglImmediateSwizzleComponent(const std::uint8_t texel[4], GLint swizzle) {
    switch (swizzle) {
        case GL_RED: return texel[0];
        case GL_GREEN: return texel[1];
        case GL_BLUE: return texel[2];
        case GL_ALPHA: return texel[3];
        case GL_ONE: return 255u;
        case GL_ZERO:
        default:
            return 0u;
    }
}

void appglImmediateApplyTextureEnv(GLenum envMode,
                                   std::uint32_t textureBaseClass,
                                   const std::uint8_t incoming[4],
                                   const std::uint8_t sampled[4],
                                   const std::uint8_t envColor[4],
                                   std::uint8_t out[4]) {
    const std::uint8_t texLum = sampled[0];
    const std::uint8_t texAlpha = sampled[3];
    switch (envMode) {
        case GL_REPLACE:
            switch (textureBaseClass) {
                case kAppGLImmediateTextureBaseAlpha:
                    out[0] = incoming[0];
                    out[1] = incoming[1];
                    out[2] = incoming[2];
                    out[3] = texAlpha;
                    return;
                case kAppGLImmediateTextureBaseLuminance:
                    out[0] = texLum;
                    out[1] = texLum;
                    out[2] = texLum;
                    out[3] = incoming[3];
                    return;
                case kAppGLImmediateTextureBaseLuminanceAlpha:
                    out[0] = texLum;
                    out[1] = texLum;
                    out[2] = texLum;
                    out[3] = texAlpha;
                    return;
                case kAppGLImmediateTextureBaseIntensity:
                    out[0] = texLum;
                    out[1] = texLum;
                    out[2] = texLum;
                    out[3] = texLum;
                    return;
                case kAppGLImmediateTextureBaseRGB:
                    out[0] = sampled[0];
                    out[1] = sampled[1];
                    out[2] = sampled[2];
                    out[3] = incoming[3];
                    return;
                case kAppGLImmediateTextureBaseRGBA:
                default:
                    std::memcpy(out, sampled, 4u);
                    return;
            }
        case GL_DECAL:
            if (textureBaseClass == kAppGLImmediateTextureBaseRGB) {
                out[0] = sampled[0];
                out[1] = sampled[1];
                out[2] = sampled[2];
                out[3] = incoming[3];
                return;
            }
            if (textureBaseClass == kAppGLImmediateTextureBaseRGBA) {
                out[0] = appglImmediateBlendByte(incoming[0], sampled[0], texAlpha);
                out[1] = appglImmediateBlendByte(incoming[1], sampled[1], texAlpha);
                out[2] = appglImmediateBlendByte(incoming[2], sampled[2], texAlpha);
                out[3] = incoming[3];
                return;
            }
            std::memcpy(out, incoming, 4u);
            return;
        case GL_BLEND:
            switch (textureBaseClass) {
                case kAppGLImmediateTextureBaseAlpha:
                    out[0] = incoming[0];
                    out[1] = incoming[1];
                    out[2] = incoming[2];
                    out[3] = appglImmediateMultiplyByte(incoming[3], texAlpha);
                    return;
                case kAppGLImmediateTextureBaseLuminance:
                    out[0] = appglImmediateBlendByte(incoming[0], envColor[0], texLum);
                    out[1] = appglImmediateBlendByte(incoming[1], envColor[1], texLum);
                    out[2] = appglImmediateBlendByte(incoming[2], envColor[2], texLum);
                    out[3] = incoming[3];
                    return;
                case kAppGLImmediateTextureBaseLuminanceAlpha:
                    out[0] = appglImmediateBlendByte(incoming[0], envColor[0], texLum);
                    out[1] = appglImmediateBlendByte(incoming[1], envColor[1], texLum);
                    out[2] = appglImmediateBlendByte(incoming[2], envColor[2], texLum);
                    out[3] = appglImmediateMultiplyByte(incoming[3], texAlpha);
                    return;
                case kAppGLImmediateTextureBaseIntensity:
                    out[0] = appglImmediateBlendByte(incoming[0], envColor[0], texLum);
                    out[1] = appglImmediateBlendByte(incoming[1], envColor[1], texLum);
                    out[2] = appglImmediateBlendByte(incoming[2], envColor[2], texLum);
                    out[3] = appglImmediateBlendByte(incoming[3], envColor[3], texLum);
                    return;
                case kAppGLImmediateTextureBaseRGB:
                    out[0] = appglImmediateBlendByte(incoming[0], envColor[0], sampled[0]);
                    out[1] = appglImmediateBlendByte(incoming[1], envColor[1], sampled[1]);
                    out[2] = appglImmediateBlendByte(incoming[2], envColor[2], sampled[2]);
                    out[3] = incoming[3];
                    return;
                case kAppGLImmediateTextureBaseRGBA:
                default:
                    out[0] = appglImmediateBlendByte(incoming[0], envColor[0], sampled[0]);
                    out[1] = appglImmediateBlendByte(incoming[1], envColor[1], sampled[1]);
                    out[2] = appglImmediateBlendByte(incoming[2], envColor[2], sampled[2]);
                    out[3] = appglImmediateMultiplyByte(incoming[3], texAlpha);
                    return;
            }
        case GL_ADD:
            switch (textureBaseClass) {
                case kAppGLImmediateTextureBaseAlpha:
                    out[0] = incoming[0];
                    out[1] = incoming[1];
                    out[2] = incoming[2];
                    out[3] = appglImmediateMultiplyByte(incoming[3], texAlpha);
                    return;
                case kAppGLImmediateTextureBaseLuminance:
                    out[0] = appglImmediateAddByte(incoming[0], texLum);
                    out[1] = appglImmediateAddByte(incoming[1], texLum);
                    out[2] = appglImmediateAddByte(incoming[2], texLum);
                    out[3] = incoming[3];
                    return;
                case kAppGLImmediateTextureBaseLuminanceAlpha:
                    out[0] = appglImmediateAddByte(incoming[0], texLum);
                    out[1] = appglImmediateAddByte(incoming[1], texLum);
                    out[2] = appglImmediateAddByte(incoming[2], texLum);
                    out[3] = appglImmediateMultiplyByte(incoming[3], texAlpha);
                    return;
                case kAppGLImmediateTextureBaseIntensity:
                    out[0] = appglImmediateAddByte(incoming[0], texLum);
                    out[1] = appglImmediateAddByte(incoming[1], texLum);
                    out[2] = appglImmediateAddByte(incoming[2], texLum);
                    out[3] = appglImmediateAddByte(incoming[3], texLum);
                    return;
                case kAppGLImmediateTextureBaseRGB:
                    out[0] = appglImmediateAddByte(incoming[0], sampled[0]);
                    out[1] = appglImmediateAddByte(incoming[1], sampled[1]);
                    out[2] = appglImmediateAddByte(incoming[2], sampled[2]);
                    out[3] = incoming[3];
                    return;
                case kAppGLImmediateTextureBaseRGBA:
                default:
                    out[0] = appglImmediateAddByte(incoming[0], sampled[0]);
                    out[1] = appglImmediateAddByte(incoming[1], sampled[1]);
                    out[2] = appglImmediateAddByte(incoming[2], sampled[2]);
                    out[3] = appglImmediateMultiplyByte(incoming[3], texAlpha);
                    return;
            }
        case GL_MODULATE:
        default:
            break;
    }

    switch (textureBaseClass) {
        case kAppGLImmediateTextureBaseAlpha:
            out[0] = incoming[0];
            out[1] = incoming[1];
            out[2] = incoming[2];
            out[3] = appglImmediateMultiplyByte(incoming[3], texAlpha);
            return;
        case kAppGLImmediateTextureBaseLuminance:
            out[0] = appglImmediateMultiplyByte(incoming[0], texLum);
            out[1] = appglImmediateMultiplyByte(incoming[1], texLum);
            out[2] = appglImmediateMultiplyByte(incoming[2], texLum);
            out[3] = incoming[3];
            return;
        case kAppGLImmediateTextureBaseLuminanceAlpha:
            out[0] = appglImmediateMultiplyByte(incoming[0], texLum);
            out[1] = appglImmediateMultiplyByte(incoming[1], texLum);
            out[2] = appglImmediateMultiplyByte(incoming[2], texLum);
            out[3] = appglImmediateMultiplyByte(incoming[3], texAlpha);
            return;
        case kAppGLImmediateTextureBaseIntensity:
            out[0] = appglImmediateMultiplyByte(incoming[0], texLum);
            out[1] = appglImmediateMultiplyByte(incoming[1], texLum);
            out[2] = appglImmediateMultiplyByte(incoming[2], texLum);
            out[3] = appglImmediateMultiplyByte(incoming[3], texLum);
            return;
        case kAppGLImmediateTextureBaseRGB:
            out[0] = appglImmediateMultiplyByte(incoming[0], sampled[0]);
            out[1] = appglImmediateMultiplyByte(incoming[1], sampled[1]);
            out[2] = appglImmediateMultiplyByte(incoming[2], sampled[2]);
            out[3] = incoming[3];
            return;
        case kAppGLImmediateTextureBaseRGBA:
        default:
            out[0] = appglImmediateMultiplyByte(incoming[0], sampled[0]);
            out[1] = appglImmediateMultiplyByte(incoming[1], sampled[1]);
            out[2] = appglImmediateMultiplyByte(incoming[2], sampled[2]);
            out[3] = appglImmediateMultiplyByte(incoming[3], texAlpha);
            return;
    }
}

// The texture source colour (Cs, As) of a sampled 8-bit texel for its base
// internal format (GL 4.6 compatibility table 16.1).
void appglImmediateTextureSourceColor(std::uint32_t textureBaseClass,
                                      const std::uint8_t sampled[4],
                                      GLfloat out[4]) {
    const GLfloat r = static_cast<GLfloat>(sampled[0]) / 255.0f;
    const GLfloat g = static_cast<GLfloat>(sampled[1]) / 255.0f;
    const GLfloat b = static_cast<GLfloat>(sampled[2]) / 255.0f;
    const GLfloat a = static_cast<GLfloat>(sampled[3]) / 255.0f;
    switch (textureBaseClass) {
        case kAppGLImmediateTextureBaseAlpha:
            out[0] = 0.0f; out[1] = 0.0f; out[2] = 0.0f; out[3] = a;
            return;
        case kAppGLImmediateTextureBaseLuminance:
            out[0] = r; out[1] = r; out[2] = r; out[3] = 1.0f;
            return;
        case kAppGLImmediateTextureBaseLuminanceAlpha:
            out[0] = r; out[1] = r; out[2] = r; out[3] = a;
            return;
        case kAppGLImmediateTextureBaseIntensity:
            out[0] = r; out[1] = r; out[2] = r; out[3] = r;
            return;
        case kAppGLImmediateTextureBaseRGB:
            out[0] = r; out[1] = g; out[2] = b; out[3] = 1.0f;
            return;
        case kAppGLImmediateTextureBaseRGBA:
        default:
            out[0] = r; out[1] = g; out[2] = b; out[3] = a;
            return;
    }
}

// The COMBINE texture function of one texture unit (GL 4.6 compatibility
// section 16.1, tables 16.4 to 16.6), evaluated in floating point. `env` is
// the unit's texture environment. `primary` is the fragment's colour before
// any unit and `previous` the result of the unit before this one.
// `unitSource` holds the texture source colours of GL units 0 and 1, zero
// for a unit with no texture to apply; `unit` selects this unit's own.
template <typename Env>
void appglImmediateApplyTextureCombine(const Env& env,
                                       std::size_t unit,
                                       const GLfloat primary[4],
                                       const GLfloat previous[4],
                                       const GLfloat unitSource[2][4],
                                       GLfloat out[4]) {
    static const GLfloat kZero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    const auto source = [&](GLenum name) -> const GLfloat* {
        switch (name) {
            case GL_TEXTURE: return unit < 2u ? unitSource[unit] : kZero;
            case GL_TEXTURE0: return unitSource[0];
            case GL_TEXTURE1: return unitSource[1];
            case GL_CONSTANT: return env.color;
            case GL_PRIMARY_COLOR: return primary;
            case GL_PREVIOUS: return previous;
            default: return kZero;
        }
    };
    GLfloat arg[3][4] = {};
    for (std::size_t n = 0; n < 3; ++n) {
        const GLfloat* rgb = source(env.sourceRGB[n]);
        const GLfloat* alpha = source(env.sourceAlpha[n]);
        for (std::size_t c = 0; c < 3; ++c) {
            switch (env.operandRGB[n]) {
                case GL_ONE_MINUS_SRC_COLOR: arg[n][c] = 1.0f - rgb[c]; break;
                case GL_SRC_ALPHA: arg[n][c] = rgb[3]; break;
                case GL_ONE_MINUS_SRC_ALPHA: arg[n][c] = 1.0f - rgb[3]; break;
                case GL_SRC_COLOR:
                default: arg[n][c] = rgb[c]; break;
            }
        }
        arg[n][3] = env.operandAlpha[n] == GL_ONE_MINUS_SRC_ALPHA
            ? 1.0f - alpha[3]
            : alpha[3];
    }
    const auto combine = [&](GLenum function, std::size_t c) -> GLfloat {
        switch (function) {
            case GL_MODULATE: return arg[0][c] * arg[1][c];
            case GL_ADD: return arg[0][c] + arg[1][c];
            case GL_ADD_SIGNED: return arg[0][c] + arg[1][c] - 0.5f;
            case GL_SUBTRACT: return arg[0][c] - arg[1][c];
            case GL_INTERPOLATE:
                return arg[0][c] * arg[2][c] + arg[1][c] * (1.0f - arg[2][c]);
            case GL_REPLACE:
            default:
                return arg[0][c];
        }
    };
    GLfloat result[4] = {};
    const bool dot3 =
        env.combineRGB == GL_DOT3_RGB || env.combineRGB == GL_DOT3_RGBA;
    if (dot3) {
        const GLfloat dot = 4.0f *
            ((arg[0][0] - 0.5f) * (arg[1][0] - 0.5f) +
             (arg[0][1] - 0.5f) * (arg[1][1] - 0.5f) +
             (arg[0][2] - 0.5f) * (arg[1][2] - 0.5f));
        result[0] = dot;
        result[1] = dot;
        result[2] = dot;
    } else {
        for (std::size_t c = 0; c < 3; ++c) {
            result[c] = combine(env.combineRGB, c);
        }
    }
    // DOT3_RGBA places the dot product in alpha too; the alpha combiner's
    // result is ignored.
    result[3] = env.combineRGB == GL_DOT3_RGBA
        ? result[0]
        : combine(env.combineAlpha, 3u);
    for (std::size_t c = 0; c < 3; ++c) {
        out[c] = std::clamp(result[c] * env.rgbScale, 0.0f, 1.0f);
    }
    out[3] = std::clamp(result[3] * env.alphaScale, 0.0f, 1.0f);
}

GLsizei appglImmediateWrappedTexel(float coord,
                                   GLsizei extent,
                                   GLint wrapMode,
                                   bool& borderSample) {
    if (extent <= 0) {
        borderSample = true;
        return 0;
    }
    const GLint texel = static_cast<GLint>(
        std::floor(coord * static_cast<float>(extent)));
    auto positiveModulo = [](GLint value, GLint divisor) {
        GLint result = value % divisor;
        return result < 0 ? result + divisor : result;
    };
    switch (wrapMode) {
        case GL_REPEAT:
            return positiveModulo(texel, extent);
        case GL_MIRRORED_REPEAT: {
            const GLint period = extent * 2;
            GLint mirrored = positiveModulo(texel, period);
            if (mirrored >= extent) {
                mirrored = period - 1 - mirrored;
            }
            return mirrored;
        }
        case GL_CLAMP_TO_BORDER:
            if (texel < 0 || texel >= extent) {
                borderSample = true;
            }
            return std::clamp<GLint>(texel, 0, extent - 1);
        case GL_CLAMP:
        case GL_CLAMP_TO_EDGE:
        default:
            return std::clamp<GLint>(texel, 0, extent - 1);
    }
}

}  // namespace

static GLint appglRasterIntegerCoordinate(GLfloat value) {
    if (!std::isfinite(value)) {
        return 0;
    }
    return static_cast<GLint>(std::lround(value));
}

static void appglPixelZoomSpan(GLfloat a, GLfloat b, GLint& lo, GLint& hi) {
    constexpr GLfloat kPixelBoundaryEpsilon = 1.0e-4f;
    const GLfloat minV = std::min(a, b);
    const GLfloat maxV = std::max(a, b);
    lo = static_cast<GLint>(std::floor(minV + kPixelBoundaryEpsilon));
    hi = static_cast<GLint>(std::ceil(maxV - kPixelBoundaryEpsilon));
    if (hi < lo) {
        hi = lo;
    }
}

#ifndef GL_LINE_STIPPLE
#define GL_LINE_STIPPLE 0x0B24
#endif
#ifndef GL_COMPILE
#define GL_COMPILE 0x1300
#endif
#ifndef GL_COMPILE_AND_EXECUTE
#define GL_COMPILE_AND_EXECUTE 0x1301
#endif
#ifndef GL_2_BYTES
#define GL_2_BYTES 0x1407
#endif
#ifndef GL_3_BYTES
#define GL_3_BYTES 0x1408
#endif
#ifndef GL_4_BYTES
#define GL_4_BYTES 0x1409
#endif
#ifndef GL_FRONT
#define GL_FRONT 0x0404
#endif
#ifndef GL_BACK
#define GL_BACK 0x0405
#endif
#ifndef GL_FRONT_AND_BACK
#define GL_FRONT_AND_BACK 0x0408
#endif
#ifndef GL_AMBIENT
#define GL_AMBIENT 0x1200
#endif
#ifndef GL_DIFFUSE
#define GL_DIFFUSE 0x1201
#endif
#ifndef GL_SPECULAR
#define GL_SPECULAR 0x1202
#endif
#ifndef GL_EMISSION
#define GL_EMISSION 0x1600
#endif
#ifndef GL_SHININESS
#define GL_SHININESS 0x1601
#endif
#ifndef GL_AMBIENT_AND_DIFFUSE
#define GL_AMBIENT_AND_DIFFUSE 0x1602
#endif
#ifndef GL_COLOR_MATERIAL
#define GL_COLOR_MATERIAL 0x0B57
#endif
#ifndef GL_NORMAL_ARRAY
#define GL_NORMAL_ARRAY 0x8075
#endif
#ifndef GL_TEXTURE_COORD_ARRAY
#define GL_TEXTURE_COORD_ARRAY 0x8078
#endif
#ifndef GL_ACCUM_BUFFER_BIT
#define GL_ACCUM_BUFFER_BIT 0x00000200
#endif
#ifndef GL_RETURN
#define GL_RETURN 0x0102
#endif
#ifndef GL_FOG
#define GL_FOG 0x0B60
#endif
#ifndef GL_FOG_MODE
#define GL_FOG_MODE 0x0B65
#endif
#ifndef GL_FOG_DENSITY
#define GL_FOG_DENSITY 0x0B62
#endif
#ifndef GL_FOG_START
#define GL_FOG_START 0x0B63
#endif
#ifndef GL_FOG_END
#define GL_FOG_END 0x0B64
#endif
#ifndef GL_FOG_COLOR
#define GL_FOG_COLOR 0x0B66
#endif
#ifndef GL_EXP
#define GL_EXP 0x0800
#endif
#ifndef GL_EXP2
#define GL_EXP2 0x0801
#endif
#ifndef GL_LIGHTING
#define GL_LIGHTING 0x0B50
#endif
#ifndef GL_LIGHT0
#define GL_LIGHT0 0x4000
#endif
#ifndef GL_LIGHT7
#define GL_LIGHT7 0x4007
#endif
#ifndef GL_LIGHT_MODEL_AMBIENT
#define GL_LIGHT_MODEL_AMBIENT 0x0B53
#endif
#ifndef GL_LIGHT_MODEL_TWO_SIDE
#define GL_LIGHT_MODEL_TWO_SIDE 0x0B52
#endif
#ifndef GL_POSITION
#define GL_POSITION 0x1203
#endif
#ifndef GL_SPOT_DIRECTION
#define GL_SPOT_DIRECTION 0x1204
#endif
#ifndef GL_SPOT_EXPONENT
#define GL_SPOT_EXPONENT 0x1205
#endif
#ifndef GL_SPOT_CUTOFF
#define GL_SPOT_CUTOFF 0x1206
#endif
#ifndef GL_CONSTANT_ATTENUATION
#define GL_CONSTANT_ATTENUATION 0x1207
#endif
#ifndef GL_LINEAR_ATTENUATION
#define GL_LINEAR_ATTENUATION 0x1208
#endif
#ifndef GL_QUADRATIC_ATTENUATION
#define GL_QUADRATIC_ATTENUATION 0x1209
#endif
#ifndef GL_CLIP_PLANE0
#define GL_CLIP_PLANE0 0x3000
#endif
#ifndef GL_CLIP_PLANE7
#define GL_CLIP_PLANE7 0x3007
#endif
#ifndef GL_TEXTURE_ENV
#define GL_TEXTURE_ENV 0x2300
#endif
#ifndef GL_TEXTURE_ENV_MODE
#define GL_TEXTURE_ENV_MODE 0x2200
#endif
#ifndef GL_TEXTURE_ENV_COLOR
#define GL_TEXTURE_ENV_COLOR 0x2201
#endif
#ifndef GL_MODULATE
#define GL_MODULATE 0x2100
#endif
#ifndef GL_DECAL
#define GL_DECAL 0x2101
#endif
#ifndef GL_ADD
#define GL_ADD 0x0104
#endif
#ifndef GL_REPLACE
#define GL_REPLACE 0x1E01
#endif
#ifndef GL_TEXTURE_GEN_S
#define GL_TEXTURE_GEN_S 0x0C60
#endif
#ifndef GL_TEXTURE_GEN_T
#define GL_TEXTURE_GEN_T 0x0C61
#endif
#ifndef GL_TEXTURE_GEN_R
#define GL_TEXTURE_GEN_R 0x0C62
#endif
#ifndef GL_TEXTURE_GEN_Q
#define GL_TEXTURE_GEN_Q 0x0C63
#endif
#ifndef GL_S
#define GL_S 0x2000
#endif
#ifndef GL_T
#define GL_T 0x2001
#endif
#ifndef GL_R
#define GL_R 0x2002
#endif
#ifndef GL_Q
#define GL_Q 0x2003
#endif
#ifndef GL_TEXTURE_GEN_MODE
#define GL_TEXTURE_GEN_MODE 0x2500
#endif
#ifndef GL_OBJECT_LINEAR
#define GL_OBJECT_LINEAR 0x2401
#endif
#ifndef GL_EYE_LINEAR
#define GL_EYE_LINEAR 0x2400
#endif
#ifndef GL_SPHERE_MAP
#define GL_SPHERE_MAP 0x2402
#endif
#ifndef GL_OBJECT_PLANE
#define GL_OBJECT_PLANE 0x2501
#endif
#ifndef GL_EYE_PLANE
#define GL_EYE_PLANE 0x2502
#endif

void GLContext::setShadeModel(GLenum mode) {
    if (mode != GL_FLAT && mode != GL_SMOOTH) {
        pushError(GL_INVALID_ENUM, "glShadeModel",
                  "mode is not GL_FLAT or GL_SMOOTH");
        return;
    }
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::ShadeModel;
        command.enumValue = mode;
        impl_->displayLists.compileCommands.push_back(command);
        if (!impl_->displayLists.compileAndExecute) {
            return;
        }
    }
    impl_->fixedFunctionShadeModel = mode;
}

GLenum GLContext::shadeModel() const {
    return impl_->fixedFunctionShadeModel;
}

void GLContext::setRasterPosition(float x, float y, float z, float w) {
    // GL 4.6 compatibility section 21.4: RasterPos is placed in the display
    // list under construction (section 21.4.1 does not name it). In
    // GL_COMPILE mode the current raster position does not change until
    // the list is called; the replay transforms the position with the
    // matrices and the viewport current then.
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying &&
        recordDisplayListCallback([x, y, z, w](GLContext& replayContext) {
            replayContext.setRasterPosition(x, y, z, w);
        })) {
        return;
    }
    if (!assemblyRasterPosAllowed()) {
        return;
    }
    // GL 4.6 compatibility section 14.7: with a vertex shader active it runs
    // for the raster position in place of the fixed-function transformation.
    if (rasterPosThroughVertexStage(x, y, z, w)) {
        return;
    }
    const Matrix4 mvp = impl_->matrixState.modelViewProjection();
    float clip[4] = {};
    for (int row = 0; row < 4; ++row) {
        clip[row] =
            mvp.m[0 * 4 + row] * x +
            mvp.m[1 * 4 + row] * y +
            mvp.m[2 * 4 + row] * z +
            mvp.m[3 * 4 + row] * w;
    }
    // GL_NV_viewport_swizzle: the raster position passes to clipping as a
    // point sent to viewport 0, whose swizzle its clip coordinates take.
    impl_->swizzleClipCoordinates(clip, 0);
    if (clip[3] == 0.0f ||
        !std::isfinite(clip[0]) ||
        !std::isfinite(clip[1]) ||
        !std::isfinite(clip[2]) ||
        !std::isfinite(clip[3])) {
        impl_->fixedFunctionRasterPositionValid = false;
        return;
    }
    const float invW = 1.0f / clip[3];
    const float ndcX = clip[0] * invW;
    const float ndcY = clip[1] * invW;
    const float ndcZ = clip[2] * invW;
    // GL 4.6 compatibility sections 13.7 and 14.7: the raster position is
    // clipped as a point. While depth clamping is enabled the near and far
    // planes do not clip it (a w at or below zero is outside the clip
    // volume all the same) and its window z is clamped to
    // [min(n, f), max(n, f)] below. The near plane is zc = -wc under the
    // NEGATIVE_ONE_TO_ONE clip depth mode and zc = 0 under ZERO_TO_ONE, and
    // the mode maps zd to the depth range (sections 13.7 and 13.8.1).
    // GL_AMD_depth_clamp_separate: each plane is ignored while depth
    // clamping is enabled at it, and the other one still clips.
    const bool depthClamped = impl_->state->isEnabled(GL_DEPTH_CLAMP);
    const bool nearClamped = impl_->state->isEnabled(GL_DEPTH_CLAMP_NEAR_AMD);
    const bool farClamped = impl_->state->isEnabled(GL_DEPTH_CLAMP_FAR_AMD);
    const bool zeroToOne = impl_->state->clipDepthMode() == GL_ZERO_TO_ONE;
    if (ndcX < -1.0f || ndcX > 1.0f ||
        ndcY < -1.0f || ndcY > 1.0f ||
        (depthClamped && clip[3] <= 0.0f) ||
        (!nearClamped && ndcZ < (zeroToOne ? 0.0f : -1.0f)) ||
        (!farClamped && ndcZ > 1.0f)) {
        impl_->fixedFunctionRasterPositionValid = false;
        return;
    }
    const auto& vp = impl_->state->viewport();
    const auto& dr = impl_->state->depthRange();
    const float windowX = static_cast<float>(vp.x) +
        (ndcX + 1.0f) * 0.5f * static_cast<float>(vp.width);
    const float windowY =
        appglClipControlWindowY(impl_->state->clipOrigin(),
                                vp.y,
                                vp.height,
                                ndcY);
    float windowZ =
        static_cast<float>(dr.nearValue) +
        (zeroToOne ? ndcZ : (ndcZ + 1.0f) * 0.5f) *
            static_cast<float>(dr.farValue - dr.nearValue);
    if (depthClamped) {
        windowZ = std::clamp(
            windowZ,
            static_cast<float>(std::min(dr.nearValue, dr.farValue)),
            static_cast<float>(std::max(dr.nearValue, dr.farValue)));
    }
    impl_->fixedFunctionRasterX = appglRasterIntegerCoordinate(windowX);
    impl_->fixedFunctionRasterY = appglRasterIntegerCoordinate(windowY);
    impl_->fixedFunctionRasterZ = windowZ;
    impl_->fixedFunctionRasterPosition[0] = windowX;
    impl_->fixedFunctionRasterPosition[1] = windowY;
    impl_->fixedFunctionRasterPosition[2] = windowZ;
    impl_->fixedFunctionRasterPosition[3] = clip[3];
    // Section 14.7: the raster position's colours are generated from the
    // current values "just as is done for a vertex". With lighting enabled
    // the colour is the front colour lighting computes at the raster
    // position from the current normal, the colour material tracking the
    // current colour (section 12.2.1.1; a point always takes the front
    // colour), and the secondary colour is lighting's c_sec, (0, 0, 0, 1)
    // with the light model's colour control SINGLE_COLOR. Without lighting
    // they are the current colour and secondary colour.
    if (impl_->state->isEnabled(GL_LIGHTING)) {
        const Impl::FixedFunctionLightingFrame frame =
            impl_->fixedFunctionLightingFrame();
        const std::array<float, 3> eyeNormal =
            impl_->fixedFunctionEyeNormal(frame, impl_->lighting.currentNormal);
        Impl::FixedFunctionMaterial front = impl_->material.front;
        impl_->applyFixedFunctionColorMaterial(front, false,
                                               impl_->immediate.currentColor);
        const float objectPosition[4] = {x, y, z, w};
        float lit[4] = {};
        impl_->fixedFunctionLightVertex(frame, objectPosition, eyeNormal, front,
                                        lit);
        for (int c = 0; c < 4; ++c) {
            impl_->fixedFunctionRasterColor[c] = std::clamp(lit[c], 0.0f, 1.0f);
        }
        impl_->fixedFunctionRasterSecondaryColor[0] = 0.0f;
        impl_->fixedFunctionRasterSecondaryColor[1] = 0.0f;
        impl_->fixedFunctionRasterSecondaryColor[2] = 0.0f;
        impl_->fixedFunctionRasterSecondaryColor[3] = 1.0f;
    } else {
        std::memcpy(impl_->fixedFunctionRasterColor,
                    impl_->immediate.currentColor,
                    sizeof(impl_->fixedFunctionRasterColor));
        std::memcpy(impl_->fixedFunctionRasterSecondaryColor,
                    impl_->fixedFunctionCurrentSecondaryColor,
                    sizeof(impl_->fixedFunctionRasterSecondaryColor));
    }
    impl_->fixedFunctionRasterTexcoords = impl_->fixedFunctionCurrentTexcoords;
    impl_->fixedFunctionRasterPositionValid = true;
}

void GLContext::setWindowRasterPosition(GLfloat x, GLfloat y, GLfloat z) {
    // Placed in a display list under construction, as RasterPos is.
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying &&
        recordDisplayListCallback([x, y, z](GLContext& replayContext) {
            replayContext.setWindowRasterPosition(x, y, z);
        })) {
        return;
    }
    const GLfloat clampedZ = std::clamp(z, 0.0f, 1.0f);
    impl_->fixedFunctionRasterX = appglRasterIntegerCoordinate(x);
    impl_->fixedFunctionRasterY = appglRasterIntegerCoordinate(y);
    impl_->fixedFunctionRasterZ = clampedZ;
    impl_->fixedFunctionRasterPosition[0] = x;
    impl_->fixedFunctionRasterPosition[1] = y;
    impl_->fixedFunctionRasterPosition[2] = clampedZ;
    impl_->fixedFunctionRasterPosition[3] = 1.0f;
    std::memcpy(impl_->fixedFunctionRasterColor,
                impl_->immediate.currentColor,
                sizeof(impl_->fixedFunctionRasterColor));
    std::memcpy(impl_->fixedFunctionRasterSecondaryColor,
                impl_->fixedFunctionCurrentSecondaryColor,
                sizeof(impl_->fixedFunctionRasterSecondaryColor));
    impl_->fixedFunctionRasterTexcoords = impl_->fixedFunctionCurrentTexcoords;
    impl_->fixedFunctionRasterPositionValid = true;
}

void GLContext::setSecondaryColorCompat(GLfloat r, GLfloat g, GLfloat b) {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::SecondaryColor;
        command.values[0] = r;
        command.values[1] = g;
        command.values[2] = b;
        impl_->displayLists.compileCommands.push_back(command);
        if (!impl_->displayLists.compileAndExecute) {
            return;
        }
    }
    impl_->fixedFunctionCurrentSecondaryColor[0] = r;
    impl_->fixedFunctionCurrentSecondaryColor[1] = g;
    impl_->fixedFunctionCurrentSecondaryColor[2] = b;
    impl_->fixedFunctionCurrentSecondaryColor[3] = 1.0f;
}

void GLContext::setLogicOp(GLenum opcode) {
    switch (opcode) {
        case GL_CLEAR:
        case GL_SET:
        case GL_COPY:
        case GL_COPY_INVERTED:
        case GL_NOOP:
        case GL_INVERT:
        case GL_AND:
        case GL_NAND:
        case GL_OR:
        case GL_NOR:
        case GL_XOR:
        case GL_EQUIV:
        case GL_AND_REVERSE:
        case GL_AND_INVERTED:
        case GL_OR_REVERSE:
        case GL_OR_INVERTED:
            impl_->fixedFunctionLogicOp = opcode;
            return;
        default:
            pushError(GL_INVALID_ENUM, "glLogicOp",
                      "opcode is not a valid color logic operation");
            return;
    }
}

// APPGL_TRACE_POINT_SPRITE=1 names, for each draw of points the Begin / End
// route or the client-array encoder makes, the route that drew them
// (squares of the point's size, or points through the program), the number
// of points, the coordinate sets the point sprite coordinates replace, the
// size of the first point and whether the route drew the points.
static void appglTracePointDraw(const char* route,
                                const char* command,
                                std::size_t points,
                                unsigned int spriteUnits,
                                float firstSize,
                                bool drawn) {
    static const bool enabled =
        std::getenv("APPGL_TRACE_POINT_SPRITE") != nullptr;
    if (!enabled) {
        return;
    }
    std::fprintf(stderr,
                 "[POINT-SPRITE] route=%s command=%s points=%zu "
                 "sprite-units=0x%x size=%.9g drawn=%d\n",
                 route, command, points, spriteUnits,
                 static_cast<double>(firstSize), drawn ? 1 : 0);
    std::fflush(stderr);
}

// GL 4.6 compatibility section 14.4.1: in the default state, with neither
// point sprites nor point antialiasing enabled, a point is "rasterized by
// truncating its xw and yw coordinates" to integers, so a point of size 1
// produces the one fragment (floor(xw), floor(yw)); with one sample a pixel
// (section 14.4.3 rasterizes points on samples otherwise). The Begin / End
// and client-array encoders draw a point as a square of two triangles
// centred on it, and a point whose window coordinate is an integer puts the
// square's edges through pixel centres. So the centre (x, y) of such a
// square of size 1, in normalized device coordinates, is moved on each axis
// whose window coordinate lies within 1/32 of a pixel (half a step of the
// published SUBPIXEL_BITS, 4) of a pixel edge to the centre of the pixel the
// truncation names; the square's edges then lie on pixel edges. Window y
// follows yd = f * y, f -1 under the UPPER_LEFT clip origin (section 13.8;
// the encoders' vertex function negates y there). Any other centre is kept.
static void appglMoveUnitPointOffPixelEdges(float& x,
                                            float& y,
                                            GLint viewportX,
                                            GLint viewportY,
                                            GLsizei viewportWidth,
                                            GLsizei viewportHeight,
                                            bool upperLeft) {
    auto move = [](float& ndc, GLint origin, GLsizei extent) {
        if (extent <= 0) {
            return;
        }
        const double half = static_cast<double>(extent) * 0.5;
        const double window = static_cast<double>(origin) +
            (static_cast<double>(ndc) + 1.0) * half;
        const double edge = std::nearbyint(window);
        if (std::fabs(window - edge) <= 1.0 / 32.0) {
            ndc = static_cast<float>(
                (edge + 0.5 - static_cast<double>(origin)) / half - 1.0);
        }
    };
    move(x, viewportX, viewportWidth);
    float yd = upperLeft ? -y : y;
    move(yd, viewportY, viewportHeight);
    y = upperLeft ? -yd : yd;
}

std::uint8_t GLContext::pointSpriteCoordReplaceMask() const {
    std::uint8_t mask = 0;
    const std::size_t units = std::min<std::size_t>(impl_->texEnvUnits.size(), 8u);
    for (std::size_t unit = 0; unit < units; ++unit) {
        if (impl_->texEnvUnits[unit].coordReplace == GL_TRUE) {
            mask = static_cast<std::uint8_t>(mask | (1u << unit));
        }
    }
    return mask;
}

void GLContext::setLineStipple(GLint factor, GLushort pattern) {
    impl_->fixedFunctionLineStippleFactor =
        std::clamp<GLint>(factor, 1, 256);
    impl_->fixedFunctionLineStipplePattern = pattern;
}

namespace {
// The layout of a 32 x 32 image of type BITMAP under the pixel-store
// modes of one direction (GL 4.6 compatibility section 18.1, equation
// 18.1, for unpacking; section 18.2 packs the same way): k ubytes per
// row, the first row after skipRows rows, the first element after
// skipPixels elements, and the bytes the image spans from its pointer.
struct AppGLStippleBitmapLayout {
    std::size_t rowBytes = 0;
    std::size_t skipRows = 0;
    std::size_t skipPixels = 0;
    std::size_t extentBytes = 0;
};

AppGLStippleBitmapLayout appglStippleBitmapLayout(GLint rowLength,
                                                  GLint alignment,
                                                  GLint skipRows,
                                                  GLint skipPixels) {
    AppGLStippleBitmapLayout layout;
    const std::size_t elements =
        static_cast<std::size_t>(rowLength > 0 ? rowLength : 32);
    const std::size_t align =
        static_cast<std::size_t>(alignment > 0 ? alignment : 1);
    const std::size_t rowUbytes = (elements + 7u) / 8u;
    layout.rowBytes = ((rowUbytes + align - 1u) / align) * align;
    layout.skipRows = static_cast<std::size_t>(std::max<GLint>(skipRows, 0));
    layout.skipPixels =
        static_cast<std::size_t>(std::max<GLint>(skipPixels, 0));
    layout.extentBytes = (layout.skipRows + 31u) * layout.rowBytes +
                         (layout.skipPixels + 32u + 7u) / 8u;
    return layout;
}
}  // namespace

// GL 4.6 compatibility section 14.6.2: the pattern is unpacked as
// DrawPixels unpacks a 32 x 32 image of type BITMAP and format
// COLOR_INDEX (section 18.1: the unpack row length, skip rows, skip
// pixels, alignment and LSB_FIRST modes; from the bound pixel unpack
// buffer when there is one), when the command is issued: while a display
// list is compiled the unpacked pattern is placed in the list (section
// 21.4) and the command executes when the list is called.
void GLContext::polygonStippleCompat(const GLubyte* pattern) {
    if (impl_->immediate.active && !displayListCompiling()) {
        pushError(GL_INVALID_OPERATION, "glPolygonStipple",
                  "cannot be called between glBegin and glEnd");
        return;
    }
    const auto& store = impl_->state->pixelStore();
    const AppGLStippleBitmapLayout layout = appglStippleBitmapLayout(
        store.unpackRowLength, store.unpackAlignment,
        store.unpackSkipRows, store.unpackSkipPixels);
    auto [source, sourceOk] =
        impl_->resolveUnpackPBO(pattern, layout.extentBytes, 1);
    if (!sourceOk) {
        pushError(GL_INVALID_OPERATION, "glPolygonStipple",
                  "the pixel unpack buffer cannot supply the pattern");
        return;
    }
    if (source == nullptr) {
        return;
    }
    const bool lsbFirst = store.unpackLsbFirst == GL_TRUE;
    const auto* bytes = static_cast<const std::uint8_t*>(source) +
                        layout.skipRows * layout.rowBytes;
    std::array<std::uint32_t, 32> rows{};
    for (std::size_t y = 0; y < 32u; ++y) {
        const std::uint8_t* row = bytes + y * layout.rowBytes;
        std::uint32_t bits = 0;
        for (std::size_t x = 0; x < 32u; ++x) {
            const std::size_t element = layout.skipPixels + x;
            const std::uint8_t byte = row[element / 8u];
            const unsigned shift = lsbFirst
                ? static_cast<unsigned>(element & 7u)
                : static_cast<unsigned>(7u - (element & 7u));
            if (((byte >> shift) & 1u) != 0u) {
                bits |= 1u << x;
            }
        }
        rows[y] = bits;
    }
    if (recordDisplayListCallback([rows](GLContext& replayContext) {
            replayContext.setPolygonStippleRowsCompat(rows);
        })) {
        return;
    }
    setPolygonStippleRowsCompat(rows);
}

// The command's execution: between Begin and End it is an
// INVALID_OPERATION error (GL 4.6 compatibility section 10.7.5), also when
// a display list holding it is called there.
void GLContext::setPolygonStippleRowsCompat(
    const std::array<std::uint32_t, 32>& rows) {
    if (impl_->immediate.active) {
        pushError(GL_INVALID_OPERATION, "glPolygonStipple",
                  "cannot be called between glBegin and glEnd");
        return;
    }
    impl_->polygonStipple = rows;
}

// GL 4.6 compatibility section 14.6.2.1: the pattern is packed as
// ReadPixels packs a 32 x 32 image of type BITMAP and format COLOR_INDEX
// (section 18.2: the pack row length, skip rows, skip pixels, alignment
// and LSB_FIRST modes; into the bound pixel pack buffer when there is
// one). Only the image's own bits are written. GetnPolygonStipple
// refuses a bufSize below the bytes the packed image spans (an
// INVALID_OPERATION error). A Get command executes at once while a
// list is compiled (section 21.4.1); between Begin and End it is an
// INVALID_OPERATION error (section 10.7.5).
void GLContext::getPolygonStippleCompat(GLubyte* pattern,
                                        GLsizei bufSize,
                                        bool robust) {
    const char* name = robust ? "glGetnPolygonStipple" : "glGetPolygonStipple";
    if (impl_->immediate.active) {
        pushError(GL_INVALID_OPERATION, name,
                  "cannot be called between glBegin and glEnd");
        return;
    }
    if (robust && bufSize < 0) {
        pushError(GL_INVALID_VALUE, name, "bufSize is negative");
        return;
    }
    const auto& store = impl_->state->pixelStore();
    const AppGLStippleBitmapLayout layout = appglStippleBitmapLayout(
        store.packRowLength, store.packAlignment,
        store.packSkipRows, store.packSkipPixels);
    if (robust &&
        layout.extentBytes > static_cast<std::size_t>(bufSize)) {
        pushError(GL_INVALID_OPERATION, name,
                  "bufSize is smaller than the packed pattern");
        return;
    }
    auto [destination, destinationOk] = impl_->resolvePackPBO(
        static_cast<void*>(pattern), layout.extentBytes, 1);
    if (!destinationOk) {
        pushError(GL_INVALID_OPERATION, name,
                  "the pixel pack buffer cannot hold the pattern");
        return;
    }
    if (destination == nullptr) {
        return;
    }
    const bool lsbFirst = store.packLsbFirst == GL_TRUE;
    auto* bytes = static_cast<std::uint8_t*>(destination) +
                  layout.skipRows * layout.rowBytes;
    for (std::size_t y = 0; y < 32u; ++y) {
        std::uint8_t* row = bytes + y * layout.rowBytes;
        // GL_MESA_pack_invert: while PACK_INVERT_MESA is TRUE the pattern's
        // rows are packed top to bottom, its row 31 - y at memory row y
        // (the extension's placement of a packed image).
        const std::uint32_t bits = impl_->polygonStipple[
            store.packInvertMesa == GL_TRUE ? 31u - y : y];
        for (std::size_t x = 0; x < 32u; ++x) {
            const std::size_t element = layout.skipPixels + x;
            const unsigned shift = lsbFirst
                ? static_cast<unsigned>(element & 7u)
                : static_cast<unsigned>(7u - (element & 7u));
            const std::uint8_t mask = static_cast<std::uint8_t>(1u << shift);
            if (((bits >> x) & 1u) != 0u) {
                row[element / 8u] = static_cast<std::uint8_t>(row[element / 8u] | mask);
            } else {
                row[element / 8u] = static_cast<std::uint8_t>(row[element / 8u] & ~mask);
            }
        }
    }
}

const std::array<std::uint32_t, 32>& GLContext::polygonStipplePattern() const {
    return impl_->polygonStipple;
}

void GLContext::setFogFloat(GLenum pname, GLfloat value) {
    impl_->state->setFogFloat(pname, value);
    const GLfloat values[4] = {value, value, value, value};
    setFogFloatVector(pname, values);
}

void GLContext::setFogFloatVector(GLenum pname, const GLfloat* params) {
    if (params == nullptr) {
        return;
    }
    switch (pname) {
        case GL_FOG_MODE: {
            const GLenum mode = static_cast<GLenum>(params[0]);
            if (mode != GL_LINEAR && mode != GL_EXP && mode != GL_EXP2) {
                pushError(GL_INVALID_ENUM, "glFog", "mode is invalid");
                return;
            }
            impl_->fog.mode = mode;
            return;
        }
        case GL_FOG_DENSITY:
            if (params[0] < 0.0f || !std::isfinite(params[0])) {
                pushError(GL_INVALID_VALUE, "glFog", "density is invalid");
                return;
            }
            impl_->fog.density = params[0];
            return;
        case GL_FOG_START:
            impl_->fog.start = params[0];
            impl_->state->setFogFloat(pname, params[0]);
            return;
        case GL_FOG_END:
            impl_->fog.end = params[0];
            return;
        case GL_FOG_COLOR:
            impl_->fog.color[0] = params[0];
            impl_->fog.color[1] = params[1];
            impl_->fog.color[2] = params[2];
            impl_->fog.color[3] = params[3];
            return;
        case GL_FOG_COORD_SRC: {
            // Section 16.4: FRAGMENT_DEPTH or FOG_COORD; any other value
            // is INVALID_ENUM.
            const GLenum source = static_cast<GLenum>(params[0]);
            if (source != GL_FRAGMENT_DEPTH && source != GL_FOG_COORD) {
                pushError(GL_INVALID_ENUM, "glFog", "fog coordinate source is invalid");
                return;
            }
            impl_->fog.coordSource = source;
            return;
        }
        case GL_FOG_DISTANCE_MODE_NV: {
            // NV_fog_distance: EYE_RADIAL_NV, EYE_PLANE or
            // EYE_PLANE_ABSOLUTE_NV; any other value is INVALID_ENUM, and so
            // is the parameter name while the extension is not advertised.
            if (!extensions::nvFogDistanceRequested() ||
                !appglCompatProfileEnabled()) {
                pushError(GL_INVALID_ENUM, "glFog", "pname is invalid");
                return;
            }
            const GLenum distanceMode = static_cast<GLenum>(params[0]);
            if (distanceMode != GL_EYE_RADIAL_NV && distanceMode != GL_EYE_PLANE &&
                distanceMode != GL_EYE_PLANE_ABSOLUTE_NV) {
                pushError(GL_INVALID_ENUM, "glFog", "fog distance mode is invalid");
                return;
            }
            impl_->fog.distanceMode = distanceMode;
            return;
        }
        default:
            pushError(GL_INVALID_ENUM, "glFog", "pname is invalid");
            return;
    }
}

void GLContext::setLightFloatCompat(GLenum light, GLenum pname, const GLfloat* params) {
    if (params == nullptr) {
        return;
    }
    // GL 4.6 compatibility section 21.4: Light is placed in the display
    // list under construction (section 21.4.1 does not name it), with its
    // own copy of the values: four for the colours and the position, three
    // for the spot direction, one otherwise. In GL_COMPILE mode the light
    // does not change until the list is called; the replay checks the
    // light and the parameter name then.
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        const std::size_t count =
            (pname == GL_AMBIENT || pname == GL_DIFFUSE ||
             pname == GL_SPECULAR || pname == GL_POSITION)
                ? 4u
                : (pname == GL_SPOT_DIRECTION ? 3u : 1u);
        std::array<GLfloat, 4> captured{0.0f, 0.0f, 0.0f, 0.0f};
        for (std::size_t k = 0; k < count; ++k) {
            captured[k] = params[k];
        }
        if (recordDisplayListCallback([light, pname, captured](GLContext& replayContext) {
                replayContext.setLightFloatCompat(light, pname, captured.data());
            })) {
            return;
        }
    }
    if (light < GL_LIGHT0 || light > GL_LIGHT7) {
        pushError(GL_INVALID_ENUM, "glLight", "light is invalid");
        return;
    }
    auto& dst = impl_->lighting.lights[static_cast<std::size_t>(light - GL_LIGHT0)];
    auto copy4 = [&](float* out) {
        out[0] = params[0];
        out[1] = params[1];
        out[2] = params[2];
        out[3] = params[3];
    };
    switch (pname) {
        case GL_AMBIENT:
            copy4(dst.ambient);
            return;
        case GL_DIFFUSE:
            copy4(dst.diffuse);
            return;
        case GL_SPECULAR:
            copy4(dst.specular);
            return;
        case GL_POSITION: {
            // GL 4.6 compatibility section 12.2.2: the current model-view
            // matrix is applied to the position when it is specified, and
            // the transformed value is the one lighting uses (lighting is
            // computed in eye coordinates, section 12.2.1.1).
            const Matrix4 modelView = impl_->matrixState.modelView();
            for (int row = 0; row < 4; ++row) {
                dst.position[row] = modelView.m[row] * params[0] +
                                    modelView.m[4 + row] * params[1] +
                                    modelView.m[8 + row] * params[2] +
                                    modelView.m[12 + row] * params[3];
            }
            return;
        }
        case GL_SPOT_DIRECTION: {
            // Section 12.2.2: the spotlight direction is transformed when
            // it is specified, by the upper leftmost 3x3 of the current
            // model-view matrix.
            const Matrix4 modelView = impl_->matrixState.modelView();
            for (int row = 0; row < 3; ++row) {
                dst.spotDirection[row] =
                    modelView.m[row] * params[0] +
                    modelView.m[4 + row] * params[1] +
                    modelView.m[8 + row] * params[2];
            }
            return;
        }
        case GL_SPOT_EXPONENT:
            dst.spotExponent = std::clamp(params[0], 0.0f, 128.0f);
            return;
        case GL_SPOT_CUTOFF:
            dst.spotCutoff = params[0] == 180.0f
                ? 180.0f
                : std::clamp(params[0], 0.0f, 90.0f);
            return;
        case GL_CONSTANT_ATTENUATION:
            dst.constantAttenuation = std::max(0.0f, params[0]);
            return;
        case GL_LINEAR_ATTENUATION:
            dst.linearAttenuation = std::max(0.0f, params[0]);
            return;
        case GL_QUADRATIC_ATTENUATION:
            dst.quadraticAttenuation = std::max(0.0f, params[0]);
            return;
        default:
            pushError(GL_INVALID_ENUM, "glLight", "pname is invalid");
            return;
    }
}

void GLContext::setPointParameterFloatCompat(GLenum pname,
                                             const GLfloat* params) {
    if (params == nullptr) {
        return;
    }
    auto& point = impl_->pointParams;
    switch (pname) {
        case 0x8126:  // GL_POINT_SIZE_MIN
            point.sizeMin = params[0];
            return;
        case 0x8127:  // GL_POINT_SIZE_MAX
            point.sizeMax = params[0];
            return;
        case 0x8128:  // GL_POINT_FADE_THRESHOLD_SIZE
            point.fadeThresholdSize = params[0];
            return;
        case 0x8129:  // GL_POINT_DISTANCE_ATTENUATION
            point.distanceAttenuation[0] = params[0];
            point.distanceAttenuation[1] = params[1];
            point.distanceAttenuation[2] = params[2];
            return;
        default:
            return;
    }
}

void GLContext::setLightModelFloatCompat(GLenum pname, const GLfloat* params) {
    if (params == nullptr) {
        return;
    }
    // Placed in a display list under construction, as Light is: four values
    // for the ambient colour, one otherwise.
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        const std::size_t count = pname == GL_LIGHT_MODEL_AMBIENT ? 4u : 1u;
        std::array<GLfloat, 4> captured{0.0f, 0.0f, 0.0f, 0.0f};
        for (std::size_t k = 0; k < count; ++k) {
            captured[k] = params[k];
        }
        if (recordDisplayListCallback([pname, captured](GLContext& replayContext) {
                replayContext.setLightModelFloatCompat(pname, captured.data());
            })) {
            return;
        }
    }
    switch (pname) {
        case GL_LIGHT_MODEL_AMBIENT:
            impl_->lighting.modelAmbient[0] = params[0];
            impl_->lighting.modelAmbient[1] = params[1];
            impl_->lighting.modelAmbient[2] = params[2];
            impl_->lighting.modelAmbient[3] = params[3];
            return;
        case GL_LIGHT_MODEL_TWO_SIDE:
            impl_->lighting.twoSide = params[0] != 0.0f;
            return;
        // Table 12.1's v_bs, a boolean: FALSE when the value given is
        // zero, TRUE otherwise.
        case GL_LIGHT_MODEL_LOCAL_VIEWER:
            impl_->lighting.localViewer = params[0] != 0.0f;
            return;
        default:
            pushError(GL_INVALID_ENUM, "glLightModel", "pname is invalid");
            return;
    }
}

void GLContext::setNormalCompat(GLfloat x, GLfloat y, GLfloat z) {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::Normal;
        command.values[0] = x;
        command.values[1] = y;
        command.values[2] = z;
        impl_->displayLists.compileCommands.push_back(command);
        if (!impl_->displayLists.compileAndExecute) {
            return;
        }
    }
    impl_->lighting.currentNormal[0] = x;
    impl_->lighting.currentNormal[1] = y;
    impl_->lighting.currentNormal[2] = z;
}

void GLContext::setClipPlaneCompat(GLenum plane, const GLdouble* equation) {
    if (equation == nullptr) {
        return;
    }
    if (plane < GL_CLIP_PLANE0 || plane > GL_CLIP_PLANE7) {
        pushError(GL_INVALID_ENUM, "glClipPlane", "plane is invalid");
        return;
    }
    auto& dst = impl_->clipPlanes[static_cast<std::size_t>(plane - GL_CLIP_PLANE0)];
    const Matrix4 inverseModelView = impl_->matrixState.modelViewInverse();
    // OpenGL stores legacy clip equations in eye coordinates at call time:
    // row-vector equation * inverse(current modelview).
    for (std::size_t col = 0; col < 4; ++col) {
        double transformed = 0.0;
        for (std::size_t row = 0; row < 4; ++row) {
            transformed += equation[row] *
                static_cast<double>(inverseModelView.m[col * 4 + row]);
        }
        dst[col] = transformed;
    }
}

void GLContext::setTexEnvFloatCompat(GLenum target, GLenum pname, const GLfloat* params) {
    if (params == nullptr) {
        return;
    }
    const GLuint activeUnit = impl_->state != nullptr
        ? impl_->state->activeTextureUnit()
        : 0u;
    auto& env = activeUnit < impl_->texEnvUnits.size()
        ? impl_->texEnvUnits[activeUnit]
        : impl_->texEnv;
    auto syncActiveEnv = [&]() {
        if (activeUnit < impl_->texEnvUnits.size()) {
            impl_->texEnv = env;
        }
    };

    if (target == GL_TEXTURE_FILTER_CONTROL) {
        if (pname != GL_TEXTURE_LOD_BIAS) {
            pushError(GL_INVALID_ENUM, "glTexEnv", "pname is invalid for GL_TEXTURE_FILTER_CONTROL");
            return;
        }
        env.lodBias = params[0];
        syncActiveEnv();
        return;
    }
    if (target == GL_POINT_SPRITE) {
        if (pname != GL_COORD_REPLACE) {
            pushError(GL_INVALID_ENUM, "glTexEnv", "pname is invalid for GL_POINT_SPRITE");
            return;
        }
        const GLenum value = static_cast<GLenum>(params[0]);
        if (value != GL_TRUE && value != GL_FALSE) {
            pushError(GL_INVALID_ENUM, "glTexEnv", "GL_COORD_REPLACE value is invalid");
            return;
        }
        env.coordReplace = static_cast<GLboolean>(value);
        syncActiveEnv();
        return;
    }
    if (target != GL_TEXTURE_ENV) {
        pushError(GL_INVALID_ENUM, "glTexEnv", "target is invalid");
        return;
    }
    // NV_texture_env_combine4, while its flag is on: the COMBINE4_NV
    // function, the fourth argument's source and operand, and ZERO as the
    // source of any argument, of COMBINE as of COMBINE4_NV (the extension's
    // modifications to EXT_texture_env_combine: "All params specified by
    // Table 3.22 and Table 3.23 are valid").
    const bool combine4 = extensions::nvTextureEnvCombine4Requested();
    const GLenum enumValue = static_cast<GLenum>(params[0]);
    auto setCombineMode = [&](GLenum& dst) {
        switch (enumValue) {
            case GL_REPLACE:
            case GL_MODULATE:
            case GL_ADD:
            case GL_ADD_SIGNED:
            case GL_SUBTRACT:
            case GL_INTERPOLATE:
            case GL_DOT3_RGB:
            case GL_DOT3_RGBA:
                dst = enumValue;
                return true;
            default:
                pushError(GL_INVALID_ENUM, "glTexEnv",
                          "texture combine mode is invalid");
                return false;
        }
    };
    auto setSource = [&](std::array<GLenum, 3>& dst, std::size_t index) {
        if (enumValue == GL_TEXTURE ||
            enumValue == GL_CONSTANT ||
            enumValue == GL_PRIMARY_COLOR ||
            enumValue == GL_PREVIOUS ||
            (enumValue >= GL_TEXTURE0 &&
             enumValue < GL_TEXTURE0 + MatrixStateMirror::kMaxTextureUnits) ||
            (enumValue == GL_ZERO && combine4)) {
            dst[index] = enumValue;
            return true;
        }
        pushError(GL_INVALID_ENUM, "glTexEnv",
                  "texture combine source is invalid");
        return false;
    };
    auto setOperandRGB = [&](std::array<GLenum, 3>& dst, std::size_t index) {
        switch (enumValue) {
            case GL_SRC_COLOR:
            case GL_ONE_MINUS_SRC_COLOR:
            case GL_SRC_ALPHA:
            case GL_ONE_MINUS_SRC_ALPHA:
                dst[index] = enumValue;
                return true;
            default:
                pushError(GL_INVALID_ENUM, "glTexEnv",
                          "texture combine RGB operand is invalid");
                return false;
        }
    };
    auto setOperandAlpha = [&](std::array<GLenum, 3>& dst, std::size_t index) {
        switch (enumValue) {
            case GL_SRC_ALPHA:
            case GL_ONE_MINUS_SRC_ALPHA:
                dst[index] = enumValue;
                return true;
            default:
                pushError(GL_INVALID_ENUM, "glTexEnv",
                          "texture combine alpha operand is invalid");
                return false;
        }
    };
    // ATI_envmap_bumpmap, while it is available: BUMP_ENVMAP_ATI as the
    // COMBINE_RGB function of a bump unit, and BUMP_TARGET_ATI.
    const bool bumpMap = extensions::atiEnvmapBumpmapAvailable();
    switch (pname) {
        case GL_TEXTURE_ENV_MODE:
            switch (enumValue) {
                case GL_REPLACE:
                case GL_MODULATE:
                case GL_DECAL:
                case GL_BLEND:
                case GL_ADD:
                case GL_COMBINE:
                    env.mode = enumValue;
                    syncActiveEnv();
                    return;
                case GL_COMBINE4_NV:
                    if (combine4) {
                        env.mode = enumValue;
                        syncActiveEnv();
                        return;
                    }
                    pushError(GL_INVALID_ENUM, "glTexEnv",
                              "texture env mode is invalid");
                    return;
                default:
                    pushError(GL_INVALID_ENUM, "glTexEnv",
                              "texture env mode is invalid");
                    return;
            }
        case GL_COMBINE_RGB:
            // The bump function, on a unit BUMP_TEX_UNITS_ATI lists
            // (INVALID_VALUE on another: the extension's Errors section).
            if (enumValue == GL_BUMP_ENVMAP_ATI && bumpMap) {
                if (activeUnit >= kAppGLBumpTextureUnits) {
                    pushError(GL_INVALID_VALUE, "glTexEnv",
                              "the active texture unit takes no bump map");
                    return;
                }
                env.combineRGB = enumValue;
                syncActiveEnv();
                return;
            }
            if (setCombineMode(env.combineRGB)) syncActiveEnv();
            return;
        case GL_COMBINE_ALPHA:
            if (setCombineMode(env.combineAlpha)) syncActiveEnv();
            return;
        case GL_SOURCE0_RGB:
            if (setSource(env.sourceRGB, 0u)) syncActiveEnv();
            return;
        case GL_SOURCE1_RGB:
            if (setSource(env.sourceRGB, 1u)) syncActiveEnv();
            return;
        case GL_SOURCE2_RGB:
            if (setSource(env.sourceRGB, 2u)) syncActiveEnv();
            return;
        case GL_SOURCE0_ALPHA:
            if (setSource(env.sourceAlpha, 0u)) syncActiveEnv();
            return;
        case GL_SOURCE1_ALPHA:
            if (setSource(env.sourceAlpha, 1u)) syncActiveEnv();
            return;
        case GL_SOURCE2_ALPHA:
            if (setSource(env.sourceAlpha, 2u)) syncActiveEnv();
            return;
        case GL_OPERAND0_RGB:
            if (setOperandRGB(env.operandRGB, 0u)) syncActiveEnv();
            return;
        case GL_OPERAND1_RGB:
            if (setOperandRGB(env.operandRGB, 1u)) syncActiveEnv();
            return;
        case GL_OPERAND2_RGB:
            if (setOperandRGB(env.operandRGB, 2u)) syncActiveEnv();
            return;
        case GL_OPERAND0_ALPHA:
            if (setOperandAlpha(env.operandAlpha, 0u)) syncActiveEnv();
            return;
        case GL_OPERAND1_ALPHA:
            if (setOperandAlpha(env.operandAlpha, 1u)) syncActiveEnv();
            return;
        case GL_OPERAND2_ALPHA:
            if (setOperandAlpha(env.operandAlpha, 2u)) syncActiveEnv();
            return;
        case GL_SOURCE3_RGB_NV:
        case GL_SOURCE3_ALPHA_NV:
        case GL_OPERAND3_RGB_NV:
        case GL_OPERAND3_ALPHA_NV: {
            if (!combine4) {
                pushError(GL_INVALID_ENUM, "glTexEnv", "pname is invalid");
                return;
            }
            // The fourth argument takes the values the first three take
            // (the extension's Errors section).
            std::array<GLenum, 3> value = {};
            const bool accepted =
                (pname == GL_SOURCE3_RGB_NV || pname == GL_SOURCE3_ALPHA_NV)
                    ? setSource(value, 0u)
                    : (pname == GL_OPERAND3_RGB_NV ? setOperandRGB(value, 0u)
                                                   : setOperandAlpha(value, 0u));
            if (!accepted) {
                return;
            }
            GLenum& dst = pname == GL_SOURCE3_RGB_NV ? env.extension.sourceRGB3
                : pname == GL_SOURCE3_ALPHA_NV       ? env.extension.sourceAlpha3
                : pname == GL_OPERAND3_RGB_NV        ? env.extension.operandRGB3
                                                     : env.extension.operandAlpha3;
            dst = value[0];
            syncActiveEnv();
            return;
        }
        case GL_TEXTURE_ENV_COLOR:
            env.color[0] = params[0];
            env.color[1] = params[1];
            env.color[2] = params[2];
            env.color[3] = params[3];
            syncActiveEnv();
            return;
        case GL_RGB_SCALE:
        case GL_ALPHA_SCALE:
            // The combiner scale factors are three-valued state: 1.0, 2.0
            // or 4.0. Any other value is rejected with INVALID_VALUE, as
            // the texture_env_combine extension specifies.
            if (params[0] != 1.0f && params[0] != 2.0f && params[0] != 4.0f) {
                pushError(GL_INVALID_VALUE, "glTexEnv",
                          "texture combine scale must be 1, 2 or 4");
                return;
            }
            (pname == GL_RGB_SCALE ? env.rgbScale : env.alphaScale) = params[0];
            syncActiveEnv();
            return;
        case GL_BUMP_TARGET_ATI:
            // The unit whose texture coordinates the unit's bump map offsets:
            // one of TEXTURE0 to TEXTURE31 (the extension's New Tokens).
            if (!bumpMap) {
                pushError(GL_INVALID_ENUM, "glTexEnv", "pname is invalid");
                return;
            }
            if (enumValue < GL_TEXTURE0 || enumValue > GL_TEXTURE31) {
                pushError(GL_INVALID_ENUM, "glTexEnv",
                          "bump target is not a texture unit");
                return;
            }
            env.extension.bumpTarget = enumValue;
            syncActiveEnv();
            return;
        default:
            pushError(GL_INVALID_ENUM, "glTexEnv", "pname is invalid");
            return;
    }
}

bool GLContext::getTexEnvFloatCompat(GLenum target, GLenum pname, GLfloat* params) {
    if (params == nullptr) {
        pushError(GL_INVALID_VALUE, "glGetTexEnv", "params is null");
        return false;
    }
    const GLuint activeUnit = impl_->state != nullptr
        ? impl_->state->activeTextureUnit()
        : 0u;
    const auto& env = activeUnit < impl_->texEnvUnits.size()
        ? impl_->texEnvUnits[activeUnit]
        : impl_->texEnv;
    if (target == GL_TEXTURE_FILTER_CONTROL) {
        if (pname != GL_TEXTURE_LOD_BIAS) {
            pushError(GL_INVALID_ENUM, "glGetTexEnv", "pname is invalid for GL_TEXTURE_FILTER_CONTROL");
            return false;
        }
        params[0] = env.lodBias;
        return true;
    }
    if (target == GL_POINT_SPRITE) {
        if (pname != GL_COORD_REPLACE) {
            pushError(GL_INVALID_ENUM, "glGetTexEnv", "pname is invalid for GL_POINT_SPRITE");
            return false;
        }
        params[0] = static_cast<GLfloat>(env.coordReplace);
        return true;
    }
    if (target != GL_TEXTURE_ENV) {
        pushError(GL_INVALID_ENUM, "glGetTexEnv", "target is invalid");
        return false;
    }
    switch (pname) {
        case GL_TEXTURE_ENV_MODE: params[0] = static_cast<GLfloat>(env.mode); return true;
        case GL_COMBINE_RGB: params[0] = static_cast<GLfloat>(env.combineRGB); return true;
        case GL_COMBINE_ALPHA: params[0] = static_cast<GLfloat>(env.combineAlpha); return true;
        case GL_SOURCE0_RGB: params[0] = static_cast<GLfloat>(env.sourceRGB[0]); return true;
        case GL_SOURCE1_RGB: params[0] = static_cast<GLfloat>(env.sourceRGB[1]); return true;
        case GL_SOURCE2_RGB: params[0] = static_cast<GLfloat>(env.sourceRGB[2]); return true;
        case GL_SOURCE0_ALPHA: params[0] = static_cast<GLfloat>(env.sourceAlpha[0]); return true;
        case GL_SOURCE1_ALPHA: params[0] = static_cast<GLfloat>(env.sourceAlpha[1]); return true;
        case GL_SOURCE2_ALPHA: params[0] = static_cast<GLfloat>(env.sourceAlpha[2]); return true;
        case GL_OPERAND0_RGB: params[0] = static_cast<GLfloat>(env.operandRGB[0]); return true;
        case GL_OPERAND1_RGB: params[0] = static_cast<GLfloat>(env.operandRGB[1]); return true;
        case GL_OPERAND2_RGB: params[0] = static_cast<GLfloat>(env.operandRGB[2]); return true;
        case GL_OPERAND0_ALPHA: params[0] = static_cast<GLfloat>(env.operandAlpha[0]); return true;
        case GL_OPERAND1_ALPHA: params[0] = static_cast<GLfloat>(env.operandAlpha[1]); return true;
        case GL_OPERAND2_ALPHA: params[0] = static_cast<GLfloat>(env.operandAlpha[2]); return true;
        // NV_texture_env_combine4's fourth argument, while its flag is on.
        case GL_SOURCE3_RGB_NV:
        case GL_SOURCE3_ALPHA_NV:
        case GL_OPERAND3_RGB_NV:
        case GL_OPERAND3_ALPHA_NV:
            if (!extensions::nvTextureEnvCombine4Requested()) {
                pushError(GL_INVALID_ENUM, "glGetTexEnv", "pname is invalid");
                return false;
            }
            params[0] = static_cast<GLfloat>(
                pname == GL_SOURCE3_RGB_NV ? env.extension.sourceRGB3
                : pname == GL_SOURCE3_ALPHA_NV ? env.extension.sourceAlpha3
                : pname == GL_OPERAND3_RGB_NV ? env.extension.operandRGB3
                                              : env.extension.operandAlpha3);
            return true;
        case GL_RGB_SCALE: params[0] = env.rgbScale; return true;
        case GL_ALPHA_SCALE: params[0] = env.alphaScale; return true;
        case GL_TEXTURE_ENV_COLOR:
            params[0] = env.color[0];
            params[1] = env.color[1];
            params[2] = env.color[2];
            params[3] = env.color[3];
            impl_->applyFragmentColorClamp(params, 4);
            return true;
        // ATI_envmap_bumpmap's bump target, while it is available.
        case GL_BUMP_TARGET_ATI:
            if (!extensions::atiEnvmapBumpmapAvailable()) {
                pushError(GL_INVALID_ENUM, "glGetTexEnv", "pname is invalid");
                return false;
            }
            params[0] = static_cast<GLfloat>(env.extension.bumpTarget);
            return true;
        default:
            pushError(GL_INVALID_ENUM, "glGetTexEnv", "pname is invalid");
            return false;
    }
}

bool GLContext::getTexEnvIntegerCompat(GLenum target, GLenum pname, GLint* params) {
    if (params == nullptr) {
        pushError(GL_INVALID_VALUE, "glGetTexEnv", "params is null");
        return false;
    }
    GLfloat values[4] = {};
    if (!getTexEnvFloatCompat(target, pname, values)) {
        return false;
    }
    params[0] = static_cast<GLint>(values[0]);
    if (pname == GL_TEXTURE_ENV_COLOR) {
        params[1] = static_cast<GLint>(values[1]);
        params[2] = static_cast<GLint>(values[2]);
        params[3] = static_cast<GLint>(values[3]);
    }
    return true;
}

// ATI_envmap_bumpmap (its section 3.8.11): TexBumpParameter sets the
// rotation of the active unit's bump map, BUMP_ROT_MATRIX_ATI, four values
// (Rot[00], Rot[01], Rot[10], Rot[11]); any other name is INVALID_ENUM.
void GLContext::setTexBumpParameterCompat(GLenum pname, const GLfloat* params) {
    if (pname != GL_BUMP_ROT_MATRIX_ATI) {
        pushError(GL_INVALID_ENUM, "glTexBumpParameterATI",
                  "pname is not BUMP_ROT_MATRIX_ATI");
        return;
    }
    if (params == nullptr) {
        return;
    }
    const GLuint activeUnit = impl_->state != nullptr
        ? impl_->state->activeTextureUnit()
        : 0u;
    auto& env = activeUnit < impl_->texEnvUnits.size()
        ? impl_->texEnvUnits[activeUnit]
        : impl_->texEnv;
    for (std::size_t i = 0; i < 4; ++i) {
        env.extension.bumpRotation[i] = params[i];
    }
    if (activeUnit < impl_->texEnvUnits.size()) {
        impl_->texEnv = env;
    }
}

// GetTexBumpParameter: the active unit's BUMP_ROT_MATRIX_ATI, its size
// (BUMP_ROT_MATRIX_SIZE_ATI, 4), the number of units that take a bump map
// (BUMP_NUM_TEX_UNITS_ATI) and those units (BUMP_TEX_UNITS_ATI); any other
// name is INVALID_ENUM.
std::size_t GLContext::getTexBumpParameterCompat(GLenum pname, GLfloat* params) {
    if (params == nullptr) {
        return 0;
    }
    switch (pname) {
        case GL_BUMP_ROT_MATRIX_ATI: {
            const GLuint activeUnit = impl_->state != nullptr
                ? impl_->state->activeTextureUnit()
                : 0u;
            const auto& env = activeUnit < impl_->texEnvUnits.size()
                ? impl_->texEnvUnits[activeUnit]
                : impl_->texEnv;
            for (std::size_t i = 0; i < 4; ++i) {
                params[i] = env.extension.bumpRotation[i];
            }
            return 4;
        }
        case GL_BUMP_ROT_MATRIX_SIZE_ATI:
            params[0] = 4.0f;
            return 1;
        case GL_BUMP_NUM_TEX_UNITS_ATI:
            params[0] = static_cast<GLfloat>(kAppGLBumpTextureUnits);
            return 1;
        case GL_BUMP_TEX_UNITS_ATI:
            for (GLuint unit = 0; unit < kAppGLBumpTextureUnits; ++unit) {
                params[unit] = static_cast<GLfloat>(GL_TEXTURE0 + unit);
            }
            return kAppGLBumpTextureUnits;
        default:
            pushError(GL_INVALID_ENUM, "glGetTexBumpParameterATI",
                      "pname is not a bump parameter");
            return 0;
    }
}

void GLContext::setTexGenFloatCompat(GLenum coord, GLenum pname, const GLfloat* params) {
    if (params == nullptr) {
        return;
    }
    const auto coordIndex = [&]() -> int {
        switch (coord) {
            case GL_S: return 0;
            case GL_T: return 1;
            case GL_R: return 2;
            case GL_Q: return 3;
            default: return -1;
        }
    }();
    if (coordIndex < 0) {
        pushError(GL_INVALID_ENUM, "glTexGen", "coord is invalid");
        return;
    }
    const GLuint activeUnit = impl_->state != nullptr
        ? impl_->state->activeTextureUnit()
        : 0u;
    auto& gen = activeUnit < impl_->texGenUnits.size()
        ? impl_->texGenUnits[activeUnit]
        : impl_->texGen;
    auto& dst = gen[static_cast<std::size_t>(coordIndex)];
    auto syncActiveGen = [&]() {
        if (activeUnit < impl_->texGenUnits.size()) {
            impl_->texGen = gen;
        }
    };
    switch (pname) {
        case GL_TEXTURE_GEN_MODE:
            dst.mode = static_cast<GLenum>(params[0]);
            syncActiveGen();
            return;
        case GL_OBJECT_PLANE:
            dst.objectPlane[0] = params[0];
            dst.objectPlane[1] = params[1];
            dst.objectPlane[2] = params[2];
            dst.objectPlane[3] = params[3];
            syncActiveGen();
            return;
        case GL_EYE_PLANE:
            dst.eyePlane[0] = params[0];
            dst.eyePlane[1] = params[1];
            dst.eyePlane[2] = params[2];
            dst.eyePlane[3] = params[3];
            syncActiveGen();
            return;
        default:
            pushError(GL_INVALID_ENUM, "glTexGen", "pname is invalid");
            return;
    }
}

bool GLContext::getTexGenFloatCompat(GLenum coord, GLenum pname, GLfloat* params) {
    if (params == nullptr) {
        pushError(GL_INVALID_VALUE, "glGetTexGen", "params is null");
        return false;
    }
    const auto coordIndex = [&]() -> int {
        switch (coord) {
            case GL_S: return 0;
            case GL_T: return 1;
            case GL_R: return 2;
            case GL_Q: return 3;
            default: return -1;
        }
    }();
    if (coordIndex < 0) {
        pushError(GL_INVALID_ENUM, "glGetTexGen", "coord is invalid");
        return false;
    }
    const GLuint activeUnit = impl_->state != nullptr
        ? impl_->state->activeTextureUnit()
        : 0u;
    const auto& gen = activeUnit < impl_->texGenUnits.size()
        ? impl_->texGenUnits[activeUnit]
        : impl_->texGen;
    const auto& src = gen[static_cast<std::size_t>(coordIndex)];
    switch (pname) {
        case GL_TEXTURE_GEN_MODE:
            params[0] = static_cast<GLfloat>(src.mode);
            return true;
        case GL_OBJECT_PLANE:
            params[0] = src.objectPlane[0];
            params[1] = src.objectPlane[1];
            params[2] = src.objectPlane[2];
            params[3] = src.objectPlane[3];
            return true;
        case GL_EYE_PLANE:
            params[0] = src.eyePlane[0];
            params[1] = src.eyePlane[1];
            params[2] = src.eyePlane[2];
            params[3] = src.eyePlane[3];
            return true;
        default:
            pushError(GL_INVALID_ENUM, "glGetTexGen", "pname is invalid");
            return false;
    }
}

bool GLContext::getTexGenIntegerCompat(GLenum coord, GLenum pname, GLint* params) {
    if (params == nullptr) {
        pushError(GL_INVALID_VALUE, "glGetTexGen", "params is null");
        return false;
    }
    GLfloat values[4] = {};
    if (!getTexGenFloatCompat(coord, pname, values)) {
        return false;
    }
    params[0] = static_cast<GLint>(values[0]);
    if (pname == GL_OBJECT_PLANE || pname == GL_EYE_PLANE) {
        params[1] = static_cast<GLint>(values[1]);
        params[2] = static_cast<GLint>(values[2]);
        params[3] = static_cast<GLint>(values[3]);
    }
    return true;
}

bool GLContext::getTexGenDoubleCompat(GLenum coord, GLenum pname, GLdouble* params) {
    if (params == nullptr) {
        pushError(GL_INVALID_VALUE, "glGetTexGen", "params is null");
        return false;
    }
    GLfloat values[4] = {};
    if (!getTexGenFloatCompat(coord, pname, values)) {
        return false;
    }
    params[0] = static_cast<GLdouble>(values[0]);
    if (pname == GL_OBJECT_PLANE || pname == GL_EYE_PLANE) {
        params[1] = static_cast<GLdouble>(values[1]);
        params[2] = static_cast<GLdouble>(values[2]);
        params[3] = static_cast<GLdouble>(values[3]);
    }
    return true;
}

void GLContext::setAccumClearCompat(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha) {
    impl_->accumClearColor[0] = red;
    impl_->accumClearColor[1] = green;
    impl_->accumClearColor[2] = blue;
    impl_->accumClearColor[3] = alpha;
}

bool GLContext::accumCompat(GLenum op, GLfloat value) {
    if (op != GL_RETURN) {
        return true;
    }
    if (impl_->state->boundDrawFramebuffer() != 0) {
        return true;
    }
    impl_->ensureDefaultFramebufferShadow();
    const std::uint8_t rgba[4] = {
        normalizedByte(impl_->accumClearColor[0] * value),
        normalizedByte(impl_->accumClearColor[1] * value),
        normalizedByte(impl_->accumClearColor[2] * value),
        normalizedByte(impl_->accumClearColor[3] * value),
    };
    for (std::size_t i = 0; i + 3 < impl_->defaultFramebufferRGBA8.size(); i += 4) {
        std::memcpy(impl_->defaultFramebufferRGBA8.data() + i, rgba, 4u);
    }
    impl_->defaultFramebufferShadowValid = true;
    return true;
}

bool GLContext::immediateModeActiveCompat() const {
    return impl_->immediate.active;
}

bool GLContext::commandChecksApply() const {
    return impl_->betweenBeginAndEnd ||
           (impl_->displayLists.compiling && !impl_->displayLists.replaying &&
            Impl::beginEndRuleEnabled());
}

// GL 4.6 compatibility section 10.7.5: between the execution of Begin and
// End a command the section does not allow generates INVALID_OPERATION and
// has no other effect. When that command is executed in a display list
// compiled in COMPILE_AND_EXECUTE mode it is still placed in the list
// (section 21.4); the list keeps a mark in its place, and calling the list
// generates the same error where the command would run again.
//
// The rule follows a command into a display list compiled in either mode
// (section 21.4: calling the list executes its commands "just as if they
// were issued without using a display list"). A command compiled after a
// Begin that a GL_COMPILE list holds, which did not execute, is not
// executed either; it would run between that Begin and its End when the
// list is called, where it is refused, so the list keeps the mark for it
// and nothing else. A command compiled outside Begin and End is compiled as
// before, and the mark before it makes a call of the list between Begin
// and End generate its error; the call refuses the commands a list records
// for themselves there too (callListCompat). A Begin needs no mark: a Begin
// the list holds applies the rule itself when it is called. The commands
// section 21.4.1 executes at once never enter a list and meet the rule as
// they execute.
bool GLContext::admitCommand(BeginEndCommandClass commandClass,
                             std::string_view functionName) {
    if (commandClass == BeginEndCommandClass::Allowed) {
        return true;
    }
    auto& lists = impl_->displayLists;
    const bool compiling = lists.compiling && !lists.replaying &&
                           Impl::beginEndRuleEnabled();
    const bool listCommand = commandClass != BeginEndCommandClass::ExecutedAtOnce;
    auto markList = [&]() {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::NotAllowedBetweenBeginAndEnd;
        lists.compileCommands.push_back(std::move(command));
    };
    if (impl_->betweenBeginAndEnd) {
        if (compiling && listCommand) {
            markList();
        }
        pushError(GL_INVALID_OPERATION, functionName,
                  "the command is not allowed between glBegin and glEnd");
        return false;
    }
    if (!compiling || !listCommand) {
        return true;
    }
    if (impl_->immediate.active) {
        markList();
        return false;
    }
    if (commandClass == BeginEndCommandClass::ListCommand) {
        markList();
    }
    return true;
}

void GLContext::setPixelZoomCompat(GLfloat xfactor, GLfloat yfactor) {
    if (impl_->immediate.active) {
        pushError(GL_INVALID_OPERATION, "glPixelZoom",
                  "cannot change pixel zoom inside glBegin/glEnd");
        return;
    }
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::PixelZoom;
        command.values[0] = xfactor;
        command.values[1] = yfactor;
        impl_->displayLists.compileCommands.push_back(std::move(command));
        if (!impl_->displayLists.compileAndExecute) {
            return;
        }
    }
    impl_->fixedFunctionPixelZoomX = xfactor;
    impl_->fixedFunctionPixelZoomY = yfactor;
}

bool GLContext::bitmapCompat(GLsizei width,
                             GLsizei height,
                             GLfloat xorig,
                             GLfloat yorig,
                             GLfloat xmove,
                             GLfloat ymove,
                             const GLubyte* bitmap) {
    if (width < 0 || height < 0) {
        pushError(GL_INVALID_VALUE, "glBitmap",
                  "width and height must be non-negative");
        return false;
    }
    if (impl_->immediate.active) {
        pushError(GL_INVALID_OPERATION, "glBitmap",
                  "cannot draw bitmap inside glBegin/glEnd");
        return false;
    }

    // GL 4.6 compatibility sections 14.8 and 18.1: the bitmap is unpacked
    // as a COLOR_INDEX image of type BITMAP. With a pixel unpack buffer
    // bound, `bitmap` is an offset into the buffer; a bitmap that would be
    // read past the end of the buffer, or from a mapped buffer, is an
    // INVALID_OPERATION error.
    if (impl_->state->boundBuffer(GL_PIXEL_UNPACK_BUFFER) != 0 &&
        width > 0 && height > 0) {
        const auto& store = impl_->state->pixelStore();
        const std::size_t sourceWidth =
            static_cast<std::size_t>(store.unpackRowLength > 0
                ? store.unpackRowLength
                : width);
        const std::size_t rowBytes =
            alignByteCount((sourceWidth + 7u) / 8u, store.unpackAlignment);
        const std::size_t skipRows =
            static_cast<std::size_t>(std::max<GLint>(store.unpackSkipRows, 0));
        const std::size_t skipPixels =
            static_cast<std::size_t>(std::max<GLint>(store.unpackSkipPixels, 0));
        const std::size_t requiredBytes =
            (skipRows + static_cast<std::size_t>(height) - 1u) * rowBytes +
            (skipPixels + static_cast<std::size_t>(width) + 7u) / 8u;
        auto [resolvedBitmap, pboOk] =
            impl_->resolveUnpackPBO(bitmap, requiredBytes, 1u);
        if (!pboOk) {
            pushError(GL_INVALID_OPERATION, "glBitmap",
                      "the bitmap does not fit the pixel unpack buffer, or the buffer is mapped");
            return false;
        }
        bitmap = static_cast<const GLubyte*>(resolvedBitmap);
    }
    std::vector<std::uint8_t> mask(
        static_cast<std::size_t>(width) *
        static_cast<std::size_t>(height),
        0);
    if (bitmap != nullptr && width > 0 && height > 0) {
        const auto& store = impl_->state->pixelStore();
        const std::size_t sourceWidth =
            static_cast<std::size_t>(store.unpackRowLength > 0
                ? store.unpackRowLength
                : width);
        const std::size_t rowBytes =
            alignByteCount((sourceWidth + 7u) / 8u, store.unpackAlignment);
        const std::size_t skipRows =
            static_cast<std::size_t>(std::max<GLint>(store.unpackSkipRows, 0));
        const std::size_t skipPixels =
            static_cast<std::size_t>(std::max<GLint>(store.unpackSkipPixels, 0));
        const auto* source =
            static_cast<const std::uint8_t*>(bitmap) + skipRows * rowBytes;
        const bool lsbFirst = store.unpackLsbFirst == GL_TRUE;
        for (GLsizei y = 0; y < height; ++y) {
            const auto* row =
                source + static_cast<std::size_t>(y) * rowBytes;
            for (GLsizei x = 0; x < width; ++x) {
                const std::size_t bitIndex =
                    skipPixels + static_cast<std::size_t>(x);
                const std::uint8_t byte = row[bitIndex / 8u];
                const std::uint8_t bit =
                    lsbFirst
                        ? static_cast<std::uint8_t>((byte >> (bitIndex & 7u)) & 1u)
                        : static_cast<std::uint8_t>((byte >> (7u - (bitIndex & 7u))) & 1u);
                mask[static_cast<std::size_t>(y) *
                     static_cast<std::size_t>(width) +
                     static_cast<std::size_t>(x)] = bit;
            }
        }
    }

    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::Bitmap;
        command.width = width;
        command.height = height;
        command.values[0] = xorig;
        command.values[1] = yorig;
        command.values[2] = xmove;
        command.values[3] = ymove;
        command.bitmapMask = mask;
        impl_->displayLists.compileCommands.push_back(std::move(command));
        if (!impl_->displayLists.compileAndExecute) {
            return true;
        }
    }

    return bitmapMaskCompat(width, height, xorig, yorig, xmove, ymove, mask.data());
}

bool GLContext::bitmapMaskCompat(GLsizei width,
                                 GLsizei height,
                                 GLfloat xorig,
                                 GLfloat yorig,
                                 GLfloat xmove,
                                 GLfloat ymove,
                                 const std::uint8_t* mask) {
    if (width < 0 || height < 0) {
        pushError(GL_INVALID_VALUE, "glBitmap",
                  "width and height must be non-negative");
        return false;
    }
    if (impl_->immediate.active) {
        pushError(GL_INVALID_OPERATION, "glBitmap",
                  "cannot draw bitmap inside glBegin/glEnd");
        return false;
    }
    if (!impl_->fixedFunctionRasterPositionValid) {
        return true;
    }

    auto advanceRasterPosition = [&]() {
        impl_->fixedFunctionRasterPosition[0] += xmove;
        impl_->fixedFunctionRasterPosition[1] += ymove;
        impl_->fixedFunctionRasterX =
            appglRasterIntegerCoordinate(impl_->fixedFunctionRasterPosition[0]);
        impl_->fixedFunctionRasterY =
            appglRasterIntegerCoordinate(impl_->fixedFunctionRasterPosition[1]);
    };
    // GL 4.6 compatibility section 21.3: in feedback mode a bitmap updates
    // no framebuffer and returns BITMAP_TOKEN and the raster position,
    // whatever its size; the raster position still advances (appendix B,
    // corollary 18: state continues to be modified).
    if (impl_->selection.renderMode == GL_FEEDBACK) {
        if (!impl_->state->isEnabled(GL_RASTERIZER_DISCARD) &&
            !impl_->shouldSkipDrawForConditionalRender()) {
            feedbackRasterPositionCompat(GL_BITMAP_TOKEN);
        }
        advanceRasterPosition();
        return true;
    }
    if (width == 0 || height == 0 ||
        mask == nullptr ||
        impl_->state->isEnabled(GL_RASTERIZER_DISCARD) ||
        impl_->shouldSkipDrawForConditionalRender()) {
        advanceRasterPosition();
        return true;
    }
    if (classicDrawRefusedForMeshPipeline("glBitmap")) {
        advanceRasterPosition();
        return true;
    }
    // GL_EXT_depth_bounds_test: the test applies to a bitmap's fragments (the
    // extension's issue on bitmap, draw and copy pixels operations), which no
    // pixel rectangle route tests against the stored depth: a bitmap under
    // the test is refused by name, nothing is drawn, and the raster position
    // advances as after every bitmap.
    if (impl_->depthBoundsTestApplies()) {
        appglReportDepthBoundsRefusal("pixel-rectangle", "bitmap");
        advanceRasterPosition();
        return true;
    }
    // GL 4.6 compatibility section 14.8: the bitmap's fragments form a
    // w x h array of pixels with its lower left corner at
    // (floor(xrp - xbo), floor(yrp - ybo)), one fragment where the bit is
    // 1, each with the data associated with the raster position (its
    // colour, window z and texture coordinates); they go through the
    // per-fragment operations. They are drawn on the GPU into a framebuffer
    // object, into the default framebuffer when its CPU colour copy no
    // longer holds its contents, and while a samples query counts the
    // fragments that pass (section 17.3.5); otherwise the CPU route below
    // paints the copy and sends the box it drew to the render target.
    if (impl_->state->boundDrawFramebuffer() != 0 ||
        !impl_->defaultFramebufferShadowValid ||
        (impl_->activeQueryTargetMask & kNonGsSampleQueryMask) != 0) {
        std::vector<float> groups(
            static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
        for (std::size_t i = 0; i < groups.size(); ++i) {
            groups[i] = mask[i] != 0 ? 1.0f : 0.0f;
        }
        // The lower left corner is taken as the CPU route takes it
        // (appglPixelZoomSpan): a raster position computed a hair below an
        // integer, as glRasterPos2i(16, 16) under glOrtho can give
        // 15.99998, still floors to that integer.
        GLint lowerLeftX = 0;
        GLint lowerLeftY = 0;
        GLint upperRightX = 0;
        GLint upperRightY = 0;
        appglPixelZoomSpan(impl_->fixedFunctionRasterPosition[0] - xorig,
                           impl_->fixedFunctionRasterPosition[0] - xorig +
                               static_cast<GLfloat>(width),
                           lowerLeftX, upperRightX);
        appglPixelZoomSpan(impl_->fixedFunctionRasterPosition[1] - yorig,
                           impl_->fixedFunctionRasterPosition[1] - yorig +
                               static_cast<GLfloat>(height),
                           lowerLeftY, upperRightY);
        const bool drawn = drawPixelRectangleOnGpu(
            static_cast<std::uint32_t>(PixelRectangleDrawInfo::Kind::BitmapMask),
            groups.data(), width, height,
            static_cast<GLfloat>(lowerLeftX), static_cast<GLfloat>(lowerLeftY),
            1.0f, 1.0f);
        advanceRasterPosition();
        return drawn;
    }
    impl_->noteDrawInQueryScope();

    std::vector<std::uint8_t> mappedRGBA(
        static_cast<std::size_t>(width) *
        static_cast<std::size_t>(height) * 4u,
        0);
    for (GLsizei row = 0; row < height; ++row) {
        for (GLsizei col = 0; col < width; ++col) {
            const std::size_t maskIndex =
                static_cast<std::size_t>(row) *
                static_cast<std::size_t>(width) +
                static_cast<std::size_t>(col);
            const std::size_t dst = maskIndex * 4u;
            const std::uint8_t bit = mask[maskIndex] == 0 ? 0 : 1;
            mappedRGBA[dst + 0] = normalizedByte(impl_->compatPixelMapValue(0, bit));
            mappedRGBA[dst + 1] = normalizedByte(impl_->compatPixelMapValue(1, bit));
            mappedRGBA[dst + 2] = normalizedByte(impl_->compatPixelMapValue(2, bit));
            mappedRGBA[dst + 3] = normalizedByte(impl_->compatPixelMapValue(3, bit));
        }
    }

    const GLfloat zoomX = impl_->fixedFunctionPixelZoomX;
    const GLfloat zoomY = impl_->fixedFunctionPixelZoomY;
    if (zoomX == 0.0f || zoomY == 0.0f) {
        advanceRasterPosition();
        return true;
    }

    const auto& blend = impl_->state->blendState();
    const bool blendEnabled = impl_->state->isEnabled(GL_BLEND);
    auto blendFactor = [](GLenum factor,
                          int component,
                          const GLfloat src[4],
                          const GLfloat dst[4],
                          const GLfloat constant[4]) -> GLfloat {
        switch (factor) {
            case GL_ZERO: return 0.0f;
            case GL_ONE: return 1.0f;
            case GL_SRC_COLOR: return src[component];
            case GL_ONE_MINUS_SRC_COLOR: return 1.0f - src[component];
            case GL_DST_COLOR: return dst[component];
            case GL_ONE_MINUS_DST_COLOR: return 1.0f - dst[component];
            case GL_SRC_ALPHA: return src[3];
            case GL_ONE_MINUS_SRC_ALPHA: return 1.0f - src[3];
            case GL_DST_ALPHA: return dst[3];
            case GL_ONE_MINUS_DST_ALPHA: return 1.0f - dst[3];
            case GL_CONSTANT_COLOR: return constant[component];
            case GL_ONE_MINUS_CONSTANT_COLOR: return 1.0f - constant[component];
            case GL_CONSTANT_ALPHA: return constant[3];
            case GL_ONE_MINUS_CONSTANT_ALPHA: return 1.0f - constant[3];
            default: return 1.0f;
        }
    };
    auto applyBlend = [&](std::uint8_t rgba[4],
                          std::vector<std::uint8_t>& target,
                          std::size_t offset) {
        if (!blendEnabled) {
            return;
        }
        const GLfloat src[4] = {
            static_cast<GLfloat>(rgba[0]) / 255.0f,
            static_cast<GLfloat>(rgba[1]) / 255.0f,
            static_cast<GLfloat>(rgba[2]) / 255.0f,
            static_cast<GLfloat>(rgba[3]) / 255.0f,
        };
        const GLfloat dst[4] = {
            static_cast<GLfloat>(target[offset + 0]) / 255.0f,
            static_cast<GLfloat>(target[offset + 1]) / 255.0f,
            static_cast<GLfloat>(target[offset + 2]) / 255.0f,
            &target == &impl_->defaultFramebufferRGBA8
                ? impl_->defaultFramebufferDestinationAlpha(&target[offset])
                : static_cast<GLfloat>(target[offset + 3]) / 255.0f,
        };
        GLfloat out[4] = {};
        for (int c = 0; c < 3; ++c) {
            const GLfloat sf = blendFactor(blend.srcRGB, c, src, dst, blend.color);
            const GLfloat df = blendFactor(blend.dstRGB, c, src, dst, blend.color);
            out[c] = src[c] * sf + dst[c] * df;
        }
        const GLfloat saf = blendFactor(blend.srcAlpha, 3, src, dst, blend.color);
        const GLfloat daf = blendFactor(blend.dstAlpha, 3, src, dst, blend.color);
        out[3] = src[3] * saf + dst[3] * daf;
        for (int c = 0; c < 4; ++c) {
            rgba[c] = normalizedByte(std::clamp(out[c], 0.0f, 1.0f));
        }
    };
    auto insideScissor = [&](GLint x, GLint y) -> bool {
        if (!impl_->state->isEnabled(GL_SCISSOR_TEST)) {
            return true;
        }
        const auto& sc = impl_->state->scissor();
        return x >= sc.x && y >= sc.y &&
               x < sc.x + sc.width &&
               y < sc.y + sc.height;
    };

    const GLfloat baseX = impl_->fixedFunctionRasterPosition[0] - xorig;
    const GLfloat baseY = impl_->fixedFunctionRasterPosition[1] - yorig;
    auto sourceColor = [&](GLsizei col, GLsizei row, std::uint8_t rgba[4]) {
        const std::size_t src =
            (static_cast<std::size_t>(row) *
             static_cast<std::size_t>(width) +
             static_cast<std::size_t>(col)) * 4u;
        for (int c = 0; c < 4; ++c) {
            const GLfloat mapped =
                static_cast<GLfloat>(mappedRGBA[src + static_cast<std::size_t>(c)]) /
                255.0f;
            rgba[c] = normalizedByte(
                impl_->fixedFunctionRasterColor[c] * mapped);
        }
    };
    auto destSpan = [](GLfloat a, GLfloat b, GLint& lo, GLint& hi) {
        appglPixelZoomSpan(a, b, lo, hi);
    };
    GLint touchedMinX = std::numeric_limits<GLint>::max();
    GLint touchedMinY = std::numeric_limits<GLint>::max();
    GLint touchedMaxX = std::numeric_limits<GLint>::min();
    GLint touchedMaxY = std::numeric_limits<GLint>::min();
    auto noteTouched = [&](GLint x, GLint y) {
        touchedMinX = std::min(touchedMinX, x);
        touchedMinY = std::min(touchedMinY, y);
        touchedMaxX = std::max(touchedMaxX, x);
        touchedMaxY = std::max(touchedMaxY, y);
    };
    auto paintToTarget = [&](std::vector<std::uint8_t>& target,
                             GLsizei targetWidth,
                             GLsizei targetHeight,
                             bool flipY,
                             std::size_t layerOffset) {
        const std::size_t targetBytes =
            static_cast<std::size_t>(targetWidth) *
            static_cast<std::size_t>(targetHeight) * 4u;
        if (target.size() < layerOffset + targetBytes) {
            target.resize(layerOffset + targetBytes, 0);
        }
        for (GLsizei row = 0; row < height; ++row) {
            for (GLsizei col = 0; col < width; ++col) {
                const std::size_t maskIndex =
                    static_cast<std::size_t>(row) *
                    static_cast<std::size_t>(width) +
                    static_cast<std::size_t>(col);
                if (mask[maskIndex] == 0) {
                    continue;
                }
                GLint x0 = 0;
                GLint x1 = 0;
                GLint y0 = 0;
                GLint y1 = 0;
                destSpan(baseX + static_cast<GLfloat>(col) * zoomX,
                         baseX + static_cast<GLfloat>(col + 1) * zoomX,
                         x0,
                         x1);
                destSpan(baseY + static_cast<GLfloat>(row) * zoomY,
                         baseY + static_cast<GLfloat>(row + 1) * zoomY,
                         y0,
                         y1);
                x0 = std::max<GLint>(x0, 0);
                y0 = std::max<GLint>(y0, 0);
                x1 = std::min<GLint>(x1, targetWidth);
                y1 = std::min<GLint>(y1, targetHeight);
                if (x0 >= x1 || y0 >= y1) {
                    continue;
                }
                std::uint8_t srcRGBA[4];
                sourceColor(col, row, srcRGBA);
                for (GLint y = y0; y < y1; ++y) {
                    if (!insideScissor(x0, y) && !insideScissor(x1 - 1, y)) {
                        bool rowVisible = false;
                        for (GLint x = x0; x < x1; ++x) {
                            if (insideScissor(x, y)) {
                                rowVisible = true;
                                break;
                            }
                        }
                        if (!rowVisible) {
                            continue;
                        }
                    }
                    const GLint storageY =
                        flipY ? (targetHeight - 1 - y) : y;
                    for (GLint x = x0; x < x1; ++x) {
                        if (!insideScissor(x, y)) {
                            continue;
                        }
                        const std::size_t offset =
                            layerOffset +
                            (static_cast<std::size_t>(storageY) *
                             static_cast<std::size_t>(targetWidth) +
                             static_cast<std::size_t>(x)) * 4u;
                        std::uint8_t outRGBA[4] = {
                            srcRGBA[0], srcRGBA[1], srcRGBA[2], srcRGBA[3]
                        };
                        applyBlend(outRGBA, target, offset);
                        for (int c = 0; c < 4; ++c) {
                            if (blend.colorMask[c] != GL_FALSE) {
                                target[offset + static_cast<std::size_t>(c)] =
                                    outRGBA[c];
                            }
                        }
                        if (blend.colorMask[0] != GL_FALSE ||
                            blend.colorMask[1] != GL_FALSE ||
                            blend.colorMask[2] != GL_FALSE ||
                            blend.colorMask[3] != GL_FALSE) {
                            noteTouched(x, y);
                        }
                    }
                }
            }
        }
    };

    bool ok = true;
    if (impl_->state->boundDrawFramebuffer() == 0) {
        impl_->ensureDefaultFramebufferShadow();
        impl_->materializeDefaultFbShadowClear();
        paintToTarget(impl_->defaultFramebufferRGBA8,
                      impl_->defaultFramebufferShadowWidth,
                      impl_->defaultFramebufferShadowHeight,
                      false,
                      0);
        impl_->defaultFramebufferShadowValid = true;
        if (impl_->frameGraph != nullptr && touchedMinX <= touchedMaxX &&
            touchedMinY <= touchedMaxY) {
            // The box lands after any clear recorded before the bitmap, as
            // a draw does: a clear still held for the next draw would
            // otherwise be applied on top of it.
            impl_->ensureDefaultDrawableForViewportExtent();
            impl_->encodePendingWork();
            const GLsizei uploadWidth =
                static_cast<GLsizei>(touchedMaxX - touchedMinX + 1);
            const GLsizei uploadHeight =
                static_cast<GLsizei>(touchedMaxY - touchedMinY + 1);
            const std::size_t sourceRowBytes =
                static_cast<std::size_t>(impl_->defaultFramebufferShadowWidth) *
                4u;
            const std::size_t sourceOffset =
                static_cast<std::size_t>(touchedMinY) * sourceRowBytes +
                static_cast<std::size_t>(touchedMinX) * 4u;
            (void)impl_->frameGraph->writeDefaultColorRegion(
                touchedMinX,
                touchedMinY,
                uploadWidth,
                uploadHeight,
                impl_->defaultFramebufferRGBA8.data() + sourceOffset,
                sourceRowBytes);
        }
    }

    advanceRasterPosition();
    return ok;
}

// One pixel rectangle drawn on the GPU into the current draw framebuffer
// (GL 4.6 compatibility sections 18.1.2, 14.8 and 18.3.1): `groups` holds
// width x height groups, row 0 the bottom row, as PixelRectangleDrawInfo
// describes them for `kind`. Group (n, m) covers the window rectangle from
// (originX + zoomX n, originY + zoomY m) to (originX + zoomX (n + 1),
// originY + zoomY (m + 1)); its fragments take the raster position's
// window z, colour and texture coordinates where the group does not supply
// them, and the per-fragment state of the context. The quad is drawn after
// every clear recorded before it, as an immediate-mode draw is. The default
// framebuffer's CPU copies of what the quad writes are left stale, so that
// every later reader reads the render target; a framebuffer object's
// attachments are marked written on the GPU, each colour image records the
// row order the write leaves, and a colour texture's CPU copies are read
// back from the texture. Returns false when the frame graph refused the
// draw.
bool GLContext::drawPixelRectangleOnGpu(std::uint32_t kind,
                                        const float* groups,
                                        GLsizei width,
                                        GLsizei height,
                                        GLfloat originX,
                                        GLfloat originY,
                                        GLfloat zoomX,
                                        GLfloat zoomY) {
    using Kind = PixelRectangleDrawInfo::Kind;
    if (impl_->frameGraph == nullptr || groups == nullptr ||
        width <= 0 || height <= 0 || zoomX == 0.0f || zoomY == 0.0f ||
        kind > static_cast<std::uint32_t>(Kind::DepthStencil)) {
        return false;
    }
    PixelRectangleDrawInfo info;
    info.kind = static_cast<Kind>(kind);
    info.groups = groups;
    info.width = width;
    info.height = height;
    // Section 18.1.2: a pixel belongs to the image when its centre c lies
    // in [low, high) on each axis, low and high the image's edges in the
    // order of increasing window coordinates.
    auto coveredSpan = [](double origin, double zoom, GLsizei count,
                          GLint& lo, GLint& hi) {
        const double a = origin;
        const double b = origin + zoom * static_cast<double>(count);
        constexpr double kLimit = 16777216.0;
        lo = static_cast<GLint>(
            std::clamp(std::ceil(std::min(a, b) - 0.5), -kLimit, kLimit));
        hi = static_cast<GLint>(
            std::clamp(std::ceil(std::max(a, b) - 0.5), -kLimit, kLimit));
    };
    coveredSpan(originX, zoomX, width, info.windowX0, info.windowX1);
    coveredSpan(originY, zoomY, height, info.windowY0, info.windowY1);
    if (info.windowX0 >= info.windowX1 || info.windowY0 >= info.windowY1) {
        return true;
    }
    info.rasterX = originX;
    info.rasterY = originY;
    info.rasterZ = impl_->fixedFunctionRasterPosition[2];
    // GL 4.6 compatibility section 17.3.4: while depth clamping is enabled
    // the window z of the rectangle's fragments, the raster position's, is
    // clamped to the current [min(n, f), max(n, f)] before the depth test.
    if (impl_->state->isEnabled(GL_DEPTH_CLAMP)) {
        const auto& clampRange = impl_->state->depthRange();
        info.rasterZ = std::clamp(
            info.rasterZ,
            static_cast<GLfloat>(std::min(clampRange.nearValue, clampRange.farValue)),
            static_cast<GLfloat>(std::max(clampRange.nearValue, clampRange.farValue)));
    }
    info.zoomX = zoomX;
    info.zoomY = zoomY;
    for (std::size_t c = 0; c < 4; ++c) {
        info.rasterColor[c] = impl_->fixedFunctionRasterColor[c];
        info.rasterTexcoord0[c] = impl_->fixedFunctionRasterTexcoords[0][c];
        info.rasterTexcoord1[c] = impl_->fixedFunctionRasterTexcoords[1][c];
    }
    info.clampGroups = impl_->fragmentColorClampActive();

    ImmediateDrawInfo& state = info.state;
    // The texture units apply to the fragments of a colour rectangle, a
    // bitmap and a depth rectangle with the raster position's texture
    // coordinates (section 18.1.2). Two-dimensional and rectangle textures
    // on the two lowest enabled units are applied, as on the immediate-mode
    // route; a unit whose enabled target is another one passes the fragment
    // on unaltered here.
    const bool texturedKind = info.kind == Kind::Color ||
        info.kind == Kind::BitmapMask || info.kind == Kind::Depth;
    Impl::ImmediateModeVertex corners[4] = {};
    for (int v = 0; v < 4; ++v) {
        corners[v].position[0] = static_cast<float>(
            (v & 1) ? info.windowX1 : info.windowX0);
        corners[v].position[1] = static_cast<float>(
            (v & 2) ? info.windowY1 : info.windowY0);
        corners[v].position[2] = info.rasterZ;
        corners[v].position[3] = 1.0f;
        for (std::size_t c = 0; c < 4; ++c) {
            corners[v].color[c] = info.rasterColor[c];
            corners[v].texcoord[c] = info.rasterTexcoord0[c];
            corners[v].texcoord1[c] = info.rasterTexcoord1[c];
        }
    }
    struct PixelUnitTexture {
        void* metalTexture = nullptr;
        void* samplerState = nullptr;
        GLenum internalFormat = 0;
        GLenum target = 0;
        GLTextureParameters params;
        bool sampleYFlip = false;
        GLuint unit = 0;
    };
    auto resolveUnitTexture = [&](GLuint unit, PixelUnitTexture& out) -> bool {
        for (GLenum target : {GL_TEXTURE_CUBE_MAP, GL_TEXTURE_3D,
                              GL_TEXTURE_RECTANGLE, GL_TEXTURE_2D,
                              GL_TEXTURE_1D}) {
            if (!impl_->state->isTextureEnableIndexed(target, unit)) {
                continue;
            }
            if (target != GL_TEXTURE_2D && target != GL_TEXTURE_RECTANGLE) {
                return false;
            }
            const GLuint texName = impl_->state->boundTextureOnUnit(unit, target);
            GLTextureObject* tex = texName != 0
                ? impl_->objects->textures().get(texName)
                : impl_->compatDefaultTexture(target);
            if (tex == nullptr ||
                !impl_->rebuildReleasedTextureStorage(*tex, texName)) {
                continue;
            }
            const GLTextureParameters effectiveParams =
                impl_->effectiveFixedFunctionTextureParams(unit, *tex);
            if (!impl_->sampledTextureCompleteForSampler(*tex, effectiveParams)) {
                continue;
            }
            const GLuint samplerName = impl_->state->boundSampler(unit);
            GLSamplerObject* sampler = samplerName != 0
                ? impl_->objects->samplers().get(samplerName)
                : nullptr;
            if (sampler != nullptr && sampler->instantiated) {
                out.samplerState = impl_->samplerStateForTarget(*sampler, target);
            }
            if (out.samplerState == nullptr) {
                (void)impl_->rebuildTextureSamplerState(texName, *tex);
                out.samplerState = tex->metalSampler;
            }
            out.internalFormat = tex->desc.internalFormat;
            out.target = target;
            out.params = effectiveParams;
            out.unit = unit;
            out.sampleYFlip =
                target == GL_TEXTURE_2D &&
                isColorFormat(tex->desc.internalFormat) &&
                impl_->fixedFunctionTextureSampleYFlip(
                    unit, *tex, corners, 4, Matrix4::identity());
            out.metalTexture = impl_->srgbDecodeSamplingTexture(
                *tex, impl_->resolveSwizzledTexture(*tex), effectiveParams);
            return out.metalTexture != nullptr;
        }
        return false;
    };
    PixelUnitTexture unitTextures[2];
    std::size_t unitTextureCount = 0;
    if (texturedKind && appglCompatProfileEnabled()) {
        for (GLuint unit = 0; unit < 2; ++unit) {
            if (resolveUnitTexture(unit, unitTextures[unitTextureCount])) {
                ++unitTextureCount;
            } else {
                unitTextures[unitTextureCount] = PixelUnitTexture{};
            }
        }
    }
    auto fillSlot = [&](const PixelUnitTexture& unitTexture, bool second) {
        const std::uint32_t baseClass = appglImmediateTextureBaseClass(
            unitTexture.internalFormat, &unitTexture.params);
        const auto& env = impl_->texEnvUnits[unitTexture.unit];
        const std::array<GLfloat, 4> envColor = {
            env.color[0], env.color[1], env.color[2], env.color[3]};
        const std::array<GLfloat, 4> border =
            appglImmediateResolvedBorderColor(unitTexture.internalFormat,
                                              unitTexture.params);
        const GLfloat lodBias =
            impl_->fixedFunctionLodBias(unitTexture.unit, unitTexture.params);
        const bool isDepth =
            appglImmediateTextureFormatIsDepth(unitTexture.internalFormat);
        const GLenum compareFunc = appglImmediateTextureCompareFunc(
            unitTexture.internalFormat, unitTexture.params);
        const bool compareClamp =
            appglImmediateTextureDepthIsFixedPoint(unitTexture.internalFormat);
        if (!second) {
            state.metalTexture = unitTexture.metalTexture;
            state.metalSamplerState = unitTexture.samplerState;
            state.textureTarget = unitTexture.target;
            state.textureUnit = unitTexture.unit;
            state.textureSampleYFlip = unitTexture.sampleYFlip;
            state.textureWrapS = unitTexture.params.wrapS;
            state.textureWrapT = unitTexture.params.wrapT;
            state.textureMinFilter = unitTexture.params.minFilter;
            state.textureMagFilter = unitTexture.params.magFilter;
            state.textureBorderColor = border;
            state.textureLodBias = lodBias;
            if (baseClass != 0u) {
                state.textureEnvMode = env.mode;
                state.textureBaseClass = baseClass;
                state.textureSampleIsDepth = isDepth;
                state.textureCompareFunc = compareFunc;
                state.textureCompareClamp = compareClamp;
                state.textureCompareBorderDepth = unitTexture.params.borderColor[0];
                state.textureEnvColor = envColor;
                state.textureCombineRGB = env.combineRGB;
                state.textureCombineAlpha = env.combineAlpha;
                state.textureSourceRGB = env.sourceRGB;
                state.textureSourceAlpha = env.sourceAlpha;
                state.textureOperandRGB = env.operandRGB;
                state.textureOperandAlpha = env.operandAlpha;
                state.textureRGBScale = env.rgbScale;
                state.textureAlphaScale = env.alphaScale;
                state.textureEnvExtension = env.extension;
            }
            return;
        }
        state.metalTexture1 = unitTexture.metalTexture;
        state.metalSamplerState1 = unitTexture.samplerState;
        state.textureTarget1 = unitTexture.target;
        state.textureUnit1 = unitTexture.unit;
        state.textureSampleYFlip1 = unitTexture.sampleYFlip;
        state.textureWrapS1 = unitTexture.params.wrapS;
        state.textureWrapT1 = unitTexture.params.wrapT;
        state.textureMinFilter1 = unitTexture.params.minFilter;
        state.textureMagFilter1 = unitTexture.params.magFilter;
        state.textureBorderColor1 = border;
        state.textureLodBias1 = lodBias;
        if (baseClass != 0u) {
            state.textureEnvMode1 = env.mode;
            state.textureBaseClass1 = baseClass;
            state.textureSampleIsDepth1 = isDepth;
            state.textureCompareFunc1 = compareFunc;
            state.textureCompareClamp1 = compareClamp;
            state.textureCompareBorderDepth1 = unitTexture.params.borderColor[0];
            state.textureEnvColor1 = envColor;
            state.textureCombineRGB1 = env.combineRGB;
            state.textureCombineAlpha1 = env.combineAlpha;
            state.textureSourceRGB1 = env.sourceRGB;
            state.textureSourceAlpha1 = env.sourceAlpha;
            state.textureOperandRGB1 = env.operandRGB;
            state.textureOperandAlpha1 = env.operandAlpha;
            state.textureRGBScale1 = env.rgbScale;
            state.textureAlphaScale1 = env.alphaScale;
            state.textureEnvExtension1 = env.extension;
        }
    };
    if (unitTextureCount > 0) {
        fillSlot(unitTextures[0], false);
    }
    if (unitTextureCount > 1) {
        fillSlot(unitTextures[1], true);
    }

    // The draw framebuffer's targets and the per-fragment state, as an
    // immediate-mode draw takes them (endImmediate).
    {
        GLsizei fboW = 0;
        GLsizei fboH = 0;
        void* fboDSTex = nullptr;
        std::uint32_t fboArrayLen = 0;
        std::uint32_t fboDSSlice = 0;
        std::uint32_t fboDSLevel = 0;
        std::array<void*, 7> extraColTex = {};
        std::array<std::uint32_t, 8> colSlices = {};
        std::array<std::uint32_t, 8> colLevels = {};
        std::array<TranslatedDrawInfo::FboColorAlphaMode, 8> colAlphaModes = {};
        void* fboColTex = impl_->resolveFBOColorTarget(
            fboW, fboH, fboDSTex, &fboArrayLen, &extraColTex,
            &colSlices, &colLevels, &colAlphaModes, &fboDSSlice, &fboDSLevel);
        state.fboColorTexture = fboColTex;
        state.fboDepthStencilTexture = fboDSTex;
        state.fboStencilTexture = impl_->resolveFBOSeparateStencilTarget(
            &state.fboStencilSlice, &state.fboStencilLevel);
        state.fboExtraColorTextures = extraColTex;
        state.fboColorSlices = colSlices;
        state.fboColorLevels = colLevels;
        state.fboColorAlphaModes = colAlphaModes;
        state.fboColorSlice = colSlices[0];
        state.fboColorLevel = colLevels[0];
        state.fboColorAlphaMode = colAlphaModes[0];
        state.fboDepthStencilSlice = fboDSSlice;
        state.fboDepthStencilLevel = fboDSLevel;
        state.fboWidth = fboW;
        state.fboHeight = fboH;
    }
    if (impl_->state->boundDrawFramebuffer() != 0 &&
        state.fboColorTexture == nullptr &&
        state.fboDepthStencilTexture == nullptr &&
        state.fboStencilTexture == nullptr &&
        std::all_of(state.fboExtraColorTextures.begin(),
                    state.fboExtraColorTextures.end(),
                    [](void* texture) { return texture == nullptr; })) {
        // A framebuffer object with nothing to draw into.
        return true;
    }
    state.clipOrigin = impl_->state->clipOrigin();
    state.clipDepthMode = impl_->state->clipDepthMode();
    // Multisample rasterization and the draw framebuffer's programmable
    // sample locations: the sample positions of the rectangle's pass.
    state.multisampleRasterizationEnabled =
        impl_->state->isEnabled(GL_MULTISAMPLE);
    drawFramebufferSampleLocations(state.sampleLocations);
    // The window rectangles test (GL_EXT_window_rectangles), for a
    // framebuffer object.
    state.windowRectangles = impl_->state->boundDrawFramebuffer() != 0
        ? impl_->windowRectangles
        : WindowRectangles{};
    state.depthTestEnabled = impl_->state->isEnabled(GL_DEPTH_TEST);
    state.depthFunc = impl_->state->depthState().func;
    state.depthWriteMask = impl_->state->depthState().writeMask != GL_FALSE;
    {
        const auto& stencil = impl_->state->stencilState();
        state.stencilTestEnabled = impl_->state->isEnabled(GL_STENCIL_TEST);
        state.stencilFrontFunc = stencil.front.func;
        state.stencilFrontRef = stencil.front.ref;
        state.stencilFrontValueMask = stencil.front.valueMask;
        state.stencilFrontFail = stencil.front.fail;
        state.stencilFrontDepthFail = stencil.front.depthFail;
        state.stencilFrontDepthPass = stencil.front.depthPass;
        state.stencilFrontWriteMask = stencil.front.writeMask;
        state.stencilBackFunc = stencil.back.func;
        state.stencilBackRef = stencil.back.ref;
        state.stencilBackValueMask = stencil.back.valueMask;
        state.stencilBackFail = stencil.back.fail;
        state.stencilBackDepthFail = stencil.back.depthFail;
        state.stencilBackDepthPass = stencil.back.depthPass;
        state.stencilBackWriteMask = stencil.back.writeMask;
    }
    maskMissingFboDepthStencilAttachmentsForDraw(*impl_, state);
    state.frontFace = impl_->state->rasterState().frontFace;
    state.polygonOffsetEnabled = false;
    state.clampFragmentColor = impl_->fragmentColorClampActive();
    const auto& alphaTest = impl_->state->alphaTestState();
    state.alphaTestEnabled =
        appglCompatFeatureEnabled(AppGLCompatFeature::AlphaTest) &&
        impl_->state->isEnabled(GL_ALPHA_TEST);
    state.alphaTestFunc = alphaTest.func;
    state.alphaTestRef = impl_->alphaTestReferenceForDraw();
    const auto& glBlend = impl_->state->blendState();
    state.blend.enabled =
        impl_->state->isEnabled(GL_BLEND) &&
        !impl_->state->isEnabled(GL_COLOR_LOGIC_OP);
    state.blend.srcRGB = glBlend.srcRGB;
    state.blend.dstRGB = glBlend.dstRGB;
    state.blend.srcAlpha = glBlend.srcAlpha;
    state.blend.dstAlpha = glBlend.dstAlpha;
    state.blend.equationRGB = glBlend.equationRGB;
    state.blend.equationAlpha = glBlend.equationAlpha;
    std::memcpy(state.blend.color, glBlend.color, sizeof(state.blend.color));
    state.blend.colorMaskR = glBlend.colorMask[0] != GL_FALSE;
    state.blend.colorMaskG = glBlend.colorMask[1] != GL_FALSE;
    state.blend.colorMaskB = glBlend.colorMask[2] != GL_FALSE;
    state.blend.colorMaskA = glBlend.colorMask[3] != GL_FALSE;
    state.drawBufferBlendDiffers = fillDrawBufferBlendStates(
        *impl_->state, state.blend,
        !impl_->state->isEnabled(GL_COLOR_LOGIC_OP),
        state.drawBufferBlend);
    state.scissorTestEnabled = impl_->state->isEnabled(GL_SCISSOR_TEST);
    {
        const auto& sc = impl_->state->scissor();
        state.scissorX = sc.x;
        state.scissorY = sc.y;
        state.scissorWidth = sc.width;
        state.scissorHeight = sc.height;
    }

    // A glClear of the default framebuffer is held until the next draw
    // encodes it (encodePendingWork): the quad lands after it, as an
    // immediate-mode draw does, so that a clear recorded before the pixel
    // rectangle cannot land on top of it. The drawable is sized for the
    // viewport first: a resize drops work not yet committed.
    impl_->ensureDefaultDrawableForViewportExtent();
    impl_->encodePendingWork();
    if (!impl_->materializeLazyFboCanonicalClearsForDrawFramebuffer()) {
        return false;
    }
    {
        // The planes the quad writes, as markBoundDrawFramebufferWrites
        // takes them below, keep one row order in each level.
        const bool stencilQuad =
            info.kind == Kind::Stencil || info.kind == Kind::DepthStencil;
        // A colour or bitmap quad stores a framebuffer object's colour rows
        // in the order its images hold, as a fixed-function draw does
        // (fixedFunctionDrawStoresWindowOrderRows); every other quad, and
        // every quad's depth and stencil rows, top-first under both clip
        // origins (encodePixelRectangleDraw: its corners are window
        // coordinates).
        state.rowsInWindowOrder =
            (info.kind == Kind::Color || info.kind == Kind::BitmapMask) &&
            impl_->fixedFunctionDrawStoresWindowOrderRows(
                state.depthTestEnabled, state.stencilTestEnabled,
                impl_->depthBoundsTestApplies(),
                state.blend.enabled && state.blend.advancedEquation);
        impl_->keepDrawFramebufferDepthStencilRowOrder(
            true,
            stencilQuad
                ? (info.kind == Kind::DepthStencil && state.depthWriteMask)
                : (state.depthTestEnabled && state.depthWriteMask),
            stencilQuad || state.stencilTestEnabled,
            "pixel-rectangle");
        // The colour images the quad's records name below (every colour
        // quad's) keep one row order too.
        if (!stencilQuad) {
            impl_->keepDrawFramebufferColorRowOrder(!state.rowsInWindowOrder,
                                                    "pixel-rectangle");
        }
    }
    if (!impl_->frameGraph->encodePixelRectangleDraw(info)) {
        emitDebugMessage(GL_DEBUG_SOURCE_API,
                         GL_DEBUG_TYPE_ERROR,
                         0,
                         GL_DEBUG_SEVERITY_HIGH,
                         "pixel rectangle: MetalFrameGraph failed to encode the quad");
        return false;
    }
    const bool stencilKind =
        info.kind == Kind::Stencil || info.kind == Kind::DepthStencil;
    const bool depthWritten = stencilKind
        ? (info.kind == Kind::DepthStencil && state.depthWriteMask)
        : (state.depthTestEnabled && state.depthWriteMask);
    const bool stencilWritten = stencilKind || state.stencilTestEnabled;
    if (impl_->state->boundDrawFramebuffer() == 0) {
        if (!stencilKind) {
            // The quad's colour is in the render target only: the CPU colour
            // copy, and a clear still to be applied to it, no longer hold the
            // framebuffer's contents.
            impl_->defaultFramebufferShadowValid = false;
            impl_->defaultFbShadowClearPending = false;
        }
        if (depthWritten) {
            impl_->defaultFramebufferDepthShadowValid = false;
        }
        if (stencilWritten) {
            impl_->defaultFramebufferStencilShadowValid = false;
        }
    } else {
        impl_->markBoundDrawFramebufferWrites(
            0, depthWritten, stencilWritten, true);
        if (!stencilKind) {
            // The quad leaves an image's rows in the order it stored: render
            // order, window row 0 the last row of the Metal texture under
            // both clip origins (the quad's corners are window coordinates),
            // or window order (state.rowsInWindowOrder: window row 0 the
            // first row, for texture images alone). Each colour image the
            // quad drew records that order (the level and its texture, or the
            // renderbuffer), as the other framebuffer writes do, so that
            // sampling, GetTexImage and ReadPixels take its rows the right
            // way up. A texture level written on the GPU
            // holds its texels in the Metal texture alone,
            // while GenerateMipmap, partial uploads and the CPU drawing routes
            // read and write the level's CPU copies: those are read back from
            // the texture here, so that a later command finds what the quad
            // drew (GL 4.6 compatibility section 18.1; core section 2.1).
            const bool lowerLeft = !state.rowsInWindowOrder;
            static const bool tracePixelRectangle =
                appglEnvEnabledDefaultOff("APPGL_TRACE_PIXEL_RECT");
            std::vector<std::pair<GLTextureObject*, GLuint>> drawnTextures;
            if (GLFramebufferObject* fbo =
                    impl_->objects->framebuffers().get(
                        impl_->state->boundDrawFramebuffer())) {
                for (GLenum drawBuffer : fbo->drawBuffers) {
                    if (drawBuffer == GL_NONE) {
                        continue;
                    }
                    const GLFramebufferAttachment* attachment =
                        impl_->framebufferAttachment(*fbo, drawBuffer);
                    if (attachment == nullptr || attachment->object == 0) {
                        continue;
                    }
                    if (attachment->kind ==
                        GLFramebufferAttachment::Kind::Renderbuffer) {
                        // A renderbuffer's rows are stored top-first (a
                        // framebuffer with one is never drawn in window
                        // order).
                        if (GLRenderbufferObject* rb =
                                impl_->objects->renderbuffers().get(
                                    attachment->object)) {
                            rb->framebufferReadbackYFlip = true;
                        }
                        continue;
                    }
                    if (attachment->kind !=
                        GLFramebufferAttachment::Kind::Texture) {
                        continue;
                    }
                    const auto resolved =
                        impl_->resolveTextureAttachmentStorage(*attachment);
                    GLTextureObject* texture = resolved.storageTexture;
                    if (!resolved.valid || texture == nullptr) {
                        continue;
                    }
                    setTextureLevelFramebufferYFlipped(
                        *texture, resolved.level, lowerLeft,
                        framebufferWriteCubeFace(*texture, *attachment,
                                                 resolved.layer));
                    if (lowerLeft) {
                        texture->wasFramebufferRenderedTo = true;
                        if (resolved.attachedTexture != nullptr) {
                            resolved.attachedTexture->wasFramebufferRenderedTo =
                                true;
                        }
                    }
                    if (tracePixelRectangle) {
                        std::fprintf(stderr,
                                     "[APPGL_PIXEL_RECT] framebuffer object "
                                     "colour texture=%u level=%d layer=%d "
                                     "lower-left=%d\n",
                                     attachment->object, resolved.level,
                                     resolved.layer, lowerLeft ? 1 : 0);
                    }
                    if (std::none_of(drawnTextures.begin(), drawnTextures.end(),
                                     [&](const auto& drawn) {
                                         return drawn.first == texture;
                                     })) {
                        drawnTextures.emplace_back(texture, attachment->object);
                    }
                }
            }
            for (const auto& [texture, name] : drawnTextures) {
                // The quad's command buffer completes first: the drain is
                // taken by the attached name, which a view shares with the
                // texture whose storage it is.
                impl_->drainPendingGpuProducers({
                    {Impl::GpuResourceAccess::Kind::Texture, name,
                     kProducerAll},
                });
                const bool current =
                    impl_->refreshTextureColorShadowsFromMetal(*texture);
                if (tracePixelRectangle) {
                    std::fprintf(stderr,
                                 "[APPGL_PIXEL_RECT] texture=%u CPU copies %s\n",
                                 name, current ? "read back" : "left behind");
                }
            }
        }
    }
    return true;
}

bool GLContext::drawPixelsCompat(GLsizei width,
                                 GLsizei height,
                                 GLenum format,
                                 GLenum type,
                                 const void* pixels) {
    if (width < 0 || height < 0) {
        pushError(GL_INVALID_VALUE, "glDrawPixels", "width and height must be non-negative");
        return false;
    }
    // In feedback mode an empty image is checked and fed back as any other
    // (GL 4.6 compatibility section 21.3), below.
    const bool feedbackMode = impl_->selection.renderMode == GL_FEEDBACK;
    if (((width == 0 || height == 0) && !feedbackMode) ||
        !impl_->fixedFunctionRasterPositionValid ||
        impl_->state->isEnabled(GL_RASTERIZER_DISCARD)) {
        return true;
    }
    // NV_conditional_render: a false condition discards this operation.
    if (impl_->shouldSkipDrawForConditionalRender()) {
        return true;
    }
    if (classicDrawRefusedForMeshPipeline("glDrawPixels")) {
        return true;
    }
    // GL_EXT_depth_bounds_test: the test applies to the fragments of a pixel
    // rectangle, which no pixel rectangle route tests against the stored
    // depth: DrawPixels under the test is refused by name and draws nothing.
    // Feedback mode produces no fragments.
    if (!feedbackMode && impl_->depthBoundsTestApplies()) {
        appglReportDepthBoundsRefusal("pixel-rectangle", "draw-pixels");
        return true;
    }
    const bool packedRGB =
        type == GL_UNSIGNED_BYTE_3_3_2 ||
        type == GL_UNSIGNED_BYTE_2_3_3_REV ||
        type == GL_UNSIGNED_SHORT_5_6_5 ||
        type == GL_UNSIGNED_SHORT_5_6_5_REV;
    const bool packedRGBA =
        type == GL_UNSIGNED_SHORT_4_4_4_4 ||
        type == GL_UNSIGNED_SHORT_4_4_4_4_REV ||
        type == GL_UNSIGNED_SHORT_5_5_5_1 ||
        type == GL_UNSIGNED_SHORT_1_5_5_5_REV ||
        type == GL_UNSIGNED_INT_8_8_8_8 ||
        type == GL_UNSIGNED_INT_8_8_8_8_REV ||
        type == GL_UNSIGNED_INT_10_10_10_2 ||
        type == GL_UNSIGNED_INT_2_10_10_10_REV;
    const bool packedDepthStencil =
        type == GL_UNSIGNED_INT_24_8 ||
        type == GL_FLOAT_32_UNSIGNED_INT_24_8_REV;
    if (format == GL_DEPTH_STENCIL && !packedDepthStencil) {
        pushError(GL_INVALID_ENUM, "glDrawPixels",
                  "depth-stencil format requires a packed depth-stencil type");
        return false;
    }
    if ((packedRGB && format != GL_RGB) ||
        (packedRGBA && format != GL_RGBA && format != GL_BGRA)) {
        pushError(GL_INVALID_OPERATION, "glDrawPixels",
                  "packed pixel type is incompatible with format");
        return false;
    }
    if (packedDepthStencil && format != GL_DEPTH_STENCIL) {
        pushError(GL_INVALID_OPERATION, "glDrawPixels",
                  "depth-stencil format requires a packed depth-stencil type");
        return false;
    }
    const bool integerDrawPixelsFormat =
        format == GL_RED_INTEGER ||
        format == GL_GREEN_INTEGER ||
        format == GL_BLUE_INTEGER ||
        format == GL_RG_INTEGER ||
        format == GL_RGB_INTEGER ||
        format == GL_BGR_INTEGER ||
        format == GL_RGBA_INTEGER ||
        format == GL_BGRA_INTEGER ||
        format == GL_ALPHA_INTEGER_EXT ||
        format == GL_LUMINANCE_INTEGER_EXT ||
        format == GL_LUMINANCE_ALPHA_INTEGER_EXT;
    if (integerDrawPixelsFormat) {
        pushError(GL_INVALID_OPERATION, "glDrawPixels",
                  "integer component formats are invalid for glDrawPixels");
        return false;
    }
    const auto componentCount = [&]() -> std::size_t {
        switch (format) {
            case GL_RED:
            case GL_GREEN:
            case GL_BLUE:
            case GL_ALPHA:
            case GL_LUMINANCE:
            case GL_DEPTH_COMPONENT:
            case GL_STENCIL_INDEX:
            case GL_COLOR_INDEX:
                return 1u;
            case GL_RG:
            case GL_LUMINANCE_ALPHA:
            case GL_DEPTH_STENCIL:
                return 2u;
            case GL_RGB:
            case GL_BGR:
                return 3u;
            case GL_RGBA:
            case GL_BGRA:
                return 4u;
            default:
                return 0u;
        }
    }();
    if (componentCount == 0u) {
        pushError(GL_INVALID_ENUM, "glDrawPixels", "format is invalid");
        return false;
    }
    const auto packedPixelBytes = [&]() -> std::size_t {
        switch (type) {
            case GL_UNSIGNED_BYTE_3_3_2:
            case GL_UNSIGNED_BYTE_2_3_3_REV:
                return 1u;
            case GL_UNSIGNED_SHORT_5_6_5:
            case GL_UNSIGNED_SHORT_5_6_5_REV:
            case GL_UNSIGNED_SHORT_4_4_4_4:
            case GL_UNSIGNED_SHORT_4_4_4_4_REV:
            case GL_UNSIGNED_SHORT_5_5_5_1:
            case GL_UNSIGNED_SHORT_1_5_5_5_REV:
                return 2u;
            case GL_UNSIGNED_INT_8_8_8_8:
            case GL_UNSIGNED_INT_8_8_8_8_REV:
            case GL_UNSIGNED_INT_10_10_10_2:
            case GL_UNSIGNED_INT_2_10_10_10_REV:
            case GL_UNSIGNED_INT_24_8:
                return 4u;
            case GL_FLOAT_32_UNSIGNED_INT_24_8_REV:
                return 8u;
            default:
                return 0u;
        }
    }();
    const std::size_t componentBytes = bytesPerComponent(type);
    // Type BITMAP holds one bit an element; it is valid only with the
    // COLOR_INDEX and STENCIL_INDEX formats (GL 4.6 compatibility section
    // 8.4.4).
    const bool bitmapType = type == GL_BITMAP;
    if (bitmapType && format != GL_COLOR_INDEX && format != GL_STENCIL_INDEX) {
        pushError(GL_INVALID_ENUM, "glDrawPixels",
                  "type BITMAP requires format COLOR_INDEX or STENCIL_INDEX");
        return false;
    }
    if (!bitmapType && packedPixelBytes == 0u && componentBytes == 0u) {
        pushError(GL_INVALID_ENUM, "glDrawPixels", "type is invalid");
        return false;
    }
    const bool colorDrawPixels =
        format != GL_DEPTH_COMPONENT &&
        format != GL_STENCIL_INDEX &&
        format != GL_DEPTH_STENCIL;
    if (colorDrawPixels && impl_->state->boundDrawFramebuffer() != 0) {
        const GLFramebufferObject* drawFb =
            impl_->objects->framebuffers().get(impl_->state->boundDrawFramebuffer());
        if (drawFb != nullptr) {
            for (GLenum drawBuffer : drawFb->drawBuffers) {
                if (drawBuffer == GL_NONE) {
                    continue;
                }
                const GLFramebufferAttachment* attachment =
                    impl_->framebufferAttachment(*drawFb, drawBuffer);
                if (attachment == nullptr) {
                    continue;
                }
                GLenum internalFormat = 0;
                if (attachment->kind == GLFramebufferAttachment::Kind::Texture) {
                    if (const GLTextureObject* texture =
                            impl_->objects->textures().get(attachment->object)) {
                        internalFormat = texture->desc.internalFormat;
                    }
                } else if (attachment->kind == GLFramebufferAttachment::Kind::Renderbuffer) {
                    if (const GLRenderbufferObject* renderbuffer =
                            impl_->objects->renderbuffers().get(attachment->object)) {
                        internalFormat = renderbuffer->internalFormat;
                    }
                }
                if (Impl::isIntegerInternalFormat(internalFormat)) {
                    pushError(GL_INVALID_OPERATION, "glDrawPixels",
                              "fixed-function color draw cannot target integer color attachment");
                    return false;
                }
            }
        }
    }
    // GL 4.6 compatibility section 21.3: in feedback mode DrawPixels updates
    // no framebuffer and returns DRAW_PIXEL_TOKEN and the raster position.
    if (feedbackMode) {
        feedbackRasterPositionCompat(GL_DRAW_PIXEL_TOKEN);
        return true;
    }
    // A colour index group becomes RGBA through the maps PIXEL_MAP_I_TO_R,
    // _G, _B and _A (section 8.4.5.3, the GL in RGBA mode): the index is
    // rounded to the nearest integer and ANDed with 2^n - 1 for a table of
    // 2^n entries, and the entry so addressed is the component. Index
    // shifts and offsets are zero here (section 8.4.5.1).
    auto colorIndexToRGBA = [&](double index, float* rgba) {
        const long long rounded =
            std::isfinite(index) ? std::llround(index) : 0ll;
        for (std::size_t c = 0; c < 4; ++c) {
            const auto& map = impl_->pixelMapIndexToRGBA[c];
            if (map.empty()) {
                rgba[c] = 0.0f;
                continue;
            }
            std::size_t entries = 1;
            while (entries * 2u <= map.size()) {
                entries *= 2u;
            }
            rgba[c] = map[static_cast<std::size_t>(rounded) & (entries - 1u)];
        }
    };
    // Type BITMAP (section 18.1): each row starts on a multiple of
    // UNPACK_ALIGNMENT bytes and holds UNPACK_ROW_LENGTH (or width) bits,
    // the first UNPACK_SKIP_PIXELS of them ignored, in order from the most
    // significant bit of each byte unless UNPACK_LSB_FIRST is TRUE; each bit
    // is the index 0 or 1 of a colour index or stencil index group.
    if (bitmapType) {
        const auto& bitStore = impl_->state->pixelStore();
        const std::size_t bitRowLength =
            static_cast<std::size_t>(bitStore.unpackRowLength > 0
                ? bitStore.unpackRowLength
                : width);
        const std::size_t bitRowBytes =
            alignByteCount((bitRowLength + 7u) / 8u, bitStore.unpackAlignment);
        const std::size_t skipRows =
            static_cast<std::size_t>(std::max<GLint>(bitStore.unpackSkipRows, 0));
        const std::size_t skipPixels =
            static_cast<std::size_t>(std::max<GLint>(bitStore.unpackSkipPixels, 0));
        if (impl_->state->boundBuffer(GL_PIXEL_UNPACK_BUFFER) != 0) {
            const std::size_t requiredBytes =
                (skipRows + static_cast<std::size_t>(height) - 1u) * bitRowBytes +
                (skipPixels + static_cast<std::size_t>(width) + 7u) / 8u;
            auto [resolvedBits, pboOk] =
                impl_->resolveUnpackPBO(pixels, requiredBytes, 1u);
            if (!pboOk) {
                pushError(GL_INVALID_OPERATION, "glDrawPixels",
                          "the image does not fit the pixel unpack buffer, or the buffer is mapped");
                return false;
            }
            pixels = resolvedBits;
        }
        if (pixels == nullptr ||
            impl_->fixedFunctionPixelZoomX == 0.0f ||
            impl_->fixedFunctionPixelZoomY == 0.0f) {
            return true;
        }
        const auto* bits = static_cast<const std::uint8_t*>(pixels) + skipRows * bitRowBytes;
        const bool lsbFirst = bitStore.unpackLsbFirst == GL_TRUE;
        const std::size_t groupCount =
            static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
        const bool colorIndexGroups = format == GL_COLOR_INDEX;
        std::vector<float> groups(groupCount * (colorIndexGroups ? 4u : 1u));
        for (GLsizei row = 0; row < height; ++row) {
            const auto* rowBits = bits + static_cast<std::size_t>(row) * bitRowBytes;
            for (GLsizei col = 0; col < width; ++col) {
                const std::size_t bitIndex = skipPixels + static_cast<std::size_t>(col);
                const std::uint8_t byte = rowBits[bitIndex / 8u];
                const std::uint8_t bit = lsbFirst
                    ? static_cast<std::uint8_t>((byte >> (bitIndex & 7u)) & 1u)
                    : static_cast<std::uint8_t>((byte >> (7u - (bitIndex & 7u))) & 1u);
                const std::size_t group =
                    static_cast<std::size_t>(row) * static_cast<std::size_t>(width) +
                    static_cast<std::size_t>(col);
                if (colorIndexGroups) {
                    colorIndexToRGBA(static_cast<double>(bit), &groups[group * 4u]);
                    continue;
                }
                // A stencil index through the stencil index lookup when
                // MAP_STENCIL is TRUE (section 8.4.5.4).
                float stencil = static_cast<float>(bit);
                if (impl_->pixelTransferMapStencil) {
                    const GLfloat mapped = impl_->compatStencilMapValue(bit);
                    stencil = (!std::isfinite(mapped) || mapped <= 0.0f)
                        ? 0.0f
                        : (mapped >= 255.0f ? 255.0f : std::floor(mapped + 0.5f));
                }
                groups[group] = stencil;
            }
        }
        return drawPixelRectangleOnGpu(
            static_cast<std::uint32_t>(colorIndexGroups
                ? PixelRectangleDrawInfo::Kind::Color
                : PixelRectangleDrawInfo::Kind::Stencil),
            groups.data(), width, height,
            impl_->fixedFunctionRasterPosition[0],
            impl_->fixedFunctionRasterPosition[1],
            impl_->fixedFunctionPixelZoomX,
            impl_->fixedFunctionPixelZoomY);
    }
    const std::size_t pixelBytes =
        packedPixelBytes != 0u ? packedPixelBytes : componentCount * componentBytes;
    const auto& store = impl_->state->pixelStore();
    const bool swapBytes = (store.unpackSwapBytes == GL_TRUE);
    const std::size_t sourceWidth =
        static_cast<std::size_t>(store.unpackRowLength > 0 ? store.unpackRowLength : width);
    const std::size_t rowBytes =
        alignByteCount(sourceWidth * pixelBytes, store.unpackAlignment);
    // GL 4.6 compatibility sections 8.4.4.1 and 18.1: with a pixel unpack
    // buffer bound, `pixels` is an offset into the buffer. An image that
    // would be read past the end of the buffer, from a mapped buffer, or
    // from an offset that is not a multiple of the size of its elements is
    // an INVALID_OPERATION error.
    if (impl_->state->boundBuffer(GL_PIXEL_UNPACK_BUFFER) != 0) {
        const std::size_t skipRows =
            static_cast<std::size_t>(std::max<GLint>(store.unpackSkipRows, 0));
        const std::size_t skipPixels =
            static_cast<std::size_t>(std::max<GLint>(store.unpackSkipPixels, 0));
        const std::size_t requiredBytes =
            (skipRows + static_cast<std::size_t>(height) - 1u) * rowBytes +
            (skipPixels + static_cast<std::size_t>(width)) * pixelBytes;
        // The size of the GL data type of `type` (table 8.7); 4 for
        // FLOAT_32_UNSIGNED_INT_24_8_REV, which has none.
        const std::size_t elementBytes =
            type == GL_FLOAT_32_UNSIGNED_INT_24_8_REV
                ? 4u
                : (packedPixelBytes != 0u ? packedPixelBytes : componentBytes);
        auto [resolvedPixels, pboOk] = impl_->resolveUnpackPBO(
            pixels, requiredBytes, std::max<std::size_t>(elementBytes, 1u));
        if (!pboOk) {
            pushError(GL_INVALID_OPERATION, "glDrawPixels",
                      "the image does not fit the pixel unpack buffer, or the buffer is mapped");
            return false;
        }
        pixels = resolvedPixels;
    }
    if (pixels == nullptr) {
        return true;
    }
    const GLfloat zoomX = impl_->fixedFunctionPixelZoomX;
    const GLfloat zoomY = impl_->fixedFunctionPixelZoomY;
    if (zoomX == 0.0f || zoomY == 0.0f) {
        return true;
    }
    const auto* source =
        static_cast<const std::uint8_t*>(pixels) +
        static_cast<std::size_t>(store.unpackSkipRows) * rowBytes +
        static_cast<std::size_t>(store.unpackSkipPixels) * pixelBytes;

    // Colour groups become fragments written to the draw framebuffer (GL 4.6
    // compatibility sections 18.1.1 and 18.1.2). They are drawn on the GPU
    // into a framebuffer object; into the default framebuffer when its CPU
    // colour copy no longer holds its contents (a GPU draw since), or when
    // it has more than one sample (the CPU route cannot write its samples);
    // and while a samples query counts the fragments that pass (section
    // 17.3.5). Each
    // pixel is unpacked into a group, its components converted to floating
    // point (equations 2.1 and 2.2 for normalized ones) and expanded to RGBA
    // (sections 8.4.4.3 to 8.4.4.5); the pixel transfer operations scale and
    // bias each component (section 8.4.5); final conversion clamps the group
    // to [0, 1] while fragment colour clamping is in effect. Otherwise the
    // CPU route below paints the default framebuffer's colour copy and sends
    // the box it drew to the render target.
    // The CPU route unpacks RGBA groups only: colour indices are drawn
    // through the pixel route wherever they go. It applies unit 0's texture
    // environment, and not one it does not compute (COMBINE4_NV, a bump
    // map): such a rectangle is drawn on the GPU as well.
    const bool colorGroupsOnGpu =
        colorDrawPixels &&
        (format == GL_COLOR_INDEX ||
         impl_->state->boundDrawFramebuffer() != 0 ||
         !impl_->defaultFramebufferShadowValid ||
         impl_->drawFramebufferSamples() > 1 ||
         (impl_->activeQueryTargetMask & kNonGsSampleQueryMask) != 0 ||
         impl_->fixedFunctionEnvBeyondCpuCopies());
    if (colorGroupsOnGpu) {
        const std::size_t groupCount =
            static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
        std::vector<float> groups(groupCount * 4u);
        const auto& scale = impl_->pixelTransferColorScale;
        const auto& bias = impl_->pixelTransferColorBias;
        for (GLsizei row = 0; row < height; ++row) {
            const auto* srcRow = source + static_cast<std::size_t>(row) * rowBytes;
            for (GLsizei col = 0; col < width; ++col) {
                const std::size_t dst =
                    (static_cast<std::size_t>(row) * static_cast<std::size_t>(width) +
                     static_cast<std::size_t>(col)) * 4u;
                if (format == GL_COLOR_INDEX) {
                    // The index as it is stored (an integer, or a float);
                    // the scale and bias apply to RGBA groups only.
                    colorIndexToRGBA(
                        Impl::readSourceComponentDouble(
                            srcRow + static_cast<std::size_t>(col) * pixelBytes,
                            type, 0, true, swapBytes),
                        &groups[dst]);
                    continue;
                }
                double rgba[4] = {0.0, 0.0, 0.0, 1.0};
                Impl::readCompatUploadSourceRGBA(
                    srcRow + static_cast<std::size_t>(col) * pixelBytes,
                    format, type, false, swapBytes, rgba);
                for (std::size_t c = 0; c < 4; ++c) {
                    groups[dst + c] = static_cast<float>(
                        rgba[c] * static_cast<double>(scale[c]) +
                        static_cast<double>(bias[c]));
                }
            }
        }
        return drawPixelRectangleOnGpu(
            static_cast<std::uint32_t>(PixelRectangleDrawInfo::Kind::Color),
            groups.data(), width, height,
            impl_->fixedFunctionRasterPosition[0],
            impl_->fixedFunctionRasterPosition[1],
            zoomX, zoomY);
    }

    auto packedToU8 = [](std::uint32_t value, std::uint32_t maxValue) {
        return static_cast<std::uint8_t>(value * 255u / maxValue);
    };
    auto readColor = [&](const std::uint8_t* pixel, std::uint8_t rgba[4]) {
        rgba[0] = 0;
        rgba[1] = 0;
        rgba[2] = 0;
        rgba[3] = 255;
        if (packedPixelBytes != 0u) {
            if (type == GL_UNSIGNED_BYTE_3_3_2) {
                const std::uint8_t v = pixel[0];
                rgba[0] = packedToU8((v >> 5) & 0x7u, 7u);
                rgba[1] = packedToU8((v >> 2) & 0x7u, 7u);
                rgba[2] = packedToU8(v & 0x3u, 3u);
            } else if (type == GL_UNSIGNED_BYTE_2_3_3_REV) {
                const std::uint8_t v = pixel[0];
                rgba[0] = packedToU8(v & 0x7u, 7u);
                rgba[1] = packedToU8((v >> 3) & 0x7u, 7u);
                rgba[2] = packedToU8((v >> 6) & 0x3u, 3u);
            } else if (type == GL_UNSIGNED_SHORT_5_6_5 ||
                       type == GL_UNSIGNED_SHORT_5_6_5_REV) {
                const std::uint16_t v = Impl::readU16Value(pixel, swapBytes);
                if (type == GL_UNSIGNED_SHORT_5_6_5) {
                    rgba[0] = packedToU8((v >> 11) & 0x1fu, 31u);
                    rgba[1] = packedToU8((v >> 5) & 0x3fu, 63u);
                    rgba[2] = packedToU8(v & 0x1fu, 31u);
                } else {
                    rgba[0] = packedToU8(v & 0x1fu, 31u);
                    rgba[1] = packedToU8((v >> 5) & 0x3fu, 63u);
                    rgba[2] = packedToU8((v >> 11) & 0x1fu, 31u);
                }
            } else if (type == GL_UNSIGNED_SHORT_4_4_4_4 ||
                       type == GL_UNSIGNED_SHORT_4_4_4_4_REV ||
                       type == GL_UNSIGNED_SHORT_5_5_5_1 ||
                       type == GL_UNSIGNED_SHORT_1_5_5_5_REV) {
                const std::uint16_t v = Impl::readU16Value(pixel, swapBytes);
                if (type == GL_UNSIGNED_SHORT_4_4_4_4) {
                    rgba[0] = packedToU8((v >> 12) & 0xfu, 15u);
                    rgba[1] = packedToU8((v >> 8) & 0xfu, 15u);
                    rgba[2] = packedToU8((v >> 4) & 0xfu, 15u);
                    rgba[3] = packedToU8(v & 0xfu, 15u);
                } else if (type == GL_UNSIGNED_SHORT_4_4_4_4_REV) {
                    rgba[0] = packedToU8(v & 0xfu, 15u);
                    rgba[1] = packedToU8((v >> 4) & 0xfu, 15u);
                    rgba[2] = packedToU8((v >> 8) & 0xfu, 15u);
                    rgba[3] = packedToU8((v >> 12) & 0xfu, 15u);
                } else if (type == GL_UNSIGNED_SHORT_5_5_5_1) {
                    rgba[0] = packedToU8((v >> 11) & 0x1fu, 31u);
                    rgba[1] = packedToU8((v >> 6) & 0x1fu, 31u);
                    rgba[2] = packedToU8((v >> 1) & 0x1fu, 31u);
                    rgba[3] = (v & 0x1u) != 0 ? 255 : 0;
                } else {
                    rgba[0] = packedToU8(v & 0x1fu, 31u);
                    rgba[1] = packedToU8((v >> 5) & 0x1fu, 31u);
                    rgba[2] = packedToU8((v >> 10) & 0x1fu, 31u);
                    rgba[3] = ((v >> 15) & 0x1u) != 0 ? 255 : 0;
                }
            } else {
                const std::uint32_t v = Impl::readU32Value(pixel, swapBytes);
                if (type == GL_UNSIGNED_INT_8_8_8_8) {
                    rgba[0] = static_cast<std::uint8_t>((v >> 24) & 0xffu);
                    rgba[1] = static_cast<std::uint8_t>((v >> 16) & 0xffu);
                    rgba[2] = static_cast<std::uint8_t>((v >> 8) & 0xffu);
                    rgba[3] = static_cast<std::uint8_t>(v & 0xffu);
                } else if (type == GL_UNSIGNED_INT_8_8_8_8_REV) {
                    rgba[0] = static_cast<std::uint8_t>(v & 0xffu);
                    rgba[1] = static_cast<std::uint8_t>((v >> 8) & 0xffu);
                    rgba[2] = static_cast<std::uint8_t>((v >> 16) & 0xffu);
                    rgba[3] = static_cast<std::uint8_t>((v >> 24) & 0xffu);
                } else if (type == GL_UNSIGNED_INT_10_10_10_2) {
                    rgba[0] = packedToU8((v >> 22) & 0x3ffu, 1023u);
                    rgba[1] = packedToU8((v >> 12) & 0x3ffu, 1023u);
                    rgba[2] = packedToU8((v >> 2) & 0x3ffu, 1023u);
                    rgba[3] = packedToU8(v & 0x3u, 3u);
                } else {
                    rgba[0] = packedToU8(v & 0x3ffu, 1023u);
                    rgba[1] = packedToU8((v >> 10) & 0x3ffu, 1023u);
                    rgba[2] = packedToU8((v >> 20) & 0x3ffu, 1023u);
                    rgba[3] = packedToU8((v >> 30) & 0x3u, 3u);
                }
            }
            if (format == GL_BGRA) {
                std::swap(rgba[0], rgba[2]);
            }
            return;
        }
        switch (format) {
            case GL_RED:
                rgba[0] = Impl::readComponentAsU8(pixel, type, 0, swapBytes);
                break;
            case GL_GREEN:
                rgba[1] = Impl::readComponentAsU8(pixel, type, 0, swapBytes);
                break;
            case GL_BLUE:
                rgba[2] = Impl::readComponentAsU8(pixel, type, 0, swapBytes);
                break;
            case GL_ALPHA:
                rgba[3] = Impl::readComponentAsU8(pixel, type, 0, swapBytes);
                break;
            case GL_RG:
                rgba[0] = Impl::readComponentAsU8(pixel, type, 0, swapBytes);
                rgba[1] = Impl::readComponentAsU8(pixel, type, 1, swapBytes);
                break;
            case GL_RGB:
                rgba[0] = Impl::readComponentAsU8(pixel, type, 0, swapBytes);
                rgba[1] = Impl::readComponentAsU8(pixel, type, 1, swapBytes);
                rgba[2] = Impl::readComponentAsU8(pixel, type, 2, swapBytes);
                break;
            case GL_BGR:
                rgba[0] = Impl::readComponentAsU8(pixel, type, 2, swapBytes);
                rgba[1] = Impl::readComponentAsU8(pixel, type, 1, swapBytes);
                rgba[2] = Impl::readComponentAsU8(pixel, type, 0, swapBytes);
                break;
            case GL_RGBA:
                rgba[0] = Impl::readComponentAsU8(pixel, type, 0, swapBytes);
                rgba[1] = Impl::readComponentAsU8(pixel, type, 1, swapBytes);
                rgba[2] = Impl::readComponentAsU8(pixel, type, 2, swapBytes);
                rgba[3] = Impl::readComponentAsU8(pixel, type, 3, swapBytes);
                break;
            case GL_BGRA:
                rgba[0] = Impl::readComponentAsU8(pixel, type, 2, swapBytes);
                rgba[1] = Impl::readComponentAsU8(pixel, type, 1, swapBytes);
                rgba[2] = Impl::readComponentAsU8(pixel, type, 0, swapBytes);
                rgba[3] = Impl::readComponentAsU8(pixel, type, 3, swapBytes);
                break;
            case GL_LUMINANCE: {
                const auto lum = Impl::readComponentAsU8(pixel, type, 0, swapBytes);
                rgba[0] = lum;
                rgba[1] = lum;
                rgba[2] = lum;
                break;
            }
            case GL_LUMINANCE_ALPHA: {
                const auto lum = Impl::readComponentAsU8(pixel, type, 0, swapBytes);
                rgba[0] = lum;
                rgba[1] = lum;
                rgba[2] = lum;
                rgba[3] = Impl::readComponentAsU8(pixel, type, 1, swapBytes);
                break;
            }
            default:
                break;
        }
    };
    auto readScalar = [&](const std::uint8_t* pixel) -> GLfloat {
        switch (type) {
            case GL_BYTE: {
                const auto v = *reinterpret_cast<const GLbyte*>(pixel);
                return v == -128 ? -1.0f : static_cast<GLfloat>(v) / 127.0f;
            }
            case GL_UNSIGNED_BYTE:
                return static_cast<GLfloat>(*pixel) / 255.0f;
            case GL_SHORT: {
                std::uint16_t bits = Impl::readU16Value(pixel, swapBytes);
                GLshort v = 0;
                std::memcpy(&v, &bits, sizeof(v));
                return (2.0f * static_cast<GLfloat>(v) + 1.0f) / 65535.0f;
            }
            case GL_UNSIGNED_SHORT:
                return static_cast<GLfloat>(Impl::readU16Value(pixel, swapBytes)) / 65535.0f;
            case GL_INT: {
                std::uint32_t bits = Impl::readU32Value(pixel, swapBytes);
                GLint v = 0;
                std::memcpy(&v, &bits, sizeof(v));
                return static_cast<GLfloat>((2.0 * static_cast<double>(v) + 1.0) / 4294967294.0);
            }
            case GL_UNSIGNED_INT:
                return static_cast<GLfloat>(static_cast<double>(Impl::readU32Value(pixel, swapBytes)) / 4294967295.0);
            case GL_FLOAT: {
                std::uint32_t bits = Impl::readU32Value(pixel, swapBytes);
                GLfloat v = 0.0f;
                std::memcpy(&v, &bits, sizeof(v));
                return v;
            }
            default:
                return 0.0f;
        }
    };
    auto readStencilIndex = [&](const std::uint8_t* pixel) -> std::uint8_t {
        GLuint value = 0;
        switch (type) {
            case GL_BYTE: {
                const auto v = *reinterpret_cast<const GLbyte*>(pixel);
                value = static_cast<GLuint>(static_cast<GLint>(v));
                break;
            }
            case GL_UNSIGNED_BYTE:
                value = static_cast<GLuint>(*pixel);
                break;
            case GL_SHORT: {
                std::uint16_t bits = Impl::readU16Value(pixel, swapBytes);
                GLshort v = 0;
                std::memcpy(&v, &bits, sizeof(v));
                value = static_cast<GLuint>(static_cast<GLint>(v));
                break;
            }
            case GL_UNSIGNED_SHORT:
                value = static_cast<GLuint>(Impl::readU16Value(pixel, swapBytes));
                break;
            case GL_INT: {
                std::uint32_t bits = Impl::readU32Value(pixel, swapBytes);
                GLint v = 0;
                std::memcpy(&v, &bits, sizeof(v));
                value = static_cast<GLuint>(v);
                break;
            }
            case GL_UNSIGNED_INT:
                value = Impl::readU32Value(pixel, swapBytes);
                break;
            case GL_FLOAT: {
                std::uint32_t bits = Impl::readU32Value(pixel, swapBytes);
                GLfloat v = 0.0f;
                std::memcpy(&v, &bits, sizeof(v));
                value = std::isfinite(v) ? static_cast<GLuint>(v) : 0u;
                break;
            }
            default:
                value = 0u;
                break;
        }
        return static_cast<std::uint8_t>(value & 0xffu);
    };
    auto readDepthStencilDepth = [&](const std::uint8_t* pixel) -> GLfloat {
        if (type == GL_UNSIGNED_INT_24_8) {
            const std::uint32_t packed = Impl::readU32Value(pixel, swapBytes);
            const std::uint32_t depth24 = (packed >> 8) & 0x00ffffffu;
            return static_cast<GLfloat>(
                static_cast<double>(depth24) / static_cast<double>(0x00ffffffu));
        }
        if (type == GL_FLOAT_32_UNSIGNED_INT_24_8_REV) {
            const std::uint32_t bits = Impl::readU32Value(pixel, swapBytes);
            GLfloat depth = 0.0f;
            std::memcpy(&depth, &bits, sizeof(depth));
            return depth;
        }
        return 0.0f;
    };
    auto readDepthStencilStencil = [&](const std::uint8_t* pixel) -> std::uint8_t {
        if (type == GL_UNSIGNED_INT_24_8) {
            const std::uint32_t packed = Impl::readU32Value(pixel, swapBytes);
            return static_cast<std::uint8_t>(packed & 0xffu);
        }
        if (type == GL_FLOAT_32_UNSIGNED_INT_24_8_REV) {
            const std::uint32_t stencilSlot =
                Impl::readU32Value(pixel + sizeof(GLfloat), swapBytes);
            return static_cast<std::uint8_t>(stencilSlot & 0xffu);
        }
        return 0;
    };
    auto sampleCurrentTexture2D = [&](std::uint8_t rgba[4]) {
        // Texturing is enabled per texture unit; this path applies unit 0's
        // two-dimensional texture.
        if (!impl_->state->isTextureEnableIndexed(GL_TEXTURE_2D, 0)) {
            return;
        }
        GLTextureObject* texture = impl_->textureBoundToUnit(0, GL_TEXTURE_2D);
        if (texture == nullptr) {
            return;
        }
        const GLint level = std::max<GLint>(texture->params.baseLevel, 0);
        const auto levelIt = texture->levels.find(level);
        if (levelIt == texture->levels.end() || !levelIt->second.defined) {
            return;
        }
        const GLTextureImageLevel& image = levelIt->second;
        const GLsizei texWidth = std::max<GLsizei>(image.desc.width, 1);
        const GLsizei texHeight = std::max<GLsizei>(image.desc.height, 1);
        const std::size_t required =
            static_cast<std::size_t>(texWidth) *
            static_cast<std::size_t>(texHeight) * 4u;
        if (image.rgba8.size() < required) {
            return;
        }
        auto clampTexel = [](float coord, GLsizei extent) -> GLsizei {
            const float scaled = coord * static_cast<float>(extent);
            const auto texel = static_cast<GLsizei>(std::floor(scaled));
            return std::clamp<GLsizei>(texel, 0, extent - 1);
        };
        const GLsizei tx = clampTexel(impl_->immediate.currentTexcoord[0], texWidth);
        const GLsizei ty = clampTexel(impl_->immediate.currentTexcoord[1], texHeight);
        const std::size_t texOffset =
            (static_cast<std::size_t>(ty) *
             static_cast<std::size_t>(texWidth) +
             static_cast<std::size_t>(tx)) * 4u;
        const std::uint8_t texel[4] = {
            image.rgba8[texOffset + 0],
            image.rgba8[texOffset + 1],
            image.rgba8[texOffset + 2],
            image.rgba8[texOffset + 3],
        };
        // The sampled texture is unit 0's, so is the environment.
        const auto& env = impl_->texEnvUnits[0];
        const std::uint32_t textureBaseClass =
            appglImmediateTextureBaseClass(image.desc.internalFormat,
                                           &texture->params);
        if (env.mode == GL_COMBINE && textureBaseClass != 0u) {
            const GLfloat primary[4] = {
                static_cast<GLfloat>(rgba[0]) / 255.0f,
                static_cast<GLfloat>(rgba[1]) / 255.0f,
                static_cast<GLfloat>(rgba[2]) / 255.0f,
                static_cast<GLfloat>(rgba[3]) / 255.0f,
            };
            GLfloat unitSource[2][4] = {};
            appglImmediateTextureSourceColor(
                textureBaseClass, texel, unitSource[0]);
            GLfloat combined[4] = {};
            appglImmediateApplyTextureCombine(
                env, 0u, primary, primary, unitSource, combined);
            for (std::size_t c = 0; c < 4; ++c) {
                rgba[c] = normalizedByte(combined[c]);
            }
            return;
        }
        const std::uint8_t envColor[4] = {
            appglImmediateFloatToByte(env.color[0]),
            appglImmediateFloatToByte(env.color[1]),
            appglImmediateFloatToByte(env.color[2]),
            appglImmediateFloatToByte(env.color[3]),
        };
        std::uint8_t out[4] = {};
        appglImmediateApplyTextureEnv(
            env.mode,
            textureBaseClass,
            rgba,
            texel,
            envColor,
            out);
        std::memcpy(rgba, out, 4u);
    };

    // GL 4.6 compatibility section 18.1.4: stencil indices, and depth values
    // with stencil indices, bypass the fragment processing and every
    // per-fragment operation but the pixel ownership and scissor tests. The
    // index is written through the front stencil write mask; a depth value
    // is written unless DepthMask is FALSE, whatever DepthFunc is. The
    // indices go through the stencil index lookup when MAP_STENCIL is TRUE,
    // the depth values through the depth scale and bias (section 8.4.5);
    // final conversion keeps an index's low bits, as many as the stencil
    // buffer has, and clamps a depth value to [0, 1] (section 18.1.1). Into
    // a framebuffer object they are drawn on the GPU; the default
    // framebuffer's CPU route below writes its CPU copies and then sends the
    // box they hold to the render target the same way.
    if ((format == GL_STENCIL_INDEX || format == GL_DEPTH_STENCIL) &&
        impl_->state->boundDrawFramebuffer() != 0) {
        const bool withDepth = format == GL_DEPTH_STENCIL;
        const std::size_t groupFloats = withDepth ? 2u : 1u;
        std::vector<float> groups(
            static_cast<std::size_t>(width) * static_cast<std::size_t>(height) *
            groupFloats);
        auto mappedStencil = [&](std::uint8_t index) -> float {
            if (!impl_->pixelTransferMapStencil) {
                return static_cast<float>(index);
            }
            const GLfloat mapped =
                impl_->compatStencilMapValue(static_cast<std::size_t>(index));
            if (!std::isfinite(mapped) || mapped <= 0.0f) {
                return 0.0f;
            }
            return mapped >= 255.0f ? 255.0f : std::floor(mapped + 0.5f);
        };
        for (GLsizei row = 0; row < height; ++row) {
            const auto* srcRow = source + static_cast<std::size_t>(row) * rowBytes;
            for (GLsizei col = 0; col < width; ++col) {
                const auto* pixel = srcRow + static_cast<std::size_t>(col) * pixelBytes;
                const std::size_t dst =
                    (static_cast<std::size_t>(row) * static_cast<std::size_t>(width) +
                     static_cast<std::size_t>(col)) * groupFloats;
                if (withDepth) {
                    groups[dst] = std::clamp(
                        readDepthStencilDepth(pixel) * impl_->pixelTransferDepthScale +
                            impl_->pixelTransferDepthBias,
                        0.0f, 1.0f);
                    groups[dst + 1] = mappedStencil(readDepthStencilStencil(pixel));
                } else {
                    groups[dst] = mappedStencil(readStencilIndex(pixel));
                }
            }
        }
        return drawPixelRectangleOnGpu(
            static_cast<std::uint32_t>(withDepth
                ? PixelRectangleDrawInfo::Kind::DepthStencil
                : PixelRectangleDrawInfo::Kind::Stencil),
            groups.data(), width, height,
            impl_->fixedFunctionRasterPosition[0],
            impl_->fixedFunctionRasterPosition[1],
            zoomX, zoomY);
    }
    impl_->noteDrawInQueryScope();
    const auto& blend = impl_->state->blendState();
    const bool blendEnabled = impl_->state->isEnabled(GL_BLEND);
    auto blendFactor = [](GLenum factor,
                          int component,
                          const GLfloat src[4],
                          const GLfloat dst[4],
                          const GLfloat constant[4]) -> GLfloat {
        switch (factor) {
            case GL_ZERO:
                return 0.0f;
            case GL_ONE:
                return 1.0f;
            case GL_SRC_COLOR:
                return src[component];
            case GL_ONE_MINUS_SRC_COLOR:
                return 1.0f - src[component];
            case GL_DST_COLOR:
                return dst[component];
            case GL_ONE_MINUS_DST_COLOR:
                return 1.0f - dst[component];
            case GL_SRC_ALPHA:
                return src[3];
            case GL_ONE_MINUS_SRC_ALPHA:
                return 1.0f - src[3];
            case GL_DST_ALPHA:
                return dst[3];
            case GL_ONE_MINUS_DST_ALPHA:
                return 1.0f - dst[3];
            case GL_CONSTANT_COLOR:
                return constant[component];
            case GL_ONE_MINUS_CONSTANT_COLOR:
                return 1.0f - constant[component];
            case GL_CONSTANT_ALPHA:
                return constant[3];
            case GL_ONE_MINUS_CONSTANT_ALPHA:
                return 1.0f - constant[3];
            default:
                return 1.0f;
        }
    };
    auto insideScissor = [&](GLint dstX, GLint dstY) -> bool {
        // The pixel ownership tests of a framebuffer object's pixel take the
        // window rectangles test too (GL_EXT_window_rectangles, the change
        // to section 18.1.4).
        if (impl_->state->boundDrawFramebuffer() != 0 &&
            !impl_->windowRectangles.passes(dstX, dstY)) {
            return false;
        }
        if (!impl_->state->isEnabled(GL_SCISSOR_TEST)) {
            return true;
        }
        const auto& sc = impl_->state->scissor();
        return dstX >= sc.x && dstY >= sc.y &&
               dstX < sc.x + sc.width &&
               dstY < sc.y + sc.height;
    };

    // R1.0-c item #6: glDrawPixels(GL_DEPTH_COMPONENT / GL_DEPTH_STENCIL) had
    // no framebuffer-object destination at all — the only depth/stencil writer
    // below is the default-framebuffer shadow, gated on
    // `boundDrawFramebuffer() == 0`, so with an FBO bound the call silently
    // updated the *default* framebuffer's shadow and returned. The bound FBO's
    // depth attachment kept its cleared contents, which is what
    // `fbo-depth drawpixels GL_DEPTH_COMPONENT24` observed (0.0 everywhere,
    // 14884 = 122x122 mismatches) while the `clear` variant of the same binary
    // and the same attachment passed.
    if ((format == GL_DEPTH_COMPONENT || format == GL_DEPTH_STENCIL) &&
        impl_->state->boundDrawFramebuffer() != 0) {
        GLFramebufferObject* depthFbo =
            impl_->objects->framebuffers().get(
                impl_->state->boundDrawFramebuffer());
        if (depthFbo == nullptr) {
            return false;
        }
        GLFramebufferAttachment* depthAttachment =
            impl_->framebufferAttachment(*depthFbo, GL_DEPTH_ATTACHMENT);
        if (depthAttachment == nullptr) {
            return true;
        }
        const auto depthInfo =
            impl_->framebufferAttachmentInfo(*depthAttachment);
        if (!depthInfo.complete || !isDepthFormat(depthInfo.internalFormat)) {
            return true;
        }
        const GLsizei targetWidth = std::max<GLsizei>(depthInfo.width, 1);
        const GLsizei targetHeight = std::max<GLsizei>(depthInfo.height, 1);
        const std::size_t targetPixels =
            static_cast<std::size_t>(targetWidth) *
            static_cast<std::size_t>(targetHeight);
        std::vector<GLfloat> depthTarget(targetPixels, 0.0f);
        const bool depthTestActive =
            impl_->state->isEnabled(GL_DEPTH_TEST) &&
            impl_->state->depthState().func != GL_ALWAYS;
        if (!impl_->readDepthAttachmentPixels(*depthAttachment, 0, 0,
                                              targetWidth, targetHeight,
                                              depthTarget.data())) {
            // No readable destination means the depth comparison has no second
            // operand. Only an unconditional write is defensible here.
            if (depthTestActive) {
                return true;
            }
            std::fill(depthTarget.begin(), depthTarget.end(), 0.0f);
        }
        GLFramebufferAttachment* stencilAttachment =
            format == GL_DEPTH_STENCIL
                ? impl_->framebufferAttachment(*depthFbo, GL_STENCIL_ATTACHMENT)
                : nullptr;
        std::vector<std::uint8_t> stencilTarget;
        bool stencilUsable = false;
        if (stencilAttachment != nullptr) {
            const auto stencilInfo =
                impl_->framebufferAttachmentInfo(*stencilAttachment);
            if (stencilInfo.complete &&
                isStencilFormat(stencilInfo.internalFormat) &&
                std::max<GLsizei>(stencilInfo.width, 1) == targetWidth &&
                std::max<GLsizei>(stencilInfo.height, 1) == targetHeight) {
                stencilTarget.assign(targetPixels, 0);
                stencilUsable = impl_->readStencilAttachmentPixels(
                    *stencilAttachment, 0, 0, targetWidth, targetHeight,
                    stencilTarget.data());
            }
        }
        const bool depthWriteEnabled =
            impl_->state->depthState().writeMask != GL_FALSE;
        const std::uint8_t fboStencilWriteMask = static_cast<std::uint8_t>(
            impl_->state->stencilState().front.writeMask & 0xffu);
        auto fboDepthPasses = [&](GLfloat incoming, GLfloat current) -> bool {
            if (!impl_->state->isEnabled(GL_DEPTH_TEST)) {
                return true;
            }
            switch (impl_->state->depthState().func) {
                case GL_NEVER:    return false;
                case GL_LESS:     return incoming < current;
                case GL_LEQUAL:   return incoming <= current;
                case GL_GREATER:  return incoming > current;
                case GL_GEQUAL:   return incoming >= current;
                case GL_EQUAL:    return incoming == current;
                case GL_NOTEQUAL: return incoming != current;
                case GL_ALWAYS:
                default:          return true;
            }
        };
        GLint hitMinX = std::numeric_limits<GLint>::max();
        GLint hitMinY = std::numeric_limits<GLint>::max();
        GLint hitMaxX = std::numeric_limits<GLint>::min();
        GLint hitMaxY = std::numeric_limits<GLint>::min();
        const GLfloat rasterX = impl_->fixedFunctionRasterPosition[0];
        const GLfloat rasterY = impl_->fixedFunctionRasterPosition[1];
        for (GLsizei row = 0; row < height; ++row) {
            const auto* srcRow =
                source + static_cast<std::size_t>(row) * rowBytes;
            GLint y0 = 0;
            GLint y1 = 0;
            appglPixelZoomSpan(rasterY + static_cast<GLfloat>(row) * zoomY,
                               rasterY + static_cast<GLfloat>(row + 1) * zoomY,
                               y0,
                               y1);
            y0 = std::max<GLint>(y0, 0);
            y1 = std::min<GLint>(y1, targetHeight);
            if (y0 >= y1) {
                continue;
            }
            for (GLsizei col = 0; col < width; ++col) {
                GLint x0 = 0;
                GLint x1 = 0;
                appglPixelZoomSpan(rasterX + static_cast<GLfloat>(col) * zoomX,
                                   rasterX + static_cast<GLfloat>(col + 1) * zoomX,
                                   x0,
                                   x1);
                x0 = std::max<GLint>(x0, 0);
                x1 = std::min<GLint>(x1, targetWidth);
                if (x0 >= x1) {
                    continue;
                }
                const auto* pixel =
                    srcRow + static_cast<std::size_t>(col) * pixelBytes;
                const GLfloat incomingDepth = std::clamp(
                    format == GL_DEPTH_STENCIL ? readDepthStencilDepth(pixel)
                                               : readScalar(pixel),
                    0.0f,
                    1.0f);
                const std::uint8_t incomingStencil =
                    format == GL_DEPTH_STENCIL ? readDepthStencilStencil(pixel)
                                               : static_cast<std::uint8_t>(0);
                for (GLint dstY = y0; dstY < y1; ++dstY) {
                    for (GLint dstX = x0; dstX < x1; ++dstX) {
                        if (!insideScissor(dstX, dstY)) {
                            continue;
                        }
                        const std::size_t offset =
                            static_cast<std::size_t>(dstY) *
                            static_cast<std::size_t>(targetWidth) +
                            static_cast<std::size_t>(dstX);
                        if (!fboDepthPasses(incomingDepth, depthTarget[offset])) {
                            continue;
                        }
                        if (depthWriteEnabled) {
                            depthTarget[offset] = incomingDepth;
                        }
                        if (stencilUsable) {
                            stencilTarget[offset] = static_cast<std::uint8_t>(
                                (stencilTarget[offset] & ~fboStencilWriteMask) |
                                (incomingStencil & fboStencilWriteMask));
                        }
                        hitMinX = std::min(hitMinX, dstX);
                        hitMinY = std::min(hitMinY, dstY);
                        hitMaxX = std::max(hitMaxX, dstX);
                        hitMaxY = std::max(hitMaxY, dstY);
                    }
                }
            }
        }
        if (hitMinX > hitMaxX || hitMinY > hitMaxY) {
            return true;
        }
        const GLsizei writeWidth = hitMaxX - hitMinX + 1;
        const GLsizei writeHeight = hitMaxY - hitMinY + 1;
        const std::size_t writePixels =
            static_cast<std::size_t>(writeWidth) *
            static_cast<std::size_t>(writeHeight);
        if (depthWriteEnabled) {
            std::vector<GLfloat> depthRegion(writePixels, 0.0f);
            for (GLsizei row = 0; row < writeHeight; ++row) {
                std::memcpy(
                    depthRegion.data() +
                        static_cast<std::size_t>(row) *
                            static_cast<std::size_t>(writeWidth),
                    depthTarget.data() +
                        static_cast<std::size_t>(hitMinY + row) *
                            static_cast<std::size_t>(targetWidth) +
                        static_cast<std::size_t>(hitMinX),
                    static_cast<std::size_t>(writeWidth) * sizeof(GLfloat));
            }
            if (!impl_->writeDepthAttachmentPixels(*depthAttachment,
                                                   hitMinX, hitMinY,
                                                   writeWidth, writeHeight,
                                                   depthRegion.data())) {
                return false;
            }
            impl_->markFramebufferAttachmentWrite(
                *depthAttachment, kProducerCopyWrite | kProducerFboDepthStencilWrite);
        }
        if (stencilUsable && fboStencilWriteMask != 0) {
            std::vector<std::uint8_t> stencilRegion(writePixels, 0);
            for (GLsizei row = 0; row < writeHeight; ++row) {
                std::memcpy(
                    stencilRegion.data() +
                        static_cast<std::size_t>(row) *
                            static_cast<std::size_t>(writeWidth),
                    stencilTarget.data() +
                        static_cast<std::size_t>(hitMinY + row) *
                            static_cast<std::size_t>(targetWidth) +
                        static_cast<std::size_t>(hitMinX),
                    static_cast<std::size_t>(writeWidth));
            }
            if (!impl_->writeStencilAttachmentPixels(*stencilAttachment,
                                                     hitMinX, hitMinY,
                                                     writeWidth, writeHeight,
                                                     stencilRegion.data())) {
                return false;
            }
            impl_->markFramebufferAttachmentWrite(
                *stencilAttachment, kProducerCopyWrite | kProducerFboDepthStencilWrite);
        }
        return true;
    }

    if (format == GL_STENCIL_INDEX &&
        impl_->state->boundDrawFramebuffer() != 0) {
        GLFramebufferObject* fbo =
            impl_->objects->framebuffers().get(
                impl_->state->boundDrawFramebuffer());
        if (fbo == nullptr) {
            return false;
        }
        const GLFramebufferAttachment* attachment =
            impl_->framebufferAttachment(*fbo, GL_STENCIL_ATTACHMENT);
        if (attachment == nullptr) {
            return true;
        }
        const auto info = impl_->framebufferAttachmentInfo(*attachment);
        if (!info.complete || !isStencilFormat(info.internalFormat)) {
            return true;
        }
        const GLsizei targetWidth = std::max<GLsizei>(info.width, 1);
        const GLsizei targetHeight = std::max<GLsizei>(info.height, 1);
        std::vector<std::uint8_t> stencil(
            static_cast<std::size_t>(targetWidth) *
            static_cast<std::size_t>(targetHeight),
            0);
        (void)impl_->readStencilAttachmentPixels(
            *attachment, 0, 0, targetWidth, targetHeight, stencil.data());

        bool touched = false;
        const GLfloat baseX = impl_->fixedFunctionRasterPosition[0];
        const GLfloat baseY = impl_->fixedFunctionRasterPosition[1];
        for (GLsizei row = 0; row < height; ++row) {
            const auto* srcRow =
                source + static_cast<std::size_t>(row) * rowBytes;
            GLint y0 = 0;
            GLint y1 = 0;
            appglPixelZoomSpan(baseY + static_cast<GLfloat>(row) * zoomY,
                               baseY + static_cast<GLfloat>(row + 1) * zoomY,
                               y0,
                               y1);
            y0 = std::max<GLint>(y0, 0);
            y1 = std::min<GLint>(y1, targetHeight);
            if (y0 >= y1) {
                continue;
            }
            for (GLsizei col = 0; col < width; ++col) {
                GLint x0 = 0;
                GLint x1 = 0;
                appglPixelZoomSpan(baseX + static_cast<GLfloat>(col) * zoomX,
                                   baseX + static_cast<GLfloat>(col + 1) * zoomX,
                                   x0,
                                   x1);
                x0 = std::max<GLint>(x0, 0);
                x1 = std::min<GLint>(x1, targetWidth);
                if (x0 >= x1) {
                    continue;
                }
                const auto* pixel =
                    srcRow + static_cast<std::size_t>(col) * pixelBytes;
                const std::uint8_t stencilValue = readStencilIndex(pixel);
                for (GLint dstY = y0; dstY < y1; ++dstY) {
                    for (GLint dstX = x0; dstX < x1; ++dstX) {
                        if (!insideScissor(dstX, dstY)) {
                            continue;
                        }
                        const std::size_t offset =
                            static_cast<std::size_t>(dstY) *
                            static_cast<std::size_t>(targetWidth) +
                            static_cast<std::size_t>(dstX);
                        stencil[offset] = stencilValue;
                        touched = true;
                    }
                }
            }
        }
        if (!touched) {
            return true;
        }
        if (!impl_->writeStencilAttachmentPixels(
                *attachment, 0, 0, targetWidth, targetHeight,
                stencil.data())) {
            return false;
        }
        impl_->markFramebufferAttachmentWrite(
            *attachment, kProducerCopyWrite | kProducerFboDepthStencilWrite);
        return true;
    }

    if (impl_->state->boundDrawFramebuffer() == 0 &&
        !impl_->resolveDefaultFramebufferMsaaColorIfNeeded()) {
        pushError(GL_INVALID_OPERATION, "glDrawPixels",
                  "failed to resolve default framebuffer MSAA color");
        return false;
    }

    const bool depthTestEnabled = impl_->state->isEnabled(GL_DEPTH_TEST);
    const bool stencilTestEnabled = impl_->state->isEnabled(GL_STENCIL_TEST);
    // GL 4.6 compatibility section 17.3.4: while depth clamping is enabled
    // the window z of the image's fragments, the raster position's, is
    // clamped to the current [min(n, f), max(n, f)] before the depth test.
    GLfloat rasterFragmentDepth =
        std::clamp(impl_->fixedFunctionRasterPosition[2], 0.0f, 1.0f);
    if (impl_->state->isEnabled(GL_DEPTH_CLAMP)) {
        const auto& clampRange = impl_->state->depthRange();
        rasterFragmentDepth = std::clamp(
            rasterFragmentDepth,
            static_cast<GLfloat>(std::min(clampRange.nearValue, clampRange.farValue)),
            static_cast<GLfloat>(std::max(clampRange.nearValue, clampRange.farValue)));
    }
    const bool colorDrawPixelsNeedsDefaultDepthStencil =
        colorDrawPixels &&
        impl_->state->boundDrawFramebuffer() == 0 &&
        (depthTestEnabled || stencilTestEnabled);
    // DrawPixels of depth into the default framebuffer writes its box and
    // keeps the rest of the depth render target: the drawable keeps its
    // size until it returns.
    const GLContext::Impl::KeepDefaultDrawableForPixelBox keepDrawable(
        *impl_, format == GL_DEPTH_COMPONENT &&
                    impl_->state->boundDrawFramebuffer() == 0);
    // The pixels below are tested against, and written into, the CPU depth
    // and stencil copies, which are then kept valid: bring the copies they
    // use up to date from the render target first.
    if (format == GL_DEPTH_COMPONENT ||
        format == GL_STENCIL_INDEX ||
        format == GL_DEPTH_STENCIL) {
        impl_->ensureDefaultFramebufferDepthStencilShadow();
        impl_->syncDefaultFramebufferDepthStencilCopies(
            format != GL_STENCIL_INDEX,
            format != GL_DEPTH_COMPONENT || stencilTestEnabled);
        if (format == GL_DEPTH_COMPONENT) {
            impl_->ensureDefaultFramebufferShadow();
            impl_->materializeDefaultFbShadowClear();
        }
    } else {
        impl_->ensureDefaultFramebufferShadow();
        impl_->materializeDefaultFbShadowClear();
        if (colorDrawPixelsNeedsDefaultDepthStencil) {
            impl_->ensureDefaultFramebufferDepthStencilShadow();
            impl_->syncDefaultFramebufferDepthStencilCopies(
                depthTestEnabled, stencilTestEnabled);
        }
    }
	    auto applyBlend = [&](std::uint8_t rgba[4], std::size_t offset) {
	        if (!blendEnabled) {
	            return;
	        }
        GLfloat src[4] = {
            static_cast<GLfloat>(rgba[0]) / 255.0f,
            static_cast<GLfloat>(rgba[1]) / 255.0f,
            static_cast<GLfloat>(rgba[2]) / 255.0f,
            static_cast<GLfloat>(rgba[3]) / 255.0f,
        };
        GLfloat dst[4] = {
            static_cast<GLfloat>(impl_->defaultFramebufferRGBA8[offset + 0]) / 255.0f,
            static_cast<GLfloat>(impl_->defaultFramebufferRGBA8[offset + 1]) / 255.0f,
            static_cast<GLfloat>(impl_->defaultFramebufferRGBA8[offset + 2]) / 255.0f,
            impl_->defaultFramebufferDestinationAlpha(
                &impl_->defaultFramebufferRGBA8[offset]),
        };
        GLfloat out[4] = {};
        for (int c = 0; c < 3; ++c) {
            const GLfloat sf = blendFactor(blend.srcRGB, c, src, dst, blend.color);
            const GLfloat df = blendFactor(blend.dstRGB, c, src, dst, blend.color);
            out[c] = src[c] * sf + dst[c] * df;
        }
        const GLfloat saf = blendFactor(blend.srcAlpha, 3, src, dst, blend.color);
        const GLfloat daf = blendFactor(blend.dstAlpha, 3, src, dst, blend.color);
        out[3] = src[3] * saf + dst[3] * daf;
        for (int c = 0; c < 4; ++c) {
	            rgba[c] = normalizedByte(std::clamp(out[c], 0.0f, 1.0f));
	        }
	    };
		        auto depthPasses = [&](GLfloat incoming, GLfloat current) {
	        if (!impl_->state->isEnabled(GL_DEPTH_TEST)) {
	            return true;
	        }
	        switch (impl_->state->depthState().func) {
	            case GL_NEVER:    return false;
	            case GL_LESS:     return incoming < current;
	            case GL_LEQUAL:   return incoming <= current;
	            case GL_GREATER:  return incoming > current;
	            case GL_GEQUAL:   return incoming >= current;
	            case GL_EQUAL:    return incoming == current;
	            case GL_NOTEQUAL: return incoming != current;
	            case GL_ALWAYS:
	            default:          return true;
	        }
    };
	        const auto& stencilFace = impl_->state->stencilState().front;
	        const std::uint8_t stencilWriteMask =
	            static_cast<std::uint8_t>(stencilFace.writeMask & 0xffu);
    auto stencilValuePasses = [&](std::uint8_t current) {
        const GLuint mask = stencilFace.valueMask & 0xffu;
        const GLuint ref = static_cast<GLuint>(stencilFace.ref) & 0xffu;
        const GLuint value = static_cast<GLuint>(current) & 0xffu;
        const GLuint maskedRef = ref & mask;
        const GLuint maskedValue = value & mask;
        switch (stencilFace.func) {
            case GL_NEVER:    return false;
            case GL_LESS:     return maskedRef < maskedValue;
            case GL_LEQUAL:   return maskedRef <= maskedValue;
            case GL_GREATER:  return maskedRef > maskedValue;
            case GL_GEQUAL:   return maskedRef >= maskedValue;
            case GL_EQUAL:    return maskedRef == maskedValue;
            case GL_NOTEQUAL: return maskedRef != maskedValue;
            case GL_ALWAYS:
            default:          return true;
        }
    };
    auto applyStencilOp = [&](std::uint8_t current, GLenum op) {
        const std::uint8_t ref =
            static_cast<std::uint8_t>(stencilFace.ref & 0xff);
        switch (op) {
            case GL_KEEP:
                return current;
            case GL_ZERO:
                return static_cast<std::uint8_t>(0);
            case GL_REPLACE:
                return ref;
            case GL_INCR:
                return current == 0xffu
                    ? current
                    : static_cast<std::uint8_t>(current + 1u);
            case GL_DECR:
                return current == 0u
                    ? current
                    : static_cast<std::uint8_t>(current - 1u);
            case GL_INCR_WRAP:
                return static_cast<std::uint8_t>(current + 1u);
            case GL_DECR_WRAP:
                return static_cast<std::uint8_t>(current - 1u);
            case GL_INVERT:
                return static_cast<std::uint8_t>(~current);
            default:
                return current;
        }
    };
    GLint touchedMinX = std::numeric_limits<GLint>::max();
    GLint touchedMinY = std::numeric_limits<GLint>::max();
    GLint touchedMaxX = std::numeric_limits<GLint>::min();
    GLint touchedMaxY = std::numeric_limits<GLint>::min();
    auto noteTouched = [&](GLint dstX, GLint dstY) {
        touchedMinX = std::min(touchedMinX, dstX);
        touchedMinY = std::min(touchedMinY, dstY);
        touchedMaxX = std::max(touchedMaxX, dstX);
        touchedMaxY = std::max(touchedMaxY, dstY);
    };
    const GLsizei clipWidth = std::max<GLsizei>(
        impl_->defaultFramebufferShadowWidth,
        impl_->defaultFramebufferDepthStencilShadowWidth);
    const GLsizei clipHeight = std::max<GLsizei>(
        impl_->defaultFramebufferShadowHeight,
        impl_->defaultFramebufferDepthStencilShadowHeight);
    const GLfloat baseX = impl_->fixedFunctionRasterPosition[0];
    const GLfloat baseY = impl_->fixedFunctionRasterPosition[1];
    for (GLsizei row = 0; row < height; ++row) {
        const auto* srcRow = source + static_cast<std::size_t>(row) * rowBytes;
        GLint y0 = 0;
        GLint y1 = 0;
        appglPixelZoomSpan(baseY + static_cast<GLfloat>(row) * zoomY,
                           baseY + static_cast<GLfloat>(row + 1) * zoomY,
                           y0,
                           y1);
        y0 = std::max<GLint>(y0, 0);
        y1 = std::min<GLint>(y1, clipHeight);
        if (y0 >= y1) {
            continue;
        }
        for (GLsizei col = 0; col < width; ++col) {
            GLint x0 = 0;
            GLint x1 = 0;
            appglPixelZoomSpan(baseX + static_cast<GLfloat>(col) * zoomX,
                               baseX + static_cast<GLfloat>(col + 1) * zoomX,
                               x0,
                               x1);
            x0 = std::max<GLint>(x0, 0);
            x1 = std::min<GLint>(x1, clipWidth);
            if (x0 >= x1) {
                continue;
            }
            const auto* pixel = srcRow + static_cast<std::size_t>(col) * pixelBytes;
            for (GLint dstY = y0; dstY < y1; ++dstY) {
                for (GLint dstX = x0; dstX < x1; ++dstX) {
                    if (!insideScissor(dstX, dstY)) {
                        continue;
                    }
                    if (format == GL_DEPTH_STENCIL) {
                        if (dstX >= impl_->defaultFramebufferDepthStencilShadowWidth ||
                            dstY >= impl_->defaultFramebufferDepthStencilShadowHeight) {
                            continue;
                        }
                        const std::size_t offset =
                            static_cast<std::size_t>(dstY) *
                            static_cast<std::size_t>(impl_->defaultFramebufferDepthStencilShadowWidth) +
                            static_cast<std::size_t>(dstX);
                        const GLfloat incomingDepth =
                            std::clamp(readDepthStencilDepth(pixel), 0.0f, 1.0f);
                        if (!depthPasses(incomingDepth,
                                         impl_->defaultFramebufferDepth32[offset])) {
                            continue;
                        }
                        if (impl_->state->depthState().writeMask != GL_FALSE) {
                            impl_->defaultFramebufferDepth32[offset] = incomingDepth;
                        }
                        const std::uint8_t incomingStencil =
                            readDepthStencilStencil(pixel);
                        impl_->defaultFramebufferStencil8[offset] =
                            static_cast<std::uint8_t>(
                                (impl_->defaultFramebufferStencil8[offset] &
                                 ~stencilWriteMask) |
                                (incomingStencil & stencilWriteMask));
                        noteTouched(dstX, dstY);
                        continue;
                    }
                    if (format == GL_DEPTH_COMPONENT) {
                        if (dstX >= impl_->defaultFramebufferDepthStencilShadowWidth ||
                            dstY >= impl_->defaultFramebufferDepthStencilShadowHeight) {
                            continue;
                        }
                        const std::size_t offset =
                            static_cast<std::size_t>(dstY) *
                            static_cast<std::size_t>(impl_->defaultFramebufferDepthStencilShadowWidth) +
                            static_cast<std::size_t>(dstX);
                        const GLfloat incomingDepth =
                            std::clamp(readScalar(pixel), 0.0f, 1.0f);
                        if (!depthPasses(incomingDepth,
                                         impl_->defaultFramebufferDepth32[offset])) {
                            continue;
                        }
                        if (impl_->state->depthState().writeMask != GL_FALSE) {
                            impl_->defaultFramebufferDepth32[offset] = incomingDepth;
                        }
                        if (dstX < impl_->defaultFramebufferShadowWidth &&
                            dstY < impl_->defaultFramebufferShadowHeight) {
                            std::uint8_t rgba[4] = {
                                normalizedByte(impl_->immediate.currentColor[0]),
                                normalizedByte(impl_->immediate.currentColor[1]),
                                normalizedByte(impl_->immediate.currentColor[2]),
                                normalizedByte(impl_->immediate.currentColor[3]),
                            };
                            const std::size_t colorOffset =
                                (static_cast<std::size_t>(dstY) *
                                 static_cast<std::size_t>(impl_->defaultFramebufferShadowWidth) +
                                 static_cast<std::size_t>(dstX)) * 4u;
                            applyBlend(rgba, colorOffset);
                            if (blend.colorMask[0] != GL_FALSE) impl_->defaultFramebufferRGBA8[colorOffset + 0] = rgba[0];
                            if (blend.colorMask[1] != GL_FALSE) impl_->defaultFramebufferRGBA8[colorOffset + 1] = rgba[1];
                            if (blend.colorMask[2] != GL_FALSE) impl_->defaultFramebufferRGBA8[colorOffset + 2] = rgba[2];
                            if (blend.colorMask[3] != GL_FALSE) impl_->defaultFramebufferRGBA8[colorOffset + 3] = rgba[3];
                        }
                        noteTouched(dstX, dstY);
                        continue;
                    }
                    if (format == GL_STENCIL_INDEX) {
                        if (dstX >= impl_->defaultFramebufferDepthStencilShadowWidth ||
                            dstY >= impl_->defaultFramebufferDepthStencilShadowHeight) {
                            continue;
                        }
                        const std::size_t offset =
                            static_cast<std::size_t>(dstY) *
                            static_cast<std::size_t>(impl_->defaultFramebufferDepthStencilShadowWidth) +
                            static_cast<std::size_t>(dstX);
                        // Section 18.1.4: through the front stencil write mask.
                        impl_->defaultFramebufferStencil8[offset] =
                            static_cast<std::uint8_t>(
                                (impl_->defaultFramebufferStencil8[offset] &
                                 ~stencilWriteMask) |
                                (readStencilIndex(pixel) & stencilWriteMask));
                        noteTouched(dstX, dstY);
                        continue;
                    }
	                    if (dstX >= impl_->defaultFramebufferShadowWidth ||
	                        dstY >= impl_->defaultFramebufferShadowHeight) {
	                        continue;
	                    }
                    if (colorDrawPixelsNeedsDefaultDepthStencil) {
                        if (dstX >= impl_->defaultFramebufferDepthStencilShadowWidth ||
                            dstY >= impl_->defaultFramebufferDepthStencilShadowHeight) {
                            continue;
                        }
                        const std::size_t dsOffset =
                            static_cast<std::size_t>(dstY) *
                            static_cast<std::size_t>(
                                impl_->defaultFramebufferDepthStencilShadowWidth) +
                            static_cast<std::size_t>(dstX);
                        if (stencilTestEnabled &&
                            !stencilValuePasses(
                                impl_->defaultFramebufferStencil8[dsOffset])) {
                            const std::uint8_t updated = applyStencilOp(
                                impl_->defaultFramebufferStencil8[dsOffset],
                                stencilFace.fail);
                            impl_->defaultFramebufferStencil8[dsOffset] =
                                static_cast<std::uint8_t>(
                                    (impl_->defaultFramebufferStencil8[dsOffset] &
                                     ~stencilWriteMask) |
                                    (updated & stencilWriteMask));
                            noteTouched(dstX, dstY);
                            continue;
                        }
                        const GLfloat incomingDepth = rasterFragmentDepth;
                        const bool depthPassed =
                            !depthTestEnabled ||
                            depthPasses(
                                incomingDepth,
                                impl_->defaultFramebufferDepth32[dsOffset]);
                        if (stencilTestEnabled) {
                            const std::uint8_t updated = applyStencilOp(
                                impl_->defaultFramebufferStencil8[dsOffset],
                                depthPassed
                                    ? stencilFace.depthPass
                                    : stencilFace.depthFail);
                            impl_->defaultFramebufferStencil8[dsOffset] =
                                static_cast<std::uint8_t>(
                                    (impl_->defaultFramebufferStencil8[dsOffset] &
                                     ~stencilWriteMask) |
                                    (updated & stencilWriteMask));
                        }
                        if (!depthPassed) {
                            noteTouched(dstX, dstY);
                            continue;
                        }
                        if (depthTestEnabled &&
                            impl_->state->depthState().writeMask != GL_FALSE) {
                            impl_->defaultFramebufferDepth32[dsOffset] =
                                incomingDepth;
                        }
                    }
	                    std::uint8_t rgba[4];
	                    readColor(pixel, rgba);
	                    sampleCurrentTexture2D(rgba);
                    const std::size_t offset =
                        (static_cast<std::size_t>(dstY) *
                         static_cast<std::size_t>(impl_->defaultFramebufferShadowWidth) +
                         static_cast<std::size_t>(dstX)) * 4u;
                    applyBlend(rgba, offset);
                    if (blend.colorMask[0] != GL_FALSE) impl_->defaultFramebufferRGBA8[offset + 0] = rgba[0];
                    if (blend.colorMask[1] != GL_FALSE) impl_->defaultFramebufferRGBA8[offset + 1] = rgba[1];
                    if (blend.colorMask[2] != GL_FALSE) impl_->defaultFramebufferRGBA8[offset + 2] = rgba[2];
                    if (blend.colorMask[3] != GL_FALSE) impl_->defaultFramebufferRGBA8[offset + 3] = rgba[3];
                    noteTouched(dstX, dstY);
                }
            }
        }
    }
    const bool touchedPixels = touchedMinX <= touchedMaxX && touchedMinY <= touchedMaxY;
	    if (format == GL_DEPTH_STENCIL) {
	        impl_->defaultFramebufferDepthShadowValid = true;
	        impl_->defaultFramebufferStencilShadowValid = true;
	        // The box the CPU copies now hold reaches the render target as
	        // stencil (and depth) groups through the pixel route, after the
	        // queued clear: the values as written, the scissor and the front
	        // write mask having applied already (section 18.1.4), so a later
	        // draw on the GPU tests against them.
	        if (impl_->state->boundDrawFramebuffer() == 0 &&
	            impl_->frameGraph != nullptr &&
	            touchedPixels) {
	            const bool boxWithDepth = format == GL_DEPTH_STENCIL;
	            const GLsizei boxWidth =
	                static_cast<GLsizei>(touchedMaxX - touchedMinX + 1);
	            const GLsizei boxHeight =
	                static_cast<GLsizei>(touchedMaxY - touchedMinY + 1);
	            const std::size_t boxFloats = boxWithDepth ? 2u : 1u;
	            std::vector<float> boxGroups(
	                static_cast<std::size_t>(boxWidth) *
	                static_cast<std::size_t>(boxHeight) * boxFloats);
	            for (GLsizei row = 0; row < boxHeight; ++row) {
	                for (GLsizei col = 0; col < boxWidth; ++col) {
	                    const std::size_t offset =
	                        static_cast<std::size_t>(touchedMinY + row) *
	                        static_cast<std::size_t>(impl_->defaultFramebufferDepthStencilShadowWidth) +
	                        static_cast<std::size_t>(touchedMinX + col);
	                    const std::size_t dst =
	                        (static_cast<std::size_t>(row) *
	                         static_cast<std::size_t>(boxWidth) +
	                         static_cast<std::size_t>(col)) * boxFloats;
	                    if (boxWithDepth) {
	                        boxGroups[dst] = impl_->defaultFramebufferDepth32[offset];
	                        boxGroups[dst + 1] = static_cast<float>(
	                            impl_->defaultFramebufferStencil8[offset]);
	                    } else {
	                        boxGroups[dst] = static_cast<float>(
	                            impl_->defaultFramebufferStencil8[offset]);
	                    }
	                }
	            }
	            (void)drawPixelRectangleOnGpu(
	                static_cast<std::uint32_t>(boxWithDepth
	                    ? PixelRectangleDrawInfo::Kind::DepthStencil
	                    : PixelRectangleDrawInfo::Kind::Stencil),
	                boxGroups.data(), boxWidth, boxHeight,
	                static_cast<GLfloat>(touchedMinX),
	                static_cast<GLfloat>(touchedMinY), 1.0f, 1.0f);
	            // The copies hold what the render target now holds.
	            impl_->defaultFramebufferStencilShadowValid = true;
	            if (boxWithDepth) {
	                impl_->defaultFramebufferDepthShadowValid = true;
	            }
	        }
	    } else if (format == GL_DEPTH_COMPONENT) {
	        impl_->defaultFramebufferDepthShadowValid = true;
	        impl_->defaultFramebufferShadowValid = true;
	        if (impl_->state->boundDrawFramebuffer() == 0 &&
	            impl_->frameGraph != nullptr &&
                touchedPixels) {
            const GLint minX = touchedMinX;
            const GLint minY = touchedMinY;
            const GLint maxX = touchedMaxX + 1;
            const GLint maxY = touchedMaxY + 1;
            if (minX < maxX && minY < maxY) {
                const GLsizei uploadWidth = maxX - minX;
                const GLsizei uploadHeight = maxY - minY;
                std::vector<GLfloat> depthUpload(
                    static_cast<std::size_t>(uploadWidth) *
                    static_cast<std::size_t>(uploadHeight));
                for (GLsizei row = 0; row < uploadHeight; ++row) {
                    const std::size_t srcOffset =
                        static_cast<std::size_t>(minY + row) *
                        static_cast<std::size_t>(impl_->defaultFramebufferDepthStencilShadowWidth) +
                        static_cast<std::size_t>(minX);
                    const std::size_t dstOffset =
                        static_cast<std::size_t>(row) *
                        static_cast<std::size_t>(uploadWidth);
                    std::memcpy(depthUpload.data() + dstOffset,
                                impl_->defaultFramebufferDepth32.data() + srcOffset,
                                static_cast<std::size_t>(uploadWidth) * sizeof(GLfloat));
                }
                // A glClear of the default framebuffer is held until the
                // next draw encodes it (encodePendingWork); the box is
                // written after it, as the colour box below and the pixel
                // route are, or the held clear lands on top of the box and
                // the draws that follow test the cleared depth.
                impl_->ensureDefaultDrawableForViewportExtent();
                impl_->encodePendingWork();
                (void)impl_->frameGraph->writeDefaultDepthStencilRegion(
                    minX, minY, uploadWidth, uploadHeight,
                    depthUpload.data(), true, 0, false);
            }
        }
    } else if (format == GL_STENCIL_INDEX) {
        impl_->defaultFramebufferStencilShadowValid = true;
	        // The box the CPU copies now hold reaches the render target as
	        // stencil (and depth) groups through the pixel route, after the
	        // queued clear: the values as written, the scissor and the front
	        // write mask having applied already (section 18.1.4), so a later
	        // draw on the GPU tests against them.
	        if (impl_->state->boundDrawFramebuffer() == 0 &&
	            impl_->frameGraph != nullptr &&
	            touchedPixels) {
	            const bool boxWithDepth = format == GL_DEPTH_STENCIL;
	            const GLsizei boxWidth =
	                static_cast<GLsizei>(touchedMaxX - touchedMinX + 1);
	            const GLsizei boxHeight =
	                static_cast<GLsizei>(touchedMaxY - touchedMinY + 1);
	            const std::size_t boxFloats = boxWithDepth ? 2u : 1u;
	            std::vector<float> boxGroups(
	                static_cast<std::size_t>(boxWidth) *
	                static_cast<std::size_t>(boxHeight) * boxFloats);
	            for (GLsizei row = 0; row < boxHeight; ++row) {
	                for (GLsizei col = 0; col < boxWidth; ++col) {
	                    const std::size_t offset =
	                        static_cast<std::size_t>(touchedMinY + row) *
	                        static_cast<std::size_t>(impl_->defaultFramebufferDepthStencilShadowWidth) +
	                        static_cast<std::size_t>(touchedMinX + col);
	                    const std::size_t dst =
	                        (static_cast<std::size_t>(row) *
	                         static_cast<std::size_t>(boxWidth) +
	                         static_cast<std::size_t>(col)) * boxFloats;
	                    if (boxWithDepth) {
	                        boxGroups[dst] = impl_->defaultFramebufferDepth32[offset];
	                        boxGroups[dst + 1] = static_cast<float>(
	                            impl_->defaultFramebufferStencil8[offset]);
	                    } else {
	                        boxGroups[dst] = static_cast<float>(
	                            impl_->defaultFramebufferStencil8[offset]);
	                    }
	                }
	            }
	            (void)drawPixelRectangleOnGpu(
	                static_cast<std::uint32_t>(boxWithDepth
	                    ? PixelRectangleDrawInfo::Kind::DepthStencil
	                    : PixelRectangleDrawInfo::Kind::Stencil),
	                boxGroups.data(), boxWidth, boxHeight,
	                static_cast<GLfloat>(touchedMinX),
	                static_cast<GLfloat>(touchedMinY), 1.0f, 1.0f);
	            // The copies hold what the render target now holds.
	            impl_->defaultFramebufferStencilShadowValid = true;
	            if (boxWithDepth) {
	                impl_->defaultFramebufferDepthShadowValid = true;
	            }
	        }
	    } else {
	        impl_->defaultFramebufferShadowValid = true;
        if (colorDrawPixelsNeedsDefaultDepthStencil) {
            if (depthTestEnabled) {
                impl_->defaultFramebufferDepthShadowValid = true;
            }
            if (stencilTestEnabled) {
                impl_->defaultFramebufferStencilShadowValid = true;
            }
        }
        // The fragments are written to the framebuffer (GL 4.6 compatibility
        // section 18.1): the render target receives the box the CPU copy now
        // holds, after any clear recorded before it, so that a draw on the
        // GPU that follows composes with the drawn pixels. (Colour groups
        // for a multisample default framebuffer took the GPU route above.)
        if (impl_->state->boundDrawFramebuffer() == 0 &&
            impl_->frameGraph != nullptr && touchedPixels) {
            impl_->ensureDefaultDrawableForViewportExtent();
            impl_->encodePendingWork();
            const std::size_t shadowRowBytes =
                static_cast<std::size_t>(impl_->defaultFramebufferShadowWidth) * 4u;
            (void)impl_->frameGraph->writeDefaultColorRegion(
                touchedMinX,
                touchedMinY,
                static_cast<GLsizei>(touchedMaxX - touchedMinX + 1),
                static_cast<GLsizei>(touchedMaxY - touchedMinY + 1),
                impl_->defaultFramebufferRGBA8.data() +
                    static_cast<std::size_t>(touchedMinY) * shadowRowBytes +
                    static_cast<std::size_t>(touchedMinX) * 4u,
                shadowRowBytes);
        }
	    }
    return true;
}

void GLContext::pushAttribCompat(GLbitfield mask) {
    // GL 4.6 compatibility section 21.4: PushAttrib and PopAttrib are
    // placed in the display list under construction (section 21.4.1 names
    // only the client attribute stack commands among those executed at
    // once). In GL_COMPILE mode the attribute stack does not change until
    // the list is called.
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying &&
        recordDisplayListCallback([mask](GLContext& replayContext) {
            replayContext.pushAttribCompat(mask);
        })) {
        return;
    }
    // Section 21.6: a push at a depth of MAX_ATTRIB_STACK_DEPTH is
    // STACK_OVERFLOW and pushes nothing.
    GLint maxDepth = 0;
    if (impl_->capabilities == nullptr ||
        !impl_->capabilities->queryInteger(GL_MAX_ATTRIB_STACK_DEPTH, &maxDepth) ||
        maxDepth < 16) {
        maxDepth = 16;
    }
    if (impl_->compatAttribStack.size() >= static_cast<std::size_t>(maxDepth)) {
        pushError(GL_STACK_OVERFLOW, "glPushAttrib", "attribute stack is full");
        return;
    }
    Impl::CompatAttribSnapshot snapshot;
    if ((mask & GL_CURRENT_BIT) != 0) {
        snapshot.hasCurrentColor = true;
        std::memcpy(snapshot.currentColor,
                    impl_->immediate.currentColor,
                    sizeof(snapshot.currentColor));
        snapshot.hasCurrentValues = true;
        std::memcpy(snapshot.currentSecondaryColor,
                    impl_->fixedFunctionCurrentSecondaryColor,
                    sizeof(snapshot.currentSecondaryColor));
        std::memcpy(snapshot.currentNormal, impl_->lighting.currentNormal,
                    sizeof(snapshot.currentNormal));
        snapshot.currentFogCoord = impl_->fixedFunctionCurrentFogCoord;
        snapshot.currentTexcoords = impl_->fixedFunctionCurrentTexcoords;
        snapshot.currentEdgeFlag = impl_->immediate.currentEdgeFlag;
        snapshot.rasterPositionValid = impl_->fixedFunctionRasterPositionValid;
        snapshot.rasterX = impl_->fixedFunctionRasterX;
        snapshot.rasterY = impl_->fixedFunctionRasterY;
        snapshot.rasterZ = impl_->fixedFunctionRasterZ;
        std::memcpy(snapshot.rasterPosition, impl_->fixedFunctionRasterPosition,
                    sizeof(snapshot.rasterPosition));
        std::memcpy(snapshot.rasterColor, impl_->fixedFunctionRasterColor,
                    sizeof(snapshot.rasterColor));
        std::memcpy(snapshot.rasterSecondaryColor,
                    impl_->fixedFunctionRasterSecondaryColor,
                    sizeof(snapshot.rasterSecondaryColor));
        snapshot.rasterTexcoords = impl_->fixedFunctionRasterTexcoords;
    }
    if ((mask & GL_ENABLE_BIT) != 0) {
        snapshot.hasEnables = true;
        constexpr std::size_t capCount =
            sizeof(kAppGLAttribEnableCaps) / sizeof(kAppGLAttribEnableCaps[0]);
        snapshot.enables.reserve(capCount + 2u * kAppGLAttribIndexedEnableCount);
        for (GLenum cap : kAppGLAttribEnableCaps) {
            snapshot.enables.emplace_back(cap, impl_->state->isEnabled(cap));
        }
        for (GLenum i = 0; i < kAppGLAttribIndexedEnableCount; ++i) {
            snapshot.enables.emplace_back(GL_LIGHT0 + i,
                                          impl_->state->isEnabled(GL_LIGHT0 + i));
            snapshot.enables.emplace_back(GL_CLIP_DISTANCE0 + i,
                                          impl_->state->isEnabled(GL_CLIP_DISTANCE0 + i));
        }
        snapshot.unitTextureEnables.assign(kAppGLAttribTextureUnits, 0u);
        for (GLuint unit = 0; unit < kAppGLAttribTextureUnits; ++unit) {
            std::uint16_t bits = 0u;
            for (std::size_t k = 0; k < kAppGLAttribTextureEnableCapCount; ++k) {
                if (impl_->state->isTextureEnableIndexed(
                        kAppGLAttribTextureEnableCaps[k], unit)) {
                    bits = static_cast<std::uint16_t>(bits | (1u << k));
                }
            }
            snapshot.unitTextureEnables[unit] = bits;
        }
        for (GLuint i = 0; i < snapshot.scissorTests.size(); ++i) {
            snapshot.scissorTests[i] = impl_->state->isScissorTestIndexedEnabled(i);
        }
        for (GLuint i = 0; i < snapshot.blendEnables.size(); ++i) {
            snapshot.blendEnables[i] = impl_->state->isBlendEnabledi(i);
        }
    }
    // MSAA-TAIL-4: multisample enable group.
    if ((mask & (GL_MULTISAMPLE_BIT | GL_ENABLE_BIT)) != 0) {
        snapshot.hasMultisampleEnables = true;
        snapshot.multisample = impl_->state->isEnabled(GL_MULTISAMPLE);
        snapshot.sampleAlphaToCoverage =
            impl_->state->isEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE);
        snapshot.sampleAlphaToOne =
            impl_->state->isEnabled(GL_SAMPLE_ALPHA_TO_ONE);
        snapshot.sampleCoverageEnabled =
            impl_->state->isEnabled(GL_SAMPLE_COVERAGE);
    }
    if ((mask & GL_MULTISAMPLE_BIT) != 0) {
        snapshot.hasSampleCoverageValues = true;
        snapshot.sampleCoverageValue = impl_->state->sampleCoverageValue();
        snapshot.sampleCoverageInvert = impl_->state->sampleCoverageInvert();
        snapshot.alphaToCoverageDitherMode =
            impl_->state->alphaToCoverageDitherMode();
    }
    if ((mask & (GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT)) != 0) {
        snapshot.hasFramebufferSrgb = true;
        snapshot.framebufferSrgb = impl_->state->isEnabled(GL_FRAMEBUFFER_SRGB);
    }
    if ((mask & GL_POLYGON_STIPPLE_BIT) != 0) {
        snapshot.hasPolygonStipple = true;
        snapshot.polygonStipple = impl_->polygonStipple;
    }
    if ((mask & GL_SCISSOR_BIT) != 0) {
        snapshot.hasWindowRectangles = true;
        snapshot.windowRectangles = impl_->windowRectangles;
    }
    if ((mask & GL_VIEWPORT_BIT) != 0) {
        snapshot.hasViewportSwizzle = true;
        snapshot.viewportSwizzle = impl_->viewportSwizzle;
    }
    if ((mask & (GL_ENABLE_BIT | GL_DEPTH_BUFFER_BIT)) != 0) {
        snapshot.hasDepthBoundsTest = true;
        snapshot.depthBoundsTest = impl_->state->isEnabled(GL_DEPTH_BOUNDS_TEST_EXT);
    }
    if ((mask & GL_DEPTH_BUFFER_BIT) != 0) {
        snapshot.hasDepthBounds = true;
        snapshot.depthBounds = impl_->state->depthBounds();
    }
    if ((mask & GL_TRANSFORM_BIT) != 0) {
        snapshot.hasClipControl = true;
        snapshot.clipOrigin = impl_->state->clipOrigin();
        snapshot.clipDepthMode = impl_->state->clipDepthMode();
    }
    impl_->compatAttribStack.push_back(snapshot);
}

void GLContext::popAttribCompat() {
    // Placed in a display list under construction, as PushAttrib is. The
    // values it restores are written when the command executes: in
    // GL_COMPILE_AND_EXECUTE it executes now as its replay does, so the
    // commands it restores through are not placed in the list as well.
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        if (recordDisplayListCallback([](GLContext& replayContext) {
                replayContext.popAttribCompat();
            })) {
            return;
        }
        impl_->displayLists.replaying = true;
        popAttribCompat();
        impl_->displayLists.replaying = false;
        return;
    }
    if (impl_->compatAttribStack.empty()) {
        pushError(GL_STACK_UNDERFLOW, "glPopAttrib", "attribute stack is empty");
        return;
    }
    const auto snapshot = impl_->compatAttribStack.back();
    impl_->compatAttribStack.pop_back();
    if (snapshot.hasCurrentColor) {
        immediateColor(snapshot.currentColor[0],
                       snapshot.currentColor[1],
                       snapshot.currentColor[2],
                       snapshot.currentColor[3]);
    }
    // The rest of the current group, through the commands that set each
    // value (the edge flag the next vertex takes, unit 0's coordinates the
    // fixed-function vertex latches), and the current raster position.
    if (snapshot.hasCurrentValues) {
        setSecondaryColorCompat(snapshot.currentSecondaryColor[0],
                                snapshot.currentSecondaryColor[1],
                                snapshot.currentSecondaryColor[2]);
        setNormalCompat(snapshot.currentNormal[0], snapshot.currentNormal[1],
                        snapshot.currentNormal[2]);
        immediateFogCoord(snapshot.currentFogCoord);
        for (unsigned int unit = 0; unit < snapshot.currentTexcoords.size(); ++unit) {
            const auto& coords = snapshot.currentTexcoords[unit];
            immediateTexCoord(unit, coords[0], coords[1], coords[2], coords[3]);
        }
        immediateEdgeFlag(snapshot.currentEdgeFlag);
        impl_->fixedFunctionRasterPositionValid = snapshot.rasterPositionValid;
        impl_->fixedFunctionRasterX = snapshot.rasterX;
        impl_->fixedFunctionRasterY = snapshot.rasterY;
        impl_->fixedFunctionRasterZ = snapshot.rasterZ;
        std::memcpy(impl_->fixedFunctionRasterPosition, snapshot.rasterPosition,
                    sizeof(snapshot.rasterPosition));
        std::memcpy(impl_->fixedFunctionRasterColor, snapshot.rasterColor,
                    sizeof(snapshot.rasterColor));
        std::memcpy(impl_->fixedFunctionRasterSecondaryColor,
                    snapshot.rasterSecondaryColor,
                    sizeof(snapshot.rasterSecondaryColor));
        impl_->fixedFunctionRasterTexcoords = snapshot.rasterTexcoords;
    }
    // Every enable of the group, each through the command that sets it
    // (its state's dirty marks with it), and only where it differs: the
    // indexed ones last, so that an enable of every index does not stand
    // for the values of single indices.
    if (snapshot.hasEnables) {
        for (const auto& [cap, enabled] : snapshot.enables) {
            if (impl_->state->isEnabled(cap) != enabled) {
                setEnabled(cap, enabled);
            }
        }
        for (GLuint unit = 0; unit < snapshot.unitTextureEnables.size(); ++unit) {
            for (std::size_t k = 0; k < kAppGLAttribTextureEnableCapCount; ++k) {
                const GLenum cap = kAppGLAttribTextureEnableCaps[k];
                const bool enabled = ((snapshot.unitTextureEnables[unit] >> k) & 1u) != 0;
                if (impl_->state->isTextureEnableIndexed(cap, unit) != enabled) {
                    impl_->state->setTextureEnableIndexed(cap, unit, enabled);
                }
            }
        }
        for (GLuint i = 0; i < snapshot.scissorTests.size(); ++i) {
            if (impl_->state->isScissorTestIndexedEnabled(i) != snapshot.scissorTests[i]) {
                impl_->state->setScissorTestIndexed(i, snapshot.scissorTests[i]);
            }
        }
        for (GLuint i = 0; i < snapshot.blendEnables.size(); ++i) {
            if (impl_->state->isBlendEnabledi(i) != snapshot.blendEnables[i]) {
                impl_->state->setBlendEnabledi(i, snapshot.blendEnables[i]);
            }
        }
    }
    // MSAA-TAIL-4: restore the multisample enable group.
    if (snapshot.hasMultisampleEnables) {
        setEnabled(GL_MULTISAMPLE, snapshot.multisample);
        setEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE, snapshot.sampleAlphaToCoverage);
        setEnabled(GL_SAMPLE_ALPHA_TO_ONE, snapshot.sampleAlphaToOne);
        setEnabled(GL_SAMPLE_COVERAGE, snapshot.sampleCoverageEnabled);
    }
    if (snapshot.hasSampleCoverageValues) {
        impl_->state->setSampleCoverage(snapshot.sampleCoverageValue,
                                        snapshot.sampleCoverageInvert);
        impl_->state->setAlphaToCoverageDitherMode(
            snapshot.alphaToCoverageDitherMode);
    }
    if (snapshot.hasFramebufferSrgb) {
        setEnabled(GL_FRAMEBUFFER_SRGB, snapshot.framebufferSrgb);
    }
    if (snapshot.hasClipControl) {
        impl_->state->setClipOrigin(snapshot.clipOrigin);
        impl_->state->setClipDepthMode(snapshot.clipDepthMode);
    }
    if (snapshot.hasPolygonStipple) {
        impl_->polygonStipple = snapshot.polygonStipple;
    }
    if (snapshot.hasWindowRectangles) {
        impl_->windowRectangles = snapshot.windowRectangles;
    }
    if (snapshot.hasViewportSwizzle) {
        impl_->viewportSwizzle = snapshot.viewportSwizzle;
    }
    if (snapshot.hasDepthBoundsTest) {
        setEnabled(GL_DEPTH_BOUNDS_TEST_EXT, snapshot.depthBoundsTest);
    }
    if (snapshot.hasDepthBounds) {
        impl_->state->setDepthBounds(snapshot.depthBounds.zmin,
                                     snapshot.depthBounds.zmax);
    }
}

// The client attribute stack (GL 4.6 compatibility 21.6), as deep as
// MAX_CLIENT_ATTRIB_STACK_DEPTH. A push adds one entry whatever the mask
// holds (bits that name no client group are ignored). A push onto a full
// stack is STACK_OVERFLOW and a pop of an empty one STACK_UNDERFLOW, each
// with no other change. Neither command may run between glBegin and glEnd;
// neither is compiled into a display list (both execute at once).
void GLContext::pushClientAttribCompat(GLbitfield mask) {
    if (impl_->immediate.active) {
        pushError(GL_INVALID_OPERATION, "glPushClientAttrib",
                  "cannot push client state inside glBegin/glEnd");
        return;
    }
    GLint maxDepth = 0;
    if (impl_->capabilities == nullptr ||
        !impl_->capabilities->queryInteger(GL_MAX_CLIENT_ATTRIB_STACK_DEPTH, &maxDepth) ||
        maxDepth < 16) {
        maxDepth = 16;
    }
    if (impl_->compatClientAttribStack.size() >= static_cast<std::size_t>(maxDepth)) {
        pushError(GL_STACK_OVERFLOW, "glPushClientAttrib",
                  "client attribute stack is full");
        return;
    }
    Impl::CompatClientAttribSnapshot snapshot;
    if ((mask & GL_CLIENT_PIXEL_STORE_BIT) != 0) {
        snapshot.hasPixelStore = true;
        snapshot.pixelStore = impl_->state->pixelStore();
        snapshot.pixelPackBuffer = impl_->state->boundBuffer(GL_PIXEL_PACK_BUFFER);
        snapshot.pixelUnpackBuffer = impl_->state->boundBuffer(GL_PIXEL_UNPACK_BUFFER);
    }
    if ((mask & GL_CLIENT_VERTEX_ARRAY_BIT) != 0) {
        snapshot.hasVertexArray = true;
        snapshot.vertexArrayBinding = impl_->state->boundVertexArray();
        if (const GLVertexArrayObject* object =
                impl_->objects->vertexArrays().get(snapshot.vertexArrayBinding);
            object != nullptr) {
            snapshot.vertexArrayAppleSemantics = object->appleSemantics;
        }
        snapshot.arrayBuffer = impl_->state->boundBuffer(GL_ARRAY_BUFFER);
        snapshot.vertexArray = impl_->legacyVertexArray;
        snapshot.colorArray = impl_->legacyColorArray;
        snapshot.secondaryColorArray = impl_->legacySecondaryColorArray;
        snapshot.edgeFlagArray = impl_->legacyEdgeFlagArray;
        snapshot.indexArray = impl_->legacyIndexArray;
        snapshot.normalArray = impl_->legacyNormalArray;
        snapshot.fogCoordArray = impl_->legacyFogCoordArray;
        snapshot.texCoordArrays = impl_->legacyTexCoordArrays;
        // CLIENT_ACTIVE_TEXTURE is in the vertex-array attribute group
        // (GL 4.6 compatibility table 23.8).
        snapshot.clientActiveTextureUnit =
            impl_->state->clientActiveTextureUnit();
        snapshot.primitiveRestart = impl_->state->isEnabled(GL_PRIMITIVE_RESTART);
        snapshot.primitiveRestartFixedIndex =
            impl_->state->isEnabled(GL_PRIMITIVE_RESTART_FIXED_INDEX);
        snapshot.primitiveRestartIndex = impl_->state->primitiveRestartIndex();
    }
    impl_->compatClientAttribStack.push_back(snapshot);
}

void GLContext::popClientAttribCompat() {
    if (impl_->immediate.active) {
        pushError(GL_INVALID_OPERATION, "glPopClientAttrib",
                  "cannot pop client state inside glBegin/glEnd");
        return;
    }
    if (impl_->compatClientAttribStack.empty()) {
        pushError(GL_STACK_UNDERFLOW, "glPopClientAttrib",
                  "client attribute stack is empty");
        return;
    }
    const Impl::CompatClientAttribSnapshot snapshot =
        impl_->compatClientAttribStack.back();
    impl_->compatClientAttribStack.pop_back();
    // A buffer deleted while pushed leaves nothing to bind: that binding is
    // restored as zero.
    const auto liveBuffer = [this](GLuint name) -> GLuint {
        return name == 0 || impl_->objects->buffers().get(name) != nullptr
            ? name
            : 0u;
    };
    if (snapshot.hasPixelStore) {
        const GLPixelStoreState& store = snapshot.pixelStore;
        auto* st = impl_->state.get();
        st->setPixelStore(GL_UNPACK_SWAP_BYTES, store.unpackSwapBytes);
        st->setPixelStore(GL_UNPACK_LSB_FIRST, store.unpackLsbFirst);
        st->setPixelStore(GL_UNPACK_ROW_LENGTH, store.unpackRowLength);
        st->setPixelStore(GL_UNPACK_SKIP_ROWS, store.unpackSkipRows);
        st->setPixelStore(GL_UNPACK_SKIP_PIXELS, store.unpackSkipPixels);
        st->setPixelStore(GL_UNPACK_ALIGNMENT, store.unpackAlignment);
        st->setPixelStore(GL_UNPACK_IMAGE_HEIGHT, store.unpackImageHeight);
        st->setPixelStore(GL_UNPACK_SKIP_IMAGES, store.unpackSkipImages);
        st->setPixelStore(GL_PACK_SWAP_BYTES, store.packSwapBytes);
        st->setPixelStore(GL_PACK_LSB_FIRST, store.packLsbFirst);
        st->setPixelStore(GL_PACK_ROW_LENGTH, store.packRowLength);
        st->setPixelStore(GL_PACK_SKIP_ROWS, store.packSkipRows);
        st->setPixelStore(GL_PACK_SKIP_PIXELS, store.packSkipPixels);
        st->setPixelStore(GL_PACK_ALIGNMENT, store.packAlignment);
        st->setPixelStore(GL_PACK_IMAGE_HEIGHT, store.packImageHeight);
        st->setPixelStore(GL_PACK_SKIP_IMAGES, store.packSkipImages);
        st->setPixelStore(GL_PACK_INVERT_MESA, store.packInvertMesa);
        st->bindBuffer(GL_PIXEL_PACK_BUFFER, liveBuffer(snapshot.pixelPackBuffer));
        st->bindBuffer(GL_PIXEL_UNPACK_BUFFER, liveBuffer(snapshot.pixelUnpackBuffer));
    }
    if (snapshot.hasVertexArray) {
        const GLuint name = snapshot.vertexArrayBinding;
        auto& vertexArrays = impl_->objects->vertexArrays();
        bool restore = true;
        if (name != 0 && vertexArrays.get(name) == nullptr) {
            // Deleted while pushed. The object's first bind decided its
            // semantics: restoring the binding of an APPLE object re-creates
            // it (binding an unused name creates an APPLE object), while a
            // deleted ARB object stays deleted (a core bind of a deleted name
            // fails) and none of this group is restored.
            restore = false;
            if (snapshot.vertexArrayAppleSemantics) {
                if (GLVertexArrayObject* object = vertexArrays.insertAt(name);
                    object != nullptr) {
                    object->appleSemantics = true;
                    restore = true;
                }
            }
        }
        // The binding first, then the arrays of the object it selects.
        if (restore && bindVertexArray(name)) {
            impl_->legacyVertexArray = snapshot.vertexArray;
            impl_->legacyColorArray = snapshot.colorArray;
            impl_->legacySecondaryColorArray = snapshot.secondaryColorArray;
            impl_->legacyEdgeFlagArray = snapshot.edgeFlagArray;
            impl_->legacyIndexArray = snapshot.indexArray;
            impl_->legacyNormalArray = snapshot.normalArray;
            impl_->legacyFogCoordArray = snapshot.fogCoordArray;
            impl_->legacyTexCoordArrays = snapshot.texCoordArrays;
            impl_->state->setClientActiveTextureUnit(
                snapshot.clientActiveTextureUnit);
            impl_->legacyTexCoordArray = impl_->legacyTexCoordArrays[
                legacyTexCoordClientArrayUnit(snapshot.clientActiveTextureUnit)];
            impl_->syncCompatClientArraysToBoundVertexArray();
            impl_->state->bindBuffer(GL_ARRAY_BUFFER, liveBuffer(snapshot.arrayBuffer));
            if (snapshot.primitiveRestart) {
                impl_->state->enable(GL_PRIMITIVE_RESTART);
            } else {
                impl_->state->disable(GL_PRIMITIVE_RESTART);
            }
            if (snapshot.primitiveRestartFixedIndex) {
                impl_->state->enable(GL_PRIMITIVE_RESTART_FIXED_INDEX);
            } else {
                impl_->state->disable(GL_PRIMITIVE_RESTART_FIXED_INDEX);
            }
            impl_->state->setPrimitiveRestartIndex(snapshot.primitiveRestartIndex);
        }
    }
}

void GLContext::setColorMaterialCompat(GLenum face, GLenum mode) {
    switch (face) {
        case GL_FRONT:
        case GL_BACK:
        case GL_FRONT_AND_BACK:
            break;
        default:
            pushError(GL_INVALID_ENUM, "glColorMaterial", "face is invalid");
            return;
    }
    switch (mode) {
        case GL_AMBIENT:
        case GL_DIFFUSE:
        case GL_SPECULAR:
        case GL_EMISSION:
        case GL_AMBIENT_AND_DIFFUSE:
            break;
        default:
            pushError(GL_INVALID_ENUM, "glColorMaterial", "mode is invalid");
            return;
    }
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::ColorMaterial;
        command.enumValue = face;
        command.enumValue2 = mode;
        impl_->displayLists.compileCommands.push_back(command);
        if (!impl_->displayLists.compileAndExecute) {
            return;
        }
    }
    impl_->material.colorMaterialFace = face;
    impl_->material.colorMaterialMode = mode;
}

void GLContext::setMaterialFloatCompat(GLenum face, GLenum pname, const GLfloat* params) {
    if (params == nullptr) {
        return;
    }
    if (face != GL_FRONT && face != GL_BACK && face != GL_FRONT_AND_BACK) {
        pushError(GL_INVALID_ENUM, "glMaterialfv", "face is invalid");
        return;
    }
    switch (pname) {
        case GL_AMBIENT:
        case GL_DIFFUSE:
        case GL_SPECULAR:
        case GL_EMISSION:
        case GL_AMBIENT_AND_DIFFUSE:
        case GL_SHININESS:
            break;
        default:
            pushError(GL_INVALID_ENUM, "glMaterialfv", "pname is invalid");
            return;
    }
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::Material;
        command.enumValue = face;
        command.enumValue2 = pname;
        // Table 12.2: SHININESS has one value, the colours four. Only the
        // values the parameter has are read from params.
        const std::size_t count = pname == GL_SHININESS ? 1u : 4u;
        for (std::size_t k = 0; k < count; ++k) {
            command.values[k] = params[k];
        }
        impl_->displayLists.compileCommands.push_back(command);
        if (!impl_->displayLists.compileAndExecute) {
            return;
        }
    }

    if (impl_->state->isEnabled(GL_COLOR_MATERIAL)) {
        const GLenum mode = impl_->material.colorMaterialMode;
        const bool colorSlot =
            mode == pname ||
            (mode == GL_AMBIENT_AND_DIFFUSE &&
             (pname == GL_AMBIENT || pname == GL_DIFFUSE || pname == GL_AMBIENT_AND_DIFFUSE));
        if (colorSlot) {
            return;
        }
    }

    const auto writeSlot = [&](Impl::FixedFunctionMaterial& material) {
        const auto write4 = [&](float* dst) {
            dst[0] = params[0];
            dst[1] = params[1];
            dst[2] = params[2];
            dst[3] = params[3];
        };
        switch (pname) {
            case GL_AMBIENT:
                write4(material.ambient);
                break;
            case GL_DIFFUSE:
                write4(material.diffuse);
                break;
            case GL_SPECULAR:
                write4(material.specular);
                break;
            case GL_EMISSION:
                write4(material.emission);
                break;
            case GL_AMBIENT_AND_DIFFUSE:
                write4(material.ambient);
                write4(material.diffuse);
                break;
            case GL_SHININESS:
                material.shininess = params[0];
                break;
            default:
                break;
        }
    };
    if (face == GL_FRONT || face == GL_FRONT_AND_BACK) {
        writeSlot(impl_->material.front);
    }
    if (face == GL_BACK || face == GL_FRONT_AND_BACK) {
        writeSlot(impl_->material.back);
    }
}

void GLContext::getMaterialFloatCompat(GLenum face, GLenum pname, GLfloat* params) const {
    if (params == nullptr) {
        return;
    }
    if (face != GL_FRONT && face != GL_BACK) {
        const_cast<GLContext*>(this)->pushError(GL_INVALID_ENUM, "glGetMaterialfv", "face is invalid");
        return;
    }
    const auto& material = face == GL_BACK ? impl_->material.back : impl_->material.front;
    const float* src = nullptr;
    switch (pname) {
        case GL_AMBIENT:
            src = material.ambient;
            break;
        case GL_DIFFUSE:
            src = material.diffuse;
            break;
        case GL_SPECULAR:
            src = material.specular;
            break;
        case GL_EMISSION:
            src = material.emission;
            break;
        case GL_SHININESS:
            params[0] = material.shininess;
            return;
        default:
            const_cast<GLContext*>(this)->pushError(GL_INVALID_ENUM, "glGetMaterialfv", "pname is invalid");
            return;
    }
    params[0] = src[0];
    params[1] = src[1];
    params[2] = src[2];
    params[3] = src[3];
}

void GLContext::getMaterialIntegerCompat(GLenum face, GLenum pname, GLint* params) const {
    if (params == nullptr) {
        return;
    }
    GLfloat values[4] = {};
    getMaterialFloatCompat(face, pname, values);
    params[0] = static_cast<GLint>(values[0]);
    if (pname != GL_SHININESS) {
        params[1] = static_cast<GLint>(values[1]);
        params[2] = static_cast<GLint>(values[2]);
        params[3] = static_cast<GLint>(values[3]);
    }
}

void GLContext::selectBufferCompat(GLsizei size, GLuint* buffer) {
    if (size < 0) {
        pushError(GL_INVALID_VALUE, "glSelectBuffer",
                  "size must be non-negative");
        return;
    }
    if (impl_->selection.renderMode == GL_SELECT) {
        pushError(GL_INVALID_OPERATION, "glSelectBuffer",
                  "cannot change select buffer while in GL_SELECT mode");
        return;
    }
    auto& sel = impl_->selection;
    sel.buffer = buffer;
    sel.bufferSize = size;
    sel.writeOffset = 0;
    sel.hitCount = 0;
    sel.overflow = false;
    sel.pendingHit = false;
    sel.pendingNames.clear();
    sel.pendingMinZ = 0xffffffffu;
    sel.pendingMaxZ = 0u;
}

void GLContext::flushSelectHitCompat() {
    auto& sel = impl_->selection;
    if (!sel.pendingHit) {
        return;
    }
    const GLsizei nameCount =
        static_cast<GLsizei>(sel.pendingNames.size());
    const GLsizei required = 3 + nameCount;
    if (sel.buffer == nullptr ||
        sel.writeOffset < 0 ||
        required < 0 ||
        sel.writeOffset > sel.bufferSize ||
        required > sel.bufferSize - sel.writeOffset) {
        sel.overflow = true;
    } else {
        GLuint* out = sel.buffer + sel.writeOffset;
        out[0] = static_cast<GLuint>(nameCount);
        out[1] = sel.pendingMinZ;
        out[2] = sel.pendingMaxZ;
        for (GLsizei i = 0; i < nameCount; ++i) {
            out[3 + i] = sel.pendingNames[static_cast<std::size_t>(i)];
        }
        sel.writeOffset += required;
    }
    ++sel.hitCount;
    sel.pendingHit = false;
    sel.pendingNames.clear();
    sel.pendingMinZ = 0xffffffffu;
    sel.pendingMaxZ = 0u;
}

void GLContext::recordSelectHitCompat(GLuint minDepth, GLuint maxDepth) {
    auto& sel = impl_->selection;
    if (sel.renderMode != GL_SELECT) {
        return;
    }
    if (minDepth > maxDepth) {
        std::swap(minDepth, maxDepth);
    }
    if (sel.pendingHit && sel.pendingNames == sel.nameStack) {
        sel.pendingMinZ = std::min(sel.pendingMinZ, minDepth);
        sel.pendingMaxZ = std::max(sel.pendingMaxZ, maxDepth);
        return;
    }
    flushSelectHitCompat();
    sel.pendingHit = true;
    sel.pendingNames = sel.nameStack;
    sel.pendingMinZ = minDepth;
    sel.pendingMaxZ = maxDepth;
}

GLint GLContext::renderModeCompat(GLenum mode) {
    if (mode != GL_RENDER && mode != GL_SELECT && mode != GL_FEEDBACK) {
        pushError(GL_INVALID_ENUM, "glRenderMode",
                  "mode is not GL_RENDER, GL_SELECT, or GL_FEEDBACK");
        return 0;
    }
    // GL 4.6 compatibility section 21.2: RenderMode(FEEDBACK) before any
    // FeedbackBuffer is INVALID_OPERATION.
    if (mode == GL_FEEDBACK && !impl_->feedback.bufferSpecified) {
        pushError(GL_INVALID_OPERATION, "glRenderMode",
                  "GL_FEEDBACK before glFeedbackBuffer");
        return 0;
    }
    auto& sel = impl_->selection;
    const GLenum previous = sel.renderMode;
    GLint result = 0;
    if (previous == GL_SELECT) {
        flushSelectHitCompat();
        result = sel.overflow ? -sel.hitCount : sel.hitCount;
    }
    // Section 21.3: called in feedback mode, RenderMode returns the number
    // of values placed in the feedback array, or -1 when a value did not fit
    // (the overflow flag is then reset), and the next feedback mode writes
    // from the beginning of the array again.
    if (previous == GL_FEEDBACK) {
        auto& feedback = impl_->feedback;
        result = feedback.overflow ? -1 : feedback.writeOffset;
        feedback.writeOffset = 0;
        feedback.overflow = false;
    }
    if (mode == GL_FEEDBACK) {
        impl_->feedback.writeOffset = 0;
        impl_->feedback.overflow = false;
    }
    sel.renderMode = mode;
    if (mode == GL_SELECT) {
        sel.writeOffset = 0;
        sel.hitCount = 0;
        sel.overflow = false;
        sel.pendingHit = false;
        sel.pendingNames.clear();
        sel.pendingMinZ = 0xffffffffu;
        sel.pendingMaxZ = 0u;
    }
    return result;
}

void GLContext::initNamesCompat() {
    if (impl_->selection.renderMode == GL_SELECT) {
        flushSelectHitCompat();
    }
    impl_->selection.nameStack.clear();
}

void GLContext::pushNameCompat(GLuint name) {
    auto& sel = impl_->selection;
    if (sel.renderMode == GL_SELECT) {
        flushSelectHitCompat();
    }
    if (sel.nameStack.size() >=
        static_cast<std::size_t>(Impl::kMaxSelectNameStackDepth)) {
        pushError(GL_STACK_OVERFLOW, "glPushName",
                  "select name stack is full");
        return;
    }
    sel.nameStack.push_back(name);
}

void GLContext::popNameCompat() {
    auto& sel = impl_->selection;
    if (sel.renderMode == GL_SELECT) {
        flushSelectHitCompat();
    }
    if (sel.nameStack.empty()) {
        pushError(GL_STACK_UNDERFLOW, "glPopName",
                  "select name stack is empty");
        return;
    }
    sel.nameStack.pop_back();
}

void GLContext::loadNameCompat(GLuint name) {
    auto& sel = impl_->selection;
    if (sel.renderMode == GL_SELECT) {
        flushSelectHitCompat();
    }
    if (sel.nameStack.empty()) {
        pushError(GL_INVALID_OPERATION, "glLoadName",
                  "select name stack is empty");
        return;
    }
    sel.nameStack.back() = name;
}

// The CopyPixels types of GL_NV_copy_depth_to_color, which the generated enum
// header does not hold.
#ifndef GL_DEPTH_STENCIL_TO_RGBA_NV
#define GL_DEPTH_STENCIL_TO_RGBA_NV 0x886E
#endif
#ifndef GL_DEPTH_STENCIL_TO_BGRA_NV
#define GL_DEPTH_STENCIL_TO_BGRA_NV 0x886F
#endif

bool GLContext::copyPixelsCompat(GLint x,
                                 GLint y,
                                 GLsizei width,
                                 GLsizei height,
                                 GLenum type) {
    if (width < 0 || height < 0) {
        pushError(GL_INVALID_VALUE, "glCopyPixels",
                  "width and height must be non-negative");
        return false;
    }
    // GL_NV_copy_depth_to_color: DEPTH_STENCIL_TO_RGBA_NV and
    // DEPTH_STENCIL_TO_BGRA_NV are types of CopyPixels exactly while the
    // extension is advertised.
    const bool depthStencilToColor =
        (type == GL_DEPTH_STENCIL_TO_RGBA_NV ||
         type == GL_DEPTH_STENCIL_TO_BGRA_NV) &&
        extensions::nvCopyDepthToColorAvailable();
    if (type != GL_COLOR && type != GL_DEPTH &&
        type != GL_STENCIL && type != GL_DEPTH_STENCIL &&
        !depthStencilToColor) {
        pushError(GL_INVALID_ENUM, "glCopyPixels",
                  "type is not GL_COLOR, GL_DEPTH, GL_STENCIL, or GL_DEPTH_STENCIL");
        return false;
    }
    // GL 4.6 compatibility section 18.3.1: an incomplete read or draw
    // framebuffer is an INVALID_FRAMEBUFFER_OPERATION error (checked here for
    // the two types of GL_NV_copy_depth_to_color).
    if (depthStencilToColor) {
        auto incomplete = [&](GLuint name) -> bool {
            if (name == 0) {
                return false;
            }
            const GLFramebufferObject* framebuffer =
                impl_->objects->framebuffers().get(name);
            return framebuffer == nullptr ||
                   impl_->framebufferStatus(*framebuffer) !=
                       GL_FRAMEBUFFER_COMPLETE;
        };
        if (incomplete(impl_->state->boundReadFramebuffer()) ||
            incomplete(impl_->state->boundDrawFramebuffer())) {
            pushError(GL_INVALID_FRAMEBUFFER_OPERATION, "glCopyPixels",
                      "the read or the draw framebuffer is not complete");
            return false;
        }
    }
    // MSAA-TAIL-1: GL 4.6 §18.3 — CopyPixels generates INVALID_OPERATION
    // when the read framebuffer is multisampled.
    if (impl_->boundReadFramebufferIsMultisample()) {
        pushError(GL_INVALID_OPERATION, "glCopyPixels",
                  "read framebuffer is multisampled");
        return false;
    }
    // GL_NV_copy_depth_to_color: the read framebuffer must have both a depth
    // and a stencil buffer, as for a ReadPixels of DEPTH_STENCIL groups (the
    // same attachment test as there). The default framebuffer has both.
    if (depthStencilToColor && impl_->state->boundReadFramebuffer() != 0) {
        const GLFramebufferObject* readFb = impl_->objects->framebuffers().get(
            impl_->state->boundReadFramebuffer());
        auto attachmentLive = [&](GLenum point) -> bool {
            if (readFb == nullptr) {
                return false;
            }
            auto it = readFb->attachments.find(point);
            return it != readFb->attachments.end() &&
                   it->second.kind != GLFramebufferAttachment::Kind::None &&
                   it->second.object != 0;
        };
        const bool hasDepth = attachmentLive(GL_DEPTH_ATTACHMENT) ||
                              attachmentLive(GL_DEPTH_STENCIL_ATTACHMENT);
        const bool hasStencil = attachmentLive(GL_STENCIL_ATTACHMENT) ||
                                attachmentLive(GL_DEPTH_STENCIL_ATTACHMENT);
        if (!hasDepth || !hasStencil) {
            pushError(GL_INVALID_OPERATION, "glCopyPixels",
                      "the read framebuffer does not have both a depth and a stencil buffer");
            return false;
        }
    }
    // GL 4.6 compatibility section 21.3: in feedback mode CopyPixels updates
    // no framebuffer and returns COPY_PIXEL_TOKEN and the raster position,
    // whatever its size.
    if (impl_->selection.renderMode == GL_FEEDBACK) {
        if (impl_->fixedFunctionRasterPositionValid &&
            !impl_->state->isEnabled(GL_RASTERIZER_DISCARD) &&
            !impl_->shouldSkipDrawForConditionalRender()) {
            feedbackRasterPositionCompat(GL_COPY_PIXEL_TOKEN);
        }
        return true;
    }
    if (width == 0 || height == 0 ||
        !impl_->fixedFunctionRasterPositionValid ||
        impl_->state->isEnabled(GL_RASTERIZER_DISCARD)) {
        return true;
    }
    // NV_conditional_render: a false condition discards this operation.
    if (impl_->shouldSkipDrawForConditionalRender()) {
        return true;
    }
    if (classicDrawRefusedForMeshPipeline("glCopyPixels")) {
        return true;
    }
    // GL_EXT_depth_bounds_test: as for DrawPixels, CopyPixels under the test
    // is refused by name and copies nothing.
    if (impl_->depthBoundsTestApplies()) {
        appglReportDepthBoundsRefusal("pixel-rectangle", "copy-pixels");
        return true;
    }
    // A colour copy within the default framebuffer is drawn on the GPU below
    // when its CPU colour copy no longer holds the framebuffer, while a
    // samples query counts the fragments that pass (section 17.3.5), and
    // under blending or the depth or stencil test, which the CPU route does
    // not apply; a logic op other than COPY keeps the CPU route. An
    // occlusion query counts the GPU route's samples; the other routes
    // count one.
    const bool copyColorOnGpu =
        type == GL_COLOR &&
        impl_->state->boundReadFramebuffer() == 0 &&
        impl_->state->boundDrawFramebuffer() == 0 &&
        (!impl_->state->isEnabled(GL_COLOR_LOGIC_OP) ||
         impl_->fixedFunctionLogicOp == GL_COPY) &&
        (!impl_->defaultFramebufferShadowValid ||
         (impl_->activeQueryTargetMask & kNonGsSampleQueryMask) != 0 ||
         impl_->state->isEnabled(GL_BLEND) ||
         impl_->state->isEnabled(GL_DEPTH_TEST) ||
         impl_->state->isEnabled(GL_STENCIL_TEST));
    if (!copyColorOnGpu && !depthStencilToColor) {
        impl_->noteDrawInQueryScope();
    }
    const GLfloat zoomX = impl_->fixedFunctionPixelZoomX;
    const GLfloat zoomY = impl_->fixedFunctionPixelZoomY;
    if (zoomX == 0.0f || zoomY == 0.0f) {
        return true;
    }

    // GL_NV_copy_depth_to_color (its change to section 4.3.3 of OpenGL 1.2.1,
    // over GL 4.6 compatibility section 18.3.1): the values are taken as a
    // ReadPixels of DEPTH_STENCIL groups takes them from the read framebuffer,
    // each depth through the depth scale and bias and clamped to [0, 1], each
    // index through the stencil index lookup. Each pair is packed as
    // UNSIGNED_INT_24_8, the depth converted to 24 bits as ReadPixels converts
    // it (the integer nearest (2^24 - 1) d, exact in double precision for
    // every float in [0, 1]) and the index masked to 8 bits, then unpacked as
    // UNSIGNED_INT_8_8_8_8 of format RGBA, or BGRA for
    // DEPTH_STENCIL_TO_BGRA_NV: the depth's high byte is red (blue), its low
    // byte blue (red), the index alpha. The colours are written as a colour
    // CopyPixels writes them from final conversion on: fragments at the raster
    // position, zoomed, through the per-fragment operations, drawn on the GPU
    // after the whole rectangle has been read. The GPU pixel path has no
    // colour logical operation (section 17.3.9): while one is enabled the
    // colours are written as by COPY.
    if (depthStencilToColor) {
        // Rasterization into a selected draw buffer of an integer format is
        // undefined without a fragment shader (section 18.1): such a
        // framebuffer takes no colour from this copy.
        if (impl_->state->boundDrawFramebuffer() != 0) {
            if (const GLFramebufferObject* drawFb =
                    impl_->objects->framebuffers().get(
                        impl_->state->boundDrawFramebuffer())) {
                for (GLenum drawBuffer : drawFb->drawBuffers) {
                    if (drawBuffer == GL_NONE) {
                        continue;
                    }
                    const GLFramebufferAttachment* attachment =
                        impl_->framebufferAttachment(*drawFb, drawBuffer);
                    if (attachment != nullptr &&
                        Impl::isIntegerInternalFormat(
                            impl_->framebufferAttachmentInfo(*attachment)
                                .internalFormat)) {
                        return true;
                    }
                }
            }
        }
        const std::size_t pixelCount =
            static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
        std::vector<GLfloat> sourceDepth(pixelCount, 0.0f);
        std::vector<std::uint8_t> sourceStencil(pixelCount, 0);
        const bool sourceRead = impl_->state->boundReadFramebuffer() == 0
            ? (impl_->readDefaultFramebufferDepthPixels(
                   x, y, width, height, sourceDepth.data()) &&
               impl_->readDefaultFramebufferStencilPixels(
                   x, y, width, height, sourceStencil.data()))
            : (impl_->readFramebufferPixels(GL_DEPTH_COMPONENT, x, y, width,
                                            height, sourceDepth.data()) &&
               impl_->readFramebufferPixels(GL_STENCIL_INDEX, x, y, width,
                                            height, sourceStencil.data()));
        if (!sourceRead) {
            return true;
        }
        const bool bgra = type == GL_DEPTH_STENCIL_TO_BGRA_NV;
        std::vector<float> groups(pixelCount * 4u);
        for (std::size_t i = 0; i < pixelCount; ++i) {
            GLfloat depth = sourceDepth[i] * impl_->pixelTransferDepthScale +
                            impl_->pixelTransferDepthBias;
            depth = depth < 0.0f ? 0.0f : (depth > 1.0f ? 1.0f : depth);
            std::uint32_t index = sourceStencil[i];
            if (impl_->pixelTransferMapStencil) {
                const GLfloat mapped = impl_->compatStencilMapValue(
                    static_cast<std::size_t>(index));
                index = (!std::isfinite(mapped) || mapped <= 0.0f)
                    ? 0u
                    : (mapped >= 255.0f
                           ? 255u
                           : static_cast<std::uint32_t>(
                                 static_cast<std::uint8_t>(mapped + 0.5f)));
            }
            const std::uint32_t packed =
                (Impl::packReadbackBits(static_cast<double>(depth),
                                        0x00ffffffu, false) << 8) |
                (index & 0xffu);
            // UNSIGNED_INT_8_8_8_8 holds the first component in bits 31..24.
            const float first =
                static_cast<float>((packed >> 24) & 0xffu) / 255.0f;
            const float second =
                static_cast<float>((packed >> 16) & 0xffu) / 255.0f;
            const float third =
                static_cast<float>((packed >> 8) & 0xffu) / 255.0f;
            const float fourth = static_cast<float>(packed & 0xffu) / 255.0f;
            float* rgba = groups.data() + i * 4u;
            rgba[0] = bgra ? third : first;
            rgba[1] = second;
            rgba[2] = bgra ? first : third;
            rgba[3] = fourth;
        }
        return drawPixelRectangleOnGpu(
            static_cast<std::uint32_t>(PixelRectangleDrawInfo::Kind::Color),
            groups.data(), width, height,
            impl_->fixedFunctionRasterPosition[0],
            impl_->fixedFunctionRasterPosition[1],
            zoomX, zoomY);
    }

    if (type != GL_COLOR && impl_->state->boundReadFramebuffer() == 0 &&
        impl_->state->boundDrawFramebuffer() == 0) {
        const bool copyDepth =
            type == GL_DEPTH || type == GL_DEPTH_STENCIL;
        const bool copyStencil =
            type == GL_STENCIL || type == GL_DEPTH_STENCIL;
        // The copy writes a box of the depth and stencil render target and
        // keeps the rest: the drawable keeps its size until it returns.
        const GLContext::Impl::KeepDefaultDrawableForPixelBox keepDrawable(
            *impl_, true);
        impl_->ensureDefaultFramebufferDepthStencilShadow();
        // The copy reads the CPU copies and writes part of them: bring
        // stale copies up to date from the render target first.
        impl_->syncDefaultFramebufferDepthStencilCopies(copyDepth,
                                                        copyStencil);
        if ((copyDepth && !impl_->defaultFramebufferDepthShadowValid) ||
            (copyStencil && !impl_->defaultFramebufferStencilShadowValid)) {
            return true;
        }

        const std::size_t pixelCount =
            static_cast<std::size_t>(width) *
            static_cast<std::size_t>(height);
        std::vector<GLfloat> sourceDepth;
        std::vector<std::uint8_t> sourceStencil;
        if (copyDepth) {
            sourceDepth.resize(pixelCount);
            if (!impl_->copyDefaultFramebufferDepthPixels(
                    x, y, width, height, sourceDepth.data())) {
                return true;
            }
        }
        if (copyStencil) {
            sourceStencil.resize(pixelCount);
            if (!impl_->copyDefaultFramebufferStencilPixels(
                    x, y, width, height, sourceStencil.data())) {
                return true;
            }
        }

        auto insideScissor = [&](GLint dstX, GLint dstY) -> bool {
            if (!impl_->state->isEnabled(GL_SCISSOR_TEST)) {
                return true;
            }
            const auto& sc = impl_->state->scissor();
            return dstX >= sc.x && dstY >= sc.y &&
                   dstX < sc.x + sc.width &&
                   dstY < sc.y + sc.height;
        };

        auto depthPasses = [&](GLfloat incoming, GLfloat current) {
            if (!impl_->state->isEnabled(GL_DEPTH_TEST)) {
                return true;
            }
            switch (impl_->state->depthState().func) {
                case GL_NEVER:    return false;
                case GL_LESS:     return incoming < current;
                case GL_LEQUAL:   return incoming <= current;
                case GL_GREATER:  return incoming > current;
                case GL_GEQUAL:   return incoming >= current;
                case GL_EQUAL:    return incoming == current;
                case GL_NOTEQUAL: return incoming != current;
                case GL_ALWAYS:
                default:          return true;
            }
        };

        const auto& stencilFace = impl_->state->stencilState().front;
        const std::uint8_t stencilWriteMask =
            static_cast<std::uint8_t>(stencilFace.writeMask & 0xffu);
        const bool depthWrite =
            copyDepth && impl_->state->depthState().writeMask != GL_FALSE;
        GLint touchedMinX = std::numeric_limits<GLint>::max();
        GLint touchedMinY = std::numeric_limits<GLint>::max();
        GLint touchedMaxX = std::numeric_limits<GLint>::min();
        GLint touchedMaxY = std::numeric_limits<GLint>::min();
        auto noteTouched = [&](GLint dstX, GLint dstY) {
            touchedMinX = std::min(touchedMinX, dstX);
            touchedMinY = std::min(touchedMinY, dstY);
            touchedMaxX = std::max(touchedMaxX, dstX);
            touchedMaxY = std::max(touchedMaxY, dstY);
        };
        const GLfloat baseX = impl_->fixedFunctionRasterPosition[0];
        const GLfloat baseY = impl_->fixedFunctionRasterPosition[1];
        for (GLsizei srcY = 0; srcY < height; ++srcY) {
            GLint y0 = 0;
            GLint y1 = 0;
            appglPixelZoomSpan(baseY + static_cast<GLfloat>(srcY) * zoomY,
                               baseY + static_cast<GLfloat>(srcY + 1) * zoomY,
                               y0,
                               y1);
            y0 = std::max<GLint>(y0, 0);
            y1 = std::min<GLint>(
                y1,
                impl_->defaultFramebufferDepthStencilShadowHeight);
            if (y0 >= y1) {
                continue;
            }
            for (GLsizei srcX = 0; srcX < width; ++srcX) {
                GLint x0 = 0;
                GLint x1 = 0;
                appglPixelZoomSpan(baseX + static_cast<GLfloat>(srcX) * zoomX,
                                   baseX + static_cast<GLfloat>(srcX + 1) * zoomX,
                                   x0,
                                   x1);
                x0 = std::max<GLint>(x0, 0);
                x1 = std::min<GLint>(
                    x1,
                    impl_->defaultFramebufferDepthStencilShadowWidth);
                if (x0 >= x1) {
                    continue;
                }
                const std::size_t srcOffset =
                    static_cast<std::size_t>(srcY) *
                    static_cast<std::size_t>(width) +
                    static_cast<std::size_t>(srcX);
                for (GLint dstY = y0; dstY < y1; ++dstY) {
                    for (GLint dstX = x0; dstX < x1; ++dstX) {
                        if (!insideScissor(dstX, dstY)) {
                            continue;
                        }
                        const std::size_t dstOffset =
                            static_cast<std::size_t>(dstY) *
                            static_cast<std::size_t>(
                                impl_->defaultFramebufferDepthStencilShadowWidth) +
                            static_cast<std::size_t>(dstX);

                        bool depthPassed = true;
                        if (copyDepth) {
                            depthPassed = depthPasses(
                                sourceDepth[srcOffset],
                                impl_->defaultFramebufferDepth32[dstOffset]);
                            if (depthPassed && depthWrite) {
                                impl_->defaultFramebufferDepth32[dstOffset] =
                                    sourceDepth[srcOffset];
                            }
                        }
                        if (copyStencil && depthPassed) {
                            impl_->defaultFramebufferStencil8[dstOffset] =
                                static_cast<std::uint8_t>(
                                    (impl_->defaultFramebufferStencil8[dstOffset] &
                                     ~stencilWriteMask) |
                                    (sourceStencil[srcOffset] & stencilWriteMask));
                        }
                        if (depthPassed) {
                            noteTouched(dstX, dstY);
                        }
                    }
                }
            }
        }

        if (copyDepth) {
            impl_->defaultFramebufferDepthShadowValid = true;
        }
        if (copyStencil) {
            impl_->defaultFramebufferStencilShadowValid = true;
        }
        const bool touchedPixels = touchedMinX <= touchedMaxX &&
                                  touchedMinY <= touchedMaxY;
        if (impl_->frameGraph != nullptr && touchedPixels) {
            const GLint minX = touchedMinX;
            const GLint minY = touchedMinY;
            const GLint maxX = touchedMaxX + 1;
            const GLint maxY = touchedMaxY + 1;
            const GLsizei uploadWidth = maxX - minX;
            const GLsizei uploadHeight = maxY - minY;
            std::vector<GLfloat> depthUpload;
            if (copyDepth) {
                depthUpload.resize(
                    static_cast<std::size_t>(uploadWidth) *
                    static_cast<std::size_t>(uploadHeight));
                for (GLsizei row = 0; row < uploadHeight; ++row) {
                    const std::size_t srcOffset =
                        static_cast<std::size_t>(minY + row) *
                        static_cast<std::size_t>(
                            impl_->defaultFramebufferDepthStencilShadowWidth) +
                        static_cast<std::size_t>(minX);
                    const std::size_t dstOffset =
                        static_cast<std::size_t>(row) *
                        static_cast<std::size_t>(uploadWidth);
                    std::memcpy(depthUpload.data() + dstOffset,
                                impl_->defaultFramebufferDepth32.data() +
                                    srcOffset,
                                static_cast<std::size_t>(uploadWidth) *
                                    sizeof(GLfloat));
                }
            }
            bool uniformStencil = copyStencil;
            std::uint8_t stencilValue = 0;
            if (copyStencil) {
                const std::size_t firstOffset =
                    static_cast<std::size_t>(minY) *
                    static_cast<std::size_t>(
                        impl_->defaultFramebufferDepthStencilShadowWidth) +
                    static_cast<std::size_t>(minX);
                stencilValue = impl_->defaultFramebufferStencil8[firstOffset];
                for (GLsizei row = 0; row < uploadHeight && uniformStencil; ++row) {
                    for (GLsizei col = 0; col < uploadWidth; ++col) {
                        const std::size_t offset =
                            static_cast<std::size_t>(minY + row) *
                            static_cast<std::size_t>(
                                impl_->defaultFramebufferDepthStencilShadowWidth) +
                            static_cast<std::size_t>(minX + col);
                        if (impl_->defaultFramebufferStencil8[offset] !=
                            stencilValue) {
                            uniformStencil = false;
                            break;
                        }
                    }
                }
            }
            if (!copyStencil || uniformStencil) {
                // After the held clear (encodePendingWork), as DrawPixels'
                // box is written.
                impl_->ensureDefaultDrawableForViewportExtent();
                impl_->encodePendingWork();
                (void)impl_->frameGraph->writeDefaultDepthStencilRegion(
                    minX, minY, uploadWidth, uploadHeight,
                    copyDepth ? depthUpload.data() : nullptr,
                    copyDepth, stencilValue, copyStencil);
            }
        }
        return true;
    }

    if (type == GL_STENCIL &&
        impl_->state->boundReadFramebuffer() != 0 &&
        impl_->state->boundDrawFramebuffer() == 0) {
        GLFramebufferObject* readFbo =
            impl_->objects->framebuffers().get(
                impl_->state->boundReadFramebuffer());
        if (readFbo == nullptr) {
            return false;
        }
        GLFramebufferAttachment* srcStencilAttachment =
            impl_->framebufferAttachment(*readFbo, GL_STENCIL_ATTACHMENT);
        if (srcStencilAttachment == nullptr) {
            return true;
        }
        const auto srcStencilInfo =
            impl_->framebufferAttachmentInfo(*srcStencilAttachment);
        if (!srcStencilInfo.complete ||
            !isStencilFormat(srcStencilInfo.internalFormat)) {
            return true;
        }

        const std::size_t pixelCount =
            static_cast<std::size_t>(width) *
            static_cast<std::size_t>(height);
        std::vector<std::uint8_t> sourceStencil(pixelCount, 0);
        if (!impl_->readStencilAttachmentPixels(
                *srcStencilAttachment, x, y, width, height,
                sourceStencil.data())) {
            return true;
        }

        // The copy writes a box of the stencil render target and keeps the
        // rest: the drawable keeps its size until it returns.
        const GLContext::Impl::KeepDefaultDrawableForPixelBox keepDrawable(
            *impl_, true);
        impl_->ensureDefaultFramebufferDepthStencilShadow();
        // The copy writes part of the CPU stencil copy and keeps it
        // valid: bring a stale copy up to date first.
        impl_->syncDefaultFramebufferDepthStencilCopies(false, true);
        auto insideScissor = [&](GLint dstX, GLint dstY) -> bool {
            if (!impl_->state->isEnabled(GL_SCISSOR_TEST)) {
                return true;
            }
            const auto& sc = impl_->state->scissor();
            return dstX >= sc.x && dstY >= sc.y &&
                   dstX < sc.x + sc.width &&
                   dstY < sc.y + sc.height;
        };

        const auto& stencilFace = impl_->state->stencilState().front;
        const std::uint8_t stencilWriteMask =
            static_cast<std::uint8_t>(stencilFace.writeMask & 0xffu);
        GLint touchedMinX = std::numeric_limits<GLint>::max();
        GLint touchedMinY = std::numeric_limits<GLint>::max();
        GLint touchedMaxX = std::numeric_limits<GLint>::min();
        GLint touchedMaxY = std::numeric_limits<GLint>::min();
        auto noteTouched = [&](GLint dstX, GLint dstY) {
            touchedMinX = std::min(touchedMinX, dstX);
            touchedMinY = std::min(touchedMinY, dstY);
            touchedMaxX = std::max(touchedMaxX, dstX);
            touchedMaxY = std::max(touchedMaxY, dstY);
        };

        const GLfloat baseX = impl_->fixedFunctionRasterPosition[0];
        const GLfloat baseY = impl_->fixedFunctionRasterPosition[1];
        for (GLsizei srcY = 0; srcY < height; ++srcY) {
            GLint y0 = 0;
            GLint y1 = 0;
            appglPixelZoomSpan(baseY + static_cast<GLfloat>(srcY) * zoomY,
                               baseY + static_cast<GLfloat>(srcY + 1) * zoomY,
                               y0,
                               y1);
            y0 = std::max<GLint>(y0, 0);
            y1 = std::min<GLint>(
                y1,
                impl_->defaultFramebufferDepthStencilShadowHeight);
            if (y0 >= y1) {
                continue;
            }
            for (GLsizei srcX = 0; srcX < width; ++srcX) {
                GLint x0 = 0;
                GLint x1 = 0;
                appglPixelZoomSpan(baseX + static_cast<GLfloat>(srcX) * zoomX,
                                   baseX + static_cast<GLfloat>(srcX + 1) * zoomX,
                                   x0,
                                   x1);
                x0 = std::max<GLint>(x0, 0);
                x1 = std::min<GLint>(
                    x1,
                    impl_->defaultFramebufferDepthStencilShadowWidth);
                if (x0 >= x1) {
                    continue;
                }
                const std::size_t srcOffset =
                    static_cast<std::size_t>(srcY) *
                    static_cast<std::size_t>(width) +
                    static_cast<std::size_t>(srcX);
                for (GLint dstY = y0; dstY < y1; ++dstY) {
                    for (GLint dstX = x0; dstX < x1; ++dstX) {
                        if (!insideScissor(dstX, dstY)) {
                            continue;
                        }
                        const std::size_t dstOffset =
                            static_cast<std::size_t>(dstY) *
                            static_cast<std::size_t>(
                                impl_->defaultFramebufferDepthStencilShadowWidth) +
                            static_cast<std::size_t>(dstX);
                        impl_->defaultFramebufferStencil8[dstOffset] =
                            static_cast<std::uint8_t>(
                                (impl_->defaultFramebufferStencil8[dstOffset] &
                                 ~stencilWriteMask) |
                                (sourceStencil[srcOffset] & stencilWriteMask));
                        noteTouched(dstX, dstY);
                    }
                }
            }
        }

        const bool touchedPixels = touchedMinX <= touchedMaxX &&
                                  touchedMinY <= touchedMaxY;
        if (!touchedPixels) {
            return true;
        }
        impl_->defaultFramebufferStencilShadowValid = true;
        if (impl_->frameGraph != nullptr) {
            const GLint minX = touchedMinX;
            const GLint minY = touchedMinY;
            const GLsizei uploadWidth = touchedMaxX - touchedMinX + 1;
            const GLsizei uploadHeight = touchedMaxY - touchedMinY + 1;
            const std::size_t firstOffset =
                static_cast<std::size_t>(minY) *
                static_cast<std::size_t>(
                    impl_->defaultFramebufferDepthStencilShadowWidth) +
                static_cast<std::size_t>(minX);
            std::uint8_t stencilValue =
                impl_->defaultFramebufferStencil8[firstOffset];
            bool uniformStencil = true;
            for (GLsizei row = 0; row < uploadHeight && uniformStencil; ++row) {
                for (GLsizei col = 0; col < uploadWidth; ++col) {
                    const std::size_t offset =
                        static_cast<std::size_t>(minY + row) *
                        static_cast<std::size_t>(
                            impl_->defaultFramebufferDepthStencilShadowWidth) +
                        static_cast<std::size_t>(minX + col);
                    if (impl_->defaultFramebufferStencil8[offset] !=
                        stencilValue) {
                        uniformStencil = false;
                        break;
                    }
                }
            }
            if (uniformStencil) {
                // After the held clear (encodePendingWork), as DrawPixels'
                // box is written.
                impl_->ensureDefaultDrawableForViewportExtent();
                impl_->encodePendingWork();
                (void)impl_->frameGraph->writeDefaultDepthStencilRegion(
                    minX, minY, uploadWidth, uploadHeight,
                    nullptr, false, stencilValue, true);
            }
        }
        return true;
    }

    // R1.0-c item #6: glCopyPixels(GL_DEPTH / GL_DEPTH_STENCIL) with an FBO
    // bound fell through every branch below to the bare `type != GL_COLOR`
    // early-out and became a silent no-op. Only GL_STENCIL had an FBO route
    // (the glBlitFramebuffer hand-off below), which is why
    // `fbo-stencil …-copypixels` passed while every `fbo-depth …-copypixels`
    // and `fbo-depthstencil …-copypixels` row failed with the destination
    // still holding its cleared value.
    if ((type == GL_DEPTH || type == GL_DEPTH_STENCIL) &&
        impl_->state->boundDrawFramebuffer() != 0) {
        GLFramebufferObject* drawFbo =
            impl_->objects->framebuffers().get(
                impl_->state->boundDrawFramebuffer());
        if (drawFbo == nullptr) {
            return false;
        }
        GLFramebufferAttachment* dstDepth =
            impl_->framebufferAttachment(*drawFbo, GL_DEPTH_ATTACHMENT);
        if (dstDepth == nullptr) {
            return true;
        }
        const auto dstDepthInfo = impl_->framebufferAttachmentInfo(*dstDepth);
        if (!dstDepthInfo.complete ||
            !isDepthFormat(dstDepthInfo.internalFormat)) {
            return true;
        }
        const GLsizei dstWidth = std::max<GLsizei>(dstDepthInfo.width, 1);
        const GLsizei dstHeight = std::max<GLsizei>(dstDepthInfo.height, 1);
        const std::size_t dstPixels =
            static_cast<std::size_t>(dstWidth) *
            static_cast<std::size_t>(dstHeight);
        const std::size_t srcPixels =
            static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
        const bool copyStencilToo = (type == GL_DEPTH_STENCIL);

        // Snapshot the source region before touching the destination — source
        // and destination are routinely the same attachment here.
        std::vector<GLfloat> srcDepth(srcPixels, 0.0f);
        std::vector<std::uint8_t> srcStencil;
        bool haveSrcStencil = false;
        if (impl_->state->boundReadFramebuffer() != 0) {
            GLFramebufferObject* readFbo =
                impl_->objects->framebuffers().get(
                    impl_->state->boundReadFramebuffer());
            if (readFbo == nullptr) {
                return false;
            }
            GLFramebufferAttachment* srcDepthAttachment =
                impl_->framebufferAttachment(*readFbo, GL_DEPTH_ATTACHMENT);
            if (srcDepthAttachment == nullptr ||
                !impl_->readDepthAttachmentPixels(*srcDepthAttachment, x, y,
                                                  width, height,
                                                  srcDepth.data())) {
                return true;
            }
            if (copyStencilToo) {
                GLFramebufferAttachment* srcStencilAttachment =
                    impl_->framebufferAttachment(*readFbo,
                                                 GL_STENCIL_ATTACHMENT);
                if (srcStencilAttachment != nullptr) {
                    srcStencil.assign(srcPixels, 0);
                    haveSrcStencil = impl_->readStencilAttachmentPixels(
                        *srcStencilAttachment, x, y, width, height,
                        srcStencil.data());
                }
            }
        } else {
            impl_->ensureDefaultFramebufferDepthStencilShadow();
            // The CPU copies while they are valid, the render target
            // otherwise.
            if (!impl_->readDefaultFramebufferDepthPixels(
                    x, y, width, height, srcDepth.data())) {
                return true;
            }
            if (copyStencilToo) {
                srcStencil.assign(srcPixels, 0);
                haveSrcStencil = impl_->readDefaultFramebufferStencilPixels(
                    x, y, width, height, srcStencil.data());
            }
        }

        std::vector<GLfloat> dstDepthPixels(dstPixels, 0.0f);
        const bool copyDepthTestActive =
            impl_->state->isEnabled(GL_DEPTH_TEST) &&
            impl_->state->depthState().func != GL_ALWAYS;
        if (!impl_->readDepthAttachmentPixels(*dstDepth, 0, 0,
                                              dstWidth, dstHeight,
                                              dstDepthPixels.data())) {
            if (copyDepthTestActive) {
                return true;
            }
            std::fill(dstDepthPixels.begin(), dstDepthPixels.end(), 0.0f);
        }
        GLFramebufferAttachment* dstStencil =
            copyStencilToo
                ? impl_->framebufferAttachment(*drawFbo, GL_STENCIL_ATTACHMENT)
                : nullptr;
        std::vector<std::uint8_t> dstStencilPixels;
        bool dstStencilUsable = false;
        if (dstStencil != nullptr && haveSrcStencil) {
            const auto dstStencilInfo =
                impl_->framebufferAttachmentInfo(*dstStencil);
            if (dstStencilInfo.complete &&
                isStencilFormat(dstStencilInfo.internalFormat) &&
                std::max<GLsizei>(dstStencilInfo.width, 1) == dstWidth &&
                std::max<GLsizei>(dstStencilInfo.height, 1) == dstHeight) {
                dstStencilPixels.assign(dstPixels, 0);
                dstStencilUsable = impl_->readStencilAttachmentPixels(
                    *dstStencil, 0, 0, dstWidth, dstHeight,
                    dstStencilPixels.data());
            }
        }

        const bool copyDepthWrite =
            impl_->state->depthState().writeMask != GL_FALSE;
        const std::uint8_t copyStencilWriteMask = static_cast<std::uint8_t>(
            impl_->state->stencilState().front.writeMask & 0xffu);
        auto copyDepthPasses = [&](GLfloat incoming, GLfloat current) -> bool {
            if (!impl_->state->isEnabled(GL_DEPTH_TEST)) {
                return true;
            }
            switch (impl_->state->depthState().func) {
                case GL_NEVER:    return false;
                case GL_LESS:     return incoming < current;
                case GL_LEQUAL:   return incoming <= current;
                case GL_GREATER:  return incoming > current;
                case GL_GEQUAL:   return incoming >= current;
                case GL_EQUAL:    return incoming == current;
                case GL_NOTEQUAL: return incoming != current;
                case GL_ALWAYS:
                default:          return true;
            }
        };
        auto copyInsideScissor = [&](GLint dstX, GLint dstY) -> bool {
            // A framebuffer object's pixel is tested against the window
            // rectangles too (GL_EXT_window_rectangles issue 26).
            if (!impl_->windowRectangles.passes(dstX, dstY)) {
                return false;
            }
            if (!impl_->state->isEnabled(GL_SCISSOR_TEST)) {
                return true;
            }
            const auto& sc = impl_->state->scissor();
            return dstX >= sc.x && dstY >= sc.y &&
                   dstX < sc.x + sc.width &&
                   dstY < sc.y + sc.height;
        };
        GLint hitMinX = std::numeric_limits<GLint>::max();
        GLint hitMinY = std::numeric_limits<GLint>::max();
        GLint hitMaxX = std::numeric_limits<GLint>::min();
        GLint hitMaxY = std::numeric_limits<GLint>::min();
        const GLfloat rasterX = impl_->fixedFunctionRasterPosition[0];
        const GLfloat rasterY = impl_->fixedFunctionRasterPosition[1];
        for (GLsizei srcRow = 0; srcRow < height; ++srcRow) {
            GLint y0 = 0;
            GLint y1 = 0;
            appglPixelZoomSpan(rasterY + static_cast<GLfloat>(srcRow) * zoomY,
                               rasterY + static_cast<GLfloat>(srcRow + 1) * zoomY,
                               y0,
                               y1);
            y0 = std::max<GLint>(y0, 0);
            y1 = std::min<GLint>(y1, dstHeight);
            if (y0 >= y1) {
                continue;
            }
            for (GLsizei srcCol = 0; srcCol < width; ++srcCol) {
                GLint x0 = 0;
                GLint x1 = 0;
                appglPixelZoomSpan(rasterX + static_cast<GLfloat>(srcCol) * zoomX,
                                   rasterX + static_cast<GLfloat>(srcCol + 1) * zoomX,
                                   x0,
                                   x1);
                x0 = std::max<GLint>(x0, 0);
                x1 = std::min<GLint>(x1, dstWidth);
                if (x0 >= x1) {
                    continue;
                }
                const std::size_t srcOffset =
                    static_cast<std::size_t>(srcRow) *
                    static_cast<std::size_t>(width) +
                    static_cast<std::size_t>(srcCol);
                const GLfloat incomingDepth =
                    std::clamp(srcDepth[srcOffset], 0.0f, 1.0f);
                for (GLint dstY = y0; dstY < y1; ++dstY) {
                    for (GLint dstX = x0; dstX < x1; ++dstX) {
                        if (!copyInsideScissor(dstX, dstY)) {
                            continue;
                        }
                        const std::size_t dstOffset =
                            static_cast<std::size_t>(dstY) *
                            static_cast<std::size_t>(dstWidth) +
                            static_cast<std::size_t>(dstX);
                        if (!copyDepthPasses(incomingDepth,
                                             dstDepthPixels[dstOffset])) {
                            continue;
                        }
                        if (copyDepthWrite) {
                            dstDepthPixels[dstOffset] = incomingDepth;
                        }
                        if (dstStencilUsable) {
                            dstStencilPixels[dstOffset] =
                                static_cast<std::uint8_t>(
                                    (dstStencilPixels[dstOffset] &
                                     ~copyStencilWriteMask) |
                                    (srcStencil[srcOffset] &
                                     copyStencilWriteMask));
                        }
                        hitMinX = std::min(hitMinX, dstX);
                        hitMinY = std::min(hitMinY, dstY);
                        hitMaxX = std::max(hitMaxX, dstX);
                        hitMaxY = std::max(hitMaxY, dstY);
                    }
                }
            }
        }
        if (hitMinX > hitMaxX || hitMinY > hitMaxY) {
            return true;
        }
        const GLsizei writeWidth = hitMaxX - hitMinX + 1;
        const GLsizei writeHeight = hitMaxY - hitMinY + 1;
        const std::size_t writePixels =
            static_cast<std::size_t>(writeWidth) *
            static_cast<std::size_t>(writeHeight);
        if (copyDepthWrite) {
            std::vector<GLfloat> depthRegion(writePixels, 0.0f);
            for (GLsizei row = 0; row < writeHeight; ++row) {
                std::memcpy(
                    depthRegion.data() +
                        static_cast<std::size_t>(row) *
                            static_cast<std::size_t>(writeWidth),
                    dstDepthPixels.data() +
                        static_cast<std::size_t>(hitMinY + row) *
                            static_cast<std::size_t>(dstWidth) +
                        static_cast<std::size_t>(hitMinX),
                    static_cast<std::size_t>(writeWidth) * sizeof(GLfloat));
            }
            if (!impl_->writeDepthAttachmentPixels(*dstDepth,
                                                   hitMinX, hitMinY,
                                                   writeWidth, writeHeight,
                                                   depthRegion.data())) {
                return false;
            }
            impl_->markFramebufferAttachmentWrite(
                *dstDepth, kProducerCopyWrite | kProducerFboDepthStencilWrite);
        }
        if (dstStencilUsable && copyStencilWriteMask != 0) {
            std::vector<std::uint8_t> stencilRegion(writePixels, 0);
            for (GLsizei row = 0; row < writeHeight; ++row) {
                std::memcpy(
                    stencilRegion.data() +
                        static_cast<std::size_t>(row) *
                            static_cast<std::size_t>(writeWidth),
                    dstStencilPixels.data() +
                        static_cast<std::size_t>(hitMinY + row) *
                            static_cast<std::size_t>(dstWidth) +
                        static_cast<std::size_t>(hitMinX),
                    static_cast<std::size_t>(writeWidth));
            }
            if (!impl_->writeStencilAttachmentPixels(*dstStencil,
                                                     hitMinX, hitMinY,
                                                     writeWidth, writeHeight,
                                                     stencilRegion.data())) {
                return false;
            }
            impl_->markFramebufferAttachmentWrite(
                *dstStencil, kProducerCopyWrite | kProducerFboDepthStencilWrite);
        }
        return true;
    }

    if (type == GL_STENCIL &&
        impl_->state->boundReadFramebuffer() != 0 &&
        impl_->state->boundDrawFramebuffer() != 0) {
        GLint dstX0 = 0;
        GLint dstX1 = 0;
        GLint dstY0 = 0;
        GLint dstY1 = 0;
        const GLfloat baseX = impl_->fixedFunctionRasterPosition[0];
        const GLfloat baseY = impl_->fixedFunctionRasterPosition[1];
        appglPixelZoomSpan(baseX,
                           baseX + static_cast<GLfloat>(width) * zoomX,
                           dstX0,
                           dstX1);
        appglPixelZoomSpan(baseY,
                           baseY + static_cast<GLfloat>(height) * zoomY,
                           dstY0,
                           dstY1);
        if (dstX0 == dstX1 || dstY0 == dstY1) {
            return true;
        }
        (void)impl_->blitFramebuffer(x, y, x + width, y + height,
                                      dstX0, dstY0, dstX1, dstY1,
                                      GL_STENCIL_BUFFER_BIT, GL_NEAREST);
        return true;
    }

    if (type != GL_COLOR) {
        return true;
    }
    // GL 4.6 compatibility section 18.3.1: the copied pixels are read from
    // the read buffer, put through the pixel transfer operations as
    // ReadPixels would (each component scaled and biased), and written as
    // DrawPixels would write them from final conversion on: as fragments at
    // the raster position, zoomed, through the per-fragment operations. The
    // whole source rectangle is read before any pixel is written: from the
    // CPU colour copy while it holds the framebuffer, else from the render
    // target.
    if (copyColorOnGpu) {
        impl_->materializeDefaultFbShadowClear();
        std::vector<std::uint8_t> copied(
            static_cast<std::size_t>(width) *
            static_cast<std::size_t>(height) * 4u);
        if (!impl_->copyDefaultFramebufferShadowPixels(
                x, y, width, height, copied.data())) {
            impl_->ensureDefaultDrawableForViewportExtent();
            impl_->encodePendingWork();
            if (impl_->frameGraph == nullptr) {
                return true;
            }
            impl_->frameGraph->flushForReadback();
            if (!impl_->frameGraph->copyRGBA8Pixels(
                    x, y, width, height, copied.data())) {
                return true;
            }
        }
        std::vector<float> groups(copied.size());
        const auto& scale = impl_->pixelTransferColorScale;
        const auto& bias = impl_->pixelTransferColorBias;
        for (std::size_t i = 0; i < copied.size(); ++i) {
            const std::size_t c = i & 3u;
            groups[i] = static_cast<float>(copied[i]) / 255.0f * scale[c] + bias[c];
        }
        return drawPixelRectangleOnGpu(
            static_cast<std::uint32_t>(PixelRectangleDrawInfo::Kind::Color),
            groups.data(), width, height,
            impl_->fixedFunctionRasterPosition[0],
            impl_->fixedFunctionRasterPosition[1],
            zoomX, zoomY);
    }
    if (impl_->state->isEnabled(GL_BLEND) ||
        impl_->state->isEnabled(GL_DEPTH_TEST) ||
        impl_->state->isEnabled(GL_STENCIL_TEST)) {
        return true;
    }
    const bool logicOpEnabled = impl_->state->isEnabled(GL_COLOR_LOGIC_OP);
    if (logicOpEnabled &&
        impl_->fixedFunctionLogicOp != GL_COPY &&
        impl_->fixedFunctionLogicOp != GL_XOR) {
        return true;
    }

    const GLBlendState& blend = impl_->state->blendState();
    if (blend.colorMask[0] == GL_FALSE &&
        blend.colorMask[1] == GL_FALSE &&
        blend.colorMask[2] == GL_FALSE &&
        blend.colorMask[3] == GL_FALSE) {
        return true;
    }

    const bool readDefaultFramebuffer =
        impl_->state->boundReadFramebuffer() == 0;
    const bool drawDefaultFramebuffer =
        impl_->state->boundDrawFramebuffer() == 0;
    if (!readDefaultFramebuffer || !drawDefaultFramebuffer) {
        const bool fullColorMask =
            blend.colorMask[0] != GL_FALSE &&
            blend.colorMask[1] != GL_FALSE &&
            blend.colorMask[2] != GL_FALSE &&
            blend.colorMask[3] != GL_FALSE;
        if (!fullColorMask ||
            (logicOpEnabled && impl_->fixedFunctionLogicOp != GL_COPY) ||
            impl_->boundReadFramebufferHasMultipleViews()) {
            return true;
        }

        GLint dstX0 = 0;
        GLint dstX1 = 0;
        GLint dstY0 = 0;
        GLint dstY1 = 0;
        const GLfloat baseX = impl_->fixedFunctionRasterPosition[0];
        const GLfloat baseY = impl_->fixedFunctionRasterPosition[1];
        appglPixelZoomSpan(baseX,
                           baseX + static_cast<GLfloat>(width) * zoomX,
                           dstX0,
                           dstX1);
        appglPixelZoomSpan(baseY,
                           baseY + static_cast<GLfloat>(height) * zoomY,
                           dstY0,
                           dstY1);
        if (dstX0 == dstX1 || dstY0 == dstY1) {
            return true;
        }
        (void)impl_->blitFramebuffer(x, y, x + width, y + height,
                                      dstX0, dstY0, dstX1, dstY1,
                                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
        return true;
    }

    // The CPU route below copies within the default framebuffer's CPU
    // colour copy; the logic op XOR is applied there to each destination
    // value (section 17.3.9). A copy left stale by GPU draws is brought up
    // to date from the render target first, so that the source and the
    // destination values are the current ones; the written box is sent back
    // to the render target below.
    if (!impl_->defaultFramebufferShadowValid && impl_->frameGraph != nullptr) {
        impl_->ensureDefaultFramebufferShadowAtLeast(0, 0);
        impl_->ensureDefaultDrawableForViewportExtent();
        impl_->encodePendingWork();
        impl_->frameGraph->flushForReadback();
        if (!impl_->defaultFramebufferRGBA8.empty()) {
            (void)impl_->frameGraph->copyRGBA8Pixels(
                0, 0,
                impl_->defaultFramebufferShadowWidth,
                impl_->defaultFramebufferShadowHeight,
                impl_->defaultFramebufferRGBA8.data());
        }
    }
    impl_->materializeDefaultFbShadowClear();
    std::vector<std::uint8_t> source(
        static_cast<std::size_t>(width) *
        static_cast<std::size_t>(height) * 4u);
    bool sourceFromShadow = impl_->copyDefaultFramebufferShadowPixels(
        x, y, width, height, source.data());
    if (!sourceFromShadow) {
        impl_->encodePendingWork();
        if (impl_->frameGraph == nullptr) {
            return true;
        }
        impl_->frameGraph->flushForReadback();
        if (!impl_->frameGraph->copyRGBA8Pixels(
                x, y, width, height, source.data())) {
            return true;
        }
    }

    impl_->ensureDefaultFramebufferShadow();
    impl_->materializeDefaultFbShadowClear();
    if (!sourceFromShadow) {
        for (GLsizei srcRow = 0; srcRow < height; ++srcRow) {
            const GLint shadowY = y + srcRow;
            if (shadowY < 0 ||
                shadowY >= impl_->defaultFramebufferShadowHeight) {
                continue;
            }
            for (GLsizei srcCol = 0; srcCol < width; ++srcCol) {
                const GLint shadowX = x + srcCol;
                if (shadowX < 0 ||
                    shadowX >= impl_->defaultFramebufferShadowWidth) {
                    continue;
                }
                const std::size_t srcOffset =
                    (static_cast<std::size_t>(srcRow) *
                     static_cast<std::size_t>(width) +
                     static_cast<std::size_t>(srcCol)) * 4u;
                const std::size_t shadowOffset =
                    (static_cast<std::size_t>(shadowY) *
                     static_cast<std::size_t>(impl_->defaultFramebufferShadowWidth) +
                     static_cast<std::size_t>(shadowX)) * 4u;
                std::memcpy(impl_->defaultFramebufferRGBA8.data() + shadowOffset,
                            source.data() + srcOffset,
                            4u);
            }
        }
    }
    auto insideScissor = [&](GLint dstX, GLint dstY) -> bool {
        if (!impl_->state->isEnabled(GL_SCISSOR_TEST)) {
            return true;
        }
        const auto& sc = impl_->state->scissor();
        return dstX >= sc.x && dstY >= sc.y &&
               dstX < sc.x + sc.width &&
               dstY < sc.y + sc.height;
    };

    const GLfloat baseX = impl_->fixedFunctionRasterPosition[0];
    const GLfloat baseY = impl_->fixedFunctionRasterPosition[1];
    bool touchedPixels = false;
    for (GLsizei srcY = 0; srcY < height; ++srcY) {
        GLint y0 = 0;
        GLint y1 = 0;
        appglPixelZoomSpan(baseY + static_cast<GLfloat>(srcY) * zoomY,
                           baseY + static_cast<GLfloat>(srcY + 1) * zoomY,
                           y0,
                           y1);
        y0 = std::max<GLint>(y0, 0);
        y1 = std::min<GLint>(y1, impl_->defaultFramebufferShadowHeight);
        if (y0 >= y1) {
            continue;
        }
        for (GLsizei srcX = 0; srcX < width; ++srcX) {
            GLint x0 = 0;
            GLint x1 = 0;
            appglPixelZoomSpan(baseX + static_cast<GLfloat>(srcX) * zoomX,
                               baseX + static_cast<GLfloat>(srcX + 1) * zoomX,
                               x0,
                               x1);
            x0 = std::max<GLint>(x0, 0);
            x1 = std::min<GLint>(x1, impl_->defaultFramebufferShadowWidth);
            if (x0 >= x1) {
                continue;
            }
            const std::size_t srcOffset =
                (static_cast<std::size_t>(srcY) *
                 static_cast<std::size_t>(width) +
                 static_cast<std::size_t>(srcX)) * 4u;
            for (GLint dstY = y0; dstY < y1; ++dstY) {
                for (GLint dstX = x0; dstX < x1; ++dstX) {
                    if (!insideScissor(dstX, dstY)) {
                        continue;
                    }
                    const std::size_t dstOffset =
                        (static_cast<std::size_t>(dstY) *
                         static_cast<std::size_t>(impl_->defaultFramebufferShadowWidth) +
                         static_cast<std::size_t>(dstX)) * 4u;
                    for (int c = 0; c < 4; ++c) {
                        if (blend.colorMask[c] != GL_FALSE) {
                            const std::uint8_t src =
                                source[srcOffset + static_cast<std::size_t>(c)];
                            const std::uint8_t dst =
                                impl_->defaultFramebufferRGBA8[
                                    dstOffset + static_cast<std::size_t>(c)];
                            const std::uint8_t out =
                                logicOpEnabled && impl_->fixedFunctionLogicOp == GL_XOR
                                    ? static_cast<std::uint8_t>(src ^ dst)
                                    : src;
                            impl_->defaultFramebufferRGBA8[
                                dstOffset + static_cast<std::size_t>(c)] =
                                out;
                        }
                    }
                    touchedPixels = true;
                }
            }
        }
    }
    if (!touchedPixels) {
        return true;
    }
    impl_->defaultFramebufferShadowValid = true;
    // The copied pixels are written to the framebuffer (section 18.3.1):
    // the render target receives the box the CPU copy now holds, after any
    // clear recorded before it, so that a draw on the GPU that follows
    // composes with them.
    if (impl_->frameGraph != nullptr) {
        impl_->ensureDefaultDrawableForViewportExtent();
        impl_->encodePendingWork();
        GLint dstX0 = 0;
        GLint dstX1 = 0;
        GLint dstY0 = 0;
        GLint dstY1 = 0;
        appglPixelZoomSpan(baseX,
                           baseX + static_cast<GLfloat>(width) * zoomX,
                           dstX0,
                           dstX1);
        appglPixelZoomSpan(baseY,
                           baseY + static_cast<GLfloat>(height) * zoomY,
                           dstY0,
                           dstY1);
        dstX0 = std::max<GLint>(dstX0, 0);
        dstY0 = std::max<GLint>(dstY0, 0);
        dstX1 = std::min<GLint>(dstX1, impl_->defaultFramebufferShadowWidth);
        dstY1 = std::min<GLint>(dstY1, impl_->defaultFramebufferShadowHeight);
        if (dstX0 < dstX1 && dstY0 < dstY1) {
            const std::size_t rowBytes =
                static_cast<std::size_t>(impl_->defaultFramebufferShadowWidth) * 4u;
            (void)impl_->frameGraph->writeDefaultColorRegion(
                dstX0, dstY0, dstX1 - dstX0, dstY1 - dstY0,
                impl_->defaultFramebufferRGBA8.data() +
                    static_cast<std::size_t>(dstY0) * rowBytes +
                    static_cast<std::size_t>(dstX0) * 4u,
                rowBytes);
        }
    }
    return true;
}

bool GLContext::setLegacyClientArrayPointer(GLenum array,
                                            GLint size,
                                            GLenum type,
                                            GLsizei stride,
                                            const void* pointer) {
    Impl::LegacyClientArray* state = nullptr;
    GLint minSize = 0;
    GLint maxSize = 0;
    const char* label = nullptr;
    switch (array) {
        case GL_VERTEX_ARRAY:
            state = &impl_->legacyVertexArray;
            minSize = 2;
            maxSize = 4;
            label = "glVertexPointer";
            break;
        case GL_COLOR_ARRAY:
            state = &impl_->legacyColorArray;
            minSize = 3;
            maxSize = 4;
            label = "glColorPointer";
            break;
        case GL_SECONDARY_COLOR_ARRAY:
            state = &impl_->legacySecondaryColorArray;
            minSize = 3;
            maxSize = 3;
            label = "glSecondaryColorPointer";
            break;
        case GL_INDEX_ARRAY:
            state = &impl_->legacyIndexArray;
            minSize = 1;
            maxSize = 1;
            label = "glIndexPointer";
            break;
        case GL_NORMAL_ARRAY:
            state = &impl_->legacyNormalArray;
            minSize = 3;
            maxSize = 3;
            label = "glNormalPointer";
            break;
        case GL_FOG_COORD_ARRAY:
            state = &impl_->legacyFogCoordArray;
            minSize = 1;
            maxSize = 1;
            label = "glFogCoordPointer";
            break;
        case GL_TEXTURE_COORD_ARRAY:
            state = &impl_->legacyTexCoordArrays[
                legacyTexCoordClientArrayUnit(impl_->state->clientActiveTextureUnit())];
            minSize = 1;
            maxSize = 4;
            label = "glTexCoordPointer";
            break;
        default:
            pushError(GL_INVALID_ENUM, "glClientArrayPointer",
                      "array is not a supported legacy client array");
            return false;
    }
    // GL 4.6 compatibility section 10.3.3, table 10.4: the colour and
    // secondary colour arrays also take BGRA as their size (four values,
    // read in memory as blue, green, red and alpha).
    const bool sizeIsBgra = size == static_cast<GLint>(GL_BGRA) &&
        (array == GL_COLOR_ARRAY || array == GL_SECONDARY_COLOR_ARRAY);
    if (!sizeIsBgra && (size < minSize || size > maxSize)) {
        pushError(GL_INVALID_VALUE, label, "array size is outside the supported compat range");
        return false;
    }
    if (stride < 0) {
        pushError(GL_INVALID_VALUE, label, "stride must be non-negative");
        return false;
    }
    // Each fixed-function array takes its own set of types (the
    // compatibility profile's table of array sizes and types, GL 4.6
    // §10.3, with ARB_half_float_vertex and
    // ARB_vertex_type_2_10_10_10_rev); any other type is INVALID_ENUM.
    // GL_FIXED is not among them: ARB_ES2_compatibility adds it to
    // VertexAttribPointer only.
    bool typeAccepted = false;
    switch (type) {
        case GL_FLOAT:
        case GL_DOUBLE:
            typeAccepted = true;
            break;
        case GL_HALF_FLOAT:
            typeAccepted = array != GL_INDEX_ARRAY;
            break;
        case GL_SHORT:
        case GL_INT:
            typeAccepted = array != GL_FOG_COORD_ARRAY;
            break;
        case GL_BYTE:
            typeAccepted = array == GL_NORMAL_ARRAY ||
                           array == GL_COLOR_ARRAY ||
                           array == GL_SECONDARY_COLOR_ARRAY;
            break;
        case GL_UNSIGNED_BYTE:
            typeAccepted = array == GL_COLOR_ARRAY ||
                           array == GL_SECONDARY_COLOR_ARRAY ||
                           array == GL_INDEX_ARRAY;
            break;
        case GL_UNSIGNED_SHORT:
        case GL_UNSIGNED_INT:
            typeAccepted = array == GL_COLOR_ARRAY ||
                           array == GL_SECONDARY_COLOR_ARRAY;
            break;
        case GL_INT_2_10_10_10_REV:
        case GL_UNSIGNED_INT_2_10_10_10_REV:
            typeAccepted = array != GL_INDEX_ARRAY &&
                           array != GL_FOG_COORD_ARRAY;
            break;
        default:
            break;
    }
    if (!typeAccepted) {
        pushError(GL_INVALID_ENUM, label, "type is not accepted by this client array");
        return false;
    }
    // The errors of VertexAttribPointer (section 10.3.3): an array of size
    // BGRA takes unsigned bytes or a packed type, INVALID_OPERATION otherwise.
    if (sizeIsBgra && type != GL_UNSIGNED_BYTE &&
        type != GL_INT_2_10_10_10_REV &&
        type != GL_UNSIGNED_INT_2_10_10_10_REV) {
        pushError(GL_INVALID_OPERATION, label,
                  "an array of size BGRA takes unsigned bytes or a packed type");
        return false;
    }
    state->size = size;
    state->type = type;
    state->stride = stride;
    state->pointer = pointer;
    state->bufferName = impl_->state->boundBuffer(GL_ARRAY_BUFFER);
    if (array == GL_TEXTURE_COORD_ARRAY) {
        impl_->legacyTexCoordArray = *state;
    }
    impl_->syncCompatClientArraysToBoundVertexArray();
    return true;
}

bool GLContext::setLegacyEdgeFlagPointer(GLsizei stride, const void* pointer) {
    if (stride < 0) {
        pushError(GL_INVALID_VALUE, "glEdgeFlagPointer",
                  "stride must be non-negative");
        return false;
    }
    auto& state = impl_->legacyEdgeFlagArray;
    state.size = 1;
    state.type = GL_UNSIGNED_BYTE;
    state.stride = stride;
    state.pointer = pointer;
    state.bufferName = impl_->state->boundBuffer(GL_ARRAY_BUFFER);
    impl_->syncCompatClientArraysToBoundVertexArray();
    return true;
}

// GL_EXT_vertex_array (its Array Specification): the count of an array is
// the number of its elements, counting from the first, that are static. It
// is kept with the array, as the vertex array object state it belongs with,
// and changes nothing a draw reads.
bool GLContext::setLegacyClientArrayStaticCount(GLenum array, GLsizei count) {
    Impl::LegacyClientArray* state = nullptr;
    switch (array) {
        case GL_VERTEX_ARRAY: state = &impl_->legacyVertexArray; break;
        case GL_NORMAL_ARRAY: state = &impl_->legacyNormalArray; break;
        case GL_COLOR_ARRAY: state = &impl_->legacyColorArray; break;
        case GL_INDEX_ARRAY: state = &impl_->legacyIndexArray; break;
        case GL_EDGE_FLAG_ARRAY: state = &impl_->legacyEdgeFlagArray; break;
        case GL_TEXTURE_COORD_ARRAY:
            state = &impl_->legacyTexCoordArrays[
                legacyTexCoordClientArrayUnit(impl_->state->clientActiveTextureUnit())];
            break;
        default:
            return false;
    }
    state->staticCount = count;
    if (array == GL_TEXTURE_COORD_ARRAY) {
        impl_->legacyTexCoordArray = *state;
    }
    impl_->syncCompatClientArraysToBoundVertexArray();
    return true;
}

bool GLContext::setLegacyClientArrayEnabled(GLenum array, bool enabled) {
    switch (array) {
        case GL_EDGE_FLAG_ARRAY:
            impl_->legacyEdgeFlagArray.enabled = enabled;
            impl_->syncCompatClientArraysToBoundVertexArray();
            return true;
        case GL_VERTEX_ARRAY:
            impl_->legacyVertexArray.enabled = enabled;
            impl_->syncCompatClientArraysToBoundVertexArray();
            return true;
        case GL_COLOR_ARRAY:
            impl_->legacyColorArray.enabled = enabled;
            impl_->syncCompatClientArraysToBoundVertexArray();
            return true;
        case GL_SECONDARY_COLOR_ARRAY:
            impl_->legacySecondaryColorArray.enabled = enabled;
            impl_->syncCompatClientArraysToBoundVertexArray();
            return true;
        case GL_INDEX_ARRAY:
            impl_->legacyIndexArray.enabled = enabled;
            impl_->syncCompatClientArraysToBoundVertexArray();
            return true;
        case GL_NORMAL_ARRAY:
            impl_->legacyNormalArray.enabled = enabled;
            impl_->syncCompatClientArraysToBoundVertexArray();
            return true;
        case GL_FOG_COORD_ARRAY:
            impl_->legacyFogCoordArray.enabled = enabled;
            impl_->syncCompatClientArraysToBoundVertexArray();
            return true;
        case GL_TEXTURE_COORD_ARRAY: {
            auto& state = impl_->legacyTexCoordArrays[
                legacyTexCoordClientArrayUnit(impl_->state->clientActiveTextureUnit())];
            state.enabled = enabled;
            impl_->legacyTexCoordArray = state;
            impl_->syncCompatClientArraysToBoundVertexArray();
            return true;
        }
        // GL_NV_primitive_restart: PRIMITIVE_RESTART_NV enables and disables
        // primitive restart, client vertex-array state (the extension's
        // New State), while the extension is available. It is the enable
        // Enable and Disable set with PRIMITIVE_RESTART (section 10.3.6).
        case GL_PRIMITIVE_RESTART_NV:
            if (!extensions::nvPrimitiveRestartAvailable()) {
                break;
            }
            if (enabled) {
                impl_->state->enable(GL_PRIMITIVE_RESTART);
            } else {
                impl_->state->disable(GL_PRIMITIVE_RESTART);
            }
            return true;
        default:
            break;
    }
    pushError(GL_INVALID_ENUM, enabled ? "glEnableClientState" : "glDisableClientState",
              "array is not a supported legacy client array");
    return false;
}

bool GLContext::isLegacyClientArrayEnabled(GLenum array) const {
    switch (array) {
        case GL_EDGE_FLAG_ARRAY:
            return impl_->legacyEdgeFlagArray.enabled;
        case GL_VERTEX_ARRAY:
            return impl_->legacyVertexArray.enabled;
        case GL_COLOR_ARRAY:
            return impl_->legacyColorArray.enabled;
        case GL_SECONDARY_COLOR_ARRAY:
            return impl_->legacySecondaryColorArray.enabled;
        case GL_INDEX_ARRAY:
            return impl_->legacyIndexArray.enabled;
        case GL_NORMAL_ARRAY:
            return impl_->legacyNormalArray.enabled;
        case GL_FOG_COORD_ARRAY:
            return impl_->legacyFogCoordArray.enabled;
        case GL_TEXTURE_COORD_ARRAY:
            return impl_->legacyTexCoordArrays[
                legacyTexCoordClientArrayUnit(impl_->state->clientActiveTextureUnit())].enabled;
        default:
            return false;
    }
}

bool GLContext::setLegacyTextureCoordArrayEnabledIndexed(GLuint index, bool enabled) {
    if (index >= MatrixStateMirror::kMaxTextureUnits) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    auto& state = impl_->legacyTexCoordArrays[index];
    state.enabled = enabled;
    if (index == impl_->state->clientActiveTextureUnit()) {
        impl_->legacyTexCoordArray = state;
    }
    impl_->syncCompatClientArraysToBoundVertexArray();
    return true;
}

bool GLContext::isLegacyTextureCoordArrayEnabledIndexed(GLuint index) const {
    if (index >= MatrixStateMirror::kMaxTextureUnits) {
        return false;
    }
    return impl_->legacyTexCoordArrays[index].enabled;
}

bool GLContext::getLegacyTextureCoordArrayPointerIndexed(GLuint index, void** params) const {
    if (params == nullptr) {
        return false;
    }
    if (index >= MatrixStateMirror::kMaxTextureUnits) {
        return false;
    }
    *params = const_cast<void*>(impl_->legacyTexCoordArrays[index].pointer);
    return true;
}

namespace {
const char* compatMatrixCommandName(GLContext::CompatMatrixCommand command) {
    switch (command) {
        case GLContext::CompatMatrixCommand::LoadIdentity: return "glMatrixLoadIdentityEXT";
        case GLContext::CompatMatrixCommand::LoadMatrixFloat: return "glMatrixLoadfEXT";
        case GLContext::CompatMatrixCommand::LoadMatrixDouble: return "glMatrixLoaddEXT";
        case GLContext::CompatMatrixCommand::LoadTransposeMatrixFloat: return "glMatrixLoadTransposefEXT";
        case GLContext::CompatMatrixCommand::LoadTransposeMatrixDouble: return "glMatrixLoadTransposedEXT";
        case GLContext::CompatMatrixCommand::MultMatrixFloat: return "glMatrixMultfEXT";
        case GLContext::CompatMatrixCommand::MultMatrixDouble: return "glMatrixMultdEXT";
        case GLContext::CompatMatrixCommand::MultTransposeMatrixFloat: return "glMatrixMultTransposefEXT";
        case GLContext::CompatMatrixCommand::MultTransposeMatrixDouble: return "glMatrixMultTransposedEXT";
        case GLContext::CompatMatrixCommand::Translate: return "glMatrixTranslateEXT";
        case GLContext::CompatMatrixCommand::Rotate: return "glMatrixRotateEXT";
        case GLContext::CompatMatrixCommand::Scale: return "glMatrixScaleEXT";
        case GLContext::CompatMatrixCommand::Ortho: return "glMatrixOrthoEXT";
        case GLContext::CompatMatrixCommand::Frustum: return "glMatrixFrustumEXT";
        case GLContext::CompatMatrixCommand::Push: return "glMatrixPushEXT";
        case GLContext::CompatMatrixCommand::Pop: return "glMatrixPopEXT";
    }
    return "glMatrix*EXT";
}

std::size_t compatMatrixFloatValueCount(GLContext::CompatMatrixCommand command) {
    switch (command) {
        case GLContext::CompatMatrixCommand::LoadMatrixFloat:
        case GLContext::CompatMatrixCommand::LoadTransposeMatrixFloat:
        case GLContext::CompatMatrixCommand::MultMatrixFloat:
        case GLContext::CompatMatrixCommand::MultTransposeMatrixFloat:
            return 16;
        default:
            return 0;
    }
}

std::size_t compatMatrixDoubleValueCount(GLContext::CompatMatrixCommand command) {
    switch (command) {
        case GLContext::CompatMatrixCommand::LoadMatrixDouble:
        case GLContext::CompatMatrixCommand::LoadTransposeMatrixDouble:
        case GLContext::CompatMatrixCommand::MultMatrixDouble:
        case GLContext::CompatMatrixCommand::MultTransposeMatrixDouble:
            return 16;
        case GLContext::CompatMatrixCommand::Rotate:
            return 4;
        case GLContext::CompatMatrixCommand::Translate:
        case GLContext::CompatMatrixCommand::Scale:
            return 3;
        case GLContext::CompatMatrixCommand::Ortho:
        case GLContext::CompatMatrixCommand::Frustum:
            return 6;
        default:
            return 0;
    }
}
}  // namespace

void GLContext::applyMatrixCommandCompat(CompatMatrixCommand command,
                                         GLenum matrixMode,
                                         const GLfloat* floatValues,
                                         const GLdouble* doubleValues,
                                         const char* functionName) {
    const std::size_t floatCount = compatMatrixFloatValueCount(command);
    const std::size_t doubleCount = compatMatrixDoubleValueCount(command);
    if ((floatCount != 0 && floatValues == nullptr) ||
        (doubleCount != 0 && doubleValues == nullptr)) {
        return;
    }
    if (functionName == nullptr) {
        functionName = compatMatrixCommandName(command);
    }

    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        Impl::DisplayListCommand listCommand;
        listCommand.kind = Impl::DisplayListCommand::Kind::MatrixCommand;
        listCommand.enumValue = matrixMode;
        listCommand.enumValue2 = static_cast<GLenum>(command);
        if (floatCount != 0) {
            listCommand.uniformFloats.assign(floatValues, floatValues + floatCount);
        }
        if (doubleCount != 0) {
            listCommand.uniformDoubles.assign(doubleValues, doubleValues + doubleCount);
        }
        impl_->displayLists.compileCommands.push_back(std::move(listCommand));
        if (!impl_->displayLists.compileAndExecute) {
            return;
        }
    }

    const GLenum savedMatrixMode = matrixState().matrixMode();
    const GLuint savedActiveTextureUnit = impl_->state->activeTextureUnit();

    if (matrixMode >= GL_TEXTURE0 && matrixMode <= GL_TEXTURE31) {
        const GLuint unit = matrixMode - GL_TEXTURE0;
        if (unit >= MatrixStateMirror::kMaxTextureUnits) {
            pushError(GL_INVALID_ENUM, functionName,
                      "texture matrix unit exceeds the compat texture-matrix stack count");
            return;
        }
        if (!activeTexture(matrixMode)) {
            return;
        }
        (void)matrixState().setMatrixMode(GL_TEXTURE);
    } else if (!matrixState().setMatrixMode(matrixMode)) {
        pushError(GL_INVALID_ENUM, functionName,
                  "mode is not GL_MODELVIEW, GL_PROJECTION, GL_TEXTURE, or GL_TEXTUREi");
        return;
    }

    auto restoreMatrixState = [&]() {
        (void)matrixState().setMatrixMode(savedMatrixMode);
        impl_->state->setActiveTextureUnit(savedActiveTextureUnit);
        matrixState().setActiveTextureUnit(savedActiveTextureUnit);
    };

    switch (command) {
        case CompatMatrixCommand::LoadIdentity:
            matrixState().loadIdentity();
            break;
        case CompatMatrixCommand::LoadMatrixFloat:
            matrixState().loadMatrix(floatValues);
            break;
        case CompatMatrixCommand::LoadMatrixDouble:
            matrixState().loadMatrix(doubleValues);
            break;
        case CompatMatrixCommand::LoadTransposeMatrixFloat:
            matrixState().loadTransposeMatrix(floatValues);
            break;
        case CompatMatrixCommand::LoadTransposeMatrixDouble:
            matrixState().loadTransposeMatrix(doubleValues);
            break;
        case CompatMatrixCommand::MultMatrixFloat:
            matrixState().multMatrix(floatValues);
            break;
        case CompatMatrixCommand::MultMatrixDouble:
            matrixState().multMatrix(doubleValues);
            break;
        case CompatMatrixCommand::MultTransposeMatrixFloat:
            matrixState().multTransposeMatrix(floatValues);
            break;
        case CompatMatrixCommand::MultTransposeMatrixDouble:
            matrixState().multTransposeMatrix(doubleValues);
            break;
        case CompatMatrixCommand::Translate:
            matrixState().translate(doubleValues[0], doubleValues[1], doubleValues[2]);
            break;
        case CompatMatrixCommand::Rotate:
            matrixState().rotate(doubleValues[0], doubleValues[1],
                                 doubleValues[2], doubleValues[3]);
            break;
        case CompatMatrixCommand::Scale:
            matrixState().scale(doubleValues[0], doubleValues[1], doubleValues[2]);
            break;
        case CompatMatrixCommand::Ortho:
            matrixState().ortho(doubleValues[0], doubleValues[1], doubleValues[2],
                                doubleValues[3], doubleValues[4], doubleValues[5]);
            break;
        case CompatMatrixCommand::Frustum:
            matrixState().frustum(doubleValues[0], doubleValues[1], doubleValues[2],
                                  doubleValues[3], doubleValues[4], doubleValues[5]);
            break;
        case CompatMatrixCommand::Push:
            if (!matrixState().pushMatrix()) {
                pushError(GL_STACK_OVERFLOW, functionName,
                          "matrix stack would exceed maximum depth");
            }
            break;
        case CompatMatrixCommand::Pop:
            if (!matrixState().popMatrix()) {
                pushError(GL_STACK_UNDERFLOW, functionName,
                          "matrix stack would underflow below the implicit identity entry");
            }
            break;
    }

    restoreMatrixState();
}

void GLContext::pushMatrixCompat() {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::PushMatrix;
        impl_->displayLists.compileCommands.push_back(command);
        if (!impl_->displayLists.compileAndExecute) {
            return;
        }
    }
    if (!matrixState().pushMatrix()) {
        pushError(GL_STACK_OVERFLOW, "glPushMatrix",
                  "matrix stack would exceed maximum depth");
    }
}

void GLContext::popMatrixCompat() {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::PopMatrix;
        impl_->displayLists.compileCommands.push_back(command);
        if (!impl_->displayLists.compileAndExecute) {
            return;
        }
    }
    if (!matrixState().popMatrix()) {
        pushError(GL_STACK_UNDERFLOW, "glPopMatrix",
                  "matrix stack would underflow below the implicit identity entry");
    }
}

void GLContext::beginImmediate(GLenum mode) {
    switch (mode) {
        case GL_TRIANGLES:
        case GL_TRIANGLE_STRIP:
        case GL_TRIANGLE_FAN:
        case GL_QUADS:
        case GL_QUAD_STRIP:
        case GL_POLYGON:
        case GL_LINES:
        case GL_LINE_STRIP:
        case GL_LINE_LOOP:
        case GL_POINTS:
        // GL 4.6 compatibility section 10.7: the mode is one of the primitive
        // types of section 10.1, separate patches (10.1.15) among them; End
        // sends a patch to the tessellation stages (endImmediate).
        case GL_PATCHES:
            break;
        default:
            if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
                Impl::DisplayListCommand command;
                command.kind = Impl::DisplayListCommand::Kind::InvalidBegin;
                command.enumValue = mode;
                impl_->displayLists.compileCommands.push_back(command);
                impl_->immediate.suppressNextInvalidEnd = true;
            }
            pushError(GL_INVALID_ENUM);
            return;
    }
    if (impl_->immediate.active) {
        // Nested glBegin is invalid in the GL spec.
        pushError(GL_INVALID_OPERATION);
        return;
    }
    // A second-source blend factor with a draw buffer at index 1 or above
    // in use fails at Begin (MAX_DUAL_SOURCE_DRAW_BUFFERS is 1; GL 4.6
    // 17.3.6.3). Checked when the Begin executes, not while a list records it.
    if (!(impl_->displayLists.compiling && !impl_->displayLists.replaying) &&
        impl_->dualSourceBlendExceedsDrawBuffers()) {
        pushError(GL_INVALID_OPERATION);
        return;
    }
    // GL_NV_fill_rectangle: Begin generates INVALID_OPERATION when only one
    // of the front and back polygon modes is FILL_RECTANGLE_NV (the
    // extension's changes to section 14.6.4); checked when the Begin
    // executes.
    if (!(impl_->displayLists.compiling && !impl_->displayLists.replaying) &&
        !impl_->state->fillRectangleModesAgree()) {
        pushError(GL_INVALID_OPERATION);
        return;
    }
    // GL_INTEL_conservative_rasterization: a Begin of a mode the enabled
    // conservative rasterization refuses (section 14.6.4) fails the same way.
    if (!(impl_->displayLists.compiling && !impl_->displayLists.replaying) &&
        conservativeRasterizationRefusesDraw(mode)) {
        pushError(GL_INVALID_OPERATION);
        return;
    }
    // With a program mode enabled the primitive is drawn by the bound
    // programs: Begin generates INVALID_OPERATION for an invalid one and does
    // not start a primitive. The program's inputs are taken per vertex as a
    // current GLSL program's are (the scope makes it current until here).
    AssemblyDrawScope assemblyScope(*this, "glBegin");
    if (!assemblyScope.proceed()) {
        return;
    }
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::Begin;
        command.enumValue = mode;
        impl_->displayLists.compileCommands.push_back(command);
    }
    impl_->immediate.active = true;
    // A Begin that a list compiled in GL_COMPILE mode only holds is not
    // executed, and the commands after it are not between Begin and End
    // (section 21.4).
    impl_->setBetweenBeginAndEnd(
        !(impl_->displayLists.compiling && !impl_->displayLists.replaying &&
          !impl_->displayLists.compileAndExecute));
    impl_->immediate.suppressNextInvalidEnd = false;
    impl_->immediate.mode = mode;
    impl_->immediate.vertices.clear();
    impl_->immediate.materialSnapshots.clear();
    // A vertex shader that reads gl_SecondaryColor, gl_MultiTexCoord1 to 7,
    // gl_Normal or gl_FogCoord takes each vertex's current values of them
    // (GL 4.6 compatibility profile, section 10.7.3): they are latched per
    // vertex from the first vertex on.
    impl_->immediate.captureGenericAttribSnapshots =
        impl_->programReadsImmediateSnapshotInput(impl_->immediateDrawProgramName());
    impl_->immediate.genericAttribSnapshots.clear();
    impl_->immediate.normalSnapshots.clear();
    impl_->immediate.edgeFlags.clear();
    impl_->immediate.feedbackPrimaryColors.clear();
    // GL 4.6 compatibility section 12.2.2: Material may be called between
    // Begin and End, but "when a vertex shader is active such property
    // changes are not guaranteed to update material parameters ... until the
    // following End command" (section 12.2.3 says the same of ColorMaterial
    // changes). With a vertex shader current, the primitive's translated
    // draw reads the material current here; the changes made before End
    // stay in the material state, for the draws after End. Fixed-function
    // lighting keeps its material per vertex.
    {
        const GLuint programName = impl_->immediateDrawProgramName();
        const GLProgramObject* program = programName != 0
            ? impl_->objects->programs().get(programName)
            : nullptr;
        impl_->beginMaterialCaptured =
            program != nullptr && program->hasExecutable() &&
            (program->linkedStageBits & GL_VERTEX_SHADER_BIT) != 0;
        if (impl_->beginMaterialCaptured) {
            impl_->beginMaterial = impl_->material;
        }
    }
}

void GLContext::immediateVertex(float x, float y, float z, float w) {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::Vertex;
        command.values[0] = x;
        command.values[1] = y;
        command.values[2] = z;
        command.values[3] = w;
        impl_->displayLists.compileCommands.push_back(command);
        if (!impl_->displayLists.compileAndExecute) {
            return;
        }
    }
    if (!impl_->immediate.active) {
        // glVertex* outside glBegin/glEnd is silently ignored per GL 1.x.
        // During list compilation it must still be recorded for replay.
        return;
    }
    Impl::ImmediateModeVertex v;
    v.position[0] = x;
    v.position[1] = y;
    v.position[2] = z;
    v.position[3] = w;
    v.color[0] = impl_->immediate.currentColor[0];
    v.color[1] = impl_->immediate.currentColor[1];
    v.color[2] = impl_->immediate.currentColor[2];
    v.color[3] = impl_->immediate.currentColor[3];
    if (impl_->colorSumFoldsSecondaryColor()) {
        for (std::size_t channel = 0; channel < 3; ++channel) {
            v.color[channel] = std::clamp(
                v.color[channel] +
                    impl_->fixedFunctionCurrentSecondaryColor[channel],
                0.0f, 1.0f);
        }
    }
    v.texcoord[0] = impl_->immediate.currentTexcoord[0];
    v.texcoord[1] = impl_->immediate.currentTexcoord[1];
    v.texcoord[2] = impl_->immediate.currentTexcoord[2];
    v.texcoord[3] = impl_->immediate.currentTexcoord[3];
    // Texture unit 1 has its own current coordinates (glMultiTexCoord).
    const auto& unit1Texcoord = impl_->fixedFunctionCurrentTexcoords[1];
    v.texcoord1[0] = unit1Texcoord[0];
    v.texcoord1[1] = unit1Texcoord[1];
    v.texcoord1[2] = unit1Texcoord[2];
    v.texcoord1[3] = unit1Texcoord[3];
    impl_->immediate.vertices.push_back(v);
    if (impl_->selection.renderMode == GL_FEEDBACK) {
        const float* primary = impl_->immediate.currentColor;
        impl_->immediate.feedbackPrimaryColors.push_back(
            {primary[0], primary[1], primary[2], primary[3]});
    }
    if (impl_->immediate.captureGenericAttribSnapshots) {
        impl_->immediate.genericAttribSnapshots.push_back(
            impl_->currentImmediateGenericAttribSnapshot());
    }
    impl_->immediate.normalSnapshots.push_back(
        impl_->currentImmediateNormalSnapshot());
    impl_->immediate.edgeFlags.push_back(
        impl_->immediate.currentEdgeFlag ? 1u : 0u);

    Impl::ImmediateModeMaterialSnapshot materialSnapshot;
    materialSnapshot.valid = true;
    std::memcpy(materialSnapshot.frontAmbient,
                impl_->material.front.ambient,
                sizeof(materialSnapshot.frontAmbient));
    std::memcpy(materialSnapshot.frontDiffuse,
                impl_->material.front.diffuse,
                sizeof(materialSnapshot.frontDiffuse));
    std::memcpy(materialSnapshot.frontSpecular,
                impl_->material.front.specular,
                sizeof(materialSnapshot.frontSpecular));
    std::memcpy(materialSnapshot.frontEmission,
                impl_->material.front.emission,
                sizeof(materialSnapshot.frontEmission));
    std::memcpy(materialSnapshot.backAmbient,
                impl_->material.back.ambient,
                sizeof(materialSnapshot.backAmbient));
    std::memcpy(materialSnapshot.backDiffuse,
                impl_->material.back.diffuse,
                sizeof(materialSnapshot.backDiffuse));
    std::memcpy(materialSnapshot.backSpecular,
                impl_->material.back.specular,
                sizeof(materialSnapshot.backSpecular));
    std::memcpy(materialSnapshot.backEmission,
                impl_->material.back.emission,
                sizeof(materialSnapshot.backEmission));
    materialSnapshot.frontShininess = impl_->material.front.shininess;
    materialSnapshot.backShininess = impl_->material.back.shininess;
    impl_->immediate.materialSnapshots.push_back(materialSnapshot);
}

void GLContext::immediateEdgeFlag(bool flag) {
    // Valid inside and outside Begin / End. GL 4.6 compatibility section
    // 21.4: EdgeFlag is placed in the display list under construction
    // (section 21.4.1 does not name it); in GL_COMPILE mode the current
    // edge flag does not change until the list is called.
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying &&
        recordDisplayListCallback(
            [flag](GLContext& replayContext) {
                replayContext.immediateEdgeFlag(flag);
            },
            /*vertexData=*/true)) {
        return;
    }
    impl_->immediate.currentEdgeFlag = flag;
}

void GLContext::immediateFogCoord(float coord) {
    // Valid inside and outside Begin / End (GL 4.6 compatibility section
    // 10.2.2). Section 21.4: FogCoord is placed in the display list under
    // construction; in GL_COMPILE mode the current fog coordinate does not
    // change until the list is called.
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying &&
        recordDisplayListCallback(
            [coord](GLContext& replayContext) {
                replayContext.immediateFogCoord(coord);
            },
            /*vertexData=*/true)) {
        return;
    }
    impl_->fixedFunctionCurrentFogCoord = coord;
}

// GL_NV_primitive_restart: "Between the execution of a Begin and its
// corresponding End, this command is equivalent to a call to End,
// followed by a call to Begin where the mode argument is the same mode as
// that used by the previous Begin. Outside the execution of a Begin and
// its corresponding End, this command generates the error
// INVALID_OPERATION." The extension names only PrimitiveRestartIndexNV as
// executed at once: PrimitiveRestartNV is placed in a display list under
// construction, and in GL_COMPILE mode nothing executes until the list
// is called; the call restarts the primitive of the Begin it executes in.
void GLContext::primitiveRestartCompat() {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        if (recordDisplayListCallback(
                [](GLContext& replayContext) {
                    replayContext.primitiveRestartCompat();
                },
                /*vertexData=*/true)) {
            return;
        }
        // GL_COMPILE_AND_EXECUTE: executed now as its replay would be,
        // marked as a replay so that the End and the Begin are not placed
        // in the list a second time.
        const bool previousReplaying = impl_->displayLists.replaying;
        impl_->displayLists.replaying = true;
        primitiveRestartCompat();
        impl_->displayLists.replaying = previousReplaying;
        return;
    }
    if (!impl_->immediate.active) {
        pushError(GL_INVALID_OPERATION, "glPrimitiveRestartNV",
                  "called outside glBegin/glEnd");
        return;
    }
    const GLenum mode = impl_->immediate.mode;
    endImmediate();
    beginImmediate(mode);
}

// The restart index (section 10.3.6), which PrimitiveRestartIndex and
// the extension's PrimitiveRestartIndexNV both set. Neither is among the
// commands allowed between Begin and End (section 10.7.5; the
// extension's Errors): between the execution of Begin and End the
// command is INVALID_OPERATION and the index is kept. Neither is placed
// in a display list (section 21.4.1; the extension's section 5.4): the
// command executes at once, and the Begin of a list under construction
// in GL_COMPILE mode was not executed.
void GLContext::primitiveRestartIndexCompat(GLuint index, const char* name) {
    const bool betweenExecutedBeginAndEnd =
        impl_->immediate.active &&
        !(impl_->displayLists.compiling && !impl_->displayLists.replaying &&
          !impl_->displayLists.compileAndExecute);
    if (betweenExecutedBeginAndEnd) {
        pushError(GL_INVALID_OPERATION, name,
                  "called between glBegin and glEnd");
        return;
    }
    impl_->state->setPrimitiveRestartIndex(index);
}

// Element `element` of a fixed-function client array, read as
// arrayElementCompat reads it (Impl::readLegacyArrayElement).
bool GLContext::Impl::readLegacyArrayElement(const LegacyClientArray& array,
                                             GLuint element,
                                             GLint componentCount,
                                             bool normalize,
                                             float out[4]) {
    static const float kDefaults[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    if (!array.enabled) {
        return false;
    }
    const std::uint8_t* base = nullptr;
    std::size_t availableBytes = 0;
    if (array.bufferName != 0) {
        GLBufferObject* buffer = objects->buffers().get(array.bufferName);
        if (buffer == nullptr || buffer->shadowBytes.empty()) {
            return false;
        }
        const std::uintptr_t offset =
            reinterpret_cast<std::uintptr_t>(array.pointer);
        if (offset > buffer->shadowBytes.size()) {
            return false;
        }
        // The storage of a persistent write mapping, else the shadow.
        base = bufferBytesForCpuRead(*buffer) + static_cast<std::size_t>(offset);
        availableBytes = buffer->shadowBytes.size() - static_cast<std::size_t>(offset);
    } else {
        if (array.pointer == nullptr) {
            return false;
        }
        base = static_cast<const std::uint8_t*>(array.pointer);
        availableBytes = std::numeric_limits<std::size_t>::max();
    }
    const std::size_t stride = array.stride > 0
        ? static_cast<std::size_t>(array.stride)
        : appglLegacyClientArrayElementSize(array.type, componentCount);
    return appglLegacyClientArrayReadFloatVector(
        base, availableBytes, element, stride, componentCount, array.type,
        normalize, kDefaults, out);
}

// GL 4.6 compatibility section 10.7.4: ArrayElement(i) transfers element
// i of each enabled array as the commands of the section's pseudocode
// would: Normal3, Color, SecondaryColor3, FogCoord, MultiTexCoord for
// each texture coordinate set, EdgeFlag, then Vertex, which ends the
// vertex. An element is read from the buffer object bound to its array
// when there is one, else from client memory, and converted as that
// command converts its type: the integer components of normals,
// colours and secondary colours are normalized (equations 2.1 and 2.2),
// those of fog and texture coordinates and vertices are converted
// directly. Between Begin and End the values go to the primitive;
// while a display list is compiled the commands are placed in the list
// with the values read now (section 21.4: array data is dereferenced
// when the command is compiled). The colour index array has no effect
// on an RGBA framebuffer, and a generic vertex attribute array is not
// transferred here.
void GLContext::arrayElementCompat(GLint i) {
    if (i < 0) {
        // "Specifying i < 0 results in undefined behavior. Generating an
        // INVALID_VALUE error is recommended in this case."
        pushError(GL_INVALID_VALUE, "glArrayElement",
                  "the element index is negative");
        return;
    }
    const GLuint element = static_cast<GLuint>(i);
    // GL_NV_primitive_restart: while primitive restart is enabled, an
    // ArrayElement of the restart index dereferences no array data and
    // changes no current value; it is PrimitiveRestartNV (End, then Begin
    // with the same mode), an error outside Begin and End. Compatibility
    // section 10.7.4 states the same of ArrayElement.
    if (extensions::nvPrimitiveRestartAvailable() &&
        impl_->state->isEnabled(GL_PRIMITIVE_RESTART) &&
        element == impl_->state->primitiveRestartIndex()) {
        primitiveRestartCompat();
        return;
    }
    auto readElement = [&](const Impl::LegacyClientArray& array,
                           GLint componentCount,
                           bool normalize,
                           float out[4]) -> bool {
        return impl_->readLegacyArrayElement(array, element, componentCount,
                                             normalize, out);
    };
    float value[4] = {};
    if (readElement(impl_->legacyNormalArray, 3, true, value)) {
        setNormalCompat(value[0], value[1], value[2]);
    }
    {
        // A colour array given the size BGRA holds its four components
        // in the order blue, green, red, alpha.
        const auto& colorArray = impl_->legacyColorArray;
        const bool bgra = colorArray.size == GL_BGRA;
        if (readElement(colorArray, bgra ? 4 : colorArray.size, true, value)) {
            if (bgra) {
                std::swap(value[0], value[2]);
            }
            immediateColor(value[0], value[1], value[2], value[3]);
        }
    }
    {
        const auto& secondaryColorArray = impl_->legacySecondaryColorArray;
        const bool bgra = secondaryColorArray.size == GL_BGRA;
        if (readElement(secondaryColorArray, bgra ? 4 : 3, true, value)) {
            if (bgra) {
                std::swap(value[0], value[2]);
            }
            setSecondaryColorCompat(value[0], value[1], value[2]);
        }
    }
    if (readElement(impl_->legacyFogCoordArray, 1, false, value)) {
        immediateFogCoord(value[0]);
    }
    for (std::size_t unit = 0; unit < impl_->legacyTexCoordArrays.size(); ++unit) {
        const auto& texCoordArray = impl_->legacyTexCoordArrays[unit];
        if (readElement(texCoordArray, texCoordArray.size, false, value)) {
            immediateTexCoord(static_cast<unsigned int>(unit), value[0],
                              value[1], value[2], value[3]);
        }
    }
    if (readElement(impl_->legacyEdgeFlagArray, 1, false, value)) {
        immediateEdgeFlag(value[0] != 0.0f);
    }
    {
        const auto& vertexArray = impl_->legacyVertexArray;
        if (readElement(vertexArray, vertexArray.size, false, value)) {
            immediateVertex(value[0], value[1], value[2], value[3]);
        }
    }
}

void GLContext::immediateColor(float r, float g, float b, float a) {
    // Per GL 1.x spec, glColor* is valid outside begin/end and simply
    // updates the current color register; it's read by the next glVertex*
    // inside a begin/end pair.
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::Color;
        command.values[0] = r;
        command.values[1] = g;
        command.values[2] = b;
        command.values[3] = a;
        impl_->displayLists.compileCommands.push_back(command);
        if (!impl_->displayLists.compileAndExecute) {
            return;
        }
    }
    impl_->immediate.currentColor[0] = r;
    impl_->immediate.currentColor[1] = g;
    impl_->immediate.currentColor[2] = b;
    impl_->immediate.currentColor[3] = a;
    if (impl_->state->isEnabled(GL_COLOR_MATERIAL)) {
        const GLenum face = impl_->material.colorMaterialFace;
        const GLenum mode = impl_->material.colorMaterialMode;
        const auto write4 = [&](float* dst) {
            dst[0] = r;
            dst[1] = g;
            dst[2] = b;
            dst[3] = a;
        };
        const auto applyTo = [&](Impl::FixedFunctionMaterial& material) {
            switch (mode) {
                case GL_AMBIENT:
                    write4(material.ambient);
                    break;
                case GL_DIFFUSE:
                    write4(material.diffuse);
                    break;
                case GL_SPECULAR:
                    write4(material.specular);
                    break;
                case GL_EMISSION:
                    write4(material.emission);
                    break;
                case GL_AMBIENT_AND_DIFFUSE:
                    write4(material.ambient);
                    write4(material.diffuse);
                    break;
                default:
                    break;
            }
        };
        if (face == GL_FRONT || face == GL_FRONT_AND_BACK) {
            applyTo(impl_->material.front);
        }
        if (face == GL_BACK || face == GL_FRONT_AND_BACK) {
            applyTo(impl_->material.back);
        }
    }
}

void GLContext::immediateTexCoord(unsigned int unit, float s, float t, float r, float q) {
    if (unit >= Impl::kCompatRasterTextureUnits) {
        return;
    }
    // GL 4.6 compatibility section 21.4: TexCoord and MultiTexCoord are
    // placed in the display list under construction, for each unit whose
    // current coordinates the context keeps. In GL_COMPILE mode the
    // command is not executed: neither the current coordinates nor the
    // vertex latch change until the list is called. GL_COMPILE_AND_EXECUTE
    // executes it as well, and the replay runs this method.
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::TexCoord;
        command.first = static_cast<GLint>(unit);
        command.values[0] = s;
        command.values[1] = t;
        command.values[2] = r;
        command.values[3] = q;
        impl_->displayLists.compileCommands.push_back(command);
        if (!impl_->displayLists.compileAndExecute) {
            return;
        }
    }
    // Every texture unit has its own current coordinates. The per-unit
    // mirror serves the raster position and state queries for all
    // units; the fixed-function vertex carries the coordinate sets of
    // units 0 and 1, the two units the fragment stage applies. Unit 0's
    // is latched from `currentTexcoord`, unit 1's from the mirror.
    impl_->fixedFunctionCurrentTexcoords[unit] = {s, t, r, q};
    if (unit != 0) {
        return;
    }
    impl_->immediate.currentTexcoord[0] = s;
    impl_->immediate.currentTexcoord[1] = t;
    impl_->immediate.currentTexcoord[2] = r;
    impl_->immediate.currentTexcoord[3] = q;
}

// GL_NV_fill_rectangle (the extension's changes to section 14.6.4 of the
// OpenGL 4.3 compatibility profile): the two triangles of the window-aligned
// bounding box of each triangle of a fixed-function triangle list, as the
// rasterizer fills them in the FILL_RECTANGLE_NV mode. `vertices` are the
// vertices as the fixed-function draw hands them on (lighting, texture
// coordinate generation, the vertex colour clamp and fog applied) and
// `clipMatrix` the matrix it takes their positions to clip coordinates
// with. What the draw does with a vertex after that is linear in each of its
// fields (the matrix on the position, the texture matrices on the
// coordinates), so a corner of the box is the triangle's vertices combined
// with the weights that put the corner on the triangle's plane: its
// attributes are the triangle's, extrapolated with perspective correction
// (a field equal at the three vertices, as a flat-shaded colour, is kept
// as it is). The two triangles keep the triangle's orientation. A triangle
// the clip volume would clip at its near or far plane or behind the eye, of
// no area, or whose plane cannot be drawn at a corner is culled rather than
// clipped. Returns the number of triangles culled.
template <typename Vertex>
static std::size_t appglFillRectangleFixedFunctionTriangles(
    const Vertex* vertices,
    std::size_t count,
    const Matrix4& clipMatrix,
    bool depthZeroToOne,
    bool clampNear,
    bool clampFar,
    std::vector<Vertex>& out)
{
    static_assert(sizeof(Vertex) % sizeof(float) == 0,
                  "a fixed-function vertex is a record of floats");
    constexpr std::size_t kFloats = sizeof(Vertex) / sizeof(float);
    out.clear();
    out.reserve((count / 3) * 6);
    std::size_t culled = 0;
    for (std::size_t t = 0; t + 2 < count; t += 3) {
        float fields[3][kFloats];
        double clip[3][4] = {};
        double nx[3], ny[3], nz[3];
        bool cull = false;
        for (std::size_t i = 0; i < 3; ++i) {
            std::memcpy(fields[i], &vertices[t + i], sizeof(Vertex));
            for (std::size_t row = 0; row < 4; ++row) {
                for (std::size_t col = 0; col < 4; ++col) {
                    clip[i][row] +=
                        static_cast<double>(clipMatrix.m[col * 4 + row]) *
                        static_cast<double>(vertices[t + i].position[col]);
                }
            }
            const double w = clip[i][3];
            if (!(w > 0.0) || !std::isfinite(clip[i][0]) ||
                !std::isfinite(clip[i][1]) || !std::isfinite(clip[i][2]) ||
                !std::isfinite(w)) {
                cull = true;
                break;
            }
            const double nearBound = depthZeroToOne ? 0.0 : -w;
            if ((!clampNear && clip[i][2] < nearBound) ||
                (!clampFar && clip[i][2] > w)) {
                cull = true;
                break;
            }
            nx[i] = clip[i][0] / w;
            ny[i] = clip[i][1] / w;
            nz[i] = clip[i][2] / w;
        }
        double area = 0.0;
        if (!cull) {
            area = (nx[1] - nx[0]) * (ny[2] - ny[0]) -
                   (nx[2] - nx[0]) * (ny[1] - ny[0]);
            cull = !(area != 0.0) || !std::isfinite(area);
        }
        Vertex corners[4];
        if (!cull) {
            const double minX = std::min({nx[0], nx[1], nx[2]});
            const double maxX = std::max({nx[0], nx[1], nx[2]});
            const double minY = std::min({ny[0], ny[1], ny[2]});
            const double maxY = std::max({ny[0], ny[1], ny[2]});
            const double cornerX[4] = {minX, maxX, maxX, minX};
            const double cornerY[4] = {minY, minY, maxY, maxY};
            for (std::size_t c = 0; c < 4 && !cull; ++c) {
                const double l1 = ((cornerX[c] - nx[0]) * (ny[2] - ny[0]) -
                                   (nx[2] - nx[0]) * (cornerY[c] - ny[0])) / area;
                const double l2 = ((nx[1] - nx[0]) * (cornerY[c] - ny[0]) -
                                   (cornerX[c] - nx[0]) * (ny[1] - ny[0])) / area;
                const double l[3] = {1.0 - l1 - l2, l1, l2};
                const double inverseW = l[0] / clip[0][3] + l[1] / clip[1][3] +
                                        l[2] / clip[2][3];
                if (!(inverseW > 0.0) || !std::isfinite(inverseW)) {
                    cull = true;
                    break;
                }
                // The weights of the vertices at the corner, in the space the
                // matrix maps linearly to clip coordinates; they sum to one.
                double beta[3];
                for (std::size_t i = 0; i < 3; ++i) {
                    beta[i] = (l[i] / clip[i][3]) / inverseW;
                }
                float corner[kFloats];
                for (std::size_t f = 0; f < kFloats; ++f) {
                    if (std::memcmp(&fields[0][f], &fields[1][f], sizeof(float)) == 0 &&
                        std::memcmp(&fields[0][f], &fields[2][f], sizeof(float)) == 0) {
                        corner[f] = fields[0][f];
                        continue;
                    }
                    corner[f] = static_cast<float>(
                        beta[0] * fields[0][f] + beta[1] * fields[1][f] +
                        beta[2] * fields[2][f]);
                }
                std::memcpy(&corners[c], corner, sizeof(Vertex));
            }
        }
        if (cull) {
            ++culled;
            continue;
        }
        static const std::size_t kCounterclockwise[6] = {0, 1, 2, 0, 2, 3};
        static const std::size_t kClockwise[6] = {0, 2, 1, 0, 3, 2};
        const std::size_t* order = area > 0.0 ? kCounterclockwise : kClockwise;
        for (std::size_t k = 0; k < 6; ++k) {
            out.push_back(corners[order[k]]);
        }
    }
    return culled;
}

void GLContext::endImmediate() {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        if (impl_->immediate.suppressNextInvalidEnd) {
            impl_->immediate.suppressNextInvalidEnd = false;
            return;
        }
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::End;
        impl_->displayLists.compileCommands.push_back(command);
        if (!impl_->displayLists.compileAndExecute) {
            impl_->immediate.active = false;
            impl_->setBetweenBeginAndEnd(false);
            impl_->immediate.suppressNextInvalidEnd = false;
            impl_->immediate.vertices.clear();
            impl_->immediate.materialSnapshots.clear();
            impl_->immediate.captureGenericAttribSnapshots = false;
            impl_->immediate.genericAttribSnapshots.clear();
            impl_->immediate.normalSnapshots.clear();
            impl_->immediate.edgeFlags.clear();
            return;
        }
    }
    if (!impl_->immediate.active) {
        pushError(GL_INVALID_OPERATION);
        return;
    }
    impl_->immediate.active = false;
    impl_->setBetweenBeginAndEnd(false);
    // The primitive's draws below read the material captured at Begin when
    // a vertex shader was current then (beginImmediate); every return of
    // this function clears the flag.
    struct BeginMaterialScope {
        bool& flag;
        BeginMaterialScope(bool& target, bool on) : flag(target) { flag = on; }
        ~BeginMaterialScope() { flag = false; }
        BeginMaterialScope(const BeginMaterialScope&) = delete;
        BeginMaterialScope& operator=(const BeginMaterialScope&) = delete;
    } beginMaterialScope(impl_->drawWithBeginMaterial,
                         impl_->beginMaterialCaptured);
    AssemblyDrawScope assemblyScope(*this, "glEnd");
    if (!assemblyScope.proceed()) {
        impl_->immediate.vertices.clear();
        impl_->immediate.materialSnapshots.clear();
        impl_->immediate.captureGenericAttribSnapshots = false;
        impl_->immediate.genericAttribSnapshots.clear();
        impl_->immediate.normalSnapshots.clear();
        impl_->immediate.edgeFlags.clear();
        return;
    }
    if (!impl_->validateCurrentProgramPipelineForDraw()) {
        impl_->immediate.vertices.clear();
        impl_->immediate.materialSnapshots.clear();
        impl_->immediate.captureGenericAttribSnapshots = false;
        impl_->immediate.genericAttribSnapshots.clear();
        impl_->immediate.normalSnapshots.clear();
        impl_->immediate.edgeFlags.clear();
        return;
    }
    // NV_conditional_render names Begin/End among the discarded commands, and an
    // active occlusion query must see this draw the way drawArrays/drawElements
    // report theirs (noteDrawInQueryScope at their entry). Before this the flag
    // was raised on no immediate-mode route, so SAMPLES_PASSED around a
    // glBegin/glEnd read 0 and a conditional render keyed on it discarded the
    // dependent draw. glRect arrives here through emitRect -> endImmediate.
    if (impl_->shouldSkipDrawForConditionalRender()) {
        impl_->immediate.vertices.clear();
        impl_->immediate.materialSnapshots.clear();
        impl_->immediate.captureGenericAttribSnapshots = false;
        impl_->immediate.genericAttribSnapshots.clear();
        impl_->immediate.normalSnapshots.clear();
        impl_->immediate.edgeFlags.clear();
        return;
    }
    if (classicDrawRefusedForMeshPipeline("glEnd")) {
        impl_->immediate.vertices.clear();
        impl_->immediate.materialSnapshots.clear();
        impl_->immediate.captureGenericAttribSnapshots = false;
        impl_->immediate.genericAttribSnapshots.clear();
        impl_->immediate.normalSnapshots.clear();
        impl_->immediate.edgeFlags.clear();
        return;
    }
    // GL 4.6 compatibility section 21.3: in feedback mode the primitive is
    // returned in the feedback array and the framebuffer is not updated.
    if (impl_->selection.renderMode == GL_FEEDBACK) {
        feedbackImmediateCompat();
        return;
    }
    impl_->noteDrawInQueryScope();
    const bool immediateTargetsIntegerColorAttachment = [&]() {
        if (impl_->state->boundDrawFramebuffer() == 0) {
            return false;
        }
        const GLFramebufferObject* drawFb =
            impl_->objects->framebuffers().get(impl_->state->boundDrawFramebuffer());
        if (drawFb != nullptr) {
            for (GLenum drawBuffer : drawFb->drawBuffers) {
                if (drawBuffer == GL_NONE) {
                    continue;
                }
                const GLFramebufferAttachment* attachment =
                    impl_->framebufferAttachment(*drawFb, drawBuffer);
                if (attachment == nullptr) {
                    continue;
                }
                GLenum internalFormat = 0;
                if (attachment->kind == GLFramebufferAttachment::Kind::Texture) {
                    if (const GLTextureObject* texture =
                            impl_->objects->textures().get(attachment->object)) {
                        internalFormat = texture->desc.internalFormat;
                    }
                } else if (attachment->kind == GLFramebufferAttachment::Kind::Renderbuffer) {
                    if (const GLRenderbufferObject* renderbuffer =
                            impl_->objects->renderbuffers().get(attachment->object)) {
                        internalFormat = renderbuffer->internalFormat;
                    }
                }
                if (Impl::isIntegerInternalFormat(internalFormat)) {
                    return true;
                }
            }
        }
        return false;
    }();

    const GLenum mode = impl_->immediate.mode;
    auto& captured = impl_->immediate.vertices;
    auto& capturedMaterials = impl_->immediate.materialSnapshots;
    if (captured.empty()) {
        if (immediateTargetsIntegerColorAttachment) {
            impl_->immediate.vertices.clear();
            impl_->immediate.materialSnapshots.clear();
            impl_->immediate.captureGenericAttribSnapshots = false;
            impl_->immediate.genericAttribSnapshots.clear();
            impl_->immediate.normalSnapshots.clear();
            impl_->immediate.edgeFlags.clear();
            pushError(GL_INVALID_OPERATION, "glEnd",
                      "immediate-mode color draw cannot target integer color attachment");
        }
        return;
    }

    // GL 4.6 compatibility section 10.7: the vertices between Begin and End
    // are transferred as a drawing command transfers them, and a patch
    // (section 10.1.15) goes to the tessellation stages, which only the
    // drawing-command route holds. The client vertex, colour, secondary colour
    // and texture coordinate 0 arrays point at a copy of the vertices for
    // that one draw and are restored after it; a list being compiled has
    // recorded the Begin / End already and does not record the draw again.
    if (mode == GL_PATCHES) {
        const GLuint patchProgramName = impl_->state->currentProgram();
        const GLProgramObject* patchProgram = patchProgramName != 0
            ? impl_->objects->programs().get(patchProgramName)
            : nullptr;
        const GLuint patchPipelineName = impl_->state->currentProgramPipeline();
        const GLProgramPipelineObject* patchPipeline =
            (patchProgramName == 0 && patchPipelineName != 0)
                ? impl_->objects->programPipelines().get(patchPipelineName)
                : nullptr;
        const bool evaluationShaderActive =
            (patchProgram != nullptr && patchProgram->hasExecutable() &&
             patchProgram->hasTessellation) ||
            (patchPipeline != nullptr && patchPipeline->tessEvalProgram != 0);
        struct PatchVertex {
            float position[4];
            float color[4];
            float texcoord[4];
            float secondaryColor[4];
        };
        std::vector<PatchVertex> patchVertices(captured.size());
        for (std::size_t i = 0; i < captured.size(); ++i) {
            std::memcpy(patchVertices[i].position, captured[i].position,
                        sizeof(patchVertices[i].position));
            std::memcpy(patchVertices[i].color, captured[i].color,
                        sizeof(patchVertices[i].color));
            std::memcpy(patchVertices[i].texcoord, captured[i].texcoord,
                        sizeof(patchVertices[i].texcoord));
            std::memcpy(patchVertices[i].secondaryColor,
                        impl_->fixedFunctionCurrentSecondaryColor,
                        sizeof(patchVertices[i].secondaryColor));
        }
        impl_->immediate.vertices.clear();
        impl_->immediate.materialSnapshots.clear();
        impl_->immediate.captureGenericAttribSnapshots = false;
        impl_->immediate.genericAttribSnapshots.clear();
        impl_->immediate.normalSnapshots.clear();
        impl_->immediate.edgeFlags.clear();
        if (!evaluationShaderActive) {
            pushError(GL_INVALID_OPERATION, "glEnd",
                      "GL_PATCHES needs an active tessellation evaluation shader");
            return;
        }
        const auto savedVertexArray = impl_->legacyVertexArray;
        const auto savedColorArray = impl_->legacyColorArray;
        const auto savedSecondaryColorArray = impl_->legacySecondaryColorArray;
        const auto savedTexCoordArray0 = impl_->legacyTexCoordArrays[0];
        const bool savedCompiling = impl_->displayLists.compiling;
        const GLsizei patchStride = static_cast<GLsizei>(sizeof(PatchVertex));
        impl_->legacyVertexArray = {true, 4, GL_FLOAT, patchStride,
                                    patchVertices.front().position, 0};
        impl_->legacyColorArray = {true, 4, GL_FLOAT, patchStride,
                                   patchVertices.front().color, 0};
        impl_->legacySecondaryColorArray = {true, 3, GL_FLOAT, patchStride,
                                            patchVertices.front().secondaryColor, 0};
        impl_->legacyTexCoordArrays[0] = {true, 4, GL_FLOAT, patchStride,
                                          patchVertices.front().texcoord, 0};
        impl_->displayLists.compiling = false;
        (void)drawArrays(GL_PATCHES, 0,
                         static_cast<GLsizei>(patchVertices.size()), 0);
        impl_->displayLists.compiling = savedCompiling;
        impl_->legacyVertexArray = savedVertexArray;
        impl_->legacyColorArray = savedColorArray;
        impl_->legacySecondaryColorArray = savedSecondaryColorArray;
        impl_->legacyTexCoordArrays[0] = savedTexCoordArray0;
        return;
    }

    const Matrix4 mvp = impl_->matrixState.modelViewProjection();
    // GL_NV_viewport_swizzle: the clip coordinates this route computes on
    // the CPU (selection, the window-space expansion of points and lines and
    // the CPU copies of the drawn pixels) and those its fixed-function draw
    // hands on take viewport 0's swizzle (clipMvp, drawClipMvp). A
    // program's gl_ModelViewProjectionMatrix keeps the matrix: the program's
    // vertex function is swizzled where it is drawn.
    const Matrix4 clipMvp = impl_->viewportSwizzledClipMatrix(mvp);
    auto recordSelectPrimitives = [&](GLenum primitiveMode,
                                      const Impl::ImmediateModeVertex* verts,
                                      std::size_t count) {
        if (verts == nullptr || count == 0 ||
            impl_->selection.renderMode != GL_SELECT) {
            return;
        }
        struct SelectVertex {
            float x = 0.0f;
            float y = 0.0f;
            float z = 0.0f;
            bool ok = false;
        };
        const auto& dr = impl_->state->depthRange();
        auto toSelectVertex = [&](const Impl::ImmediateModeVertex& src) {
            SelectVertex out;
            float clip[4] = {};
            for (int row = 0; row < 4; ++row) {
                clip[row] =
                    clipMvp.m[0 * 4 + row] * src.position[0] +
                    clipMvp.m[1 * 4 + row] * src.position[1] +
                    clipMvp.m[2 * 4 + row] * src.position[2] +
                    clipMvp.m[3 * 4 + row] * src.position[3];
            }
            if (clip[3] == 0.0f ||
                !std::isfinite(clip[0]) ||
                !std::isfinite(clip[1]) ||
                !std::isfinite(clip[2]) ||
                !std::isfinite(clip[3])) {
                return out;
            }
            const float invW = 1.0f / clip[3];
            out.x = clip[0] * invW;
            out.y = clip[1] * invW;
            out.z = clip[2] * invW;
            out.ok = true;
            return out;
        };
        auto depthToUint = [&](float ndcZ) {
            const double windowZ =
                static_cast<double>(dr.nearValue) +
                (static_cast<double>(ndcZ) + 1.0) * 0.5 *
                    static_cast<double>(dr.farValue - dr.nearValue);
            const double clamped = std::clamp(windowZ, 0.0, 1.0);
            return static_cast<GLuint>(
                std::llround(clamped * 4294967294.0));
        };
        auto recordPrimitive = [&](std::initializer_list<const Impl::ImmediateModeVertex*> primitive) {
            float minX = std::numeric_limits<float>::infinity();
            float minY = std::numeric_limits<float>::infinity();
            float minZ = std::numeric_limits<float>::infinity();
            float maxX = -std::numeric_limits<float>::infinity();
            float maxY = -std::numeric_limits<float>::infinity();
            float maxZ = -std::numeric_limits<float>::infinity();
            for (const auto* v : primitive) {
                if (v == nullptr) {
                    return;
                }
                const SelectVertex sv = toSelectVertex(*v);
                if (!sv.ok) {
                    return;
                }
                minX = std::min(minX, sv.x);
                minY = std::min(minY, sv.y);
                minZ = std::min(minZ, sv.z);
                maxX = std::max(maxX, sv.x);
                maxY = std::max(maxY, sv.y);
                maxZ = std::max(maxZ, sv.z);
            }
            // GL 4.6 section 13.7: with depth clamping enabled the near and
            // far planes do not clip, and the hit's window depths are those
            // of the primitive clamped to [min(n, f), max(n, f)].
            // GL_AMD_depth_clamp_separate: a plane at which depth clamping is
            // disabled still clips.
            const bool selectDepthClamped =
                impl_->state->isEnabled(GL_DEPTH_CLAMP);
            const bool selectNearClamped =
                impl_->state->isEnabled(GL_DEPTH_CLAMP_NEAR_AMD);
            const bool selectFarClamped =
                impl_->state->isEnabled(GL_DEPTH_CLAMP_FAR_AMD);
            if (minX > 1.0f || maxX < -1.0f ||
                minY > 1.0f || maxY < -1.0f ||
                (!selectFarClamped && minZ > 1.0f) ||
                (!selectNearClamped && maxZ < -1.0f)) {
                return;
            }
            if (selectDepthClamped) {
                minZ = std::clamp(minZ, -1.0f, 1.0f);
                maxZ = std::clamp(maxZ, -1.0f, 1.0f);
            }
            recordSelectHitCompat(depthToUint(minZ), depthToUint(maxZ));
        };

        switch (primitiveMode) {
            case GL_POINTS:
                for (std::size_t i = 0; i < count; ++i) {
                    recordPrimitive({&verts[i]});
                }
                break;
            case GL_LINES:
                for (std::size_t i = 0; i + 1 < count; i += 2) {
                    recordPrimitive({&verts[i], &verts[i + 1]});
                }
                break;
            case GL_LINE_STRIP:
                for (std::size_t i = 0; i + 1 < count; ++i) {
                    recordPrimitive({&verts[i], &verts[i + 1]});
                }
                break;
            case GL_LINE_LOOP:
                for (std::size_t i = 0; i + 1 < count; ++i) {
                    recordPrimitive({&verts[i], &verts[i + 1]});
                }
                if (count > 2) {
                    recordPrimitive({&verts[count - 1], &verts[0]});
                }
                break;
            case GL_TRIANGLES:
                for (std::size_t i = 0; i + 2 < count; i += 3) {
                    recordPrimitive({&verts[i], &verts[i + 1], &verts[i + 2]});
                }
                break;
            case GL_TRIANGLE_STRIP:
                for (std::size_t i = 0; i + 2 < count; ++i) {
                    recordPrimitive({&verts[i], &verts[i + 1], &verts[i + 2]});
                }
                break;
            case GL_TRIANGLE_FAN:
                for (std::size_t i = 1; i + 1 < count; ++i) {
                    recordPrimitive({&verts[0], &verts[i], &verts[i + 1]});
                }
                break;
            case GL_QUADS:
                for (std::size_t i = 0; i + 3 < count; i += 4) {
                    recordPrimitive({&verts[i], &verts[i + 1],
                                     &verts[i + 2], &verts[i + 3]});
                }
                break;
            case GL_QUAD_STRIP:
                for (std::size_t i = 0; i + 3 < count; i += 2) {
                    recordPrimitive({&verts[i], &verts[i + 1],
                                     &verts[i + 3], &verts[i + 2]});
                }
                break;
            case GL_POLYGON:
                if (count >= 3) {
                    float minX = std::numeric_limits<float>::infinity();
                    float minY = std::numeric_limits<float>::infinity();
                    float minZ = std::numeric_limits<float>::infinity();
                    float maxX = -std::numeric_limits<float>::infinity();
                    float maxY = -std::numeric_limits<float>::infinity();
                    float maxZ = -std::numeric_limits<float>::infinity();
                    bool ok = true;
                    for (std::size_t i = 0; i < count; ++i) {
                        const SelectVertex sv = toSelectVertex(verts[i]);
                        if (!sv.ok) {
                            ok = false;
                            break;
                        }
                        minX = std::min(minX, sv.x);
                        minY = std::min(minY, sv.y);
                        minZ = std::min(minZ, sv.z);
                        maxX = std::max(maxX, sv.x);
                        maxY = std::max(maxY, sv.y);
                        maxZ = std::max(maxZ, sv.z);
                    }
                    if (ok &&
                        !(minX > 1.0f || maxX < -1.0f ||
                          minY > 1.0f || maxY < -1.0f ||
                          minZ > 1.0f || maxZ < -1.0f)) {
                        recordSelectHitCompat(depthToUint(minZ),
                                              depthToUint(maxZ));
                    }
                }
                break;
            default:
                break;
        }
    };
    if (impl_->selection.renderMode == GL_SELECT) {
        recordSelectPrimitives(mode, captured.data(), captured.size());
        return;
    }
    if (impl_->frameGraph == nullptr) {
        return;
    }

    // GL_NV_fill_rectangle: a primitive of triangles that the application's
    // vertex shader processes, in the FILL_RECTANGLE_NV mode, is drawn as a
    // drawing command draws it (the CPU vertex route fills each triangle's
    // bounding rectangle, drawArrays): as for a patch above, the client
    // vertex, colour, secondary colour and texture coordinate 0 arrays point
    // at a copy of the vertices for that one draw. A shader that reads other
    // attributes per vertex is refused by name: the copy does not hold them;
    // so is a draw while a vertex array object is bound, whose arrays the
    // drawing command would read in place of the copy.
    {
        const bool trianglePrimitive =
            mode == GL_TRIANGLES || mode == GL_TRIANGLE_STRIP ||
            mode == GL_TRIANGLE_FAN || mode == GL_QUADS ||
            mode == GL_QUAD_STRIP || mode == GL_POLYGON;
        const GLuint rectangleProgramName = impl_->immediateDrawProgramName();
        const GLProgramObject* rectangleProgram = rectangleProgramName != 0
            ? impl_->objects->programs().get(rectangleProgramName)
            : nullptr;
        if (trianglePrimitive && impl_->state->fillRectangleRasterization() &&
            !impl_->state->isEnabled(GL_RASTERIZER_DISCARD) &&
            rectangleProgram != nullptr && rectangleProgram->hasExecutable() &&
            (rectangleProgram->applicationStageBits() & GL_VERTEX_SHADER_BIT) != 0) {
            struct RectangleVertex {
                float position[4];
                float color[4];
                float texcoord[4];
                float secondaryColor[4];
            };
            const bool attributesPerVertex =
                impl_->immediate.captureGenericAttribSnapshots;
            std::vector<RectangleVertex> rectangleVertices(captured.size());
            for (std::size_t i = 0; i < captured.size(); ++i) {
                std::memcpy(rectangleVertices[i].position, captured[i].position,
                            sizeof(rectangleVertices[i].position));
                std::memcpy(rectangleVertices[i].color, captured[i].color,
                            sizeof(rectangleVertices[i].color));
                std::memcpy(rectangleVertices[i].texcoord, captured[i].texcoord,
                            sizeof(rectangleVertices[i].texcoord));
                std::memcpy(rectangleVertices[i].secondaryColor,
                            impl_->fixedFunctionCurrentSecondaryColor,
                            sizeof(rectangleVertices[i].secondaryColor));
            }
            impl_->immediate.vertices.clear();
            impl_->immediate.materialSnapshots.clear();
            impl_->immediate.captureGenericAttribSnapshots = false;
            impl_->immediate.genericAttribSnapshots.clear();
            impl_->immediate.normalSnapshots.clear();
            impl_->immediate.edgeFlags.clear();
            if (attributesPerVertex) {
                appglReportFillRectangleRefusal("immediate-program",
                                                "attributes-per-vertex");
                return;
            }
            if (impl_->state->boundVertexArray() != 0) {
                appglReportFillRectangleRefusal("immediate-program",
                                                "vertex-array-object-bound");
                return;
            }
            const auto savedVertexArray = impl_->legacyVertexArray;
            const auto savedColorArray = impl_->legacyColorArray;
            const auto savedSecondaryColorArray = impl_->legacySecondaryColorArray;
            const auto savedTexCoordArray0 = impl_->legacyTexCoordArrays[0];
            const bool savedCompiling = impl_->displayLists.compiling;
            const GLsizei rectangleStride =
                static_cast<GLsizei>(sizeof(RectangleVertex));
            impl_->legacyVertexArray = {true, 4, GL_FLOAT, rectangleStride,
                                        rectangleVertices.front().position, 0};
            impl_->legacyColorArray = {true, 4, GL_FLOAT, rectangleStride,
                                       rectangleVertices.front().color, 0};
            impl_->legacySecondaryColorArray = {true, 3, GL_FLOAT, rectangleStride,
                                                rectangleVertices.front().secondaryColor, 0};
            impl_->legacyTexCoordArrays[0] = {true, 4, GL_FLOAT, rectangleStride,
                                              rectangleVertices.front().texcoord, 0};
            impl_->displayLists.compiling = false;
            (void)drawArrays(mode, 0,
                             static_cast<GLsizei>(rectangleVertices.size()), 0);
            impl_->displayLists.compiling = savedCompiling;
            impl_->legacyVertexArray = savedVertexArray;
            impl_->legacyColorArray = savedColorArray;
            impl_->legacySecondaryColorArray = savedSecondaryColorArray;
            impl_->legacyTexCoordArrays[0] = savedTexCoordArray0;
            return;
        }
    }

    // A translated immediate draw must land after any queued clear just like
    // the fixed-function path below.
    impl_->ensureDefaultDrawableForViewportExtent();
    impl_->encodePendingWork();

    // A current program, or the vertex program of a bound program pipeline
    // (GL 4.6 compatibility section 7.3): its vertex stage processes the
    // vertices.
    const GLuint immediateProgramName = impl_->immediateDrawProgramName();
    GLProgramObject* immediateProgram = immediateProgramName != 0
        ? impl_->objects->programs().get(immediateProgramName)
        : nullptr;
    const auto& immediateRaster = impl_->state->rasterState();
    const bool immediateProgramUsesVertexID = [&]() {
        if (immediateProgram == nullptr) {
            return false;
        }
        for (GLuint shaderName : immediateProgram->attachedShaders) {
            const GLShaderObject* shader =
                impl_->objects->shaders().get(shaderName);
            if (shader != nullptr &&
                shader->source.find("gl_VertexID") != std::string::npos) {
                return true;
            }
        }
        return false;
    }();
    const bool preserveLogicalVertexIDs =
        immediateProgram != nullptr &&
        immediateProgram->hasExecutable() &&
        immediateProgram->hasTranslatedPipeline &&
        !immediateProgram->hasTessellation &&
        !immediateProgram->gsPresent &&
        immediateProgramUsesVertexID &&
        polygonModesFill(immediateRaster);
    if (preserveLogicalVertexIDs) {
        // The vertices as specified, with each one's snapshot of the
        // attributes the 64-byte vertex does not carry (section 10.7.3).
        using LogicalVertexSnapshot =
            Impl::ImmediateModeCapture::GenericAttribSnapshot;
        std::vector<LogicalVertexSnapshot> currentValueSnapshots;
        const LogicalVertexSnapshot* vertexSnapshots = nullptr;
        if (impl_->immediate.captureGenericAttribSnapshots &&
            impl_->immediate.genericAttribSnapshots.size() == captured.size()) {
            vertexSnapshots = impl_->immediate.genericAttribSnapshots.data();
        } else if (impl_->programReadsImmediateSnapshotInput(
                       immediateProgramName)) {
            currentValueSnapshots.assign(
                captured.size(), impl_->currentImmediateGenericAttribSnapshot());
            vertexSnapshots = currentValueSnapshots.data();
        }
        if (impl_->encodeImmediateTranslatedProgramDraw(
                mode, captured.data(), captured.size(),
                sizeof(Impl::ImmediateModeVertex),
                "glEnd-immediate-logical-vertex-id",
                nullptr,
                0,
                0,
                std::numeric_limits<std::size_t>::max(),
                1,
                0,
                0,
                vertexSnapshots,
                vertexSnapshots != nullptr ? sizeof(LogicalVertexSnapshot) : 0,
                vertexSnapshots != nullptr ? captured.size() : 0,
                nullptr,
                false,
                /*takeBoundPipeline=*/true)) {
            return;
        }
    }

    std::vector<Impl::ImmediateModeVertex> expanded;
    std::vector<Impl::ImmediateModeVertex> screenExpanded;
    std::vector<Impl::ImmediateModeVertex> lineStippleSource;
    GLenum lineStippleMode = 0;
    const bool lineStippleShadowCandidate =
        impl_->state->boundDrawFramebuffer() == 0 &&
        impl_->state->isEnabled(GL_LINE_STIPPLE) &&
        !impl_->state->isEnabled(GL_COLOR_LOGIC_OP) &&
        !impl_->state->isEnabled(GL_DEPTH_TEST) &&
        !impl_->state->isEnabled(GL_STENCIL_TEST) &&
        !impl_->fixedFunctionTextureUnitEnabled(1) &&
        (!impl_->state->isEnabled(GL_TEXTURE_2D) ||
         impl_->state->boundTextureOnUnit(0, GL_TEXTURE_2D) == 0) &&
        (!impl_->state->isEnabled(GL_TEXTURE_3D) ||
         impl_->state->boundTextureOnUnit(0, GL_TEXTURE_3D) == 0) &&
        (!impl_->state->isEnabled(GL_TEXTURE_1D) ||
         impl_->state->boundTextureOnUnit(0, GL_TEXTURE_1D) == 0) &&
        (mode == GL_LINES || mode == GL_LINE_STRIP || mode == GL_LINE_LOOP) &&
        captured.size() > 1;
    if (lineStippleShadowCandidate) {
        lineStippleSource = captured;
        lineStippleMode = mode;
    }
    const Impl::ImmediateModeVertex* drawVerts = captured.data();
    std::size_t drawCount = captured.size();
    using ImmediateGenericAttribSnapshot =
        Impl::ImmediateModeCapture::GenericAttribSnapshot;
    const bool haveCapturedGenericAttribs =
        impl_->immediate.captureGenericAttribSnapshots &&
        impl_->immediate.genericAttribSnapshots.size() == captured.size();
    const ImmediateGenericAttribSnapshot* capturedGenericAttribs =
        haveCapturedGenericAttribs
            ? impl_->immediate.genericAttribSnapshots.data()
            : nullptr;
    const ImmediateGenericAttribSnapshot* drawGenericAttribs =
        capturedGenericAttribs;
    const bool haveCapturedMaterials =
        capturedMaterials.size() == captured.size();
    const Impl::ImmediateModeMaterialSnapshot* drawMaterials =
        haveCapturedMaterials ? capturedMaterials.data() : nullptr;
    using ImmediateNormalSnapshot =
        Impl::ImmediateModeCapture::NormalSnapshot;
    const bool haveCapturedNormals =
        impl_->immediate.normalSnapshots.size() == captured.size();
    const ImmediateNormalSnapshot* capturedNormals =
        haveCapturedNormals
            ? impl_->immediate.normalSnapshots.data()
            : nullptr;
    const ImmediateNormalSnapshot* drawNormals = capturedNormals;
    GLenum drawMode = mode;
    Matrix4 drawMvp = mvp;
    Matrix4 drawClipMvp = clipMvp;
    const bool flat = (impl_->fixedFunctionShadeModel == GL_FLAT);
    // GL 4.6 table 13.2: the provoking vertex is the last vertex of each
    // primitive, or the first under GL_FIRST_VERTEX_CONVENTION.
    const bool provokeFirst =
        impl_->state->provokingVertexMode() == GL_FIRST_VERTEX_CONVENTION;
    auto pv = [&](std::size_t first, std::size_t last) { return provokeFirst ? first : last; };
    // Quads and quad strips follow the convention only where the context exposes
    // QUADS_FOLLOW_PROVOKING_VERTEX_CONVENTION as TRUE; elsewhere they keep the last vertex.
    const bool quadsFollow = appglAdvertiseCompatProfile();
    auto pvq = [&](std::size_t first, std::size_t last) { return (provokeFirst && quadsFollow) ? first : last; };
    std::vector<Impl::ImmediateModeMaterialSnapshot> expandedMaterials;
    std::vector<ImmediateGenericAttribSnapshot> expandedGenericAttribs;
    std::vector<ImmediateNormalSnapshot> expandedNormals;
    // GL 4.6 compatibility sections 12.2 and 13.6: a flat-shaded
    // primitive takes the colour lighting computes at its provoking
    // vertex. For each vertex a primitive emits, the captured vertex
    // whose position and normal lighting reads: the vertex itself, or
    // the provoking vertex under flat shading.
    std::vector<const Impl::ImmediateModeVertex*> expandedLightingSources;
    // GL 2.1 §3.5.4: in GL_LINE polygon mode an edge is rasterised only if
    // the edge flag of the vertex that BEGINS it is true. The flags ride in
    // a vector parallel to `captured`; a vertex with no recorded flag (a
    // path that fed the capture without going through immediateVertex)
    // defaults to a boundary edge, which is the pre-existing behaviour.
    auto edgeFlagAt = [&](std::size_t index) -> bool {
        const auto& flags = impl_->immediate.edgeFlags;
        return index >= flags.size() || flags[index] != 0;
    };
    auto materialAt = [&](std::size_t index) -> const Impl::ImmediateModeMaterialSnapshot* {
        return drawMaterials != nullptr ? &drawMaterials[index] : nullptr;
    };
    auto genericSnapshotFor =
        [&](const Impl::ImmediateModeVertex& vertex)
            -> const ImmediateGenericAttribSnapshot* {
        if (capturedGenericAttribs == nullptr || captured.empty()) {
            return nullptr;
        }
        const auto* base = captured.data();
        const auto* ptr = &vertex;
        if (ptr < base || ptr >= base + captured.size()) {
            return nullptr;
        }
        return &capturedGenericAttribs[
            static_cast<std::size_t>(ptr - base)];
    };
    auto normalSnapshotFor =
        [&](const Impl::ImmediateModeVertex& vertex)
            -> const ImmediateNormalSnapshot* {
        if (capturedNormals == nullptr || captured.empty()) {
            return nullptr;
        }
        const auto* base = captured.data();
        const auto* ptr = &vertex;
        if (ptr < base || ptr >= base + captured.size()) {
            return nullptr;
        }
        return &capturedNormals[static_cast<std::size_t>(ptr - base)];
    };
    auto appendExpandedMaterial =
        [&](const Impl::ImmediateModeMaterialSnapshot* material) {
            if (drawMaterials != nullptr) {
                expandedMaterials.push_back(material != nullptr
                    ? *material
                    : Impl::ImmediateModeMaterialSnapshot{});
            }
        };
    auto appendExpandedGeneric =
        [&](const ImmediateGenericAttribSnapshot* snapshot) {
            if (capturedGenericAttribs != nullptr) {
                expandedGenericAttribs.push_back(
                    snapshot != nullptr
                        ? *snapshot
                        : impl_->currentImmediateGenericAttribSnapshot());
            }
        };
    auto appendExpandedNormal =
        [&](const ImmediateNormalSnapshot* snapshot) {
            if (capturedNormals != nullptr) {
                expandedNormals.push_back(
                    snapshot != nullptr
                        ? *snapshot
                        : impl_->currentImmediateNormalSnapshot());
            }
        };
    auto appendExpandedLightingSource =
        [&](const Impl::ImmediateModeVertex& vertex,
            const Impl::ImmediateModeVertex& provoking) {
            expandedLightingSources.push_back(flat ? &provoking : &vertex);
        };
    auto appendTriangle = [&](const Impl::ImmediateModeVertex& a,
                              const Impl::ImmediateModeVertex& b,
                              const Impl::ImmediateModeVertex& c,
                              const Impl::ImmediateModeVertex& provoking,
                              const Impl::ImmediateModeMaterialSnapshot* ma,
                              const Impl::ImmediateModeMaterialSnapshot* mb,
                              const Impl::ImmediateModeMaterialSnapshot* mc,
                              const Impl::ImmediateModeMaterialSnapshot* mp) {
        Impl::ImmediateModeVertex ta = a;
        Impl::ImmediateModeVertex tb = b;
        Impl::ImmediateModeVertex tc = c;
        const auto* outMa = ma;
        const auto* outMb = mb;
        const auto* outMc = mc;
        const auto* ga = genericSnapshotFor(a);
        const auto* gb = genericSnapshotFor(b);
        const auto* gc = genericSnapshotFor(c);
        const auto* na = normalSnapshotFor(a);
        const auto* nb = normalSnapshotFor(b);
        const auto* nc = normalSnapshotFor(c);
        if (flat) {
            std::memcpy(ta.color, provoking.color, sizeof(ta.color));
            std::memcpy(tb.color, provoking.color, sizeof(tb.color));
            std::memcpy(tc.color, provoking.color, sizeof(tc.color));
            outMa = mp;
            outMb = mp;
            outMc = mp;
        }
        expanded.push_back(ta);
        expanded.push_back(tb);
        expanded.push_back(tc);
        appendExpandedMaterial(outMa);
        appendExpandedMaterial(outMb);
        appendExpandedMaterial(outMc);
        appendExpandedGeneric(ga);
        appendExpandedGeneric(gb);
        appendExpandedGeneric(gc);
        appendExpandedNormal(na);
        appendExpandedNormal(nb);
        appendExpandedNormal(nc);
        appendExpandedLightingSource(a, provoking);
        appendExpandedLightingSource(b, provoking);
        appendExpandedLightingSource(c, provoking);
    };
    auto appendLine = [&](const Impl::ImmediateModeVertex& a,
                          const Impl::ImmediateModeVertex& b,
                          const Impl::ImmediateModeVertex& provoking,
                          const Impl::ImmediateModeMaterialSnapshot* ma,
                          const Impl::ImmediateModeMaterialSnapshot* mb,
                          const Impl::ImmediateModeMaterialSnapshot* mp) {
        Impl::ImmediateModeVertex ta = a;
        Impl::ImmediateModeVertex tb = b;
        const auto* outMa = ma;
        const auto* outMb = mb;
        const auto* ga = genericSnapshotFor(a);
        const auto* gb = genericSnapshotFor(b);
        const auto* na = normalSnapshotFor(a);
        const auto* nb = normalSnapshotFor(b);
        if (flat) {
            std::memcpy(ta.color, provoking.color, sizeof(ta.color));
            std::memcpy(tb.color, provoking.color, sizeof(tb.color));
            outMa = mp;
            outMb = mp;
        }
        expanded.push_back(ta);
        expanded.push_back(tb);
        appendExpandedMaterial(outMa);
        appendExpandedMaterial(outMb);
        appendExpandedGeneric(ga);
        appendExpandedGeneric(gb);
        appendExpandedNormal(na);
        appendExpandedNormal(nb);
        appendExpandedLightingSource(a, provoking);
        appendExpandedLightingSource(b, provoking);
    };
    const auto& rasterStateForPolygonMode = impl_->state->rasterState();
    // Section 14.6.1: a polygon's facing, from the window coordinates of
    // its vertices (object coordinates, which clipMvp takes to clip
    // coordinates).
    auto polygonIsFrontFacing = [&](const Impl::ImmediateModeVertex* verts,
                                    std::size_t count) {
        return appglPolygonFrontFacing(
            clipMvp, rasterStateForPolygonMode.frontFace, count,
            [&](std::size_t i) { return verts[i].position; });
    };
    // Only take the CPU line path when BOTH faces are in GL_LINE mode, so
    // the per-quad facing decision cannot disagree with the decomposition
    // this branch commits to. Mixed FILL/LINE quads keep the existing
    // triangulate-and-let-Metal-wireframe behaviour.
    auto quadsNeedCpuLineDecomposition =
        [&](const std::vector<Impl::ImmediateModeVertex>& verts) {
            return verts.size() >= 4 &&
                   rasterStateForPolygonMode.polygonModeFront == GL_LINE &&
                   rasterStateForPolygonMode.polygonModeBack == GL_LINE;
        };
    auto polygonModeForFace = [&](bool frontFacing) {
        return frontFacing
            ? rasterStateForPolygonMode.polygonModeFront
            : rasterStateForPolygonMode.polygonModeBack;
    };
    auto polygonFaceCulled = [&](bool frontFacing) {
        if (!impl_->state->isEnabled(GL_CULL_FACE)) {
            return false;
        }
        switch (rasterStateForPolygonMode.cullFaceMode) {
            case GL_FRONT:
                return frontFacing;
            case GL_BACK:
                return !frontFacing;
            case GL_FRONT_AND_BACK:
                return true;
            default:
                return false;
        }
    };
    // Section 14.6.1: culling discards a polygon by its facing before it is
    // rasterized. The fixed-function draw below fills every triangle it is
    // given and culls none, so with no program processing the vertices the
    // filled polygons are culled here, each triangle of a strip or a fan as
    // GL forms it and each quadrilateral as a whole; a program's draw is
    // culled where the program route draws it. `corner` holds a polygon's
    // vertices' indices in `captured`, in the polygon's own order.
    const bool cullFilledPolygons =
        immediateProgramName == 0 && impl_->state->isEnabled(GL_CULL_FACE);
    auto filledPolygonCulled = [&](const std::size_t* corner, std::size_t n) {
        if (!cullFilledPolygons) {
            return false;
        }
        return polygonFaceCulled(appglPolygonFrontFacing(
            clipMvp, rasterStateForPolygonMode.frontFace, n,
            [&](std::size_t k) { return captured[corner[k]].position; }));
    };
    // GL 4.6 compatibility sections 10.1.17 and 14.6.4: polygon mode LINE
    // rasterizes the boundary edges of each polygon as line segments and
    // POINT the vertices that begin a boundary edge as points, after the
    // facing test and culling. Each vertex of a single polygon, a separate
    // triangle or a separate quadrilateral carries the edge flag that was
    // current when it was specified, and the edge it begins is a boundary
    // edge when that flag is TRUE; every edge of the triangles of a strip
    // or a fan and of the quadrilaterals of a strip is a boundary edge.
    // The fixed-function draw below fills every triangle it is given, so
    // with no program current a primitive whose two faces share the LINE
    // or the POINT mode is taken apart here, polygon by polygon. Separate
    // quadrilaterals with both faces in LINE mode and single polygons are
    // taken apart in their own cases.
    const GLenum unfilledPolygonMode =
        (immediateProgramName == 0 &&
         rasterStateForPolygonMode.polygonModeFront ==
             rasterStateForPolygonMode.polygonModeBack &&
         (rasterStateForPolygonMode.polygonModeFront == GL_LINE ||
          rasterStateForPolygonMode.polygonModeFront == GL_POINT))
            ? rasterStateForPolygonMode.polygonModeFront
            : GL_FILL;
    // A vertex rasterized as a point; under flat shading it takes the
    // colours of its polygon's provoking vertex (section 13.6).
    auto appendPoint = [&](const Impl::ImmediateModeVertex& a,
                           const Impl::ImmediateModeVertex& provoking,
                           const Impl::ImmediateModeMaterialSnapshot* ma,
                           const Impl::ImmediateModeMaterialSnapshot* mp) {
        Impl::ImmediateModeVertex ta = a;
        const auto* outMa = ma;
        const auto* ga = genericSnapshotFor(a);
        const auto* na = normalSnapshotFor(a);
        if (flat) {
            std::memcpy(ta.color, provoking.color, sizeof(ta.color));
            outMa = mp;
        }
        expanded.push_back(ta);
        appendExpandedMaterial(outMa);
        appendExpandedGeneric(ga);
        appendExpandedNormal(na);
    };
    // One polygon of the primitive: its vertices' indices in `captured`,
    // in the polygon's own order. The polygons of strips and fans take no
    // edge flags.
    auto appendUnfilledPolygon = [&](const std::size_t* corner,
                                     std::size_t n,
                                     std::size_t provoking,
                                     bool useEdgeFlags) {
        Impl::ImmediateModeVertex polygon[4];
        for (std::size_t k = 0; k < n; ++k) {
            polygon[k] = captured[corner[k]];
        }
        if (polygonFaceCulled(polygonIsFrontFacing(polygon, n))) {
            return;
        }
        for (std::size_t k = 0; k < n; ++k) {
            if (useEdgeFlags && !edgeFlagAt(corner[k])) {
                continue;
            }
            if (unfilledPolygonMode == GL_LINE) {
                const std::size_t next = corner[(k + 1) % n];
                appendLine(captured[corner[k]], captured[next],
                           captured[provoking], materialAt(corner[k]),
                           materialAt(next), materialAt(provoking));
            } else {
                appendPoint(captured[corner[k]], captured[provoking],
                            materialAt(corner[k]), materialAt(provoking));
            }
        }
    };
    auto decomposeUnfilledPolygons = [&]() {
        if (unfilledPolygonMode == GL_FILL) {
            return false;
        }
        const std::size_t count = captured.size();
        switch (mode) {
            case GL_TRIANGLES:
                for (std::size_t i = 0; i + 2 < count; i += 3) {
                    const std::size_t corner[3] = {i, i + 1, i + 2};
                    appendUnfilledPolygon(corner, 3, pv(i, i + 2), true);
                }
                break;
            case GL_TRIANGLE_STRIP:
                // Section 10.1.6: every second triangle of a strip takes
                // its first two vertices in swapped order.
                for (std::size_t i = 0; i + 2 < count; ++i) {
                    const bool swapped = (i & 1u) != 0;
                    const std::size_t corner[3] = {swapped ? i + 1 : i,
                                                   swapped ? i : i + 1,
                                                   i + 2};
                    appendUnfilledPolygon(corner, 3, pv(i, i + 2), false);
                }
                break;
            case GL_TRIANGLE_FAN:
                for (std::size_t i = 1; i + 1 < count; ++i) {
                    const std::size_t corner[3] = {0, i, i + 1};
                    appendUnfilledPolygon(corner, 3, pv(i, i + 1), false);
                }
                break;
            case GL_QUADS:
                for (std::size_t i = 0; i + 3 < count; i += 4) {
                    const std::size_t corner[4] = {i, i + 1, i + 2, i + 3};
                    appendUnfilledPolygon(corner, 4, pvq(i, i + 3), true);
                }
                break;
            case GL_QUAD_STRIP:
                // Section 10.1.9: quadrilateral i of a strip has the
                // vertices 2i, 2i + 1, 2i + 3 and 2i + 2, in that order.
                for (std::size_t i = 0; i + 3 < count; i += 2) {
                    const std::size_t corner[4] = {i, i + 1, i + 3, i + 2};
                    appendUnfilledPolygon(corner, 4, pvq(i, i + 3), false);
                }
                break;
            default:
                return false;
        }
        drawVerts = expanded.data();
        if (drawMaterials != nullptr) {
            drawMaterials = expandedMaterials.data();
        }
        drawCount = expanded.size();
        drawMode = unfilledPolygonMode == GL_LINE ? GL_LINES : GL_POINTS;
        return true;
    };
    switch (mode) {
        case GL_TRIANGLES:
            if (decomposeUnfilledPolygons()) {
                break;
            }
            if (flat || cullFilledPolygons) {
                expanded.reserve((captured.size() / 3) * 3);
                for (std::size_t i = 0; i + 2 < captured.size(); i += 3) {
                    const std::size_t corner[3] = {i, i + 1, i + 2};
                    if (filledPolygonCulled(corner, 3)) {
                        continue;
                    }
                    appendTriangle(captured[i + 0], captured[i + 1], captured[i + 2], captured[pv(i, i + 2)],
                                   materialAt(i + 0), materialAt(i + 1), materialAt(i + 2), materialAt(pv(i, i + 2)));
                }
                drawVerts = expanded.data();
                if (drawMaterials != nullptr) {
                    drawMaterials = expandedMaterials.data();
                }
                drawCount = expanded.size();
            }
            drawMode = GL_TRIANGLES;
            break;
        case GL_TRIANGLE_STRIP:
            if (decomposeUnfilledPolygons()) {
                break;
            }
            if (captured.size() >= 3) {
                expanded.reserve((captured.size() - 2) * 3);
                // Section 10.1.6: every second triangle of a strip takes
                // its first two vertices in swapped order, (i + 1, i,
                // i + 2), which is its orientation (the face two-sided
                // lighting, the stencil test and culling take). Such a
                // triangle is listed in the rotation of that order whose
                // first vertex under the first vertex convention, and
                // whose last under the last, is its provoking vertex of
                // table 13.2 (vertex i or i + 2): a program's draw takes
                // its flat outputs, its layer and its viewport from that
                // end of each triangle.
                for (std::size_t i = 0; i + 2 < captured.size(); ++i) {
                    std::size_t a = i;
                    std::size_t b = i + 1;
                    std::size_t c = i + 2;
                    if ((i & 1u) != 0) {
                        if (provokeFirst) {
                            b = i + 2;
                            c = i + 1;
                        } else {
                            a = i + 1;
                            b = i;
                        }
                    }
                    // (a, b, c) is a rotation of the triangle's own order:
                    // the same facing under either convention.
                    const std::size_t corner[3] = {a, b, c};
                    if (filledPolygonCulled(corner, 3)) {
                        continue;
                    }
                    appendTriangle(captured[a], captured[b], captured[c], captured[pv(i, i + 2)],
                                   materialAt(a), materialAt(b), materialAt(c), materialAt(pv(i, i + 2)));
                }
                drawVerts = expanded.data();
                if (drawMaterials != nullptr) {
                    drawMaterials = expandedMaterials.data();
                }
                drawCount = expanded.size();
                drawMode = GL_TRIANGLES;
            }
            break;
        case GL_TRIANGLE_FAN:
            if (decomposeUnfilledPolygons()) {
                break;
            }
            if (captured.size() >= 3) {
                expanded.reserve((captured.size() - 2) * 3);
                for (std::size_t i = 1; i + 1 < captured.size(); ++i) {
                    const std::size_t corner[3] = {0, i, i + 1};
                    if (filledPolygonCulled(corner, 3)) {
                        continue;
                    }
                    appendTriangle(captured[0], captured[i], captured[i + 1], captured[pv(i, i + 1)],
                                   materialAt(0), materialAt(i), materialAt(i + 1), materialAt(pv(i, i + 1)));
                }
                drawVerts = expanded.data();
                if (drawMaterials != nullptr) {
                    drawMaterials = expandedMaterials.data();
                }
                drawCount = expanded.size();
                drawMode = GL_TRIANGLES;
            }
            break;
        case GL_QUADS:
            // GL_LINE polygon mode has to be decomposed on the CPU rather
            // than handed to Metal's MTLTriangleFillModeLines: a quad
            // triangulated into two triangles has an INTERIOR diagonal, and
            // wireframe fill draws it. GL 2.1 §3.5.4 says only the quad's
            // own four edges are boundary edges, and each is drawn only if
            // the edge flag of its starting vertex is set — which is what
            // `spec@!opengl 1.0@gl-1.0-edgeflag-quads` probes.
            if (quadsNeedCpuLineDecomposition(captured)) {
                expanded.reserve((captured.size() / 4) * 8);
                for (std::size_t i = 0; i + 3 < captured.size(); i += 4) {
                    if (polygonFaceCulled(
                            polygonIsFrontFacing(captured.data() + i, 4))) {
                        continue;
                    }
                    for (std::size_t e = 0; e < 4; ++e) {
                        if (!edgeFlagAt(i + e)) {
                            continue;
                        }
                        const std::size_t next = i + ((e + 1) % 4);
                        appendLine(captured[i + e], captured[next],
                                   captured[pvq(i, i + 3)],
                                   materialAt(i + e), materialAt(next),
                                   materialAt(i + 3));
                    }
                }
                drawVerts = expanded.data();
                if (drawMaterials != nullptr) {
                    drawMaterials = expandedMaterials.data();
                }
                drawCount = expanded.size();
                drawMode = GL_LINES;
                break;
            }
            if (decomposeUnfilledPolygons()) {
                break;
            }
            expanded.reserve((captured.size() / 4) * 6);
            for (std::size_t i = 0; i + 3 < captured.size(); i += 4) {
                const std::size_t corner[4] = {i, i + 1, i + 2, i + 3};
                if (filledPolygonCulled(corner, 4)) {
                    continue;
                }
                appendTriangle(captured[i + 0], captured[i + 1], captured[i + 2], captured[pvq(i, i + 3)],
                               materialAt(i + 0), materialAt(i + 1), materialAt(i + 2), materialAt(pvq(i, i + 3)));
                appendTriangle(captured[i + 0], captured[i + 2], captured[i + 3], captured[pvq(i, i + 3)],
                               materialAt(i + 0), materialAt(i + 2), materialAt(i + 3), materialAt(pvq(i, i + 3)));
            }
            drawVerts = expanded.data();
            if (drawMaterials != nullptr) {
                drawMaterials = expandedMaterials.data();
            }
            drawCount = expanded.size();
            drawMode = GL_TRIANGLES;
            break;
        case GL_QUAD_STRIP:
            if (decomposeUnfilledPolygons()) {
                break;
            }
            if (captured.size() >= 4) {
                expanded.reserve(((captured.size() - 2) / 2) * 6);
                for (std::size_t i = 0; i + 3 < captured.size(); i += 2) {
                    // Section 10.1.9: quadrilateral i of a strip has the
                    // vertices 2i, 2i + 1, 2i + 3 and 2i + 2, in that order.
                    const std::size_t corner[4] = {i, i + 1, i + 3, i + 2};
                    if (filledPolygonCulled(corner, 4)) {
                        continue;
                    }
                    appendTriangle(captured[i + 0], captured[i + 1], captured[i + 3], captured[pvq(i, i + 3)],
                                   materialAt(i + 0), materialAt(i + 1), materialAt(i + 3), materialAt(pvq(i, i + 3)));
                    appendTriangle(captured[i + 0], captured[i + 3], captured[i + 2], captured[pvq(i, i + 3)],
                                   materialAt(i + 0), materialAt(i + 3), materialAt(i + 2), materialAt(pvq(i, i + 3)));
                }
                drawVerts = expanded.data();
                if (drawMaterials != nullptr) {
                    drawMaterials = expandedMaterials.data();
                }
                drawCount = expanded.size();
                drawMode = GL_TRIANGLES;
            }
            break;
        case GL_POLYGON:
            if (captured.size() >= 3) {
                const bool frontFacing =
                    polygonIsFrontFacing(captured.data(), captured.size());
                if (polygonFaceCulled(frontFacing)) {
                    drawCount = 0;
                    drawMode = GL_TRIANGLES;
                    break;
                }
                switch (polygonModeForFace(frontFacing)) {
                    case GL_LINE:
                        expanded.reserve(captured.size() * 2);
                        for (std::size_t i = 0; i + 1 < captured.size(); ++i) {
                            if (!edgeFlagAt(i)) {
                                continue;
                            }
                            appendLine(captured[i], captured[i + 1], captured[0],
                                       materialAt(i), materialAt(i + 1), materialAt(0));
                        }
                        if (edgeFlagAt(captured.size() - 1)) {
                            appendLine(captured.back(), captured.front(), captured[0],
                                       materialAt(captured.size() - 1), materialAt(0), materialAt(0));
                        }
                        drawVerts = expanded.data();
                        if (drawMaterials != nullptr) {
                            drawMaterials = expandedMaterials.data();
                        }
                        drawCount = expanded.size();
                        drawMode = GL_LINES;
                        break;
                    case GL_POINT:
                        // Section 14.6.4: the vertices that begin a
                        // boundary edge are rasterized as points.
                        expanded.reserve(captured.size());
                        for (std::size_t i = 0; i < captured.size(); ++i) {
                            if (!edgeFlagAt(i)) {
                                continue;
                            }
                            appendPoint(captured[i], captured[0],
                                        materialAt(i), materialAt(0));
                        }
                        drawVerts = expanded.data();
                        if (drawMaterials != nullptr) {
                            drawMaterials = expandedMaterials.data();
                        }
                        drawCount = expanded.size();
                        drawMode = GL_POINTS;
                        break;
                    case GL_FILL:
                    default:
                        expanded.reserve((captured.size() - 2) * 3);
                        for (std::size_t i = 1; i + 1 < captured.size(); ++i) {
                            appendTriangle(captured[0], captured[i], captured[i + 1], captured[0],
                                           materialAt(0), materialAt(i), materialAt(i + 1), materialAt(0));
                        }
                        drawVerts = expanded.data();
                        if (drawMaterials != nullptr) {
                            drawMaterials = expandedMaterials.data();
                        }
                        drawCount = expanded.size();
                        drawMode = GL_TRIANGLES;
                        break;
                }
            }
            break;
        case GL_LINES:
            if (flat) {
                expanded.reserve((captured.size() / 2) * 2);
                for (std::size_t i = 0; i + 1 < captured.size(); i += 2) {
                    appendLine(captured[i], captured[i + 1], captured[pv(i, i + 1)],
                               materialAt(i), materialAt(i + 1), materialAt(pv(i, i + 1)));
                }
                drawVerts = expanded.data();
                if (drawMaterials != nullptr) {
                    drawMaterials = expandedMaterials.data();
                }
                drawCount = expanded.size();
            }
            drawMode = GL_LINES;
            break;
        case GL_LINE_STRIP:
            if (flat && captured.size() >= 2) {
                expanded.reserve((captured.size() - 1) * 2);
                for (std::size_t i = 0; i + 1 < captured.size(); ++i) {
                    appendLine(captured[i], captured[i + 1], captured[pv(i, i + 1)],
                               materialAt(i), materialAt(i + 1), materialAt(pv(i, i + 1)));
                }
                drawVerts = expanded.data();
                if (drawMaterials != nullptr) {
                    drawMaterials = expandedMaterials.data();
                }
                drawCount = expanded.size();
                drawMode = GL_LINES;
            }
            break;
        case GL_LINE_LOOP:
            if (captured.size() >= 2) {
                expanded.reserve(captured.size() * 2);
                for (std::size_t i = 0; i + 1 < captured.size(); ++i) {
                    appendLine(captured[i], captured[i + 1], captured[pv(i, i + 1)],
                               materialAt(i), materialAt(i + 1), materialAt(pv(i, i + 1)));
                }
                appendLine(captured.back(), captured.front(), provokeFirst ? captured.back() : captured.front(),
                           materialAt(captured.size() - 1), materialAt(0), materialAt(provokeFirst ? captured.size() - 1 : 0));
                drawVerts = expanded.data();
                if (drawMaterials != nullptr) {
                    drawMaterials = expandedMaterials.data();
                }
                drawCount = expanded.size();
                drawMode = GL_LINES;
            }
            break;
        default:
            break;
    }
    if (capturedGenericAttribs != nullptr) {
        if (drawVerts == captured.data()) {
            drawGenericAttribs = capturedGenericAttribs;
        } else if (drawVerts == expanded.data() &&
                   expandedGenericAttribs.size() == expanded.size()) {
            drawGenericAttribs = expandedGenericAttribs.data();
        } else {
            drawGenericAttribs = nullptr;
        }
    }
    if (capturedNormals != nullptr) {
        if (drawVerts == captured.data()) {
            drawNormals = capturedNormals;
        } else if (drawVerts == expanded.data() &&
                   expandedNormals.size() == expanded.size()) {
            drawNormals = expandedNormals.data();
        } else {
            drawNormals = nullptr;
        }
    }
    const Impl::ImmediateModeVertex* const* drawLightingSources =
        drawVerts == expanded.data() &&
                expandedLightingSources.size() == expanded.size()
            ? expandedLightingSources.data()
            : nullptr;
    std::vector<Impl::ImmediateModeVertex> fixedFunctionVertices;
    // User clip planes clip the primitives below by their eye coordinates,
    // which only fixed-function vertex processing produces. With a vertex
    // shader active they are not computed (GL 4.6 compatibility profile,
    // section 13.7; GL 2.1, section 2.12): the planes test gl_ClipVertex, or
    // gl_Position when the shader writes neither clip output (GLSL 1.30,
    // section 7.1), and the program carries that test to the rasterizer as
    // clip distances. A shader need not relate its position to modelview *
    // vertex, so clipping here would cut against planes in a space the
    // primitive is not in.
    const bool vertexShaderActive =
        immediateProgram != nullptr &&
        immediateProgram->hasExecutable() &&
        (immediateProgram->linkedStageBits & GL_VERTEX_SHADER_BIT) != 0;
    // The application's own vertex shader: a vertex stage the link
    // synthesized for a program without one is fixed-function vertex
    // processing (GL 4.6 compatibility section 14.4 sizes and replaces the
    // coordinates of the points it processes).
    const bool applicationVertexShaderActive =
        immediateProgram != nullptr &&
        immediateProgram->hasExecutable() &&
        (immediateProgram->applicationStageBits() & GL_VERTEX_SHADER_BIT) != 0;
    auto triangleFrontFacing = [&](const Impl::ImmediateModeVertex& a,
                                   const Impl::ImmediateModeVertex& b,
                                   const Impl::ImmediateModeVertex& c) {
        const Impl::ImmediateModeVertex tri[3] = {a, b, c};
        return polygonIsFrontFacing(tri, 3);
    };
    // Vertex processing is fixed-function with no program current and no
    // program pipeline bound, and with a current program whose executable has
    // no programmable stage (an empty program linked in the compatibility
    // profile; a current program takes precedence over a bound pipeline). Its
    // colours are clamped then (GL 4.6 compatibility section 13.1).
    const bool fixedFunctionClampVertexColor = [&]() {
        const GLuint clampProgramName = impl_->state->currentProgram();
        if (clampProgramName == 0) {
            return impl_->state->currentProgramPipeline() == 0 &&
                   impl_->vertexColorClampActive();
        }
        const GLProgramObject* clampProgram =
            impl_->objects->programs().get(clampProgramName);
        return clampProgram != nullptr && clampProgram->hasExecutable() &&
               clampProgram->linkedStageBits == 0 &&
               impl_->vertexColorClampActive();
    }();
    // GL 4.6 compatibility section 16.4: the fog blend clamps the fragment
    // colour and the fog colour to [0, 1] only when fragment colour clamping
    // is in effect.
    const bool fixedFunctionClampFogBlend = impl_->fragmentColorClampActive();
    // GL 4.6 compatibility section 12.2.1.1: lighting is computed in eye
    // coordinates, in the frame of this primitive's model-view matrix.
    const Impl::FixedFunctionLightingFrame lightingFrame =
        impl_->state->isEnabled(GL_LIGHTING)
            ? impl_->fixedFunctionLightingFrame()
            : Impl::FixedFunctionLightingFrame{};
    auto applyCompatVertexState = [&](Impl::ImmediateModeVertex v,
                                      bool frontFacing,
                                      const Impl::ImmediateModeMaterialSnapshot* materialSnapshot,
                                      const ImmediateNormalSnapshot* normalSnapshot,
                                      const Impl::ImmediateModeVertex* lightingSource) {
        const auto currentNormal = [&]() {
            ImmediateNormalSnapshot normal =
                normalSnapshot != nullptr
                    ? *normalSnapshot
                    : impl_->currentImmediateNormalSnapshot();
            const float len = std::sqrt(
                normal[0] * normal[0] +
                normal[1] * normal[1] +
                normal[2] * normal[2]);
            if (len > 0.0f) {
                normal[0] /= len;
                normal[1] /= len;
                normal[2] /= len;
            } else {
                normal = {0.0f, 0.0f, 1.0f};
            }
            return normal;
        };
        const auto sphereMapCoord = [&](std::size_t index) {
            const ImmediateNormalSnapshot normal = currentNormal();
            float ux = -v.position[0];
            float uy = -v.position[1];
            float uz = -v.position[2];
            const float ulen = std::sqrt(ux * ux + uy * uy + uz * uz);
            if (ulen > 0.0f) {
                ux /= ulen;
                uy /= ulen;
                uz /= ulen;
            } else {
                ux = 0.0f;
                uy = 0.0f;
                uz = 1.0f;
            }
            const float ndotu =
                normal[0] * ux + normal[1] * uy + normal[2] * uz;
            const float rx = ux - 2.0f * normal[0] * ndotu;
            const float ry = uy - 2.0f * normal[1] * ndotu;
            const float rz = uz - 2.0f * normal[2] * ndotu;
            const float m = 2.0f * std::sqrt(
                rx * rx + ry * ry + (rz + 1.0f) * (rz + 1.0f));
            if (m <= 0.0f) {
                return 0.5f;
            }
            return (index == 0 ? rx : ry) / m + 0.5f;
        };
        // Texture coordinate generation is per-unit state: a unit's own
        // enables and planes produce that unit's coordinate set.
        const auto applyTexGenCoord = [&](GLuint unit,
                                          GLenum cap,
                                          std::size_t index) {
            if (!impl_->state->isTextureEnableIndexed(cap, unit) ||
                index >= 2) {
                return;
            }
            const auto& coord = impl_->texGenUnits[unit][index];
            float* texcoord = unit == 1u ? v.texcoord1 : v.texcoord;
            if (coord.mode == GL_SPHERE_MAP) {
                texcoord[index] = sphereMapCoord(index);
                return;
            }
            const float* plane = coord.mode == GL_OBJECT_LINEAR
                ? coord.objectPlane
                : coord.eyePlane;
            texcoord[index] =
                plane[0] * v.position[0] +
                plane[1] * v.position[1] +
                plane[2] * v.position[2] +
                plane[3] * v.position[3];
        };
        for (GLuint unit = 0; unit < 2u; ++unit) {
            applyTexGenCoord(unit, GL_TEXTURE_GEN_S, 0);
            applyTexGenCoord(unit, GL_TEXTURE_GEN_T, 1);
        }

        if (impl_->state->isEnabled(GL_LIGHTING)) {
            const bool useBackMaterial = impl_->lighting.twoSide && !frontFacing;
            const auto& liveMaterial = useBackMaterial
                ? impl_->material.back
                : impl_->material.front;
            Impl::FixedFunctionMaterial capturedMaterial;
            const auto* materialPtr = &liveMaterial;
            if (materialSnapshot != nullptr && materialSnapshot->valid) {
                const auto copy4 = [](float* dst, const float* src) {
                    std::memcpy(dst, src, sizeof(float) * 4);
                };
                if (useBackMaterial) {
                    copy4(capturedMaterial.ambient, materialSnapshot->backAmbient);
                    copy4(capturedMaterial.diffuse, materialSnapshot->backDiffuse);
                    copy4(capturedMaterial.specular, materialSnapshot->backSpecular);
                    copy4(capturedMaterial.emission, materialSnapshot->backEmission);
                    capturedMaterial.shininess = materialSnapshot->backShininess;
                } else {
                    copy4(capturedMaterial.ambient, materialSnapshot->frontAmbient);
                    copy4(capturedMaterial.diffuse, materialSnapshot->frontDiffuse);
                    copy4(capturedMaterial.specular, materialSnapshot->frontSpecular);
                    copy4(capturedMaterial.emission, materialSnapshot->frontEmission);
                    capturedMaterial.shininess = materialSnapshot->frontShininess;
                }
                materialPtr = &capturedMaterial;
            }
            // Section 12.2.3: with COLOR_MATERIAL enabled the material
            // properties ColorMaterial names take the vertex's colour,
            // for the faces it names.
            Impl::FixedFunctionMaterial material = *materialPtr;
            impl_->applyFixedFunctionColorMaterial(
                material, useBackMaterial, v.color);
            // Section 12.2.1.1: the colour is computed from the position
            // and the normal of the vertex the primitive takes its colour
            // from (the provoking vertex under flat shading, section
            // 13.6); the back colour of two-sided lighting uses the back
            // material and -n.
            const Impl::ImmediateModeVertex& litVertex =
                lightingSource != nullptr ? *lightingSource : v;
            const ImmediateNormalSnapshot* litNormal =
                lightingSource != nullptr ? normalSnapshotFor(*lightingSource)
                                          : normalSnapshot;
            const ImmediateNormalSnapshot objectNormal =
                litNormal != nullptr ? *litNormal
                                     : impl_->currentImmediateNormalSnapshot();
            std::array<float, 3> eyeNormal = impl_->fixedFunctionEyeNormal(
                lightingFrame, objectNormal.data());
            if (useBackMaterial) {
                for (float& component : eyeNormal) {
                    component = -component;
                }
            }
            float out[4] = {};
            impl_->fixedFunctionLightVertex(
                lightingFrame, litVertex.position, eyeNormal, material, out);
            for (int c = 0; c < 4; ++c) {
                v.color[c] = std::clamp(out[c], 0.0f, 1.0f);
            }
        }
        // Section 13.1: the vertex colour clamp acts on the colour lighting
        // produced, before the colour reaches fog.
        if (fixedFunctionClampVertexColor) {
            impl_->applyVertexColorClamp(v.color);
        }
        if (impl_->state->isEnabled(GL_FOG)) {
            if (fixedFunctionClampFogBlend) {
                for (int c = 0; c < 4; ++c) {
                    v.color[c] = std::clamp(v.color[c], 0.0f, 1.0f);
                }
            }
            // Section 16.4: c is the fog coordinate the vertex took when
            // it was specified (section 10.2.2) when the fog source is
            // FOG_COORD, else the vertex's distance from the eye.
            const float z = impl_->fog.coordSource == GL_FOG_COORD
                ? (normalSnapshot != nullptr
                       ? (*normalSnapshot)[3]
                       : impl_->fixedFunctionCurrentFogCoord)
                : impl_->fixedFunctionFogEyeDistance(v.position);
            float factor = 1.0f;
            switch (impl_->fog.mode) {
                case GL_LINEAR:
                    if (impl_->fog.end != impl_->fog.start) {
                        factor = (impl_->fog.end - z) /
                            (impl_->fog.end - impl_->fog.start);
                    }
                    break;
                case GL_EXP:
                    factor = std::exp(-(impl_->fog.density * z));
                    break;
                case GL_EXP2: {
                    const float d = impl_->fog.density * z;
                    factor = std::exp(-(d * d));
                    break;
                }
                default:
                    break;
            }
            factor = std::clamp(factor, 0.0f, 1.0f);
            for (int c = 0; c < 3; ++c) {
                const float fogColor = fixedFunctionClampFogBlend
                    ? std::clamp(impl_->fog.color[c], 0.0f, 1.0f)
                    : impl_->fog.color[c];
                v.color[c] = factor * v.color[c] + (1.0f - factor) * fogColor;
            }
        }
        return v;
    };
    // Under a vertex shader an enabled plane is no reason to rebuild the
    // vertices here: the rebuild also drops the per-vertex generic
    // attribute values the shader reads.
    const bool anyCompatClipPlaneEnabled = !vertexShaderActive && [&]() {
        for (GLenum plane = GL_CLIP_PLANE0; plane <= GL_CLIP_PLANE7; ++plane) {
            if (impl_->state->isEnabled(plane)) {
                return true;
            }
        }
        return false;
    }();
    // GL 4.6 compatibility chapter 12: lighting, the fog applied here and
    // texture coordinate generation are fixed-function vertex operations,
    // performed only without programmable vertex processing. The vertex
    // stage the link synthesizes for a program without one is
    // fixed-function processing, so a program with only a fragment shader
    // keeps them; an application's vertex shader reads the vertices' own
    // colours and coordinates (and the rebuild would also drop the
    // per-vertex generic attribute values it reads).
    const bool fixedFunctionVertexOperations =
        !applicationVertexShaderActive &&
        (impl_->state->isEnabled(GL_LIGHTING) ||
         impl_->state->isEnabled(GL_FOG) ||
         impl_->state->isEnabled(GL_TEXTURE_GEN_S) ||
         impl_->state->isEnabled(GL_TEXTURE_GEN_T));
    const bool needsCompatVertexState =
        fixedFunctionClampVertexColor ||
        fixedFunctionVertexOperations ||
        anyCompatClipPlaneEnabled;
    // Set when the enabled client-defined clip planes clipped the vertices
    // below: the copies of the window this function paints then decline the
    // draw, or paint the clipped segments.
    bool userClipApplied = false;
    if (needsCompatVertexState && drawVerts != nullptr && drawCount > 0) {
        fixedFunctionVertices.reserve(drawCount);
        if (drawMode == GL_TRIANGLES) {
            for (std::size_t i = 0; i + 2 < drawCount; i += 3) {
                const auto& a = drawVerts[i + 0];
                const auto& b = drawVerts[i + 1];
                const auto& c = drawVerts[i + 2];
                const bool frontFacing = triangleFrontFacing(a, b, c);
                fixedFunctionVertices.push_back(applyCompatVertexState(
                    a, frontFacing,
                    drawMaterials != nullptr ? &drawMaterials[i + 0] : nullptr,
                    drawNormals != nullptr ? &drawNormals[i + 0] : nullptr,
                    drawLightingSources != nullptr ? drawLightingSources[i + 0] : nullptr));
                fixedFunctionVertices.push_back(applyCompatVertexState(
                    b, frontFacing,
                    drawMaterials != nullptr ? &drawMaterials[i + 1] : nullptr,
                    drawNormals != nullptr ? &drawNormals[i + 1] : nullptr,
                    drawLightingSources != nullptr ? drawLightingSources[i + 1] : nullptr));
                fixedFunctionVertices.push_back(applyCompatVertexState(
                    c, frontFacing,
                    drawMaterials != nullptr ? &drawMaterials[i + 2] : nullptr,
                    drawNormals != nullptr ? &drawNormals[i + 2] : nullptr,
                    drawLightingSources != nullptr ? drawLightingSources[i + 2] : nullptr));
            }
        } else {
            for (std::size_t i = 0; i < drawCount; ++i) {
                fixedFunctionVertices.push_back(applyCompatVertexState(
                    drawVerts[i], true,
                    drawMaterials != nullptr ? &drawMaterials[i] : nullptr,
                    drawNormals != nullptr ? &drawNormals[i] : nullptr,
                    drawLightingSources != nullptr ? drawLightingSources[i] : nullptr));
            }
        }
        // GL 4.6 compatibility sections 13.7 and 13.7.1: the enabled
        // client-defined clip planes clip each primitive after lighting,
        // clamping and flatshading. A triangle is clipped as a polygon (its
        // facing, taken above, is the clipped polygon's), the segments of a
        // strip or a loop one by one, and a point outside is discarded; a
        // vertex the clip makes takes the colours and texture coordinates
        // interpolated at the cut, so a flatshaded primitive keeps its
        // provoking vertex's colours. The vertices of any other mode are kept
        // or discarded one by one.
        if (anyCompatClipPlaneEnabled) {
            std::array<std::array<double, 4>, 8> userClipPlanes{};
            const std::size_t userClipPlaneCount =
                impl_->fixedFunctionUserClipPlanes(userClipPlanes);
            if (userClipPlaneCount != 0) {
                std::vector<Impl::ImmediateModeVertex> clipTriangles;
                std::vector<Impl::ImmediateModeVertex> clipSegments;
                std::vector<Impl::ImmediateModeVertex> clipPoints;
                if (drawMode == GL_TRIANGLES) {
                    clipTriangles.swap(fixedFunctionVertices);
                } else if (drawMode == GL_LINES) {
                    clipSegments.swap(fixedFunctionVertices);
                } else if (drawMode == GL_LINE_STRIP) {
                    clipSegments.reserve(fixedFunctionVertices.size() * 2);
                    for (std::size_t i = 0; i + 1 < fixedFunctionVertices.size(); ++i) {
                        clipSegments.push_back(fixedFunctionVertices[i]);
                        clipSegments.push_back(fixedFunctionVertices[i + 1]);
                    }
                    fixedFunctionVertices.clear();
                    drawMode = GL_LINES;
                } else {
                    clipPoints.swap(fixedFunctionVertices);
                }
                impl_->clipFixedFunctionPrimitives(userClipPlanes,
                                                   userClipPlaneCount,
                                                   clipTriangles,
                                                   clipSegments, clipPoints);
                fixedFunctionVertices.swap(
                    drawMode == GL_TRIANGLES ? clipTriangles
                    : drawMode == GL_LINES   ? clipSegments
                                             : clipPoints);
                userClipApplied = true;
            }
        }
        drawVerts = fixedFunctionVertices.data();
        drawCount = fixedFunctionVertices.size();
        drawGenericAttribs = nullptr;
        drawNormals = nullptr;
    }
    // GL_NV_fill_rectangle: with no vertex shader of the application, the
    // triangles of a primitive in the FILL_RECTANGLE_NV mode are drawn as
    // their bounding rectangles (a vertex shader's draw took the drawing
    // command's route above). In that mode the clip above culled each
    // triangle a plane would cut.
    std::vector<Impl::ImmediateModeVertex> fillRectangleVertices;
    bool fillRectanglesFormed = false;
    if (drawMode == GL_TRIANGLES && drawVerts != nullptr && drawCount >= 3 &&
        !applicationVertexShaderActive &&
        impl_->state->fillRectangleRasterization()) {
        const std::size_t culled = appglFillRectangleFixedFunctionTriangles(
            drawVerts, drawCount, drawClipMvp,
            impl_->state->clipDepthMode() == GL_ZERO_TO_ONE,
            impl_->state->isEnabled(GL_DEPTH_CLAMP) ||
                impl_->state->isEnabled(GL_DEPTH_CLAMP_NEAR_AMD),
            impl_->state->isEnabled(GL_DEPTH_CLAMP) ||
                impl_->state->isEnabled(GL_DEPTH_CLAMP_FAR_AMD),
            fillRectangleVertices);
        appglTraceFillRectangle("fixed-function-immediate", drawCount / 3,
                                fillRectangleVertices.size() / 6, culled);
        drawVerts = fillRectangleVertices.data();
        drawCount = fillRectangleVertices.size();
        drawGenericAttribs = nullptr;
        drawNormals = nullptr;
        if (drawCount == 0) {
            return;
        }
        fillRectanglesFormed = true;
    }
    const GLenum polygonOffsetPrimitiveMode = drawMode;
    const bool polygonOffsetEnabledForBatch =
        (polygonOffsetPrimitiveMode == GL_TRIANGLES &&
         impl_->state->isEnabled(GL_POLYGON_OFFSET_FILL)) ||
        ((polygonOffsetPrimitiveMode == GL_LINES ||
          polygonOffsetPrimitiveMode == GL_LINE_STRIP) &&
         impl_->state->isEnabled(GL_POLYGON_OFFSET_LINE)) ||
        (polygonOffsetPrimitiveMode == GL_POINTS &&
         impl_->state->isEnabled(GL_POLYGON_OFFSET_POINT));
    std::vector<Impl::ImmediateModeVertex> logicOpLineSource;
    GLenum logicOpLineMode = 0;
    const bool logicOpLineShadowCandidate =
        impl_->state->boundDrawFramebuffer() == 0 &&
        impl_->state->isEnabled(GL_COLOR_LOGIC_OP) &&
        impl_->fixedFunctionLogicOp == GL_XOR &&
        !impl_->state->isEnabled(GL_BLEND) &&
        !impl_->state->isEnabled(GL_DEPTH_TEST) &&
        !impl_->state->isEnabled(GL_STENCIL_TEST) &&
        !impl_->fixedFunctionTextureUnitEnabled(1) &&
        (!impl_->state->isEnabled(GL_TEXTURE_2D) ||
         impl_->state->boundTextureOnUnit(0, GL_TEXTURE_2D) == 0) &&
        (!impl_->state->isEnabled(GL_TEXTURE_3D) ||
         impl_->state->boundTextureOnUnit(0, GL_TEXTURE_3D) == 0) &&
        (!impl_->state->isEnabled(GL_TEXTURE_1D) ||
         impl_->state->boundTextureOnUnit(0, GL_TEXTURE_1D) == 0) &&
        drawVerts != nullptr &&
        drawCount > 1 &&
        (drawMode == GL_LINES || drawMode == GL_LINE_STRIP);
    if (logicOpLineShadowCandidate) {
        logicOpLineSource.assign(drawVerts, drawVerts + drawCount);
        logicOpLineMode = drawMode;
    }
    // The stipple copy paints what the clip above kept: the clipped
    // segments, two vertices each, in the primitive's order.
    bool lineStippleSegmentsClipped = false;
    if (userClipApplied && !lineStippleSource.empty()) {
        if (drawMode == GL_LINES && drawVerts != nullptr) {
            lineStippleSource.assign(drawVerts, drawVerts + drawCount);
        } else {
            lineStippleSource.clear();
        }
        lineStippleSegmentsClipped = true;
    }
    // GL 4.6 compatibility section 14.4: while the application's vertex
    // shader is active a point is rasterized as a point, of the size
    // PointSize sets or, in program point size mode, of the size the
    // shader writes, clamped to the implementation's point size range;
    // its fragments read the point sprite coordinates in gl_PointCoord
    // and, for the coordinate sets whose COORD_REPLACE is TRUE while
    // POINT_SPRITE is enabled, in gl_TexCoord (section 14.4.1). The
    // vertices go to the program as points, transformed by the current
    // matrices, at the size PointSize sets or, for a vertex shader that
    // writes its own size in program point size mode, the size it writes
    // (the translated vertex function clamps it to the range). A program
    // the translated route does not take, and a vertex shader that writes
    // its own size outside program point size mode, keep the squares
    // below, of PointSize.
    if (drawMode == GL_POINTS && drawVerts != nullptr && drawCount > 0 &&
        applicationVertexShaderActive &&
        immediateProgram->hasTranslatedPipeline &&
        !immediateProgram->hasTessellation &&
        !immediateProgram->gsPresent &&
        (impl_->state->isEnabled(GL_PROGRAM_POINT_SIZE) ||
         immediateProgram->vertexMSL.find("[[point_size]]") == std::string::npos)) {
        std::vector<ImmediateGenericAttribSnapshot> pointCurrentValues;
        const ImmediateGenericAttribSnapshot* pointSnapshots = drawGenericAttribs;
        if (pointSnapshots == nullptr &&
            impl_->programReadsImmediateSnapshotInput(immediateProgramName)) {
            pointCurrentValues.assign(
                drawCount, impl_->currentImmediateGenericAttribSnapshot());
            pointSnapshots = pointCurrentValues.data();
        }
        impl_->immediateTranslatedDrawHoldsNoPolygons = true;
        const bool drawnAsPoints = impl_->encodeImmediateTranslatedProgramDraw(
            GL_POINTS,
            drawVerts,
            drawCount,
            sizeof(Impl::ImmediateModeVertex),
            "glEnd-immediate-points",
            nullptr,
            0,
            0,
            std::numeric_limits<std::size_t>::max(),
            1,
            0,
            0,
            pointSnapshots,
            pointSnapshots != nullptr
                ? sizeof(ImmediateGenericAttribSnapshot)
                : 0,
            pointSnapshots != nullptr ? drawCount : 0,
            nullptr,
            false,
            /*takeBoundPipeline=*/true);
        impl_->immediateTranslatedDrawHoldsNoPolygons = false;
        appglTracePointDraw("program-points", "glEnd", drawCount, 0u,
                            impl_->state->rasterState().pointSize,
                            drawnAsPoints);
        if (drawnAsPoints) {
            return;
        }
    }
    if ((drawMode == GL_POINTS || drawMode == GL_LINES || drawMode == GL_LINE_STRIP) &&
        drawVerts != nullptr && drawCount > 0) {
        const auto& vp = impl_->state->viewport();
        const float viewportWidth = static_cast<float>(std::max<GLsizei>(1, vp.width));
        const float viewportHeight = static_cast<float>(std::max<GLsizei>(1, vp.height));
        const auto& raster = impl_->state->rasterState();
        const float pointSize = std::max(1.0f, raster.pointSize);
        const float lineWidth = std::max(1.0f, raster.lineWidth);
        const bool nativeSmoothLineCoverage =
            impl_->state->isEnabled(GL_LINE_SMOOTH) && lineWidth <= 1.0f;

        struct ClipVertex {
            Impl::ImmediateModeVertex v;
            float x = 0.0f;
            float y = 0.0f;
            float z = 0.0f;
            bool ok = false;
        };

        auto toClip = [&](const Impl::ImmediateModeVertex& src) {
            ClipVertex out;
            out.v = src;
            float clip[4] = {};
            for (int row = 0; row < 4; ++row) {
                clip[row] =
                    clipMvp.m[0 * 4 + row] * src.position[0] +
                    clipMvp.m[1 * 4 + row] * src.position[1] +
                    clipMvp.m[2 * 4 + row] * src.position[2] +
                    clipMvp.m[3 * 4 + row] * src.position[3];
            }
            if (clip[3] == 0.0f || !std::isfinite(clip[0]) ||
                !std::isfinite(clip[1]) || !std::isfinite(clip[2]) ||
                !std::isfinite(clip[3])) {
                return out;
            }
            const float invW = 1.0f / clip[3];
            out.x = clip[0] * invW;
            out.y = clip[1] * invW;
            out.z = clip[2] * invW;
            out.ok = true;
            return out;
        };
        auto makeClipVertex = [](const ClipVertex& src, float x, float y) {
            Impl::ImmediateModeVertex out = src.v;
            out.position[0] = x;
            out.position[1] = y;
            out.position[2] = src.z;
            out.position[3] = 1.0f;
            return out;
        };
        auto appendPointQuad = [&](const Impl::ImmediateModeVertex& src) {
            const ClipVertex c = toClip(src);
            if (!c.ok) return;
            const float hx = pointSize / viewportWidth;
            const float hy = pointSize / viewportHeight;
            const auto a = makeClipVertex(c, c.x - hx, c.y - hy);
            const auto b = makeClipVertex(c, c.x + hx, c.y - hy);
            const auto d = makeClipVertex(c, c.x - hx, c.y + hy);
            const auto e = makeClipVertex(c, c.x + hx, c.y + hy);
            screenExpanded.push_back(a);
            screenExpanded.push_back(b);
            screenExpanded.push_back(e);
            screenExpanded.push_back(a);
            screenExpanded.push_back(e);
            screenExpanded.push_back(d);
        };
        // A point is drawn as a square of its size (GL 4.6 compatibility
        // section 14.4). While the fixed-function vertex stage processes
        // it and POINT_SPRITE is enabled, the corners carry the point
        // sprite coordinates (section 14.4.1) in the coordinate sets whose
        // COORD_REPLACE is TRUE; under the application's vertex shader the
        // square keeps the vertex's own coordinates.
        const std::uint8_t spriteUnits = applicationVertexShaderActive
            ? std::uint8_t{0u}
            : impl_->pointSpriteExpansionUnits();
        // A point of size 1 in the default state, with one sample, takes the
        // pixel the truncation names (appglMoveUnitPointOffPixelEdges).
        const bool truncatedUnitPoints =
            !impl_->state->isEnabled(GL_POINT_SPRITE) &&
            !impl_->state->isEnabled(GL_POINT_SMOOTH) &&
            drawFramebufferSampleCount() <= 1;
        const bool upperLeftPoints = impl_->state->clipOrigin() == GL_UPPER_LEFT;
        float firstSpriteSize = 0.0f;
        auto appendSpritePointQuad = [&](const Impl::ImmediateModeVertex& src) {
            const ClipVertex c = toClip(src);
            if (!c.ok) return;
            const float spriteSize = applicationVertexShaderActive
                ? pointSize
                : impl_->fixedFunctionDerivedPointSize(src.position);
            if (firstSpriteSize == 0.0f) {
                firstSpriteSize = spriteSize;
            }
            float cx = c.x;
            float cy = c.y;
            if (truncatedUnitPoints && spriteSize == 1.0f) {
                appglMoveUnitPointOffPixelEdges(cx, cy, vp.x, vp.y, vp.width,
                                                vp.height, upperLeftPoints);
            }
            const float hx = spriteSize / viewportWidth;
            const float hy = spriteSize / viewportHeight;
            auto a = makeClipVertex(c, cx - hx, cy - hy);
            auto b = makeClipVertex(c, cx + hx, cy - hy);
            auto d = makeClipVertex(c, cx - hx, cy + hy);
            auto e = makeClipVertex(c, cx + hx, cy + hy);
            if (spriteUnits != 0u) {
                impl_->applyPointSpriteCorner(a, false, false, spriteUnits);
                impl_->applyPointSpriteCorner(b, true, false, spriteUnits);
                impl_->applyPointSpriteCorner(d, false, true, spriteUnits);
                impl_->applyPointSpriteCorner(e, true, true, spriteUnits);
            }
            screenExpanded.push_back(a);
            screenExpanded.push_back(b);
            screenExpanded.push_back(e);
            screenExpanded.push_back(a);
            screenExpanded.push_back(e);
            screenExpanded.push_back(d);
        };
        auto appendLineQuad = [&](const Impl::ImmediateModeVertex& a,
                                  const Impl::ImmediateModeVertex& b) {
            const ClipVertex ca = toClip(a);
            const ClipVertex cb = toClip(b);
            if (!ca.ok || !cb.ok) return;
            const float dxPixels = (cb.x - ca.x) * 0.5f * viewportWidth;
            const float dyPixels = (cb.y - ca.y) * 0.5f * viewportHeight;
            const float len = std::sqrt(dxPixels * dxPixels + dyPixels * dyPixels);
            if (!(len > 0.0f) || !std::isfinite(len)) {
                appendPointQuad(a);
                return;
            }
            const float halfWidth = lineWidth * 0.5f;
            const float nx = (-dyPixels / len) * halfWidth * 2.0f / viewportWidth;
            const float ny = ( dxPixels / len) * halfWidth * 2.0f / viewportHeight;
            const auto a0 = makeClipVertex(ca, ca.x + nx, ca.y + ny);
            const auto b0 = makeClipVertex(cb, cb.x + nx, cb.y + ny);
            const auto b1 = makeClipVertex(cb, cb.x - nx, cb.y - ny);
            const auto a1 = makeClipVertex(ca, ca.x - nx, ca.y - ny);
            screenExpanded.push_back(a0);
            screenExpanded.push_back(b0);
            screenExpanded.push_back(b1);
            screenExpanded.push_back(a0);
            screenExpanded.push_back(b1);
            screenExpanded.push_back(a1);
        };

        if (drawMode == GL_POINTS) {
            screenExpanded.reserve(drawCount * 6);
            for (std::size_t i = 0; i < drawCount; ++i) {
                appendSpritePointQuad(drawVerts[i]);
            }
            appglTracePointDraw("squares", "glEnd", drawCount, spriteUnits,
                                firstSpriteSize, !screenExpanded.empty());
        } else if (drawMode == GL_LINES) {
            if (!nativeSmoothLineCoverage) {
                screenExpanded.reserve((drawCount / 2) * 6);
                for (std::size_t i = 0; i + 1 < drawCount; i += 2) {
                    appendLineQuad(drawVerts[i], drawVerts[i + 1]);
                }
            }
        } else {
            if (!nativeSmoothLineCoverage) {
                screenExpanded.reserve(drawCount > 1 ? (drawCount - 1) * 6 : 0);
                for (std::size_t i = 0; i + 1 < drawCount; ++i) {
                    appendLineQuad(drawVerts[i], drawVerts[i + 1]);
                }
            }
        }
        if (!screenExpanded.empty()) {
            drawVerts = screenExpanded.data();
            drawCount = screenExpanded.size();
            drawMode = GL_TRIANGLES;
            drawMvp = Matrix4::identity();
            drawClipMvp = Matrix4::identity();
            drawGenericAttribs = nullptr;
        }
    }
    if (drawCount == 0) {
        return;
    }

    // GL_EXT_depth_bounds_test: the CPU copies below paint every fragment
    // they cover; a draw under the test is held by the GPU draw alone, whose
    // fragment functions test the stored depth.
    const bool depthBoundsTested = impl_->depthBoundsTestApplies();
    auto paintLogicOpLinesToShadow = [&]() -> bool {
        if (depthBoundsTested) {
            return false;
        }
        if (logicOpLineSource.empty() ||
            (logicOpLineMode != GL_LINES && logicOpLineMode != GL_LINE_STRIP) ||
            impl_->frameGraph == nullptr) {
            return false;
        }
        const auto& vp = impl_->state->viewport();
        if (vp.width <= 0 || vp.height <= 0) {
            return false;
        }
        const auto& blend = impl_->state->blendState();
        const bool anyColorMask =
            blend.colorMask[0] != GL_FALSE ||
            blend.colorMask[1] != GL_FALSE ||
            blend.colorMask[2] != GL_FALSE ||
            blend.colorMask[3] != GL_FALSE;
        if (!anyColorMask) {
            return false;
        }

        const bool hadValidShadow =
            impl_->defaultFramebufferShadowValid &&
            !impl_->defaultFramebufferRGBA8.empty();
        impl_->ensureDefaultFramebufferShadow(/*materializePendingClear=*/hadValidShadow);
        if (!hadValidShadow) {
            impl_->frameGraph->ensureDrawableSizeAtLeast(
                impl_->defaultFramebufferShadowWidth,
                impl_->defaultFramebufferShadowHeight);
            impl_->frameGraph->flushForReadback();
            if (!impl_->frameGraph->copyRGBA8Pixels(
                    0,
                    0,
                    impl_->defaultFramebufferShadowWidth,
                    impl_->defaultFramebufferShadowHeight,
                    impl_->defaultFramebufferRGBA8.data())) {
                impl_->invalidateDefaultFramebufferShadow();
                return false;
            }
            impl_->defaultFbShadowClearPending = false;
            impl_->defaultFramebufferShadowValid = true;
        }

	        struct WindowVertex {
	            float x = 0.0f;
	            float y = 0.0f;
	            float z = 0.0f;
	            bool ok = false;
	        };
	        const auto& dr = impl_->state->depthRange();
	        auto toWindow = [&](const Impl::ImmediateModeVertex& src) {
	            WindowVertex out;
	            float clip[4] = {};
            for (int row = 0; row < 4; ++row) {
                clip[row] =
                    clipMvp.m[0 * 4 + row] * src.position[0] +
                    clipMvp.m[1 * 4 + row] * src.position[1] +
                    clipMvp.m[2 * 4 + row] * src.position[2] +
                    clipMvp.m[3 * 4 + row] * src.position[3];
            }
            if (clip[3] == 0.0f ||
                !std::isfinite(clip[0]) ||
                !std::isfinite(clip[1]) ||
                !std::isfinite(clip[2]) ||
                !std::isfinite(clip[3])) {
                return out;
            }
            const float invW = 1.0f / clip[3];
            const float ndcX = clip[0] * invW;
            const float ndcY = clip[1] * invW;
            out.x = static_cast<float>(vp.x) +
                (ndcX + 1.0f) * 0.5f * static_cast<float>(vp.width);
            out.y = appglClipControlWindowY(impl_->state->clipOrigin(),
                                            vp.y,
                                            vp.height,
                                            ndcY);
            out.ok = true;
            return out;
        };

        const auto& raster = impl_->state->rasterState();
        const GLint stroke =
            std::max<GLint>(1, static_cast<GLint>(std::ceil(
                                   std::max(1.0f, raster.lineWidth))));
        const GLint strokeLo = -(stroke / 2);
        const GLint strokeHi = stroke - (stroke / 2);
        auto pixelInsideScissor = [&](GLint x, GLint y) {
            if (!impl_->state->isEnabled(GL_SCISSOR_TEST)) {
                return true;
            }
            const auto& sc = impl_->state->scissor();
            return x >= sc.x && y >= sc.y &&
                   x < sc.x + sc.width &&
                   y < sc.y + sc.height;
        };
        auto xorPixel = [&](GLint x, GLint y, const std::uint8_t rgba[4]) {
            if (x < 0 || y < 0 ||
                x >= impl_->defaultFramebufferShadowWidth ||
                y >= impl_->defaultFramebufferShadowHeight ||
                !pixelInsideScissor(x, y)) {
                return;
            }
            const std::size_t offset =
                (static_cast<std::size_t>(y) *
                 static_cast<std::size_t>(impl_->defaultFramebufferShadowWidth) +
                 static_cast<std::size_t>(x)) * 4u;
            for (int c = 0; c < 4; ++c) {
                if (blend.colorMask[c] != GL_FALSE) {
                    impl_->defaultFramebufferRGBA8[
                        offset + static_cast<std::size_t>(c)] =
                        static_cast<std::uint8_t>(
                            impl_->defaultFramebufferRGBA8[
                                offset + static_cast<std::size_t>(c)] ^
                            rgba[c]);
                }
            }
        };
        auto paintSample = [&](GLint x, GLint y, const std::uint8_t rgba[4]) {
            for (GLint dy = strokeLo; dy < strokeHi; ++dy) {
                for (GLint dx = strokeLo; dx < strokeHi; ++dx) {
                    xorPixel(x + dx, y + dy, rgba);
                }
            }
        };
        auto paintSegment = [&](const Impl::ImmediateModeVertex& a,
                                const Impl::ImmediateModeVertex& b) {
            const WindowVertex wa = toWindow(a);
            const WindowVertex wb = toWindow(b);
            if (!wa.ok || !wb.ok) {
                return;
            }
            const std::uint8_t rgba[4] = {
                normalizedByte(a.color[0]),
                normalizedByte(a.color[1]),
                normalizedByte(a.color[2]),
                normalizedByte(a.color[3]),
            };
            const float dx = wb.x - wa.x;
            const float dy = wb.y - wa.y;
            const GLint steps = std::max<GLint>(
                1,
                static_cast<GLint>(std::ceil(
                    std::max(std::fabs(dx), std::fabs(dy)))));
            for (GLint step = 0; step <= steps; ++step) {
                const float t =
                    static_cast<float>(step) / static_cast<float>(steps);
                const GLint px =
                    static_cast<GLint>(std::lround(wa.x + dx * t));
                const GLint py =
                    static_cast<GLint>(std::lround(wa.y + dy * t));
                paintSample(px, py, rgba);
            }
        };

        if (logicOpLineMode == GL_LINES) {
            for (std::size_t i = 0; i + 1 < logicOpLineSource.size(); i += 2) {
                paintSegment(logicOpLineSource[i], logicOpLineSource[i + 1]);
            }
        } else {
            for (std::size_t i = 0; i + 1 < logicOpLineSource.size(); ++i) {
                paintSegment(logicOpLineSource[i], logicOpLineSource[i + 1]);
            }
        }
        impl_->defaultFramebufferShadowValid = true;
        return true;
    };
    const bool logicOpLineShadowPainted = paintLogicOpLinesToShadow();
    auto paintStippledLinesToShadow = [&]() -> bool {
        if (depthBoundsTested) {
            return false;
        }
        if (lineStippleSource.empty() ||
            impl_->frameGraph == nullptr ||
            impl_->fixedFunctionLineStipplePattern == 0xffffu) {
            return false;
        }
        const auto& vp = impl_->state->viewport();
        if (vp.width <= 0 || vp.height <= 0) {
            return false;
        }
        const auto& blend = impl_->state->blendState();
        const bool anyColorMask =
            blend.colorMask[0] != GL_FALSE ||
            blend.colorMask[1] != GL_FALSE ||
            blend.colorMask[2] != GL_FALSE ||
            blend.colorMask[3] != GL_FALSE;
        if (!anyColorMask) {
            return false;
        }

        const bool hadValidShadow =
            impl_->defaultFramebufferShadowValid &&
            !impl_->defaultFramebufferRGBA8.empty();
        impl_->ensureDefaultFramebufferShadow(
            /*materializePendingClear=*/hadValidShadow);
        if (!hadValidShadow) {
            impl_->frameGraph->ensureDrawableSizeAtLeast(
                impl_->defaultFramebufferShadowWidth,
                impl_->defaultFramebufferShadowHeight);
            impl_->frameGraph->flushForReadback();
            if (!impl_->frameGraph->copyRGBA8Pixels(
                    0,
                    0,
                    impl_->defaultFramebufferShadowWidth,
                    impl_->defaultFramebufferShadowHeight,
                    impl_->defaultFramebufferRGBA8.data())) {
                impl_->invalidateDefaultFramebufferShadow();
                return false;
            }
            impl_->defaultFbShadowClearPending = false;
            impl_->defaultFramebufferShadowValid = true;
        }

        struct WindowVertex {
            float x = 0.0f;
            float y = 0.0f;
            bool ok = false;
        };
        auto toWindow = [&](const Impl::ImmediateModeVertex& src) {
            WindowVertex out;
            float clip[4] = {};
            for (int row = 0; row < 4; ++row) {
                clip[row] =
                    clipMvp.m[0 * 4 + row] * src.position[0] +
                    clipMvp.m[1 * 4 + row] * src.position[1] +
                    clipMvp.m[2 * 4 + row] * src.position[2] +
                    clipMvp.m[3 * 4 + row] * src.position[3];
            }
            if (clip[3] == 0.0f ||
                !std::isfinite(clip[0]) ||
                !std::isfinite(clip[1]) ||
                !std::isfinite(clip[2]) ||
                !std::isfinite(clip[3])) {
                return out;
            }
            const float invW = 1.0f / clip[3];
            const float ndcX = clip[0] * invW;
            const float ndcY = clip[1] * invW;
            out.x = static_cast<float>(vp.x) +
                (ndcX + 1.0f) * 0.5f *
                static_cast<float>(vp.width);
            out.y = appglClipControlWindowY(impl_->state->clipOrigin(),
                                            vp.y,
                                            vp.height,
                                            ndcY);
            out.ok = true;
            return out;
        };

        auto insideScissor = [&](GLint x, GLint y) {
            if (!impl_->state->isEnabled(GL_SCISSOR_TEST)) {
                return true;
            }
            const auto& sc = impl_->state->scissor();
            return x >= sc.x && y >= sc.y &&
                   x < sc.x + sc.width &&
                   y < sc.y + sc.height;
        };
        auto writePixel = [&](GLint x, GLint y, const std::uint8_t rgba[4]) {
            if (x < 0 || y < 0 ||
                x >= impl_->defaultFramebufferShadowWidth ||
                y >= impl_->defaultFramebufferShadowHeight ||
                !insideScissor(x, y)) {
                return;
            }
            const std::size_t offset =
                (static_cast<std::size_t>(y) *
                 static_cast<std::size_t>(impl_->defaultFramebufferShadowWidth) +
                 static_cast<std::size_t>(x)) * 4u;
            for (int c = 0; c < 4; ++c) {
                if (blend.colorMask[c] != GL_FALSE) {
                    impl_->defaultFramebufferRGBA8[
                        offset + static_cast<std::size_t>(c)] = rgba[c];
                }
            }
        };
        // Antialiased stippled lines: GL 4.6 compatibility §14.5.2.3 — the
        // segment is a sequence of one-pixel-long rectangles as wide as the
        // line, numbered from the start endpoint, each rasterized as an
        // antialiased polygon; §14.5.2.1 masks rectangle s with stipple bit
        // floor(s / factor) mod 16, and s continues across the segments of a
        // strip or loop. The painter takes the exact area of each rectangle
        // in every pixel as that fragment's coverage and applies the real
        // blend state; a blend state it does not implement declines the
        // whole paint, so the unstippled draw stands as it did before.
        const bool smoothLines = impl_->state->isEnabled(GL_LINE_SMOOTH);
        const bool blendEnabledForLines = impl_->state->isEnabled(GL_BLEND);
        auto blendFactorSupported = [](GLenum factor) {
            switch (factor) {
                case GL_ZERO: case GL_ONE:
                case GL_SRC_COLOR: case GL_ONE_MINUS_SRC_COLOR:
                case GL_DST_COLOR: case GL_ONE_MINUS_DST_COLOR:
                case GL_SRC_ALPHA: case GL_ONE_MINUS_SRC_ALPHA:
                case GL_DST_ALPHA: case GL_ONE_MINUS_DST_ALPHA:
                case GL_CONSTANT_COLOR: case GL_ONE_MINUS_CONSTANT_COLOR:
                case GL_CONSTANT_ALPHA: case GL_ONE_MINUS_CONSTANT_ALPHA:
                case GL_SRC_ALPHA_SATURATE:
                    return true;
                default:
                    return false;
            }
        };
        if (smoothLines && blendEnabledForLines &&
            (blend.equationRGB != GL_FUNC_ADD ||
             blend.equationAlpha != GL_FUNC_ADD ||
             !blendFactorSupported(blend.srcRGB) ||
             !blendFactorSupported(blend.dstRGB) ||
             !blendFactorSupported(blend.srcAlpha) ||
             !blendFactorSupported(blend.dstAlpha))) {
            return false;
        }
        auto floorByte = [](float value) {
            value = std::clamp(value, 0.0f, 1.0f);
            return static_cast<std::uint8_t>(
                std::floor(value * 255.0f + 1.0e-6f));
        };
        // One blend factor of §17.3.6, evaluated per channel.
        auto blendFactor = [&](GLenum factor, int c, const float src[4],
                               const float dst[4]) -> float {
            const bool alphaChannel = (c == 3);
            switch (factor) {
                case GL_ZERO: return 0.0f;
                case GL_ONE: return 1.0f;
                case GL_SRC_COLOR: return src[c];
                case GL_ONE_MINUS_SRC_COLOR: return 1.0f - src[c];
                case GL_DST_COLOR: return dst[c];
                case GL_ONE_MINUS_DST_COLOR: return 1.0f - dst[c];
                case GL_SRC_ALPHA: return src[3];
                case GL_ONE_MINUS_SRC_ALPHA: return 1.0f - src[3];
                case GL_DST_ALPHA: return dst[3];
                case GL_ONE_MINUS_DST_ALPHA: return 1.0f - dst[3];
                case GL_CONSTANT_COLOR: return blend.color[c];
                case GL_ONE_MINUS_CONSTANT_COLOR: return 1.0f - blend.color[c];
                case GL_CONSTANT_ALPHA: return blend.color[3];
                case GL_ONE_MINUS_CONSTANT_ALPHA: return 1.0f - blend.color[3];
                case GL_SRC_ALPHA_SATURATE:
                    return alphaChannel ? 1.0f : std::min(src[3], 1.0f - dst[3]);
                default: return 0.0f;
            }
        };
        // Writes one antialiased fragment: the colour with its alpha scaled
        // by the coverage, blended into the shadow when blending is on.
        auto writeCoveredFragment = [&](GLint x, GLint y,
                                        const float color[4], float coverage) {
            if (coverage <= 0.0f ||
                x < 0 || y < 0 ||
                x >= impl_->defaultFramebufferShadowWidth ||
                y >= impl_->defaultFramebufferShadowHeight ||
                !insideScissor(x, y)) {
                return;
            }
            const std::size_t offset =
                (static_cast<std::size_t>(y) *
                 static_cast<std::size_t>(impl_->defaultFramebufferShadowWidth) +
                 static_cast<std::size_t>(x)) * 4u;
            float src[4];
            float dst[4];
            for (int c = 0; c < 4; ++c) {
                src[c] = std::clamp(color[c], 0.0f, 1.0f);
                dst[c] = static_cast<float>(impl_->defaultFramebufferRGBA8[
                    offset + static_cast<std::size_t>(c)]) / 255.0f;
            }
            dst[3] = impl_->defaultFramebufferDestinationAlpha(
                &impl_->defaultFramebufferRGBA8[offset]);
            src[3] *= std::clamp(coverage, 0.0f, 1.0f);
            float out[4];
            for (int c = 0; c < 4; ++c) {
                if (!blendEnabledForLines) {
                    out[c] = src[c];
                    continue;
                }
                const GLenum sf = (c == 3) ? blend.srcAlpha : blend.srcRGB;
                const GLenum df = (c == 3) ? blend.dstAlpha : blend.dstRGB;
                out[c] = src[c] * blendFactor(sf, c, src, dst) +
                         dst[c] * blendFactor(df, c, src, dst);
            }
            for (int c = 0; c < 4; ++c) {
                if (blend.colorMask[c] == GL_FALSE) {
                    continue;
                }
                impl_->defaultFramebufferRGBA8[offset + static_cast<std::size_t>(c)] =
                    floorByte(out[c]);
            }
        };
        // Area of a convex polygon (window space) inside the unit pixel square
        // at (px, py): Sutherland–Hodgman against the four edges, then the
        // shoelace formula.
        auto polygonAreaInPixel = [](const float (*poly)[2], int n, GLint px, GLint py) {
            float a[8][2];
            float b[8][2];
            int na = n;
            for (int i = 0; i < n; ++i) { a[i][0] = poly[i][0]; a[i][1] = poly[i][1]; }
            const float lo[2] = {static_cast<float>(px), static_cast<float>(py)};
            const float hi[2] = {lo[0] + 1.0f, lo[1] + 1.0f};
            for (int edge = 0; edge < 4 && na > 0; ++edge) {
                const int axis = edge & 1;
                const bool keepBelow = edge < 2;   // edges 0,1 keep >= lo; 2,3 keep <= hi
                const float bound = keepBelow ? lo[axis] : hi[axis];
                auto inside = [&](const float* p) {
                    return keepBelow ? (p[axis] >= bound) : (p[axis] <= bound);
                };
                int nb = 0;
                for (int i = 0; i < na; ++i) {
                    const float* cur = a[i];
                    const float* prev = a[(i + na - 1) % na];
                    const bool curIn = inside(cur);
                    const bool prevIn = inside(prev);
                    if (curIn != prevIn) {
                        const float t = (bound - prev[axis]) / (cur[axis] - prev[axis]);
                        b[nb][0] = prev[0] + (cur[0] - prev[0]) * t;
                        b[nb][1] = prev[1] + (cur[1] - prev[1]) * t;
                        ++nb;
                    }
                    if (curIn) {
                        b[nb][0] = cur[0];
                        b[nb][1] = cur[1];
                        ++nb;
                    }
                }
                na = nb;
                for (int i = 0; i < na; ++i) { a[i][0] = b[i][0]; a[i][1] = b[i][1]; }
            }
            if (na < 3) return 0.0f;
            float twice = 0.0f;
            for (int i = 0; i < na; ++i) {
                const int j = (i + 1) % na;
                twice += a[i][0] * a[j][1] - a[j][0] * a[i][1];
            }
            return std::fabs(twice) * 0.5f;
        };
        auto paintSegment = [&](const Impl::ImmediateModeVertex& a,
                                const Impl::ImmediateModeVertex& b,
                                GLuint& fragment) {
            const WindowVertex wa = toWindow(a);
            const WindowVertex wb = toWindow(b);
            if (!wa.ok || !wb.ok) {
                return;
            }
            const std::uint8_t rgba[4] = {
                normalizedByte(a.color[0]),
                normalizedByte(a.color[1]),
                normalizedByte(a.color[2]),
                normalizedByte(a.color[3]),
            };
            const GLint x0 = static_cast<GLint>(std::floor(wa.x));
            const GLint y0 = static_cast<GLint>(std::floor(wa.y));
            const GLint x1 = static_cast<GLint>(std::floor(wb.x));
            const GLint y1 = static_cast<GLint>(std::floor(wb.y));
            const GLint dx = x1 - x0;
            const GLint dy = y1 - y0;
            const GLint steps = std::max<GLint>(
                1,
                std::max<GLint>(std::abs(dx), std::abs(dy)));
            const GLint factor =
                std::max<GLint>(1, impl_->fixedFunctionLineStippleFactor);
            const GLushort pattern = impl_->fixedFunctionLineStipplePattern;
            if (smoothLines) {
                // The rectangle rule. Rectangle k covers [k, min(k + 1, L)]
                // along the segment and half the line width to each side;
                // its stipple index is the running counter plus k.
                const float dxf = wb.x - wa.x;
                const float dyf = wb.y - wa.y;
                const float length = std::sqrt(dxf * dxf + dyf * dyf);
                if (!(length > 0.0f)) {
                    return;
                }
                const float ux = dxf / length;
                const float uy = dyf / length;
                const float halfWidth =
                    0.5f * std::max(impl_->state->rasterState().lineWidth, 0.0f);
                const float nx = -uy * halfWidth;
                const float ny = ux * halfWidth;
                const bool flatShaded = shadeModel() == GL_FLAT;
                const bool provokeFirst =
                    impl_->state->provokingVertexMode() == GL_FIRST_VERTEX_CONVENTION;
                const Impl::ImmediateModeVertex& provoking = provokeFirst ? a : b;
                const GLuint rectangles =
                    static_cast<GLuint>(std::ceil(length - 1.0e-4f));
                for (GLuint k = 0; k < rectangles; ++k) {
                    const GLuint bit =
                        ((fragment + k) / static_cast<GLuint>(factor)) & 15u;
                    if ((pattern & static_cast<GLushort>(1u << bit)) == 0) {
                        continue;
                    }
                    const float s0 = static_cast<float>(k);
                    const float s1 = std::min(s0 + 1.0f, length);
                    const float poly[4][2] = {
                        {wa.x + ux * s0 + nx, wa.y + uy * s0 + ny},
                        {wa.x + ux * s1 + nx, wa.y + uy * s1 + ny},
                        {wa.x + ux * s1 - nx, wa.y + uy * s1 - ny},
                        {wa.x + ux * s0 - nx, wa.y + uy * s0 - ny},
                    };
                    float color[4];
                    if (flatShaded) {
                        for (int c = 0; c < 4; ++c) color[c] = provoking.color[c];
                    } else {
                        const float t = std::clamp((s0 + s1) * 0.5f / length, 0.0f, 1.0f);
                        for (int c = 0; c < 4; ++c) {
                            color[c] = a.color[c] + (b.color[c] - a.color[c]) * t;
                        }
                    }
                    float minX = poly[0][0], maxX = poly[0][0];
                    float minY = poly[0][1], maxY = poly[0][1];
                    for (int i = 1; i < 4; ++i) {
                        minX = std::min(minX, poly[i][0]); maxX = std::max(maxX, poly[i][0]);
                        minY = std::min(minY, poly[i][1]); maxY = std::max(maxY, poly[i][1]);
                    }
                    const GLint px0 = static_cast<GLint>(std::floor(minX));
                    const GLint px1 = static_cast<GLint>(std::ceil(maxX));
                    const GLint py0 = static_cast<GLint>(std::floor(minY));
                    const GLint py1 = static_cast<GLint>(std::ceil(maxY));
                    for (GLint py = py0; py < py1; ++py) {
                        for (GLint px = px0; px < px1; ++px) {
                            const float coverage = polygonAreaInPixel(poly, 4, px, py);
                            writeCoveredFragment(px, py, color, coverage);
                        }
                    }
                }
                fragment += rectangles;
                return;
            }
            for (GLint step = 0; step < steps; ++step, ++fragment) {
                const GLuint bit =
                    (fragment / static_cast<GLuint>(factor)) & 15u;
                if ((pattern & static_cast<GLushort>(1u << bit)) == 0) {
                    continue;
                }
                const float t =
                    static_cast<float>(step) / static_cast<float>(steps);
                const GLint px =
                    static_cast<GLint>(std::lround(
                        static_cast<float>(x0) +
                        static_cast<float>(dx) * t));
                const GLint py =
                    static_cast<GLint>(std::lround(
                        static_cast<float>(y0) +
                        static_cast<float>(dy) * t));
                writePixel(px, py, rgba);
            }
        };

        if (lineStippleSegmentsClipped) {
            // Section 14.5.2.2: the counter restarts before each segment of
            // separate lines and runs on across the segments of a strip or a
            // loop, over the fragments each clipped segment makes.
            GLuint fragment = 0;
            for (std::size_t i = 0; i + 1 < lineStippleSource.size(); i += 2) {
                if (lineStippleMode == GL_LINES) {
                    fragment = 0;
                }
                paintSegment(lineStippleSource[i], lineStippleSource[i + 1],
                             fragment);
            }
        } else if (lineStippleMode == GL_LINES) {
            for (std::size_t i = 0; i + 1 < lineStippleSource.size(); i += 2) {
                GLuint fragment = 0;
                paintSegment(lineStippleSource[i], lineStippleSource[i + 1],
                             fragment);
            }
        } else {
            GLuint fragment = 0;
            for (std::size_t i = 0; i + 1 < lineStippleSource.size(); ++i) {
                paintSegment(lineStippleSource[i], lineStippleSource[i + 1],
                             fragment);
            }
            if (lineStippleMode == GL_LINE_LOOP && lineStippleSource.size() > 2) {
                paintSegment(lineStippleSource.back(), lineStippleSource.front(),
                             fragment);
            }
        }
        impl_->defaultFramebufferShadowValid = true;
        return true;
    };
    const bool lineStippleShadowPainted = paintStippledLinesToShadow();
    // The row order the GPU draw below stores in the texture images of a
    // framebuffer object (fixedFunctionDrawStoresWindowOrderRows), which
    // their CPU copies follow: set before the draw is encoded.
    bool immediateRowsInWindowOrder = false;
    auto paintImmediateFilledRectToShadow = [&]() -> bool {
        if (!appglCompatProfileEnabled() || depthBoundsTested) {
            return false;
        }
        // The copy paints the rectangle the vertices span; with a
        // client-defined clip plane in effect only the clipped part is
        // drawn, which the GPU draw holds alone.
        if (userClipApplied) {
            return false;
        }
        // The copy holds one value a pixel and decides coverage at the
        // pixel's centre. A multisample framebuffer holds a value a sample,
        // and a primitive's edge covers some of a pixel's samples (GL 4.6
        // section 14.3.1): with multisample rasterization enabled only the
        // GPU draw holds the result.
        if (impl_->state->isEnabled(GL_MULTISAMPLE) &&
            impl_->drawFramebufferSamples() > 1) {
            return false;
        }
        // A texture environment this mirror does not compute (COMBINE4_NV,
        // a bump map) leaves the result to the GPU draw.
        if (impl_->fixedFunctionEnvBeyondCpuCopies()) {
            return false;
        }
        // The copy paints every pixel of the rectangle; under window
        // rectangles that can fail a fragment of a framebuffer object
        // (GL_EXT_window_rectangles) the GPU draw alone holds the result.
        if (impl_->state->boundDrawFramebuffer() != 0 &&
            impl_->windowRectangles.restricts()) {
            return false;
        }
        // The copy writes every sample of a pixel alike; a draw whose
        // sample mask removes a sample (GL 4.6 section 14.9.3) is held
        // by the GPU draw alone.
        if (impl_->fragmentCoverageSampleMaskForDraw() != 0xFFFFFFFFu) {
            return false;
        }
        // This mirror paints every draw buffer with draw buffer 0's blend
        // enable and write mask; when a framebuffer object's draw buffers
        // differ, only the GPU draw holds the right result.
        if (impl_->state->boundDrawFramebuffer() != 0 &&
            impl_->state->drawBufferBlendStateDiffers()) {
            return false;
        }
        // The copies hold 8-bit unsigned normalized colours. A floating-
        // point colour buffer keeps a fragment's colour without converting
        // it to fixed point, and a signed normalized one converts it to
        // other steps (GL 4.6 compatibility section 17.3.8); this mirror
        // also writes no copy at such a buffer's own precision. Only the
        // GPU draw holds the result there.
        if (impl_->drawColorBuffersStoreOutsideUnitRange()) {
            return false;
        }
        const bool filledPrimitiveMode =
            mode == GL_TRIANGLES ||
            mode == GL_TRIANGLE_STRIP ||
            mode == GL_TRIANGLE_FAN ||
            mode == GL_QUADS ||
            mode == GL_QUAD_STRIP ||
            mode == GL_POLYGON;
        if (!filledPrimitiveMode) {
            return false;
        }
        // Texturing is enabled per texture unit. This mirror models unit 0,
        // and a rectangle texture on unit 1 over a rectangle texture on
        // unit 0; with any other texture on unit 1 only the GPU draw holds
        // the right result.
        // A cube map enabled on unit 0 textures the fragment ahead of every
        // other target (GL 4.6 compatibility section 16.2), which this
        // mirror does not model: only the GPU draw holds that result.
        const bool textureCube =
            impl_->state->isTextureEnableIndexed(GL_TEXTURE_CUBE_MAP, 0);
        const bool texture1D =
            impl_->state->isTextureEnableIndexed(GL_TEXTURE_1D, 0);
        const bool texture3D =
            impl_->state->isTextureEnableIndexed(GL_TEXTURE_3D, 0);
        const bool texture2DEnabled =
            impl_->state->isTextureEnableIndexed(GL_TEXTURE_2D, 0);
        const bool textureRectEnabled =
            impl_->state->isTextureEnableIndexed(GL_TEXTURE_RECTANGLE, 0);
        const bool unit1RectEnabled =
            impl_->state->isTextureEnableIndexed(GL_TEXTURE_RECTANGLE, 1) &&
            !impl_->state->isTextureEnableIndexed(GL_TEXTURE_CUBE_MAP, 1) &&
            !impl_->state->isTextureEnableIndexed(GL_TEXTURE_3D, 1);
        const bool projectiveTexcoord =
            drawVerts != nullptr &&
            std::any_of(drawVerts, drawVerts + drawCount,
                        [](const Impl::ImmediateModeVertex& v) {
                            return std::fabs(v.texcoord[3] - 1.0f) > 0.00001f;
                        });
        const bool projectiveTexcoord1 =
            drawVerts != nullptr &&
            std::any_of(drawVerts, drawVerts + drawCount,
                        [](const Impl::ImmediateModeVertex& v) {
                            return std::fabs(v.texcoord1[3] - 1.0f) > 0.00001f;
                        });
        if (impl_->fixedFunctionTextureUnitEnabled(1) &&
            !(unit1RectEnabled && textureRectEnabled &&
              !projectiveTexcoord1)) {
            return false;
        }
        const bool blendEnabled = impl_->state->isEnabled(GL_BLEND);
        auto effectiveSamplerParams = [&](GLuint unit,
                                          const GLTextureObject& texture)
            -> const GLTextureParameters& {
            const GLuint samplerName = impl_->state->boundSampler(unit);
            if (samplerName != 0) {
                const GLSamplerObject* sampler =
                    impl_->objects->samplers().get(samplerName);
                if (sampler != nullptr && sampler->instantiated) {
                    return sampler->params;
                }
            }
            return texture.params;
        };
        auto texture2DShadowPaintSafe = [&]() {
            if (!texture2DEnabled) {
                return true;
            }
            if (texture1D || projectiveTexcoord) {
                return false;
            }
            GLTextureObject* texture =
                impl_->textureBoundToUnit(0, GL_TEXTURE_2D);
            if (texture == nullptr) {
                return false;
            }
            // An sRGB texture's texels are decoded when they are sampled (GL
            // 4.6 compatibility section 8.24); the shadow paint copies the
            // level's stored bytes as they are, so such a texture takes the
            // GPU draw. The generic compressed sRGB formats are sRGB too.
            if (isSRGBTextureFormat(texture->desc.internalFormat)) {
                return false;
            }
            const auto& textureParams = texture->params;
            // The level's CPU texels this mirror reads hold no depth values
            // of a DEPTH_STENCIL texture: while its depth is read, the GPU
            // draw holds the lookup.
            if (appglImmediateTextureFormatIsDepthStencil(
                    texture->desc.internalFormat) &&
                !appglImmediateTextureReadsStencilIndex(
                    texture->desc.internalFormat, textureParams)) {
                return false;
            }
            const auto& samplerParams = effectiveSamplerParams(0, *texture);
            // A depth texture in compare mode returns the result of the
            // comparison (GL 4.6 compatibility section 8.23.1), which this
            // mirror does not compute: the GPU draw holds it.
            if (appglImmediateTextureCompareFunc(texture->desc.internalFormat,
                                                 samplerParams) != 0) {
                return false;
            }
            const bool identitySwizzle =
                textureParams.swizzle[0] == GL_RED &&
                textureParams.swizzle[1] == GL_GREEN &&
                textureParams.swizzle[2] == GL_BLUE &&
                textureParams.swizzle[3] == GL_ALPHA;
            const bool clampWrap =
                samplerParams.wrapS == GL_CLAMP_TO_EDGE &&
                samplerParams.wrapT == GL_CLAMP_TO_EDGE;
            const bool legacyBlendTexEnv =
                blendEnabled &&
                appglImmediateTextureBaseClass(
                    texture->desc.internalFormat, &textureParams) != 0u;
            return (clampWrap || legacyBlendTexEnv) &&
                   samplerParams.minFilter == GL_NEAREST &&
                   samplerParams.magFilter == GL_NEAREST &&
                   identitySwizzle;
        };
        if (textureCube ||
            texture1D ||
            texture3D ||
            (textureRectEnabled && texture2DEnabled) ||
            (texture2DEnabled && !texture2DShadowPaintSafe())) {
            return false;
        }
        if (drawMode != GL_TRIANGLES ||
            drawVerts == nullptr ||
            drawCount < 3 ||
            impl_->state->isEnabled(GL_DEPTH_TEST) ||
            impl_->state->isEnabled(GL_STENCIL_TEST) ||
            impl_->state->isEnabled(GL_COLOR_LOGIC_OP) ||
            impl_->state->isEnabled(GL_POLYGON_STIPPLE) ||
            impl_->state->isEnabled(GL_FOG) ||
            impl_->state->isEnabled(GL_LIGHTING)) {
            return false;
        }
        // A colour component outside [0, 1] that a floating-point or signed
        // normalized colour buffer keeps without fragment colour clamping
        // is beyond this mirror's 8-bit copies: only the GPU draw holds it.
        if (!impl_->fixedFunctionMirrorHoldsColors(drawVerts, drawCount)) {
            return false;
        }
        // F65: the alpha test, as paintSimpleRectToShadow applies it. The shadow
        // is painted by a flat colour, so the test is decided once for the draw:
        // legal only when every vertex carries the same colour; a failing test
        // paints nothing and claims no authority, so glReadPixels reads Metal.
        if (appglCompatFeatureEnabled(AppGLCompatFeature::AlphaTest) &&
            impl_->state->isEnabled(GL_ALPHA_TEST)) {
            for (std::size_t i = 1; i < drawCount; ++i) {
                for (int c = 0; c < 4; ++c) {
                    if (std::fabs(drawVerts[i].color[c] - drawVerts[0].color[c]) > 1.0e-6f) {
                        return false;
                    }
                }
            }
            const auto& alphaTest = impl_->state->alphaTestState();
            const GLfloat alpha = drawVerts[0].color[3];
            const GLfloat ref = impl_->alphaTestReferenceForDraw();
            bool alphaPasses = true;
            switch (alphaTest.func) {
                case GL_NEVER:    alphaPasses = false; break;
                case GL_LESS:     alphaPasses = alpha < ref; break;
                case GL_LEQUAL:   alphaPasses = alpha <= ref; break;
                case GL_GREATER:  alphaPasses = alpha > ref; break;
                case GL_GEQUAL:   alphaPasses = alpha >= ref; break;
                case GL_EQUAL:    alphaPasses = alpha == ref; break;
                case GL_NOTEQUAL: alphaPasses = alpha != ref; break;
                case GL_ALWAYS:
                default:          alphaPasses = true; break;
            }
            if (!alphaPasses) {
                return false;
            }
        }
        const auto& vp = impl_->state->viewport();
        if (vp.width <= 0 || vp.height <= 0) {
            return false;
        }
        struct WindowVertex {
            float x = 0.0f;
            float y = 0.0f;
            bool ok = false;
        };
        auto toWindow = [&](const Impl::ImmediateModeVertex& src) {
            WindowVertex out;
            float clip[4] = {};
            for (int row = 0; row < 4; ++row) {
                clip[row] =
                    drawClipMvp.m[0 * 4 + row] * src.position[0] +
                    drawClipMvp.m[1 * 4 + row] * src.position[1] +
                    drawClipMvp.m[2 * 4 + row] * src.position[2] +
                    drawClipMvp.m[3 * 4 + row] * src.position[3];
            }
            if (clip[3] == 0.0f ||
                !std::isfinite(clip[0]) ||
                !std::isfinite(clip[1]) ||
                !std::isfinite(clip[2]) ||
                !std::isfinite(clip[3])) {
                return out;
            }
            const float invW = 1.0f / clip[3];
            const float ndcX = clip[0] * invW;
            const float ndcY = clip[1] * invW;
            // GL 4.6 section 13.7: unless depth clamping is enabled the
            // near and far planes clip the primitive. This mirror paints
            // whole rectangles, so a vertex beyond either plane leaves the
            // draw to the GPU, which clips it. GL_AMD_depth_clamp_separate:
            // each plane clips unless depth clamping is enabled at it.
            {
                const float ndcZ = clip[2] * invW;
                const float zClipMin =
                    impl_->state->clipDepthMode() == GL_ZERO_TO_ONE ? 0.0f : -1.0f;
                if ((!impl_->state->isEnabled(GL_DEPTH_CLAMP_NEAR_AMD) &&
                     ndcZ < zClipMin) ||
                    (!impl_->state->isEnabled(GL_DEPTH_CLAMP_FAR_AMD) &&
                     ndcZ > 1.0f)) {
                    return out;
                }
            }
            out.x = static_cast<float>(vp.x) +
                (ndcX + 1.0f) * 0.5f *
                static_cast<float>(vp.width);
            out.y = appglClipControlWindowY(impl_->state->clipOrigin(),
                                            vp.y,
                                            vp.height,
                                            ndcY);
            out.ok = true;
            return out;
        };

        float minXf = std::numeric_limits<float>::infinity();
        float minYf = std::numeric_limits<float>::infinity();
        float maxXf = -std::numeric_limits<float>::infinity();
        float maxYf = -std::numeric_limits<float>::infinity();
        for (std::size_t i = 0; i < drawCount; ++i) {
            const WindowVertex w = toWindow(drawVerts[i]);
            if (!w.ok) {
                return false;
            }
            minXf = std::min(minXf, w.x);
            minYf = std::min(minYf, w.y);
            maxXf = std::max(maxXf, w.x);
            maxYf = std::max(maxYf, w.y);
        }
        const GLint x0 = static_cast<GLint>(std::ceil(minXf - 0.5f));
        const GLint y0 = static_cast<GLint>(std::ceil(minYf - 0.5f));
        const GLint x1 = static_cast<GLint>(std::ceil(maxXf - 0.5f));
        const GLint y1 = static_cast<GLint>(std::ceil(maxYf - 0.5f));
        if (x0 >= x1 || y0 >= y1) {
            return false;
        }
        const bool texture2D = texture2DEnabled;
        const bool textureRect = textureRectEnabled;
        if (texture2D || textureRect) {
            const std::uint64_t area =
                static_cast<std::uint64_t>(std::max<GLint>(0, x1 - x0)) *
                static_cast<std::uint64_t>(std::max<GLint>(0, y1 - y0));
            if (area > 65536u) {
                return false;
            }
        }

        const GLTextureImageLevel* sampledImage = nullptr;
        GLsizei sampledWidth = 1;
        GLsizei sampledHeight = 1;
        std::uint32_t sampledTextureBaseClass = 0u;
        std::array<GLint, 4> sampledSwizzle = {GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA};
        GLint sampledWrapS = GL_CLAMP_TO_EDGE;
        GLint sampledWrapT = GL_CLAMP_TO_EDGE;
        std::uint8_t sampledBorderRGBA[4] = {0u, 0u, 0u, 0u};
        struct RectSampledTexture {
            const GLTextureImageLevel* image = nullptr;
            GLsizei width = 1;
            GLsizei height = 1;
            std::uint32_t baseClass = 0u;
            std::array<GLint, 4> swizzle = {GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA};
        };
        std::array<RectSampledTexture, 2> rectTextures;
        std::size_t rectTextureCount = 0;
        float minS = std::numeric_limits<float>::infinity();
        float minT = std::numeric_limits<float>::infinity();
        float maxS = -std::numeric_limits<float>::infinity();
        float maxT = -std::numeric_limits<float>::infinity();
        const auto projectedST = [](const Impl::ImmediateModeVertex& v) {
            const float invQ = v.texcoord[3] != 0.0f
                ? 1.0f / v.texcoord[3]
                : 1.0f;
            return std::array<float, 2>{
                v.texcoord[0] * invQ,
                v.texcoord[1] * invQ
            };
        };
        // Texture unit 1's coordinate set.
        const auto projectedST1 = [](const Impl::ImmediateModeVertex& v) {
            const float invQ = v.texcoord1[3] != 0.0f
                ? 1.0f / v.texcoord1[3]
                : 1.0f;
            return std::array<float, 2>{
                v.texcoord1[0] * invQ,
                v.texcoord1[1] * invQ
            };
        };
        if (texture2D) {
            GLTextureObject* texture =
                impl_->textureBoundToUnit(0, GL_TEXTURE_2D);
            if (texture == nullptr) {
                return false;
            }
            const GLint baseLevel = std::max<GLint>(texture->params.baseLevel, 0);
            const auto baseIt = texture->levels.find(baseLevel);
            if (baseIt == texture->levels.end() || !baseIt->second.defined) {
                return false;
            }
            const GLTextureImageLevel& baseImage = baseIt->second;
            const auto& samplerParams = effectiveSamplerParams(0, *texture);
            sampledTextureBaseClass =
                appglImmediateTextureBaseClass(
                    texture->desc.internalFormat, &texture->params);
            sampledSwizzle = texture->params.swizzle;
            sampledWrapS = samplerParams.wrapS;
            sampledWrapT = samplerParams.wrapT;
            sampledBorderRGBA[0] = normalizedByte(samplerParams.borderColor[0]);
            sampledBorderRGBA[1] = normalizedByte(samplerParams.borderColor[1]);
            sampledBorderRGBA[2] = normalizedByte(samplerParams.borderColor[2]);
            sampledBorderRGBA[3] = normalizedByte(samplerParams.borderColor[3]);
            for (std::size_t i = 0; i < drawCount; ++i) {
                const auto st = projectedST(drawVerts[i]);
                minS = std::min(minS, st[0]);
                minT = std::min(minT, st[1]);
                maxS = std::max(maxS, st[0]);
                maxT = std::max(maxT, st[1]);
            }
            auto mipmappedMinFilter = [](GLint filter) {
                switch (filter) {
                    case GL_NEAREST_MIPMAP_NEAREST:
                    case GL_LINEAR_MIPMAP_NEAREST:
                    case GL_NEAREST_MIPMAP_LINEAR:
                    case GL_LINEAR_MIPMAP_LINEAR:
                        return true;
                    default:
                        return false;
                }
            };
            auto selectedTextureLevel = [&]() -> GLint {
                if (!mipmappedMinFilter(samplerParams.minFilter)) {
                    return baseLevel;
                }
                const float rectWidth = static_cast<float>(std::max<GLint>(x1 - x0, 1));
                const float rectHeight = static_cast<float>(std::max<GLint>(y1 - y0, 1));
                const float dsdx =
                    std::fabs(maxS - minS) *
                    static_cast<float>(std::max<GLsizei>(baseImage.desc.width, 1)) /
                    rectWidth;
                const float dtdy =
                    std::fabs(maxT - minT) *
                    static_cast<float>(std::max<GLsizei>(baseImage.desc.height, 1)) /
                    rectHeight;
                float lambda = std::log2(std::max(dsdx, dtdy));
                if (!std::isfinite(lambda)) {
                    lambda = 0.0f;
                }
                lambda += samplerParams.lodBias;
                lambda = std::clamp(lambda, samplerParams.minLod, samplerParams.maxLod);
                const GLint levelOffset = std::max<GLint>(
                    0,
                    static_cast<GLint>(std::floor(lambda + 0.5f)));
                GLint maxDefinedLevel = baseLevel;
                for (const auto& [definedLevel, definedImage] : texture->levels) {
                    if (definedImage.defined) {
                        maxDefinedLevel = std::max(maxDefinedLevel, definedLevel);
                    }
                }
                const GLint effectiveMaxLevel =
                    std::max(baseLevel, std::min(texture->params.maxLevel, maxDefinedLevel));
                return std::clamp(baseLevel + levelOffset, baseLevel, effectiveMaxLevel);
            };
            const GLint level = selectedTextureLevel();
            const auto levelIt = texture->levels.find(level);
            if (levelIt == texture->levels.end() || !levelIt->second.defined) {
                return false;
            }
            const GLTextureImageLevel& image = levelIt->second;
            const GLsizei tw = std::max<GLsizei>(image.desc.width, 1);
            const GLsizei th = std::max<GLsizei>(image.desc.height, 1);
            const std::size_t required =
                static_cast<std::size_t>(tw) *
                static_cast<std::size_t>(th) * 4u;
            if (image.rgba8.size() < required) {
                return false;
            }
            sampledImage = &image;
            sampledWidth = tw;
            sampledHeight = th;
        }
        if (textureRect) {
            auto loadRectTexture = [&](GLuint unit,
                                       RectSampledTexture& out) -> bool {
                const GLuint texName =
                    impl_->state->boundTextureOnUnit(unit, GL_TEXTURE_RECTANGLE);
                if (texName == 0) {
                    return false;
                }
                GLTextureObject* texture =
                    impl_->objects->textures().get(texName);
                if (texture == nullptr) {
                    return false;
                }
                const GLTextureParameters& samplerParams =
                    effectiveSamplerParams(unit, *texture);
                if (samplerParams.minFilter != GL_NEAREST ||
                    samplerParams.magFilter != GL_NEAREST) {
                    return false;
                }
                // The comparison of a depth texture in compare mode is the
                // GPU draw's (as for the two-dimensional texture above).
                if (appglImmediateTextureCompareFunc(
                        texture->desc.internalFormat, samplerParams) != 0) {
                    return false;
                }
                // So is the lookup of a DEPTH_STENCIL texture's depth: the
                // CPU texels hold none (as above).
                if (appglImmediateTextureFormatIsDepthStencil(
                        texture->desc.internalFormat) &&
                    !appglImmediateTextureReadsStencilIndex(
                        texture->desc.internalFormat, texture->params)) {
                    return false;
                }
                const GLint level = std::max<GLint>(texture->params.baseLevel, 0);
                const auto levelIt = texture->levels.find(level);
                if (levelIt == texture->levels.end() ||
                    !levelIt->second.defined) {
                    return false;
                }
                const GLTextureImageLevel& image = levelIt->second;
                const GLsizei tw = std::max<GLsizei>(image.desc.width, 1);
                const GLsizei th = std::max<GLsizei>(image.desc.height, 1);
                const std::size_t required =
                    static_cast<std::size_t>(tw) *
                    static_cast<std::size_t>(th) * 4u;
                if (image.rgba8.size() < required) {
                    return false;
                }
                out.image = &image;
                out.width = tw;
                out.height = th;
                out.baseClass = appglImmediateTextureBaseClass(
                    texture->desc.internalFormat, &texture->params);
                out.swizzle = texture->params.swizzle;
                return out.baseClass != 0u;
            };
            if (!loadRectTexture(0, rectTextures[0])) {
                return false;
            }
            rectTextureCount = 1;
            if (unit1RectEnabled) {
                if (!loadRectTexture(1, rectTextures[1])) {
                    return false;
                }
                rectTextureCount = 2;
            }
        }

        const auto& blend = impl_->state->blendState();
        if (blendEnabled &&
            mode != GL_QUADS &&
            mode != GL_QUAD_STRIP &&
            mode != GL_TRIANGLE_STRIP &&
            mode != GL_TRIANGLE_FAN) {
            return false;
        }
        auto blendFactor = [](GLenum factor,
                              int component,
                              const GLfloat src[4],
                              const GLfloat dst[4],
                              const GLfloat constant[4]) -> GLfloat {
            switch (factor) {
                case GL_ZERO: return 0.0f;
                case GL_ONE: return 1.0f;
                case GL_SRC_COLOR: return src[component];
                case GL_ONE_MINUS_SRC_COLOR: return 1.0f - src[component];
                case GL_DST_COLOR: return dst[component];
                case GL_ONE_MINUS_DST_COLOR: return 1.0f - dst[component];
                case GL_SRC_ALPHA: return src[3];
                case GL_ONE_MINUS_SRC_ALPHA: return 1.0f - src[3];
                case GL_DST_ALPHA: return dst[3];
                case GL_ONE_MINUS_DST_ALPHA: return 1.0f - dst[3];
                case GL_CONSTANT_COLOR: return constant[component];
                case GL_ONE_MINUS_CONSTANT_COLOR: return 1.0f - constant[component];
                case GL_CONSTANT_ALPHA: return constant[3];
                case GL_ONE_MINUS_CONSTANT_ALPHA: return 1.0f - constant[3];
                case GL_SRC_ALPHA_SATURATE:
                    return component == 3 ? 1.0f : std::min(src[3], 1.0f - dst[3]);
                default:
                    return 1.0f;
            }
        };
        auto applyFramebufferBlend = [&](std::uint8_t rgba[4],
                                         const std::uint8_t* dstBytes,
                                         bool windowCopy) {
            if (!blendEnabled) {
                return;
            }
            const GLfloat src[4] = {
                static_cast<GLfloat>(rgba[0]) / 255.0f,
                static_cast<GLfloat>(rgba[1]) / 255.0f,
                static_cast<GLfloat>(rgba[2]) / 255.0f,
                static_cast<GLfloat>(rgba[3]) / 255.0f,
            };
            const GLfloat dst[4] = {
                static_cast<GLfloat>(dstBytes[0]) / 255.0f,
                static_cast<GLfloat>(dstBytes[1]) / 255.0f,
                static_cast<GLfloat>(dstBytes[2]) / 255.0f,
                windowCopy
                    ? impl_->defaultFramebufferDestinationAlpha(dstBytes)
                    : static_cast<GLfloat>(dstBytes[3]) / 255.0f,
            };
            auto blendComponent = [&](GLenum equation,
                                      GLenum srcFactor,
                                      GLenum dstFactor,
                                      int component) -> GLfloat {
                if (equation == GL_MIN) {
                    return std::min(src[component], dst[component]);
                }
                if (equation == GL_MAX) {
                    return std::max(src[component], dst[component]);
                }
                const GLfloat srcTerm =
                    src[component] * blendFactor(srcFactor, component, src, dst, blend.color);
                const GLfloat dstTerm =
                    dst[component] * blendFactor(dstFactor, component, src, dst, blend.color);
                if (equation == GL_FUNC_SUBTRACT) {
                    return srcTerm - dstTerm;
                }
                if (equation == GL_FUNC_REVERSE_SUBTRACT) {
                    return dstTerm - srcTerm;
                }
                return srcTerm + dstTerm;
            };
            GLfloat out[4] = {};
            for (int c = 0; c < 3; ++c) {
                out[c] = blendComponent(
                    blend.equationRGB, blend.srcRGB, blend.dstRGB, c);
            }
            out[3] = blendComponent(
                blend.equationAlpha, blend.srcAlpha, blend.dstAlpha, 3);
            for (int c = 0; c < 4; ++c) {
                rgba[c] = normalizedByte(std::clamp(out[c], 0.0f, 1.0f));
            }
        };
        // `primary` is the fragment's colour before any texture unit, as
        // floats in [0, 1]; `incoming` is the same colour in bytes. (s, t)
        // is texture unit 0's coordinate, (s1, t1) unit 1's.
        auto sampleTexture = [&](float s,
                                 float t,
                                 float s1,
                                 float t1,
                                 const GLfloat primary[4],
                                 const std::uint8_t incoming[4],
                                 std::uint8_t out[4]) {
            std::memcpy(out, incoming, 4u);
            if (textureRect) {
                // Sample every unit before applying any: a combiner source
                // may name another unit's texture (TEXTUREn).
                std::uint8_t unitTexel[2][4] = {};
                GLfloat unitSource[2][4] = {};
                for (std::size_t unit = 0; unit < rectTextureCount; ++unit) {
                    const RectSampledTexture& sampled = rectTextures[unit];
                    if (sampled.image == nullptr) {
                        continue;
                    }
                    const GLsizei tx = std::clamp<GLsizei>(
                        static_cast<GLsizei>(std::floor(unit == 1u ? s1 : s)),
                        0,
                        sampled.width - 1);
                    const GLsizei ty = std::clamp<GLsizei>(
                        static_cast<GLsizei>(std::floor(unit == 1u ? t1 : t)),
                        0,
                        sampled.height - 1);
                    const std::size_t texOffset =
                        (static_cast<std::size_t>(ty) *
                         static_cast<std::size_t>(sampled.width) +
                         static_cast<std::size_t>(tx)) * 4u;
                    const std::uint8_t storageTexel[4] = {
                        sampled.image->rgba8[texOffset + 0],
                        sampled.image->rgba8[texOffset + 1],
                        sampled.image->rgba8[texOffset + 2],
                        sampled.image->rgba8[texOffset + 3],
                    };
                    for (std::size_t c = 0; c < 4; ++c) {
                        unitTexel[unit][c] = appglImmediateSwizzleComponent(
                            storageTexel, sampled.swizzle[c]);
                    }
                    appglImmediateTextureSourceColor(
                        sampled.baseClass, unitTexel[unit], unitSource[unit]);
                }
                std::uint8_t accum[4] = {
                    incoming[0], incoming[1], incoming[2], incoming[3]
                };
                GLfloat previous[4] = {
                    primary[0], primary[1], primary[2], primary[3]
                };
                for (std::size_t unit = 0; unit < rectTextureCount; ++unit) {
                    const RectSampledTexture& sampled = rectTextures[unit];
                    if (sampled.image == nullptr) {
                        continue;
                    }
                    // Each unit applies its own texture environment.
                    const auto& env = impl_->texEnvUnits[unit];
                    if (env.mode == GL_COMBINE) {
                        GLfloat combined[4] = {};
                        appglImmediateApplyTextureCombine(
                            env, unit, primary, previous, unitSource, combined);
                        for (std::size_t c = 0; c < 4; ++c) {
                            previous[c] = combined[c];
                            accum[c] = normalizedByte(combined[c]);
                        }
                        continue;
                    }
                    const std::uint8_t envColor[4] = {
                        appglImmediateFloatToByte(env.color[0]),
                        appglImmediateFloatToByte(env.color[1]),
                        appglImmediateFloatToByte(env.color[2]),
                        appglImmediateFloatToByte(env.color[3]),
                    };
                    std::uint8_t next[4] = {};
                    appglImmediateApplyTextureEnv(
                        env.mode,
                        sampled.baseClass,
                        accum,
                        unitTexel[unit],
                        envColor,
                        next);
                    for (std::size_t c = 0; c < 4; ++c) {
                        accum[c] = next[c];
                        previous[c] = static_cast<GLfloat>(next[c]) / 255.0f;
                    }
                }
                std::memcpy(out, accum, 4u);
                return;
            }
            if (!texture2D || sampledImage == nullptr) {
                return;
            }
            bool borderSample = false;
            const GLsizei tx = appglImmediateWrappedTexel(
                s, sampledWidth, sampledWrapS, borderSample);
            const GLsizei ty = appglImmediateWrappedTexel(
                t, sampledHeight, sampledWrapT, borderSample);
            const std::size_t texOffset =
                (static_cast<std::size_t>(ty) *
                 static_cast<std::size_t>(sampledWidth) +
                 static_cast<std::size_t>(tx)) * 4u;
            const std::uint8_t storageTexel[4] = {
                borderSample ? sampledBorderRGBA[0] : sampledImage->rgba8[texOffset + 0],
                borderSample ? sampledBorderRGBA[1] : sampledImage->rgba8[texOffset + 1],
                borderSample ? sampledBorderRGBA[2] : sampledImage->rgba8[texOffset + 2],
                borderSample ? sampledBorderRGBA[3] : sampledImage->rgba8[texOffset + 3],
            };
            const std::uint8_t texel[4] = {
                appglImmediateSwizzleComponent(storageTexel, sampledSwizzle[0]),
                appglImmediateSwizzleComponent(storageTexel, sampledSwizzle[1]),
                appglImmediateSwizzleComponent(storageTexel, sampledSwizzle[2]),
                appglImmediateSwizzleComponent(storageTexel, sampledSwizzle[3]),
            };
            // The sampled texture is unit 0's, so is the environment. As in
            // the fragment stage, COMBINE applies only to a texture with a
            // fixed-function base format.
            const auto& env = impl_->texEnvUnits[0];
            if (env.mode == GL_COMBINE && sampledTextureBaseClass != 0u) {
                GLfloat unitSource[2][4] = {};
                appglImmediateTextureSourceColor(
                    sampledTextureBaseClass, texel, unitSource[0]);
                GLfloat combined[4] = {};
                appglImmediateApplyTextureCombine(
                    env, 0u, primary, primary, unitSource, combined);
                for (std::size_t c = 0; c < 4; ++c) {
                    out[c] = normalizedByte(combined[c]);
                }
                return;
            }
            const std::uint8_t envColor[4] = {
                appglImmediateFloatToByte(env.color[0]),
                appglImmediateFloatToByte(env.color[1]),
                appglImmediateFloatToByte(env.color[2]),
                appglImmediateFloatToByte(env.color[3]),
            };
            appglImmediateApplyTextureEnv(
                env.mode,
                sampledTextureBaseClass,
                incoming,
                texel,
                envColor,
                out);
        };
        auto insideScissor = [&](GLint x, GLint y) {
            if (!impl_->state->isEnabled(GL_SCISSOR_TEST)) {
                return true;
            }
            const auto& sc = impl_->state->scissor();
            return x >= sc.x && y >= sc.y &&
                   x < sc.x + sc.width &&
                   y < sc.y + sc.height;
        };
        auto shadeTrianglePixel = [&](const Impl::ImmediateModeVertex& a,
                                      const Impl::ImmediateModeVertex& b,
                                      const Impl::ImmediateModeVertex& c,
                                      float wa,
                                      float wb,
                                      float wc,
                                      std::uint8_t out[4]) {
            const GLfloat color[4] = {
                a.color[0] * wa + b.color[0] * wb + c.color[0] * wc,
                a.color[1] * wa + b.color[1] * wb + c.color[1] * wc,
                a.color[2] * wa + b.color[2] * wb + c.color[2] * wc,
                a.color[3] * wa + b.color[3] * wb + c.color[3] * wc,
            };
            const std::uint8_t incoming[4] = {
                normalizedByte(color[0]),
                normalizedByte(color[1]),
                normalizedByte(color[2]),
                normalizedByte(color[3]),
            };
            if ((!texture2D || sampledImage == nullptr) &&
                (!textureRect || rectTextureCount == 0)) {
                std::memcpy(out, incoming, 4u);
                return;
            }
            const auto sta = projectedST(a);
            const auto stb = projectedST(b);
            const auto stc = projectedST(c);
            const float s = sta[0] * wa + stb[0] * wb + stc[0] * wc;
            const float t = sta[1] * wa + stb[1] * wb + stc[1] * wc;
            const auto st1a = projectedST1(a);
            const auto st1b = projectedST1(b);
            const auto st1c = projectedST1(c);
            const float s1 = st1a[0] * wa + st1b[0] * wb + st1c[0] * wc;
            const float t1 = st1a[1] * wa + st1b[1] * wb + st1c[1] * wc;
            const GLfloat primary[4] = {
                std::clamp(color[0], 0.0f, 1.0f),
                std::clamp(color[1], 0.0f, 1.0f),
                std::clamp(color[2], 0.0f, 1.0f),
                std::clamp(color[3], 0.0f, 1.0f),
            };
            sampleTexture(s, t, s1, t1, primary, incoming, out);
        };
        auto writeBlendedPixel = [&](std::uint8_t* target,
                                     std::size_t offset,
                                     std::uint8_t rgba[4]) {
            applyFramebufferBlend(
                rgba, target + offset,
                target == impl_->defaultFramebufferRGBA8.data());
            for (int c = 0; c < 4; ++c) {
                if (blend.colorMask[c] != GL_FALSE) {
                    target[offset + static_cast<std::size_t>(c)] = rgba[c];
                }
            }
        };
        auto edge = [](const WindowVertex& a, const WindowVertex& b, float x, float y) {
            return (x - a.x) * (b.y - a.y) - (y - a.y) * (b.x - a.x);
        };
        // A pixel centre on an edge that two triangles share (the diagonal
        // of a quadrilateral, an inner edge of a strip or a fan) lies in one
        // of them (GL 4.6 section 14.6.1). Each edge is evaluated from its
        // two endpoints in one fixed order whichever triangle names it, so
        // the triangles on its two sides take the same rounded value with
        // opposite signs and the inside test below takes the centre in at
        // least one of them.
        auto sharedEdge = [&edge](const WindowVertex& a,
                                  const WindowVertex& b,
                                  float x,
                                  float y) {
            const bool fixedOrder = a.x < b.x || (a.x == b.x && a.y <= b.y);
            return fixedOrder ? edge(a, b, x, y) : -edge(b, a, x, y);
        };
        auto paintTriangles = [&](GLsizei targetWidth,
                                  GLsizei targetHeight,
                                  bool lowerLeft,
                                  auto&& writePixel) {
            if (targetWidth <= 0 || targetHeight <= 0) {
                return false;
            }
            bool touched = false;
            std::vector<std::uint8_t> touchedPixels;
            if (blendEnabled) {
                touchedPixels.assign(
                    static_cast<std::size_t>(targetWidth) *
                    static_cast<std::size_t>(targetHeight),
                    0u);
            }
            for (std::size_t i = 0; i + 2 < drawCount; i += 3) {
                const Impl::ImmediateModeVertex& va = drawVerts[i + 0];
                const Impl::ImmediateModeVertex& vb = drawVerts[i + 1];
                const Impl::ImmediateModeVertex& vc = drawVerts[i + 2];
                const WindowVertex a = toWindow(va);
                const WindowVertex b = toWindow(vb);
                const WindowVertex c = toWindow(vc);
                if (!a.ok || !b.ok || !c.ok) {
                    continue;
                }
                const float area = edge(a, b, c.x, c.y);
                if (std::fabs(area) <= 1.0e-6f) {
                    continue;
                }
                const float minTriX = std::min({a.x, b.x, c.x});
                const float maxTriX = std::max({a.x, b.x, c.x});
                const float minTriY = std::min({a.y, b.y, c.y});
                const float maxTriY = std::max({a.y, b.y, c.y});
                const GLint px0 = std::max<GLint>(
                    0, static_cast<GLint>(std::floor(minTriX)));
                const GLint px1 = std::min<GLint>(
                    targetWidth, static_cast<GLint>(std::ceil(maxTriX)));
                const GLint py0 = std::max<GLint>(
                    0, static_cast<GLint>(std::floor(minTriY)));
                const GLint py1 = std::min<GLint>(
                    targetHeight, static_cast<GLint>(std::ceil(maxTriY)));
                if (px0 >= px1 || py0 >= py1) {
                    continue;
                }
                for (GLint y = py0; y < py1; ++y) {
                    for (GLint x = px0; x < px1; ++x) {
                        if (!insideScissor(x, y)) {
                            continue;
                        }
                        const float sampleX = static_cast<float>(x) + 0.5f;
                        const float sampleY = static_cast<float>(y) + 0.5f;
                        const float ea = sharedEdge(b, c, sampleX, sampleY);
                        const float eb = sharedEdge(c, a, sampleX, sampleY);
                        const float ec = sharedEdge(a, b, sampleX, sampleY);
                        const bool inside = area > 0.0f
                            ? (ea >= -1.0e-5f && eb >= -1.0e-5f && ec >= -1.0e-5f)
                            : (ea <=  1.0e-5f && eb <=  1.0e-5f && ec <=  1.0e-5f);
                        if (!inside) {
                            continue;
                        }
                        const std::size_t pixelIndex =
                            static_cast<std::size_t>(y) *
                            static_cast<std::size_t>(targetWidth) +
                            static_cast<std::size_t>(x);
                        if (blendEnabled && touchedPixels[pixelIndex] != 0u) {
                            continue;
                        }
                        const float wa = ea / area;
                        const float wb = eb / area;
                        const float wc = ec / area;
                        std::uint8_t rgba[4];
                        shadeTrianglePixel(va, vb, vc, wa, wb, wc, rgba);
                        const GLint storageY =
                            lowerLeft ? (targetHeight - 1 - y) : y;
                        writePixel(x, storageY, rgba);
                        if (blendEnabled) {
                            touchedPixels[pixelIndex] = 1u;
                        }
                        touched = true;
                    }
                }
            }
            return touched;
        };

        if (impl_->state->boundDrawFramebuffer() == 0) {
            // A partial CPU mirror cannot become authoritative again after a
            // GPU-only draw invalidated it.  Re-seeding from the stale clear
            // bytes here would discard every earlier GPU-only primitive.
            if (!impl_->defaultFramebufferShadowValid ||
                impl_->defaultFramebufferRGBA8.empty()) {
                return false;
            }
            impl_->materializeDefaultFbShadowClear();
            const bool paintedDefault = paintTriangles(
                impl_->defaultFramebufferShadowWidth,
                impl_->defaultFramebufferShadowHeight,
                false,
                [&](GLint x, GLint storageY, std::uint8_t rgba[4]) {
                    const std::size_t offset =
                        (static_cast<std::size_t>(storageY) *
                         static_cast<std::size_t>(impl_->defaultFramebufferShadowWidth) +
                         static_cast<std::size_t>(x)) * 4u;
                    writeBlendedPixel(
                        impl_->defaultFramebufferRGBA8.data(), offset, rgba);
                });
            if (!paintedDefault) {
                return false;
            }
            impl_->defaultFramebufferShadowValid = true;
            return true;
        }

        GLFramebufferObject* fbo =
            impl_->objects->framebuffers().get(impl_->state->boundDrawFramebuffer());
        if (fbo == nullptr) {
            return false;
        }
        // The copy keeps a framebuffer object's rows in the order the GPU
        // draw stores them, and marks them so: a renderbuffer's top-first
        // under both clip origins (the vertex function takes UPPER_LEFT as
        // yd's sign; the window coordinates above carry it), a texture
        // image's top-first or in window order (immediateRowsInWindowOrder).
        const bool lowerLeft = true;
        const bool textureRowsTopFirst = !immediateRowsInWindowOrder;
        bool painted = false;
        for (GLenum drawBuffer : fbo->drawBuffers) {
            if (drawBuffer == GL_NONE) {
                continue;
            }
            const GLFramebufferAttachment* attachment =
                impl_->framebufferAttachment(*fbo, drawBuffer);
            if (attachment == nullptr) {
                continue;
            }
            if (attachment->kind == GLFramebufferAttachment::Kind::Renderbuffer) {
                GLRenderbufferObject* rb =
                    impl_->objects->renderbuffers().get(attachment->object);
                if (rb == nullptr || !rb->storageDefined ||
                    rb->width <= 0 || rb->height <= 0) {
                    continue;
                }
                const std::size_t bytes =
                    static_cast<std::size_t>(rb->width) *
                    static_cast<std::size_t>(rb->height) * 4u;
                if (rb->rgba8.size() < bytes) {
                    rb->rgba8.assign(bytes, 0);
                }
                impl_->materializeRenderbufferRGBA8Clear(*rb);
                const bool paintedRb = paintTriangles(
                    rb->width,
                    rb->height,
                    lowerLeft,
                    [&](GLint x, GLint storageY, std::uint8_t rgba[4]) {
                        const std::size_t offset =
                            (static_cast<std::size_t>(storageY) *
                             static_cast<std::size_t>(rb->width) +
                             static_cast<std::size_t>(x)) * 4u;
                        writeBlendedPixel(rb->rgba8.data(), offset, rgba);
                    });
                if (!paintedRb) {
                    continue;
                }
                rb->rgba8ShadowClearPending = false;
                rb->colorShadowAuthoritative = true;
                rb->framebufferReadbackYFlip = lowerLeft;
                painted = true;
            } else if (attachment->kind == GLFramebufferAttachment::Kind::Texture) {
                const auto resolved =
                    impl_->resolveTextureAttachmentStorage(*attachment);
                GLTextureObject* texture = resolved.storageTexture;
                if (!resolved.valid || texture == nullptr) {
                    continue;
                }
                auto level = texture->levels.find(resolved.level);
                if (level == texture->levels.end() || !level->second.defined) {
                    continue;
                }
                GLTextureImageLevel& image = level->second;
                // GL 4.6 core section 9.2.8: an attached layer of a
                // one-dimensional array texture is a one-dimensional image.
                // The array keeps its layer count in `height` and each
                // layer is one row: the layer's image is that row, one
                // texel high.
                const bool layerRows =
                    texture->target == GL_TEXTURE_1D_ARRAY;
                const GLsizei tw = std::max<GLsizei>(image.desc.width, 1);
                const GLsizei th =
                    (texture->target == GL_TEXTURE_1D || layerRows)
                    ? 1
                    : std::max<GLsizei>(image.desc.height, 1);
                const GLint layer = std::max<GLint>(resolved.layer, 0);
                const GLsizei depth = layerRows
                    ? std::max<GLsizei>(image.desc.height, 1)
                    : std::max<GLsizei>(image.desc.depth, 1);
                if (layer >= depth) {
                    continue;
                }
                if ((image.mipShadowEvicted ||
                     image.lazyFboCanonicalClearPending) &&
                    !impl_->materializeTextureMipShadowFromMetal(
                        *texture,
                        resolved.level,
                        Impl::TextureMipShadowMaterializeConsumer::UploadRebuild)) {
                    return false;
                }
                const std::size_t layerBytes =
                    static_cast<std::size_t>(tw) *
                    static_cast<std::size_t>(th) * 4u;
                const std::size_t bytes =
                    layerBytes * static_cast<std::size_t>(depth);
                if (image.rgba8.size() < bytes) {
                    image.rgba8.assign(bytes, 0);
                }
                const bool paintedTexture = paintTriangles(
                    tw,
                    th,
                    textureRowsTopFirst,
                    [&](GLint x, GLint storageY, std::uint8_t rgba[4]) {
                        const std::size_t offset =
                            static_cast<std::size_t>(layer) * layerBytes +
                            (static_cast<std::size_t>(storageY) *
                             static_cast<std::size_t>(tw) +
                             static_cast<std::size_t>(x)) * 4u;
                        writeBlendedPixel(image.rgba8.data(), offset, rgba);
                    });
                if (!paintedTexture) {
                    continue;
                }
                impl_->clearTextureLazyFboCanonicalClear(image);
                texture->colorShadowAuthoritative = true;
                setTextureLevelFramebufferYFlipped(
                    *texture, resolved.level, textureRowsTopFirst,
                    framebufferWriteCubeFace(*texture, *attachment,
                                             resolved.layer));
                if (textureRowsTopFirst) {
                    texture->wasFramebufferRenderedTo = true;
                }
                impl_->finishLazyFboCanonicalClearTextureCpuShadowWrite(
                    attachment->object,
                    "immediate-shadow-mirror");
                painted = true;
            }
        }
        return painted;
    };

    void* fixedFunctionSamplerState = nullptr;
    void* fixedFunctionSamplerState1 = nullptr;
    GLenum fixedFunctionTextureInternalFormat = 0;
    GLenum fixedFunctionTextureInternalFormat1 = 0;
    GLenum fixedFunctionTextureTarget = 0;
    GLenum fixedFunctionTextureTarget1 = 0;
    GLTextureParameters fixedFunctionTextureParams;
    GLTextureParameters fixedFunctionTextureParams1;
    bool fixedFunctionTextureParamsValid = false;
    bool fixedFunctionTextureParamsValid1 = false;
    bool fixedFunctionTextureSampleYFlip = false;
    bool fixedFunctionTextureSampleYFlip1 = false;
    auto resolveFixedFunctionTexture = [&](GLuint unit,
                                           void*& samplerState,
                                           GLenum& internalFormat,
                                           GLenum& targetOut,
                                           GLTextureParameters& paramsOut,
                                           bool& paramsValid,
                                           bool& sampleYFlip,
                                           const Impl::ImmediateModeVertex* sampleVertices,
                                           std::size_t sampleVertexCount,
                                           const Matrix4& sampleMvp) -> void* {
        // GL 2.1 section 3.8.15 precedence when several targets are enabled on a
        // unit: CUBE_MAP > 3D > RECTANGLE > 2D > 1D.
        for (GLenum target : {GL_TEXTURE_CUBE_MAP, GL_TEXTURE_3D,
                              GL_TEXTURE_RECTANGLE, GL_TEXTURE_2D,
                              GL_TEXTURE_1D}) {
            // Texturing is enabled per texture unit (GL 4.6 compatibility
            // section 16.2), and name 0 is the default texture of the
            // target on every unit.
            if (!impl_->state->isTextureEnableIndexed(target, unit)) {
                continue;
            }
            const GLuint texName = impl_->state->boundTextureOnUnit(unit, target);
            GLTextureObject* tex = texName != 0
                ? impl_->objects->textures().get(texName)
                : impl_->compatDefaultTexture(target);
            // The enabled texture is applied when it is complete (GL 4.6
            // compatibility sections 8.17.2 and 16.2), also when a copy
            // into it released its Metal texture: the Metal texture is
            // rebuilt from the CPU copies before the lookup.
            if (tex == nullptr ||
                !impl_->rebuildReleasedTextureStorage(*tex, texName)) {
                continue;
            }
            const GLTextureParameters effectiveParams =
                impl_->effectiveFixedFunctionTextureParams(unit, *tex);
            if (!impl_->sampledTextureCompleteForSampler(*tex, effectiveParams)) {
                continue;
            }
            const GLuint samplerName = impl_->state->boundSampler(unit);
            GLSamplerObject* sampler = samplerName != 0
                ? impl_->objects->samplers().get(samplerName)
                : nullptr;
            if (sampler != nullptr && sampler->instantiated) {
                samplerState = impl_->samplerStateForTarget(*sampler, target);
            }
            if (samplerState == nullptr) {
                (void)impl_->rebuildTextureSamplerState(texName, *tex);
                samplerState = tex->metalSampler;
            }
            internalFormat = tex->desc.internalFormat;
            targetOut = target;
            paramsOut = effectiveParams;
            paramsValid = true;
            sampleYFlip =
                (target == GL_TEXTURE_2D || target == GL_TEXTURE_3D) &&
                isColorFormat(tex->desc.internalFormat) &&
                impl_->fixedFunctionTextureSampleYFlip(
                    unit, *tex, sampleVertices, sampleVertexCount, sampleMvp);
            return impl_->srgbDecodeSamplingTexture(
                *tex, impl_->resolveSwizzledTexture(*tex), effectiveParams);
        }
        targetOut = 0;
        paramsValid = false;
        sampleYFlip = false;
        return nullptr;
    };

    // Vertices rebuilt by the fixed-function vertex state above carry no
    // snapshots: a vertex shader reading the attributes the snapshots carry
    // takes their current values at every vertex.
    std::vector<ImmediateGenericAttribSnapshot> currentValueSnapshots;
    if (drawGenericAttribs == nullptr && drawVerts != nullptr && drawCount > 0 &&
        impl_->programReadsImmediateSnapshotInput(immediateProgramName)) {
        currentValueSnapshots.assign(
            drawCount, impl_->currentImmediateGenericAttribSnapshot());
        // Vertices the rebuild lit (a program whose vertex stage the link
        // wrote for fixed-function processing) carry the secondary colour
        // lighting produces, (0, 0, 0, 1) with the colour control
        // SINGLE_COLOR (section 12.2.1.1), not the current one.
        if (fixedFunctionVertexOperations &&
            impl_->state->isEnabled(GL_LIGHTING)) {
            for (auto& snapshot : currentValueSnapshots) {
                snapshot.conventional[
                    Impl::ImmediateModeCapture::kConventionalSecondaryColorRow] =
                    {0.0f, 0.0f, 0.0f, 1.0f};
            }
        }
        drawGenericAttribs = currentValueSnapshots.data();
    }
    // Points and lines expanded into triangles above are not polygons:
    // polygon stipple does not apply to them (GL 4.6 compatibility
    // section 14.6.2).
    impl_->immediateTranslatedDrawHoldsNoPolygons =
        polygonOffsetPrimitiveMode != GL_TRIANGLES;
    // GL_NV_fill_rectangle: the rectangles formed above are the triangles to
    // fill.
    impl_->immediateTranslatedDrawFillRectanglesFormed = fillRectanglesFormed;
    // GL_NV_viewport_swizzle: points and lines expanded into triangles above
    // hold clip coordinates that viewport 0's swizzle has taken already (the
    // expansion works in the window coordinates after it), so a program draw
    // of them hands the encoder no swizzle of its own.
    struct ViewportSwizzledOnCpu {
        bool& flag;
        const bool saved;
        ViewportSwizzledOnCpu(bool& f, bool on) : flag(f), saved(f) {
            flag = flag || on;
        }
        ~ViewportSwizzledOnCpu() { flag = saved; }
    } viewportSwizzledOnCpu(impl_->viewportSwizzleAppliedOnCpu,
                            !screenExpanded.empty());
    const bool drawnAsTranslatedProgram = impl_->encodeImmediateTranslatedProgramDraw(
            drawMode,
            drawVerts,
            drawCount,
            sizeof(Impl::ImmediateModeVertex),
            "glEnd-immediate-translated",
            nullptr,
            0,
            0,
            std::numeric_limits<std::size_t>::max(),
            1,
            0,
            0,
            drawGenericAttribs,
            drawGenericAttribs != nullptr
                ? sizeof(ImmediateGenericAttribSnapshot)
                : 0,
            drawGenericAttribs != nullptr ? drawCount : 0,
            &drawMvp,
            false,
            /*takeBoundPipeline=*/true);
    impl_->immediateTranslatedDrawHoldsNoPolygons = false;
    impl_->immediateTranslatedDrawFillRectanglesFormed = false;
    if (drawnAsTranslatedProgram) {
        return;
    }
    if (immediateTargetsIntegerColorAttachment) {
        impl_->immediate.vertices.clear();
        impl_->immediate.materialSnapshots.clear();
        impl_->immediate.captureGenericAttribSnapshots = false;
        impl_->immediate.genericAttribSnapshots.clear();
        impl_->immediate.normalSnapshots.clear();
        impl_->immediate.edgeFlags.clear();
        pushError(GL_INVALID_OPERATION, "glEnd",
                  "immediate-mode color draw cannot target integer color attachment");
        return;
    }

    ImmediateDrawInfo info;
    info.mode = drawMode;
    info.vertices = drawVerts;
    info.vertexCount = drawCount;
    info.vertexStride = sizeof(Impl::ImmediateModeVertex);
    info.mvp = drawClipMvp;
    info.metalTexture = resolveFixedFunctionTexture(
        0, fixedFunctionSamplerState, fixedFunctionTextureInternalFormat,
        fixedFunctionTextureTarget, fixedFunctionTextureParams,
        fixedFunctionTextureParamsValid, fixedFunctionTextureSampleYFlip,
        drawVerts, drawCount, drawClipMvp);
    info.metalTexture1 = resolveFixedFunctionTexture(
        1, fixedFunctionSamplerState1, fixedFunctionTextureInternalFormat1,
        fixedFunctionTextureTarget1, fixedFunctionTextureParams1,
        fixedFunctionTextureParamsValid1, fixedFunctionTextureSampleYFlip1,
        drawVerts, drawCount, drawClipMvp);
    // Texture units are enabled and applied independently (GL 4.6
    // compatibility section 16.2): a unit with no texture to apply passes
    // the fragment on unaltered. When that is unit 0, unit 1's texture
    // takes the draw's first texture slot.
    if (info.metalTexture == nullptr && info.metalTexture1 != nullptr) {
        info.metalTexture = info.metalTexture1;
        info.metalTexture1 = nullptr;
        fixedFunctionSamplerState = fixedFunctionSamplerState1;
        fixedFunctionSamplerState1 = nullptr;
        fixedFunctionTextureInternalFormat =
            fixedFunctionTextureInternalFormat1;
        fixedFunctionTextureInternalFormat1 = 0;
        fixedFunctionTextureTarget = fixedFunctionTextureTarget1;
        fixedFunctionTextureTarget1 = 0;
        fixedFunctionTextureParams = fixedFunctionTextureParams1;
        fixedFunctionTextureParamsValid = true;
        fixedFunctionTextureParamsValid1 = false;
        fixedFunctionTextureSampleYFlip = fixedFunctionTextureSampleYFlip1;
        fixedFunctionTextureSampleYFlip1 = false;
        info.textureUnit = 1;
    }
    info.metalSamplerState = fixedFunctionSamplerState;
    info.metalSamplerState1 = fixedFunctionSamplerState1;
    info.textureTarget = fixedFunctionTextureTarget;
    info.textureTarget1 = fixedFunctionTextureTarget1;
    info.textureSampleYFlip = fixedFunctionTextureSampleYFlip;
    info.textureSampleYFlip1 = fixedFunctionTextureSampleYFlip1;
    if (fixedFunctionTextureParamsValid) {
        info.textureWrapS = fixedFunctionTextureParams.wrapS;
        info.textureWrapT = fixedFunctionTextureParams.wrapT;
        info.textureWrapR = fixedFunctionTextureParams.wrapR;
        // GL 4.6 compatibility section 8.13.1: with seamless filtering
        // disabled a cube map lookup keeps to the selected face; the
        // fragment function does so exactly for CLAMP_TO_EDGE. Filtering
        // is seamless while the global enable is on or the texture's (or
        // its unit's sampler object's) TEXTURE_CUBE_MAP_SEAMLESS is TRUE
        // (AMD_seamless_cubemap_per_texture).
        info.textureCubeFaceClamp =
            fixedFunctionTextureTarget == GL_TEXTURE_CUBE_MAP &&
            !impl_->state->isEnabled(GL_TEXTURE_CUBE_MAP_SEAMLESS) &&
            fixedFunctionTextureParams.cubeMapSeamless == GL_FALSE &&
            fixedFunctionTextureParams.wrapS == GL_CLAMP_TO_EDGE &&
            fixedFunctionTextureParams.wrapT == GL_CLAMP_TO_EDGE;
        info.textureMinFilter = fixedFunctionTextureParams.minFilter;
        info.textureMagFilter = fixedFunctionTextureParams.magFilter;
        info.textureBorderColor = appglImmediateResolvedBorderColor(
            fixedFunctionTextureInternalFormat,
            fixedFunctionTextureParams);
        info.textureLodBias = impl_->fixedFunctionLodBias(
            info.textureUnit, fixedFunctionTextureParams);
    }
    if (fixedFunctionTextureParamsValid1) {
        info.textureWrapS1 = fixedFunctionTextureParams1.wrapS;
        info.textureWrapT1 = fixedFunctionTextureParams1.wrapT;
        info.textureWrapR1 = fixedFunctionTextureParams1.wrapR;
        info.textureMinFilter1 = fixedFunctionTextureParams1.minFilter;
        info.textureMagFilter1 = fixedFunctionTextureParams1.magFilter;
        info.textureBorderColor1 = appglImmediateResolvedBorderColor(
            fixedFunctionTextureInternalFormat1,
            fixedFunctionTextureParams1);
        info.textureLodBias1 = impl_->fixedFunctionLodBias(
            info.textureUnit1, fixedFunctionTextureParams1);
    }
    if (appglCompatProfileEnabled()) {
        // Each texture unit is paired with its own texture environment
        // (GL 4.6 compatibility section 16.2): a slot takes the environment
        // of the unit it serves, not the active unit's.
        const std::uint32_t textureBaseClass =
            appglImmediateTextureBaseClass(
                fixedFunctionTextureInternalFormat,
                fixedFunctionTextureParamsValid ? &fixedFunctionTextureParams : nullptr);
        if (textureBaseClass != 0u) {
            const auto& env = impl_->texEnvUnits[info.textureUnit];
            info.textureEnvMode = env.mode;
            info.textureBaseClass = textureBaseClass;
            info.textureSampleIsDepth =
                appglImmediateTextureFormatIsDepth(fixedFunctionTextureInternalFormat);
            if (fixedFunctionTextureParamsValid) {
                info.textureCompareFunc = appglImmediateTextureCompareFunc(
                    fixedFunctionTextureInternalFormat, fixedFunctionTextureParams);
                info.textureCompareClamp = appglImmediateTextureDepthIsFixedPoint(
                    fixedFunctionTextureInternalFormat);
                info.textureCompareBorderDepth =
                    fixedFunctionTextureParams.borderColor[0];
            }
            info.textureEnvColor = {
                env.color[0],
                env.color[1],
                env.color[2],
                env.color[3],
            };
            info.textureCombineRGB = env.combineRGB;
            info.textureCombineAlpha = env.combineAlpha;
            info.textureSourceRGB = env.sourceRGB;
            info.textureSourceAlpha = env.sourceAlpha;
            info.textureOperandRGB = env.operandRGB;
            info.textureOperandAlpha = env.operandAlpha;
            info.textureRGBScale = env.rgbScale;
            info.textureAlphaScale = env.alphaScale;
            info.textureEnvExtension = env.extension;
        }
        if (fixedFunctionTextureParamsValid1) {
            info.textureBaseClass1 =
                appglImmediateTextureBaseClass(
                    fixedFunctionTextureInternalFormat1,
                    &fixedFunctionTextureParams1);
            info.textureSampleIsDepth1 =
                appglImmediateTextureFormatIsDepth(
                    fixedFunctionTextureInternalFormat1);
            info.textureCompareFunc1 = appglImmediateTextureCompareFunc(
                fixedFunctionTextureInternalFormat1, fixedFunctionTextureParams1);
            info.textureCompareClamp1 = appglImmediateTextureDepthIsFixedPoint(
                fixedFunctionTextureInternalFormat1);
            info.textureCompareBorderDepth1 =
                fixedFunctionTextureParams1.borderColor[0];
            if (info.textureBaseClass1 != 0u) {
                const auto& env1 = impl_->texEnvUnits[info.textureUnit1];
                info.textureEnvMode1 = env1.mode;
                info.textureEnvColor1 = {
                    env1.color[0],
                    env1.color[1],
                    env1.color[2],
                    env1.color[3],
                };
                info.textureCombineRGB1 = env1.combineRGB;
                info.textureCombineAlpha1 = env1.combineAlpha;
                info.textureSourceRGB1 = env1.sourceRGB;
                info.textureSourceAlpha1 = env1.sourceAlpha;
                info.textureOperandRGB1 = env1.operandRGB;
                info.textureOperandAlpha1 = env1.operandAlpha;
                info.textureRGBScale1 = env1.rgbScale;
                info.textureAlphaScale1 = env1.alphaScale;
                info.textureEnvExtension1 = env1.extension;
            }
        }
    }
    info.fragmentShadingRate = GL_SHADING_RATE_1X1_PIXELS_EXT;
    {
        GLsizei fboW = 0;
        GLsizei fboH = 0;
        void* fboDSTex = nullptr;
        std::uint32_t fboArrayLen = 0;
        std::uint32_t fboDSSlice = 0;
        std::uint32_t fboDSLevel = 0;
        std::array<void*, 7> extraColTex = {};
        std::array<std::uint32_t, 8> colSlices = {};
        std::array<std::uint32_t, 8> colLevels = {};
        std::array<TranslatedDrawInfo::FboColorAlphaMode, 8> colAlphaModes = {};
        void* fboColTex = impl_->resolveFBOColorTarget(
            fboW,
            fboH,
            fboDSTex,
            &fboArrayLen,
            &extraColTex,
            &colSlices,
            &colLevels,
            &colAlphaModes,
            &fboDSSlice,
            &fboDSLevel);
        info.fboColorTexture = fboColTex;
        info.fboDepthStencilTexture = fboDSTex;
        // Companion to the line above: when the FBO carries depth and
        // stencil in two different images, the single fboDepthStencilTexture
        // slot holds only the depth image and the stencil one is dropped.
        info.fboStencilTexture = impl_->resolveFBOSeparateStencilTarget(
            &info.fboStencilSlice, &info.fboStencilLevel);
        info.fboExtraColorTextures = extraColTex;
        info.fboColorSlices = colSlices;
        info.fboColorLevels = colLevels;
        info.fboColorAlphaModes = colAlphaModes;
        info.fboColorSlice = colSlices[0];
        info.fboColorLevel = colLevels[0];
        info.fboColorAlphaMode = colAlphaModes[0];
        info.fboDepthStencilSlice = fboDSSlice;
        info.fboDepthStencilLevel = fboDSLevel;
        info.fboWidth = fboW;
        info.fboHeight = fboH;
        const auto& vp = impl_->state->viewport();
        info.viewportX = vp.x;
        info.viewportY = vp.y;
        info.viewportWidth = vp.width;
        info.viewportHeight = vp.height;
        const auto& dr = impl_->state->depthRange();
        info.depthRangeNear = dr.nearValue;
        info.depthRangeFar = dr.farValue;
        info.clipOrigin = impl_->state->clipOrigin();
        info.clipDepthMode = impl_->state->clipDepthMode();
        // Multisample rasterization and the draw framebuffer's
        // programmable sample locations: the sample positions of the
        // draw's pass.
        info.multisampleRasterizationEnabled =
            impl_->state->isEnabled(GL_MULTISAMPLE);
        drawFramebufferSampleLocations(info.sampleLocations);
        // The window rectangles test (GL_EXT_window_rectangles), for a
        // framebuffer object.
        info.windowRectangles = impl_->state->boundDrawFramebuffer() != 0
            ? impl_->windowRectangles
            : WindowRectangles{};
        info.depthClampEnabled = impl_->state->isEnabled(GL_DEPTH_CLAMP);
        info.depthClampClippedPlane = appglDepthClampClippedPlane(
            impl_->state->isEnabled(GL_DEPTH_CLAMP_NEAR_AMD),
            impl_->state->isEnabled(GL_DEPTH_CLAMP_FAR_AMD));
        // GL_EXT_depth_bounds_test: the test and its bounds.
        info.depthBoundsTestEnabled = impl_->depthBoundsTestApplies();
        info.depthBoundsMin =
            static_cast<float>(impl_->state->depthBounds().zmin);
        info.depthBoundsMax =
            static_cast<float>(impl_->state->depthBounds().zmax);
        info.depthTestEnabled = impl_->state->isEnabled(GL_DEPTH_TEST);
        info.depthFunc = impl_->state->depthState().func;
        info.depthWriteMask = (impl_->state->depthState().writeMask != GL_FALSE);
        {
            const auto& stencil = impl_->state->stencilState();
            info.stencilTestEnabled = impl_->state->isEnabled(GL_STENCIL_TEST);
            info.stencilFrontFunc = stencil.front.func;
            info.stencilFrontRef = stencil.front.ref;
            info.stencilFrontValueMask = stencil.front.valueMask;
            info.stencilFrontFail = stencil.front.fail;
            info.stencilFrontDepthFail = stencil.front.depthFail;
            info.stencilFrontDepthPass = stencil.front.depthPass;
            info.stencilFrontWriteMask = stencil.front.writeMask;
            info.stencilBackFunc = stencil.back.func;
            info.stencilBackRef = stencil.back.ref;
            info.stencilBackValueMask = stencil.back.valueMask;
            info.stencilBackFail = stencil.back.fail;
            info.stencilBackDepthFail = stencil.back.depthFail;
            info.stencilBackDepthPass = stencil.back.depthPass;
            info.stencilBackWriteMask = stencil.back.writeMask;
        }
        maskMissingFboDepthStencilAttachmentsForDraw(*impl_, info);
        info.frontFace = impl_->state->rasterState().frontFace;
        info.polygonOffsetEnabled = polygonOffsetEnabledForBatch;
        // Polygon stipple masks the fragments of polygons rasterized in
        // FILL mode (GL 4.6 compatibility section 14.6.2): the primitives
        // of this draw when its primitive class before the point and line
        // expansion is triangles.
        info.polygonStippleEnabled =
            polygonOffsetPrimitiveMode == GL_TRIANGLES &&
            impl_->state->isEnabled(GL_POLYGON_STIPPLE);
        if (info.polygonStippleEnabled) {
            info.polygonStipple = impl_->polygonStipple;
        }
        // Colour logical operation (GL 4.6 compatibility section 17.3.9).
        info.logicOpEnabled = impl_->state->isEnabled(GL_COLOR_LOGIC_OP);
        info.logicOp = impl_->fixedFunctionLogicOp;
        info.polygonOffsetFactor = rasterStateForPolygonMode.polygonOffsetFactor;
        info.polygonOffsetUnits = rasterStateForPolygonMode.polygonOffsetUnits;
        info.polygonOffsetClamp = rasterStateForPolygonMode.polygonOffsetClamp;
        // Fragment colour clamping (GL 4.6 compatibility sections 15.2.3
        // and 18.1.1): the fragment functions clamp the final colour.
        info.clampFragmentColor = impl_->fragmentColorClampActive();
        // The fragment coverage mask the draw applies (GL 4.6 section
        // 14.9.3); all ones unless it removes a sample.
        info.sampleMask = impl_->fragmentCoverageSampleMaskForDraw();
        const auto& alphaTest = impl_->state->alphaTestState();
        info.alphaTestEnabled =
            appglCompatFeatureEnabled(AppGLCompatFeature::AlphaTest) &&
            impl_->state->isEnabled(GL_ALPHA_TEST);
        info.alphaTestFunc = alphaTest.func;
        // The stored reference is unclamped (ARB_color_buffer_float); §17.3.4 clamps
        // it for the comparison iff the draw buffer is fixed-point -- NOT the §6.1.2
        // query predicate this site used before (CLAMP_FRAGMENT_COLOR), which let a
        // FALSE clamp mode on an RGBA8 buffer compare alpha against 7.0.
        info.alphaTestRef = impl_->alphaTestReferenceForDraw();
        const auto& glBlend = impl_->state->blendState();
        info.blend.enabled =
            impl_->state->isEnabled(GL_BLEND) &&
            !impl_->state->isEnabled(GL_COLOR_LOGIC_OP);
        info.blend.srcRGB = glBlend.srcRGB;
        info.blend.dstRGB = glBlend.dstRGB;
        info.blend.srcAlpha = glBlend.srcAlpha;
        info.blend.dstAlpha = glBlend.dstAlpha;
        info.blend.equationRGB = glBlend.equationRGB;
        info.blend.equationAlpha = glBlend.equationAlpha;
        std::memcpy(info.blend.color, glBlend.color, sizeof(info.blend.color));
        info.blend.colorMaskR = (glBlend.colorMask[0] != GL_FALSE);
        info.blend.colorMaskG = (glBlend.colorMask[1] != GL_FALSE);
        info.blend.colorMaskB = (glBlend.colorMask[2] != GL_FALSE);
        info.blend.colorMaskA = (glBlend.colorMask[3] != GL_FALSE);
        info.drawBufferBlendDiffers = fillDrawBufferBlendStates(
            *impl_->state, info.blend,
            !impl_->state->isEnabled(GL_COLOR_LOGIC_OP),
            info.drawBufferBlend);
        info.scissorTestEnabled = impl_->state->isEnabled(GL_SCISSOR_TEST);
        const auto& sc = impl_->state->scissor();
        info.scissorX = sc.x;
        info.scissorY = sc.y;
        info.scissorWidth = sc.width;
        info.scissorHeight = sc.height;
    }

    auto paintImmediateDepthFilledRectToShadow = [&]() -> bool {
        if (!appglCompatProfileEnabled() || depthBoundsTested ||
            userClipApplied ||
            impl_->state->boundDrawFramebuffer() != 0 ||
            drawMode != GL_TRIANGLES ||
            drawVerts == nullptr ||
            drawCount < 3 ||
            impl_->state->isEnabled(GL_STENCIL_TEST) ||
            impl_->state->isEnabled(GL_POLYGON_STIPPLE) ||
            polygonOffsetEnabledForBatch ||
            !impl_->state->isEnabled(GL_DEPTH_TEST)) {
            return false;
        }
        if (impl_->state->depthState().writeMask == GL_FALSE) {
            return impl_->defaultFramebufferDepthShadowValid;
        }
        // One depth a pixel cannot hold the depths a multisample draw
        // writes to the samples of an edge pixel (GL 4.6 section 14.3.1).
        if (impl_->state->isEnabled(GL_MULTISAMPLE) &&
            impl_->drawFramebufferSamples() > 1) {
            return false;
        }
        impl_->ensureDefaultFramebufferDepthStencilShadow();
        if (!impl_->defaultFramebufferDepthShadowValid ||
            impl_->defaultFramebufferDepth32.empty()) {
            return false;
        }
        const auto& vp = impl_->state->viewport();
        if (vp.width <= 0 || vp.height <= 0) {
            return false;
        }
        const auto& dr = impl_->state->depthRange();
        struct WindowVertex {
            float x = 0.0f;
            float y = 0.0f;
            float z = 0.0f;
            bool ok = false;
        };
        auto toWindow = [&](const Impl::ImmediateModeVertex& src) {
            WindowVertex out;
            float clip[4] = {};
            for (int row = 0; row < 4; ++row) {
                clip[row] =
                    drawClipMvp.m[0 * 4 + row] * src.position[0] +
                    drawClipMvp.m[1 * 4 + row] * src.position[1] +
                    drawClipMvp.m[2 * 4 + row] * src.position[2] +
                    drawClipMvp.m[3 * 4 + row] * src.position[3];
            }
            if (clip[3] == 0.0f ||
                !std::isfinite(clip[0]) ||
                !std::isfinite(clip[1]) ||
                !std::isfinite(clip[2]) ||
                !std::isfinite(clip[3])) {
                return out;
            }
            const float invW = 1.0f / clip[3];
            const float ndcX = clip[0] * invW;
            const float ndcY = clip[1] * invW;
            const float ndcZ = clip[2] * invW;
            const GLenum clipDepthMode = impl_->state->clipDepthMode();
            const float zClipMin =
                clipDepthMode == GL_ZERO_TO_ONE ? 0.0f : -1.0f;
            if (ndcZ < zClipMin || ndcZ > 1.0f) {
                return out;
            }
            const double normalizedDepth =
                clipDepthMode == GL_ZERO_TO_ONE
                    ? static_cast<double>(ndcZ)
                    : (static_cast<double>(ndcZ) + 1.0) * 0.5;
            out.x = static_cast<float>(vp.x) +
                (ndcX + 1.0f) * 0.5f *
                static_cast<float>(vp.width);
            out.y = appglClipControlWindowY(impl_->state->clipOrigin(),
                                            vp.y,
                                            vp.height,
                                            ndcY);
            out.z = static_cast<float>(
                static_cast<double>(dr.nearValue) +
                normalizedDepth *
                    static_cast<double>(dr.farValue - dr.nearValue));
            out.ok = true;
            return out;
        };
        auto depthPasses = [&](GLfloat incoming, GLfloat current) {
            switch (impl_->state->depthState().func) {
                case GL_NEVER:    return false;
                case GL_LESS:     return incoming < current;
                case GL_LEQUAL:   return incoming <= current;
                case GL_GREATER:  return incoming > current;
                case GL_GEQUAL:   return incoming >= current;
                case GL_EQUAL:    return incoming == current;
                case GL_NOTEQUAL: return incoming != current;
                case GL_ALWAYS:
                default:          return true;
            }
        };
        auto insideScissor = [&](GLint x, GLint y) {
            if (!impl_->state->isEnabled(GL_SCISSOR_TEST)) {
                return true;
            }
            const auto& sc = impl_->state->scissor();
            return x >= sc.x && y >= sc.y &&
                   x < sc.x + sc.width &&
                   y < sc.y + sc.height;
        };
        auto edge = [](const WindowVertex& a,
                       const WindowVertex& b,
                       float x,
                       float y) {
            return (x - a.x) * (b.y - a.y) -
                   (y - a.y) * (b.x - a.x);
        };
        // As in the colour copy: each edge is evaluated from its endpoints
        // in one fixed order, so a centre on an edge two triangles share
        // lies in at least one of them (GL 4.6 section 14.6.1).
        auto sharedEdge = [&edge](const WindowVertex& a,
                                  const WindowVertex& b,
                                  float x,
                                  float y) {
            const bool fixedOrder = a.x < b.x || (a.x == b.x && a.y <= b.y);
            return fixedOrder ? edge(a, b, x, y) : -edge(b, a, x, y);
        };

        bool touched = false;
        for (std::size_t i = 0; i + 2 < drawCount; i += 3) {
            const WindowVertex a = toWindow(drawVerts[i + 0]);
            const WindowVertex b = toWindow(drawVerts[i + 1]);
            const WindowVertex c = toWindow(drawVerts[i + 2]);
            if (!a.ok || !b.ok || !c.ok) {
                return false;
            }
            const float area = edge(a, b, c.x, c.y);
            if (std::fabs(area) <= 1.0e-6f) {
                continue;
            }
            const float minTriX = std::min({a.x, b.x, c.x});
            const float maxTriX = std::max({a.x, b.x, c.x});
            const float minTriY = std::min({a.y, b.y, c.y});
            const float maxTriY = std::max({a.y, b.y, c.y});
            GLint px0 = std::max<GLint>(
                0, static_cast<GLint>(std::floor(minTriX)));
            GLint px1 = std::min<GLint>(
                impl_->defaultFramebufferDepthStencilShadowWidth,
                static_cast<GLint>(std::ceil(maxTriX)));
            GLint py0 = std::max<GLint>(
                0, static_cast<GLint>(std::floor(minTriY)));
            GLint py1 = std::min<GLint>(
                impl_->defaultFramebufferDepthStencilShadowHeight,
                static_cast<GLint>(std::ceil(maxTriY)));
            if (px0 >= px1 || py0 >= py1) {
                continue;
            }
            const std::uint64_t areaPixels =
                static_cast<std::uint64_t>(px1 - px0) *
                static_cast<std::uint64_t>(py1 - py0);
            if (areaPixels > 65536u) {
                return false;
            }
            for (GLint y = py0; y < py1; ++y) {
                for (GLint x = px0; x < px1; ++x) {
                    if (!insideScissor(x, y)) {
                        continue;
                    }
                    const float sampleX = static_cast<float>(x) + 0.5f;
                    const float sampleY = static_cast<float>(y) + 0.5f;
                    const float ea = sharedEdge(b, c, sampleX, sampleY);
                    const float eb = sharedEdge(c, a, sampleX, sampleY);
                    const float ec = sharedEdge(a, b, sampleX, sampleY);
                    const bool inside = area > 0.0f
                        ? (ea >= -1.0e-5f &&
                           eb >= -1.0e-5f &&
                           ec >= -1.0e-5f)
                        : (ea <= 1.0e-5f &&
                           eb <= 1.0e-5f &&
                           ec <= 1.0e-5f);
                    if (!inside) {
                        continue;
                    }
                    const float wa = ea / area;
                    const float wb = eb / area;
                    const float wc = ec / area;
                    // Vertices of one depth give that depth at every
                    // fragment (GL 4.6 section 14.6.1, equation 14.10);
                    // the rounded weights need not sum to one exactly.
                    const GLfloat incomingDepth = std::clamp(
                        (a.z == b.z && b.z == c.z)
                            ? a.z
                            : a.z * wa + b.z * wb + c.z * wc,
                        0.0f,
                        1.0f);
                    const std::size_t offset =
                        static_cast<std::size_t>(y) *
                        static_cast<std::size_t>(
                            impl_->defaultFramebufferDepthStencilShadowWidth) +
                        static_cast<std::size_t>(x);
                    if (depthPasses(incomingDepth,
                                    impl_->defaultFramebufferDepth32[offset])) {
                        impl_->defaultFramebufferDepth32[offset] = incomingDepth;
                        touched = true;
                    }
                }
            }
        }
        if (touched) {
            impl_->defaultFramebufferDepthShadowValid = true;
        }
        return touched;
    };

    // GL_NV_fill_rectangle (the extension's changes to section 14.6.4): in
    // the FILL_RECTANGLE_NV polygon mode each triangle is filled as its
    // window-aligned bounding box (fillRectanglesFormed above); a draw of
    // triangles this route did not replace by their rectangles is refused by
    // name and draws nothing. Points and lines (those expanded into
    // triangles above among them) are drawn as they are.
    if (impl_->state->fillRectangleRasterization() &&
        polygonOffsetPrimitiveMode == GL_TRIANGLES && !fillRectanglesFormed) {
        appglReportFillRectangleRefusal("fixed-function", "triangles-not-filled");
        return;
    }
    if (!impl_->materializeLazyFboCanonicalClearsForDrawFramebuffer()) {
        return;
    }
    // A draw the encoder refuses by name writes nothing: no write is
    // recorded for it.
    bool encodedNothing = false;
    info.encodedNothingOut = &encodedNothing;
    // The encoder stores a framebuffer object's colour rows in the order its
    // images hold (fixedFunctionDrawStoresWindowOrderRows: window order, or
    // top-first under both clip origins) and the rows of every other target
    // top-first (encodeImmediateModeDrawPass); each image keeps one order
    // before the draw, and the draw is marked so.
    immediateRowsInWindowOrder = impl_->fixedFunctionDrawStoresWindowOrderRows(
        info.depthTestEnabled, info.stencilTestEnabled,
        info.depthBoundsTestEnabled,
        info.blend.enabled && info.blend.advancedEquation);
    info.rowsInWindowOrder = immediateRowsInWindowOrder;
    impl_->keepDrawFramebufferDepthStencilRowOrder(
        true,
        Impl::drawStateWritesDepth(info),
        Impl::drawStateWritesStencil(info),
        "fixed-function-draw");
    impl_->keepDrawFramebufferColorRowOrder(!immediateRowsInWindowOrder,
                                            "fixed-function-draw");
    const bool ok = impl_->frameGraph->encodeImmediateModeDraw(info);
    const bool drawEncoded = ok && !encodedNothing;
    bool filledRectShadowPainted = false;
    bool depthRectShadowPainted = false;
    if (drawEncoded) {
        impl_->markBoundDrawFramebufferWrites(
            0,
            info.depthTestEnabled && info.depthWriteMask,
            info.stencilTestEnabled,
            true);
        // The encoder wrote draw buffer 0's target, draw buffer 1's when it
        // is set, and every other draw buffer's unless the colour logical
        // operation is enabled: their rows run in the order it stored.
        impl_->markImmediateDrawColorRows(info.logicOpEnabled ? 2 : 8,
                                          !immediateRowsInWindowOrder);
        filledRectShadowPainted = paintImmediateFilledRectToShadow();
        if (impl_->state->boundDrawFramebuffer() == 0 &&
            !filledRectShadowPainted) {
            depthRectShadowPainted = paintImmediateDepthFilledRectToShadow();
        }
    }
    if (drawEncoded && impl_->state->boundDrawFramebuffer() == 0 &&
        !logicOpLineShadowPainted &&
        !lineStippleShadowPainted &&
        !filledRectShadowPainted) {
        impl_->defaultFramebufferShadowValid = false;
        impl_->defaultFramebufferStencilShadowValid = false;
        if (!depthRectShadowPainted) {
            impl_->defaultFramebufferDepthShadowValid = false;
        }
    }
    if (!ok) {
        emitDebugMessage(
            GL_DEBUG_SOURCE_API,
            GL_DEBUG_TYPE_ERROR,
            0,
            GL_DEBUG_SEVERITY_HIGH,
            "glEnd: MetalFrameGraph failed to encode immediate-mode draw"
        );
    }
}

void GLContext::newListCompat(GLuint list, GLenum mode) {
    if (list == 0) {
        pushError(GL_INVALID_VALUE, "glNewList", "list name 0 is invalid");
        return;
    }
    if (mode != GL_COMPILE && mode != GL_COMPILE_AND_EXECUTE) {
        pushError(GL_INVALID_ENUM, "glNewList",
                  "mode is not GL_COMPILE or GL_COMPILE_AND_EXECUTE");
        return;
    }
    if (impl_->displayLists.compiling || impl_->immediate.active) {
        pushError(GL_INVALID_OPERATION, "glNewList",
                  "cannot begin a display list while compiling a list or inside glBegin/glEnd");
        return;
    }
    auto& state = impl_->displayLists;
    state.compiling = true;
    state.compileAndExecute = mode == GL_COMPILE_AND_EXECUTE;
    state.currentList = list;
    state.compileCommands.clear();
    // The entry points carry the Begin and End rule into the list.
    impl_->refreshCommandChecks();
}

void GLContext::endListCompat() {
    auto& state = impl_->displayLists;
    if (!state.compiling) {
        pushError(GL_INVALID_OPERATION, "glEndList",
                  "no display list is currently being compiled");
        return;
    }
    state.lists[state.currentList].commands = state.compileCommands;
    state.compiling = false;
    state.compileAndExecute = false;
    state.currentList = 0;
    state.compileCommands.clear();
    impl_->immediate.active = false;
    impl_->setBetweenBeginAndEnd(false);
    impl_->immediate.suppressNextInvalidEnd = false;
    impl_->immediate.vertices.clear();
    impl_->immediate.materialSnapshots.clear();
    impl_->immediate.captureGenericAttribSnapshots = false;
    impl_->immediate.genericAttribSnapshots.clear();
    impl_->immediate.normalSnapshots.clear();
    impl_->immediate.edgeFlags.clear();
}

#ifndef GL_MAX_LIST_NESTING
#define GL_MAX_LIST_NESTING 0x0B31
#endif

void GLContext::callListCompat(GLuint list) {
    auto& state = impl_->displayLists;
    if (state.compiling && !state.replaying) {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::CallList;
        command.list = list;
        state.compileCommands.push_back(command);
        if (!state.compileAndExecute) {
            return;
        }
    }

    const auto found = state.lists.find(list);
    if (found == state.lists.end()) {
        return;
    }
    // GL 4.6 compatibility section 21.4: the nesting level of display lists
    // during execution is limited to the value GetIntegerv reports for
    // MAX_LIST_NESTING, at least 64. A list called beyond it is not
    // executed; the specification names no error for reaching the limit,
    // so none is generated.
    GLint maxListNesting = 64;
    (void)impl_->capabilities->queryInteger(GL_MAX_LIST_NESTING, &maxListNesting);
    if (maxListNesting < 1) {
        maxListNesting = 1;
    }
    if (state.replayDepth >= static_cast<unsigned int>(maxListNesting)) {
        return;
    }

    const bool previousReplaying = state.replaying;
    state.replaying = true;
    ++state.replayDepth;
    // Section 10.7.5 holds for the commands a list executes between Begin
    // and End as for commands issued there: only the vertex data commands,
    // Material, EdgeFlag, CallList and End may run; any other one generates
    // INVALID_OPERATION and has no effect, a Begin the list holds included.
    auto allowedBetweenBeginAndEnd = [](const Impl::DisplayListCommand& command) {
        using Kind = Impl::DisplayListCommand::Kind;
        switch (command.kind) {
            case Kind::End:
            case Kind::Vertex:
            case Kind::Color:
            case Kind::SecondaryColor:
            case Kind::TexCoord:
            case Kind::Normal:
            case Kind::Material:
            case Kind::CallList:
                return true;
            case Kind::Callback:
                return command.vertexData;
            default:
                return false;
        }
    };
    for (const auto& command : found->second.commands) {
        if (impl_->betweenBeginAndEnd && !allowedBetweenBeginAndEnd(command)) {
            pushError(GL_INVALID_OPERATION, "glCallList",
                      "the list holds a command that is not allowed between glBegin and glEnd");
            continue;
        }
        switch (command.kind) {
            case Impl::DisplayListCommand::Kind::Clear:
                clear(static_cast<GLbitfield>(command.enumValue));
                break;
            case Impl::DisplayListCommand::Kind::Begin:
                beginImmediate(command.enumValue);
                break;
            case Impl::DisplayListCommand::Kind::End:
                endImmediate();
                break;
            case Impl::DisplayListCommand::Kind::Vertex:
                immediateVertex(command.values[0],
                                command.values[1],
                                command.values[2],
                                command.values[3]);
                break;
            case Impl::DisplayListCommand::Kind::Color:
                immediateColor(command.values[0],
                               command.values[1],
                               command.values[2],
                               command.values[3]);
                break;
            case Impl::DisplayListCommand::Kind::SecondaryColor:
                setSecondaryColorCompat(command.values[0],
                                        command.values[1],
                                        command.values[2]);
                break;
            case Impl::DisplayListCommand::Kind::TexCoord:
                immediateTexCoord(static_cast<unsigned int>(command.first),
                                  command.values[0],
                                  command.values[1],
                                  command.values[2],
                                  command.values[3]);
                break;
            case Impl::DisplayListCommand::Kind::Enable:
                setEnabled(command.enumValue, command.values[0] != 0.0f);
                break;
            case Impl::DisplayListCommand::Kind::CallList:
                callListCompat(command.list);
                break;
            case Impl::DisplayListCommand::Kind::Bitmap:
                (void)bitmapMaskCompat(command.width,
                                       command.height,
                                       command.values[0],
                                       command.values[1],
                                       command.values[2],
                                       command.values[3],
                                       command.bitmapMask.data());
                break;
            case Impl::DisplayListCommand::Kind::PixelZoom:
                setPixelZoomCompat(command.values[0], command.values[1]);
                break;
            case Impl::DisplayListCommand::Kind::InvalidBegin:
                pushError(GL_INVALID_ENUM, "glBegin",
                          "mode is not a valid primitive mode");
                break;
            case Impl::DisplayListCommand::Kind::ShadeModel:
                setShadeModel(command.enumValue);
                break;
            case Impl::DisplayListCommand::Kind::Normal:
                setNormalCompat(command.values[0], command.values[1], command.values[2]);
                break;
            case Impl::DisplayListCommand::Kind::ColorMaterial:
                setColorMaterialCompat(command.enumValue, command.enumValue2);
                break;
            case Impl::DisplayListCommand::Kind::Material:
                setMaterialFloatCompat(command.enumValue, command.enumValue2, command.values);
                break;
            case Impl::DisplayListCommand::Kind::AlphaFunc:
                setAlphaFuncCompat(command.enumValue, command.values[0]);
                break;
            case Impl::DisplayListCommand::Kind::MatrixCommand: {
                const auto matrixCommand =
                    static_cast<CompatMatrixCommand>(command.enumValue2);
                applyMatrixCommandCompat(matrixCommand,
                                         command.enumValue,
                                         command.uniformFloats.empty()
                                             ? nullptr
                                             : command.uniformFloats.data(),
                                         command.uniformDoubles.empty()
                                             ? nullptr
                                             : command.uniformDoubles.data(),
                                         compatMatrixCommandName(matrixCommand));
                break;
            }
            case Impl::DisplayListCommand::Kind::PushMatrix:
                pushMatrixCompat();
                break;
            case Impl::DisplayListCommand::Kind::PopMatrix:
                popMatrixCompat();
                break;
            case Impl::DisplayListCommand::Kind::DrawClientArrays:
                if (impl_->immediate.active) {
                    pushError(GL_INVALID_OPERATION,
                              command.enumValue2 != 0 ? "glRect" : "glDrawArrays",
                              "display-list draw command is illegal inside glBegin/glEnd");
                    break;
                }
                if (!command.drawClientArrayValid ||
                    command.drawVertices.empty()) {
                    break;
                }
                {
                    // Section 10.4: the current value of an attribute whose array
                    // the draw transfers is unaffected by the draw. The vertices
                    // are drawn by the commands that set those values, which are
                    // put back when the primitive ends.
                    const auto savedColor = std::to_array(impl_->immediate.currentColor);
                    const auto savedTexcoord = std::to_array(impl_->immediate.currentTexcoord);
                    const auto savedTexcoords = impl_->fixedFunctionCurrentTexcoords;
                    const auto savedNormal = std::to_array(impl_->lighting.currentNormal);
                    const auto savedSecondaryColor =
                        std::to_array(impl_->fixedFunctionCurrentSecondaryColor);
                    const GLfloat savedFogCoord = impl_->fixedFunctionCurrentFogCoord;
                    const bool savedEdgeFlag = impl_->immediate.currentEdgeFlag;
                    // The generic attributes the command kept are put back
                    // the same way: the context's current values and their
                    // copies in the attributes of the vertex array object.
                    using GenericArray = Impl::DisplayListCommand::DrawGenericArray;
                    struct SavedGenericCopy {
                        GLuint index = 0;
                        GLVertexAttributeState::ImmediateKind kind{};
                        std::array<GLdouble, 4> doubles{};
                        std::array<GLint, 4> ints{};
                        std::array<GLuint, 4> uints{};
                    };
                    const bool withGeneric = !command.drawGenericArrays.empty();
                    const auto savedGenericDoubles = impl_->immediateDoubleAttribs;
                    const auto savedGenericInts = impl_->immediateIntAttribs;
                    const auto savedGenericUInts = impl_->immediateUIntAttribs;
                    const auto savedGenericKinds = impl_->immediateAttribKinds;
                    std::vector<SavedGenericCopy> savedGenericCopies;
                    GLVertexArrayObject* genericVao =
                        withGeneric ? impl_->currentVertexArrayOrDefault() : nullptr;
                    if (genericVao != nullptr) {
                        for (const GenericArray& array : command.drawGenericArrays) {
                            if (array.index >= genericVao->attributes.size()) {
                                continue;
                            }
                            const auto& attribute = genericVao->attributes[array.index];
                            SavedGenericCopy copy;
                            copy.index = array.index;
                            copy.kind = attribute.immediateKind;
                            std::copy(std::begin(attribute.immediateDouble),
                                      std::end(attribute.immediateDouble),
                                      copy.doubles.begin());
                            std::copy(std::begin(attribute.immediateInt),
                                      std::end(attribute.immediateInt),
                                      copy.ints.begin());
                            std::copy(std::begin(attribute.immediateUInt),
                                      std::end(attribute.immediateUInt),
                                      copy.uints.begin());
                            savedGenericCopies.push_back(copy);
                        }
                    }
                    if (withGeneric &&
                        std::getenv("APPGL_TRACE_DISPLAY_LISTS") != nullptr) {
                        std::fprintf(stderr,
                                     "[APPGL_DISPLAY_LISTS] call draws the fixed-function "
                                     "capture mode=0x%04x vertices=%zu generic-arrays=%zu\n",
                                     command.enumValue, command.drawVertices.size(),
                                     command.drawGenericArrays.size());
                        std::fflush(stderr);
                    }
                    beginImmediate(command.enumValue);
                    if (!impl_->immediate.active) {
                        break;
                    }
                    {
                        // Each vertex's attributes in the order of its
                        // ArrayElement commands (section 10.7.4).
                        using Command = Impl::DisplayListCommand;
                        const std::uint32_t mask = command.drawAttributeMask;
                        const std::size_t stride = Command::drawAttributeStride(mask);
                        for (std::size_t i = 0; i < command.drawVertices.size(); ++i) {
                            const auto& vertex = command.drawVertices[i];
                            const float* attribute = stride == 0
                                ? nullptr
                                : command.drawAttributes.data() + i * stride;
                            if ((mask & Command::kDrawNormal) != 0) {
                                setNormalCompat(attribute[0], attribute[1], attribute[2]);
                                attribute += 3;
                            }
                            if (command.drawClientArrayHasColor) {
                                immediateColor(vertex.color[0], vertex.color[1],
                                               vertex.color[2], vertex.color[3]);
                            }
                            if ((mask & Command::kDrawSecondaryColor) != 0) {
                                setSecondaryColorCompat(attribute[0], attribute[1], attribute[2]);
                                attribute += 3;
                            }
                            if ((mask & Command::kDrawFogCoord) != 0) {
                                immediateFogCoord(attribute[0]);
                                attribute += 1;
                            }
                            if (command.drawClientArrayHasTexCoord) {
                                immediateTexCoord(0, vertex.texcoord[0],
                                                  vertex.texcoord[1],
                                                  vertex.texcoord[2],
                                                  vertex.texcoord[3]);
                            }
                            for (unsigned int unit = 1; unit < MatrixStateMirror::kMaxTextureUnits; ++unit) {
                                if ((mask & Command::drawTexCoordUnit(unit)) != 0) {
                                    immediateTexCoord(unit, attribute[0], attribute[1],
                                                      attribute[2], attribute[3]);
                                    attribute += 4;
                                }
                            }
                            if ((mask & Command::kDrawEdgeFlag) != 0) {
                                immediateEdgeFlag(attribute[0] != 0.0f);
                            }
                            for (const GenericArray& array : command.drawGenericArrays) {
                                if (i >= array.values.size()) {
                                    continue;
                                }
                                const auto& value = array.values[i];
                                if (array.kind == GenericArray::Kind::Float) {
                                    (void)setVertexAttribImmediate(array.index, 4, value.data());
                                } else {
                                    GLint components[4] = {};
                                    for (std::size_t c = 0; c < 4; ++c) {
                                        components[c] = array.kind == GenericArray::Kind::Int
                                            ? static_cast<GLint>(value[c])
                                            : static_cast<GLint>(static_cast<GLuint>(value[c]));
                                    }
                                    (void)setVertexAttribIImmediate(
                                        array.index, components,
                                        array.kind == GenericArray::Kind::UnsignedInt);
                                }
                            }
                            immediateVertex(vertex.position[0], vertex.position[1],
                                            vertex.position[2], vertex.position[3]);
                        }
                    }
                    endImmediate();
                    if (withGeneric) {
                        impl_->immediateDoubleAttribs = savedGenericDoubles;
                        impl_->immediateIntAttribs = savedGenericInts;
                        impl_->immediateUIntAttribs = savedGenericUInts;
                        impl_->immediateAttribKinds = savedGenericKinds;
                        if (genericVao != nullptr) {
                            for (const SavedGenericCopy& copy : savedGenericCopies) {
                                if (copy.index >= genericVao->attributes.size()) {
                                    continue;
                                }
                                auto& attribute = genericVao->attributes[copy.index];
                                attribute.immediateKind = copy.kind;
                                std::copy(copy.doubles.begin(), copy.doubles.end(),
                                          attribute.immediateDouble);
                                std::copy(copy.ints.begin(), copy.ints.end(),
                                          attribute.immediateInt);
                                std::copy(copy.uints.begin(), copy.uints.end(),
                                          attribute.immediateUInt);
                            }
                        }
                    }
                    std::copy(savedColor.begin(), savedColor.end(), impl_->immediate.currentColor);
                    std::copy(savedTexcoord.begin(), savedTexcoord.end(),
                              impl_->immediate.currentTexcoord);
                    impl_->fixedFunctionCurrentTexcoords = savedTexcoords;
                    std::copy(savedNormal.begin(), savedNormal.end(), impl_->lighting.currentNormal);
                    std::copy(savedSecondaryColor.begin(), savedSecondaryColor.end(),
                              impl_->fixedFunctionCurrentSecondaryColor);
                    impl_->fixedFunctionCurrentFogCoord = savedFogCoord;
                    impl_->immediate.currentEdgeFlag = savedEdgeFlag;
                }
                break;
            case Impl::DisplayListCommand::Kind::DrawArraysCall:
                if (impl_->immediate.active) {
                    pushError(GL_INVALID_OPERATION,
                              "glDrawArrays",
                              "display-list draw command is illegal inside glBegin/glEnd");
                    break;
                }
                // Section 21.4: the elements the command read when it was
                // compiled, unless the arrays bound now transfer the same.
                if (command.drawCapture != nullptr &&
                    !impl_->displayListDrawSourcesUnchanged(
                        *command.drawCapture, command.first, command.count,
                        nullptr, 0, /*indicesKeptByList=*/false)) {
                    impl_->drawDisplayListCapture(command.enumValue,
                                                  *command.drawCapture);
                    break;
                }
                drawArrays(command.enumValue, command.first, command.count, 0);
                break;
            case Impl::DisplayListCommand::Kind::DrawElementsCall: {
                if (impl_->immediate.active) {
                    pushError(GL_INVALID_OPERATION,
                              "glDrawElements",
                              "display-list draw command is illegal inside glBegin/glEnd");
                    break;
                }
                const void* indexPtr = command.drawIndices.empty()
                    ? reinterpret_cast<const void*>(command.indexOffset)
                    : command.drawIndices.data();
                if (command.drawCapture != nullptr &&
                    !impl_->displayListDrawSourcesUnchanged(
                        *command.drawCapture, 0, command.count, indexPtr,
                        command.enumValue2,
                        /*indicesKeptByList=*/!command.drawIndices.empty(),
                        command.baseVertex)) {
                    impl_->drawDisplayListCapture(command.enumValue,
                                                  *command.drawCapture);
                    break;
                }
                if (command.baseVertex != 0) {
                    drawElementsBaseVertex(command.enumValue, command.count,
                                           command.enumValue2, indexPtr,
                                           command.baseVertex, 0);
                    break;
                }
                drawElements(command.enumValue, command.count,
                             command.enumValue2, indexPtr, 0);
                break;
            }
            case Impl::DisplayListCommand::Kind::UniformScalarVector: {
                const void* values = nullptr;
                switch (command.uniformElement) {
                    case UniformElementType::Float:
                        values = command.uniformFloats.data();
                        break;
                    case UniformElementType::Int:
                        values = command.uniformInts.data();
                        break;
                    case UniformElementType::UnsignedInt:
                        values = command.uniformUInts.data();
                        break;
                }
                setUniformScalarVector(command.location,
                                       command.uniformElement,
                                       command.vectorSize,
                                       command.count,
                                       values);
                break;
            }
            case Impl::DisplayListCommand::Kind::UniformMatrix:
                setUniformMatrix(command.location,
                                 command.rows,
                                 command.cols,
                                 command.count,
                                 command.transpose,
                                 command.uniformFloats.data());
                break;
            case Impl::DisplayListCommand::Kind::UniformDouble:
                setUniformDouble(command.location,
                                 command.vectorSize,
                                 command.count,
                                 command.uniformDoubles.data());
                break;
            case Impl::DisplayListCommand::Kind::UniformInt64:
                setUniformInt64(command.location,
                                command.uniformSigned64,
                                command.vectorSize,
                                command.count,
                                command.uniformWords64.data());
                break;
            case Impl::DisplayListCommand::Kind::ProgramUniformInt64:
                setUniformInt64ForProgram(command.program,
                                          command.location,
                                          command.uniformSigned64,
                                          command.vectorSize,
                                          command.count,
                                          command.uniformWords64.data());
                break;
            case Impl::DisplayListCommand::Kind::UniformDoubleMatrix:
                setUniformDoubleMatrix(command.location,
                                       command.rows,
                                       command.cols,
                                       command.count,
                                       command.transpose,
                                       command.uniformDoubles.data());
                break;
            case Impl::DisplayListCommand::Kind::ProgramUniformScalarVector: {
                const void* values = nullptr;
                switch (command.uniformElement) {
                    case UniformElementType::Float:
                        values = command.uniformFloats.data();
                        break;
                    case UniformElementType::Int:
                        values = command.uniformInts.data();
                        break;
                    case UniformElementType::UnsignedInt:
                        values = command.uniformUInts.data();
                        break;
                }
                setUniformScalarVectorForProgram(command.program,
                                                 command.location,
                                                 command.uniformElement,
                                                 command.vectorSize,
                                                 command.count,
                                                 values);
                break;
            }
            case Impl::DisplayListCommand::Kind::ProgramUniformMatrix:
                setUniformMatrixForProgram(command.program,
                                           command.location,
                                           command.rows,
                                           command.cols,
                                           command.count,
                                           command.transpose,
                                           command.uniformFloats.data());
                break;
            case Impl::DisplayListCommand::Kind::ProgramUniformDouble:
                setUniformDoubleForProgram(command.program,
                                           command.location,
                                           command.vectorSize,
                                           command.count,
                                           command.uniformDoubles.data());
                break;
            case Impl::DisplayListCommand::Kind::ProgramUniformDoubleMatrix:
                setUniformDoubleMatrixForProgram(command.program,
                                                 command.location,
                                                 command.rows,
                                                 command.cols,
                                                 command.count,
                                                 command.transpose,
                                                 command.uniformDoubles.data());
                break;
            case Impl::DisplayListCommand::Kind::UseProgramStages:
                useProgramStages(command.pipeline,
                                 command.stages,
                                 command.program);
                break;
            case Impl::DisplayListCommand::Kind::UniformBlockBinding:
                uniformBlockBinding(command.program,
                                    command.uniformBlockIndex,
                                    command.uniformBlockBinding);
                break;
            case Impl::DisplayListCommand::Kind::ClearBuffer:
                switch (command.enumValue2) {
                    case GL_FLOAT:
                        if (!command.uniformFloats.empty()) {
                            clearNamedFramebufferfv(boundDrawFramebuffer(),
                                                    command.enumValue,
                                                    command.first,
                                                    command.uniformFloats.data());
                        }
                        break;
                    case GL_INT:
                        if (!command.uniformInts.empty()) {
                            clearNamedFramebufferiv(boundDrawFramebuffer(),
                                                    command.enumValue,
                                                    command.first,
                                                    command.uniformInts.data());
                        }
                        break;
                    case GL_UNSIGNED_INT:
                        if (!command.uniformUInts.empty()) {
                            clearNamedFramebufferuiv(boundDrawFramebuffer(),
                                                     command.enumValue,
                                                     command.first,
                                                     command.uniformUInts.data());
                        }
                        break;
                    case GL_DEPTH_STENCIL:
                        if (!command.uniformInts.empty()) {
                            clearNamedFramebufferfi(boundDrawFramebuffer(),
                                                    command.enumValue,
                                                    command.first,
                                                    command.values[0],
                                                    command.uniformInts[0]);
                        }
                        break;
                    default:
                        break;
                }
                break;
            case Impl::DisplayListCommand::Kind::Callback:
                if (command.callback) {
                    command.callback(*this);
                }
                break;
            case Impl::DisplayListCommand::Kind::NotAllowedBetweenBeginAndEnd:
                if (impl_->betweenBeginAndEnd) {
                    pushError(GL_INVALID_OPERATION, "glCallList",
                              "the list holds a command that is not allowed between glBegin and glEnd");
                }
                break;
        }
    }
    --state.replayDepth;
    state.replaying = previousReplaying;
}

void GLContext::rectCompat(GLfloat x1, GLfloat y1, GLfloat x2, GLfloat y2) {
    auto makeRectCommand = [&]() {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::DrawClientArrays;
        command.enumValue = GL_QUADS;
        command.enumValue2 = 1;
        command.drawClientArrayValid = true;
        command.drawVertices.resize(4);
        command.drawVertices[0].position[0] = x1;
        command.drawVertices[0].position[1] = y1;
        command.drawVertices[0].position[2] = 0.0f;
        command.drawVertices[0].position[3] = 1.0f;
        command.drawVertices[1].position[0] = x2;
        command.drawVertices[1].position[1] = y1;
        command.drawVertices[1].position[2] = 0.0f;
        command.drawVertices[1].position[3] = 1.0f;
        command.drawVertices[2].position[0] = x2;
        command.drawVertices[2].position[1] = y2;
        command.drawVertices[2].position[2] = 0.0f;
        command.drawVertices[2].position[3] = 1.0f;
        command.drawVertices[3].position[0] = x1;
        command.drawVertices[3].position[1] = y2;
        command.drawVertices[3].position[2] = 0.0f;
        command.drawVertices[3].position[3] = 1.0f;
        return command;
    };

    auto emitRect = [&]() {
        if (impl_->immediate.active) {
            pushError(GL_INVALID_OPERATION, "glRect",
                      "glRect is illegal inside glBegin/glEnd");
            return;
        }
        beginImmediate(GL_QUADS);
        if (!impl_->immediate.active) {
            return;
        }
        immediateVertex(x1, y1, 0.0f, 1.0f);
        immediateVertex(x2, y1, 0.0f, 1.0f);
        immediateVertex(x2, y2, 0.0f, 1.0f);
        immediateVertex(x1, y2, 0.0f, 1.0f);
        endImmediate();
    };

    auto& state = impl_->displayLists;
    if (state.compiling && !state.replaying) {
        state.compileCommands.push_back(makeRectCommand());
        if (!state.compileAndExecute) {
            return;
        }
        const bool previousReplaying = state.replaying;
        state.replaying = true;
        emitRect();
        state.replaying = previousReplaying;
        return;
    }

    emitRect();
}

void GLContext::callListsCompat(GLsizei n, GLenum type, const void* lists) {
    if (n < 0) {
        pushError(GL_INVALID_VALUE, "glCallLists", "n must be non-negative");
        return;
    }
    if (n == 0) {
        return;
    }
    if (lists == nullptr) {
        pushError(GL_INVALID_VALUE, "glCallLists",
                  "lists must not be null when n is positive");
        return;
    }
    const auto fetch = [&](GLsizei index, GLuint& out) -> bool {
        switch (type) {
            case GL_BYTE:
                out = static_cast<GLuint>(static_cast<const GLbyte*>(lists)[index]);
                return true;
            case GL_UNSIGNED_BYTE:
                out = static_cast<const GLubyte*>(lists)[index];
                return true;
            case GL_SHORT:
                out = static_cast<GLuint>(static_cast<const GLshort*>(lists)[index]);
                return true;
            case GL_UNSIGNED_SHORT:
                out = static_cast<const GLushort*>(lists)[index];
                return true;
            case GL_INT:
                out = static_cast<GLuint>(static_cast<const GLint*>(lists)[index]);
                return true;
            case GL_UNSIGNED_INT:
                out = static_cast<const GLuint*>(lists)[index];
                return true;
            case GL_FLOAT:
                out = static_cast<GLuint>(static_cast<const GLfloat*>(lists)[index]);
                return true;
            case GL_2_BYTES: {
                const auto* bytes = static_cast<const GLubyte*>(lists) + index * 2;
                out = (static_cast<GLuint>(bytes[0]) << 8u) | bytes[1];
                return true;
            }
            case GL_3_BYTES: {
                const auto* bytes = static_cast<const GLubyte*>(lists) + index * 3;
                out = (static_cast<GLuint>(bytes[0]) << 16u) |
                      (static_cast<GLuint>(bytes[1]) << 8u) |
                      bytes[2];
                return true;
            }
            case GL_4_BYTES: {
                const auto* bytes = static_cast<const GLubyte*>(lists) + index * 4;
                out = (static_cast<GLuint>(bytes[0]) << 24u) |
                      (static_cast<GLuint>(bytes[1]) << 16u) |
                      (static_cast<GLuint>(bytes[2]) << 8u) |
                      bytes[3];
                return true;
            }
            default:
                return false;
        }
    };
    for (GLsizei i = 0; i < n; ++i) {
        GLuint offset = 0;
        if (!fetch(i, offset)) {
            pushError(GL_INVALID_ENUM, "glCallLists",
                      "type is not a valid display-list index type");
            return;
        }
        callListCompat(impl_->displayLists.listBase + offset);
    }
}

void GLContext::deleteListsCompat(GLuint list, GLsizei range) {
    if (range < 0) {
        pushError(GL_INVALID_VALUE, "glDeleteLists", "range must be non-negative");
        return;
    }
    for (GLsizei i = 0; i < range; ++i) {
        impl_->displayLists.lists.erase(list + static_cast<GLuint>(i));
    }
}

GLuint GLContext::genListsCompat(GLsizei range) {
    if (range < 0) {
        pushError(GL_INVALID_VALUE, "glGenLists", "range must be non-negative");
        return 0;
    }
    if (range == 0) {
        return 0;
    }
    auto& state = impl_->displayLists;
    GLuint candidate = std::max<GLuint>(state.nextGeneratedList, 1);
    while (candidate <= std::numeric_limits<GLuint>::max() - static_cast<GLuint>(range)) {
        bool available = true;
        for (GLsizei i = 0; i < range; ++i) {
            if (state.lists.find(candidate + static_cast<GLuint>(i)) != state.lists.end()) {
                available = false;
                candidate += static_cast<GLuint>(i) + 1u;
                break;
            }
        }
        if (available) {
            state.nextGeneratedList = candidate + static_cast<GLuint>(range);
            return candidate;
        }
    }
    return 0;
}

GLboolean GLContext::isListCompat(GLuint list) const {
    return impl_->displayLists.lists.find(list) != impl_->displayLists.lists.end()
        ? GL_TRUE
        : GL_FALSE;
}

void GLContext::listBaseCompat(GLuint base) {
    impl_->displayLists.listBase = base;
}

bool GLContext::recordDisplayListClear(GLbitfield mask) {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::Clear;
        command.enumValue = static_cast<GLenum>(mask);
        impl_->displayLists.compileCommands.push_back(command);
    }
    return !(impl_->displayLists.compiling &&
             !impl_->displayLists.replaying &&
             !impl_->displayLists.compileAndExecute);
}

bool GLContext::recordDisplayListClearBufferfv(GLenum buffer,
                                               GLint drawbuffer,
                                               const GLfloat* value) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying ||
        value == nullptr || drawbuffer < 0) {
        return false;
    }

    const std::size_t elementCount =
        buffer == GL_COLOR ? 4u :
        buffer == GL_DEPTH ? 1u : 0u;
    if (elementCount == 0u) {
        return false;
    }

    Impl::DisplayListCommand command;
    command.kind = Impl::DisplayListCommand::Kind::ClearBuffer;
    command.enumValue = buffer;
    command.enumValue2 = GL_FLOAT;
    command.first = drawbuffer;
    command.uniformFloats.assign(value, value + elementCount);
    impl_->displayLists.compileCommands.push_back(std::move(command));
    return !impl_->displayLists.compileAndExecute;
}

bool GLContext::recordDisplayListClearBufferiv(GLenum buffer,
                                               GLint drawbuffer,
                                               const GLint* value) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying ||
        value == nullptr || drawbuffer < 0) {
        return false;
    }

    const std::size_t elementCount =
        buffer == GL_COLOR ? 4u :
        buffer == GL_STENCIL ? 1u : 0u;
    if (elementCount == 0u) {
        return false;
    }

    Impl::DisplayListCommand command;
    command.kind = Impl::DisplayListCommand::Kind::ClearBuffer;
    command.enumValue = buffer;
    command.enumValue2 = GL_INT;
    command.first = drawbuffer;
    command.uniformInts.assign(value, value + elementCount);
    impl_->displayLists.compileCommands.push_back(std::move(command));
    return !impl_->displayLists.compileAndExecute;
}

bool GLContext::recordDisplayListClearBufferuiv(GLenum buffer,
                                                GLint drawbuffer,
                                                const GLuint* value) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying ||
        value == nullptr || drawbuffer < 0 || buffer != GL_COLOR) {
        return false;
    }

    Impl::DisplayListCommand command;
    command.kind = Impl::DisplayListCommand::Kind::ClearBuffer;
    command.enumValue = buffer;
    command.enumValue2 = GL_UNSIGNED_INT;
    command.first = drawbuffer;
    command.uniformUInts.assign(value, value + 4);
    impl_->displayLists.compileCommands.push_back(std::move(command));
    return !impl_->displayLists.compileAndExecute;
}

bool GLContext::recordDisplayListClearBufferfi(GLenum buffer,
                                               GLint drawbuffer,
                                               GLfloat depth,
                                               GLint stencil) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying ||
        drawbuffer < 0 || buffer != GL_DEPTH_STENCIL) {
        return false;
    }

    Impl::DisplayListCommand command;
    command.kind = Impl::DisplayListCommand::Kind::ClearBuffer;
    command.enumValue = buffer;
    command.enumValue2 = GL_DEPTH_STENCIL;
    command.first = drawbuffer;
    command.values[0] = depth;
    command.uniformInts.push_back(stencil);
    impl_->displayLists.compileCommands.push_back(std::move(command));
    return !impl_->displayLists.compileAndExecute;
}

// True while a display list is compiled and not replayed: the state in
// which a command is placed in the list. A caller tests it before it
// builds a callback for recordDisplayListCallback.
bool GLContext::displayListCompiling() const {
    return impl_->displayLists.compiling && !impl_->displayLists.replaying;
}

bool GLContext::recordDisplayListCallback(std::function<void(GLContext&)> callback,
                                          bool vertexData) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying ||
        !callback) {
        return false;
    }

    Impl::DisplayListCommand command;
    command.kind = Impl::DisplayListCommand::Kind::Callback;
    command.vertexData = vertexData;
    command.callback = std::move(callback);
    impl_->displayLists.compileCommands.push_back(std::move(command));
    return !impl_->displayLists.compileAndExecute;
}

bool GLContext::recordDisplayListUniformScalarVector(GLint location,
                                                     UniformElementType element,
                                                     GLint vectorSize,
                                                     GLsizei count,
                                                     const void* values) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying) {
        return false;
    }

    Impl::DisplayListCommand command;
    command.kind = Impl::DisplayListCommand::Kind::UniformScalarVector;
    command.location = location;
    command.uniformElement = element;
    command.vectorSize = vectorSize;
    command.count = count;
    const auto elementCount =
        static_cast<std::size_t>(vectorSize) *
        static_cast<std::size_t>(std::max<GLsizei>(count, 1));
    switch (element) {
        case UniformElementType::Float: {
            const auto* src = static_cast<const GLfloat*>(values);
            command.uniformFloats.assign(src, src + elementCount);
            break;
        }
        case UniformElementType::Int: {
            const auto* src = static_cast<const GLint*>(values);
            command.uniformInts.assign(src, src + elementCount);
            break;
        }
        case UniformElementType::UnsignedInt: {
            const auto* src = static_cast<const GLuint*>(values);
            command.uniformUInts.assign(src, src + elementCount);
            break;
        }
    }
    impl_->displayLists.compileCommands.push_back(std::move(command));
    return !impl_->displayLists.compileAndExecute;
}

bool GLContext::recordDisplayListUniformMatrix(GLint location,
                                               GLint rows,
                                               GLint cols,
                                               GLsizei count,
                                               GLboolean transpose,
                                               const GLfloat* values) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying) {
        return false;
    }

    Impl::DisplayListCommand command;
    command.kind = Impl::DisplayListCommand::Kind::UniformMatrix;
    command.location = location;
    command.rows = rows;
    command.cols = cols;
    command.count = count;
    command.transpose = transpose;
    const auto elementCount =
        static_cast<std::size_t>(rows) *
        static_cast<std::size_t>(cols) *
        static_cast<std::size_t>(std::max<GLsizei>(count, 1));
    command.uniformFloats.assign(values, values + elementCount);
    impl_->displayLists.compileCommands.push_back(std::move(command));
    return !impl_->displayLists.compileAndExecute;
}

bool GLContext::recordDisplayListUniformDouble(GLint location,
                                               GLint vectorSize,
                                               GLsizei count,
                                               const GLdouble* values) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying) {
        return false;
    }

    Impl::DisplayListCommand command;
    command.kind = Impl::DisplayListCommand::Kind::UniformDouble;
    command.location = location;
    command.vectorSize = vectorSize;
    command.count = count;
    const auto elementCount =
        static_cast<std::size_t>(vectorSize) *
        static_cast<std::size_t>(std::max<GLsizei>(count, 1));
    command.uniformDoubles.assign(values, values + elementCount);
    impl_->displayLists.compileCommands.push_back(std::move(command));
    return !impl_->displayLists.compileAndExecute;
}

bool GLContext::recordDisplayListUniformInt64(GLint location,
                                              bool isSigned,
                                              GLint vectorSize,
                                              GLsizei count,
                                              const void* values) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying) {
        return false;
    }

    Impl::DisplayListCommand command;
    command.kind = Impl::DisplayListCommand::Kind::UniformInt64;
    command.location = location;
    command.vectorSize = vectorSize;
    command.count = count;
    command.uniformSigned64 = isSigned;
    const auto elementCount =
        static_cast<std::size_t>(vectorSize) *
        static_cast<std::size_t>(std::max<GLsizei>(count, 1));
    const auto* words = static_cast<const std::uint64_t*>(values);
    command.uniformWords64.assign(words, words + elementCount);
    impl_->displayLists.compileCommands.push_back(std::move(command));
    return !impl_->displayLists.compileAndExecute;
}

bool GLContext::recordDisplayListProgramUniformInt64(GLuint program,
                                                     GLint location,
                                                     bool isSigned,
                                                     GLint vectorSize,
                                                     GLsizei count,
                                                     const void* values) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying) {
        return false;
    }

    Impl::DisplayListCommand command;
    command.kind = Impl::DisplayListCommand::Kind::ProgramUniformInt64;
    command.program = program;
    command.location = location;
    command.vectorSize = vectorSize;
    command.count = count;
    command.uniformSigned64 = isSigned;
    const auto elementCount =
        static_cast<std::size_t>(vectorSize) *
        static_cast<std::size_t>(std::max<GLsizei>(count, 1));
    const auto* words = static_cast<const std::uint64_t*>(values);
    command.uniformWords64.assign(words, words + elementCount);
    impl_->displayLists.compileCommands.push_back(std::move(command));
    return !impl_->displayLists.compileAndExecute;
}

bool GLContext::recordDisplayListUniformDoubleMatrix(GLint location,
                                                     GLint rows,
                                                     GLint cols,
                                                     GLsizei count,
                                                     GLboolean transpose,
                                                     const GLdouble* values) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying) {
        return false;
    }

    Impl::DisplayListCommand command;
    command.kind = Impl::DisplayListCommand::Kind::UniformDoubleMatrix;
    command.location = location;
    command.rows = rows;
    command.cols = cols;
    command.count = count;
    command.transpose = transpose;
    const auto elementCount =
        static_cast<std::size_t>(rows) *
        static_cast<std::size_t>(cols) *
        static_cast<std::size_t>(std::max<GLsizei>(count, 1));
    command.uniformDoubles.assign(values, values + elementCount);
    impl_->displayLists.compileCommands.push_back(std::move(command));
    return !impl_->displayLists.compileAndExecute;
}

bool GLContext::recordDisplayListProgramUniformScalarVector(GLuint program,
                                                            GLint location,
                                                            UniformElementType element,
                                                            GLint vectorSize,
                                                            GLsizei count,
                                                            const void* values) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying) {
        return false;
    }

    Impl::DisplayListCommand command;
    command.kind = Impl::DisplayListCommand::Kind::ProgramUniformScalarVector;
    command.program = program;
    command.location = location;
    command.uniformElement = element;
    command.vectorSize = vectorSize;
    command.count = count;
    const auto elementCount =
        static_cast<std::size_t>(vectorSize) *
        static_cast<std::size_t>(std::max<GLsizei>(count, 1));
    switch (element) {
        case UniformElementType::Float: {
            const auto* src = static_cast<const GLfloat*>(values);
            command.uniformFloats.assign(src, src + elementCount);
            break;
        }
        case UniformElementType::Int: {
            const auto* src = static_cast<const GLint*>(values);
            command.uniformInts.assign(src, src + elementCount);
            break;
        }
        case UniformElementType::UnsignedInt: {
            const auto* src = static_cast<const GLuint*>(values);
            command.uniformUInts.assign(src, src + elementCount);
            break;
        }
    }
    impl_->displayLists.compileCommands.push_back(std::move(command));
    return !impl_->displayLists.compileAndExecute;
}

bool GLContext::recordDisplayListProgramUniformMatrix(GLuint program,
                                                      GLint location,
                                                      GLint rows,
                                                      GLint cols,
                                                      GLsizei count,
                                                      GLboolean transpose,
                                                      const GLfloat* values) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying) {
        return false;
    }

    Impl::DisplayListCommand command;
    command.kind = Impl::DisplayListCommand::Kind::ProgramUniformMatrix;
    command.program = program;
    command.location = location;
    command.rows = rows;
    command.cols = cols;
    command.count = count;
    command.transpose = transpose;
    const auto elementCount =
        static_cast<std::size_t>(rows) *
        static_cast<std::size_t>(cols) *
        static_cast<std::size_t>(std::max<GLsizei>(count, 1));
    command.uniformFloats.assign(values, values + elementCount);
    impl_->displayLists.compileCommands.push_back(std::move(command));
    return !impl_->displayLists.compileAndExecute;
}

bool GLContext::recordDisplayListProgramUniformDouble(GLuint program,
                                                      GLint location,
                                                      GLint vectorSize,
                                                      GLsizei count,
                                                      const GLdouble* values) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying) {
        return false;
    }

    Impl::DisplayListCommand command;
    command.kind = Impl::DisplayListCommand::Kind::ProgramUniformDouble;
    command.program = program;
    command.location = location;
    command.vectorSize = vectorSize;
    command.count = count;
    const auto elementCount =
        static_cast<std::size_t>(vectorSize) *
        static_cast<std::size_t>(std::max<GLsizei>(count, 1));
    command.uniformDoubles.assign(values, values + elementCount);
    impl_->displayLists.compileCommands.push_back(std::move(command));
    return !impl_->displayLists.compileAndExecute;
}

bool GLContext::recordDisplayListProgramUniformDoubleMatrix(GLuint program,
                                                            GLint location,
                                                            GLint rows,
                                                            GLint cols,
                                                            GLsizei count,
                                                            GLboolean transpose,
                                                            const GLdouble* values) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying) {
        return false;
    }

    Impl::DisplayListCommand command;
    command.kind = Impl::DisplayListCommand::Kind::ProgramUniformDoubleMatrix;
    command.program = program;
    command.location = location;
    command.rows = rows;
    command.cols = cols;
    command.count = count;
    command.transpose = transpose;
    const auto elementCount =
        static_cast<std::size_t>(rows) *
        static_cast<std::size_t>(cols) *
        static_cast<std::size_t>(std::max<GLsizei>(count, 1));
    command.uniformDoubles.assign(values, values + elementCount);
    impl_->displayLists.compileCommands.push_back(std::move(command));
    return !impl_->displayLists.compileAndExecute;
}

bool GLContext::recordDisplayListUseProgramStages(GLuint pipeline,
                                                  GLbitfield stages,
                                                  GLuint program) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying) {
        return false;
    }

    Impl::DisplayListCommand command;
    command.kind = Impl::DisplayListCommand::Kind::UseProgramStages;
    command.pipeline = pipeline;
    command.stages = stages;
    command.program = program;
    impl_->displayLists.compileCommands.push_back(command);
    return !impl_->displayLists.compileAndExecute;
}

bool GLContext::recordDisplayListUniformBlockBinding(GLuint program,
                                                     GLuint uniformBlockIndex,
                                                     GLuint uniformBlockBinding) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying) {
        return false;
    }

    Impl::DisplayListCommand command;
    command.kind = Impl::DisplayListCommand::Kind::UniformBlockBinding;
    command.program = program;
    command.uniformBlockIndex = uniformBlockIndex;
    command.uniformBlockBinding = uniformBlockBinding;
    impl_->displayLists.compileCommands.push_back(command);
    return !impl_->displayLists.compileAndExecute;
}

bool GLContext::recordDisplayListClientArrayDraw(GLenum mode,
                                                 GLint first,
                                                 GLsizei count,
                                                 const void* indices,
                                                 GLenum indexType,
                                                 const char* debugLabel,
                                                 GLint baseVertex) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying) {
        return false;
    }

    Impl::DisplayListCommand command;
    command.kind = Impl::DisplayListCommand::Kind::DrawClientArrays;
    command.enumValue = mode;
    bool legacyCaptureAttempted = false;
    // The number of captured vertices at each primitive restart.
    std::vector<std::size_t> captureSegmentEnds;

    // A patch draw is replayed through the ordinary draw path below: the
    // captured-vertex form goes through immediate mode, which has no
    // tessellation.
    if (appglCompatProfileEnabled() && count > 0 && mode != GL_PATCHES) {
        // Section 21.4: the command keeps the elements it transfers from the
        // fixed-function arrays, read when it is compiled as ArrayElement
        // reads them (section 10.7.4, readLegacyArrayElement): the vertex,
        // normal, colour, secondary colour, fog coordinate, texture
        // coordinate and edge flag arrays, each of any type its command
        // accepts. The call of the list draws them with immediate mode as
        // their ArrayElement commands would. Texture unit 0's coordinates
        // come from array 0, not from the array CLIENT_ACTIVE_TEXTURE
        // selects.
        using Command = Impl::DisplayListCommand;
        auto hasSource = [](const Impl::LegacyClientArray& array) {
            return array.enabled &&
                   (array.pointer != nullptr || array.bufferName != 0);
        };
        const auto& vertexArray = impl_->legacyVertexArray;
        if (hasSource(vertexArray) &&
            vertexArray.size >= 2 && vertexArray.size <= 4) {
            legacyCaptureAttempted = true;
            const std::uint8_t* indexBase = nullptr;
            std::size_t indexAvailableBytes = 0;
            std::size_t indexSize = 0;
            bool indexSourceOk = true;
            if (indexType != 0) {
                switch (indexType) {
                    case GL_UNSIGNED_BYTE:
                        indexSize = sizeof(GLubyte);
                        break;
                    case GL_UNSIGNED_SHORT:
                        indexSize = sizeof(GLushort);
                        break;
                    case GL_UNSIGNED_INT:
                        indexSize = sizeof(GLuint);
                        break;
                    default:
                        indexSourceOk = false;
                        break;
                }
                if (indexSourceOk) {
                    const GLuint vaoName = impl_->state->boundVertexArray();
                    const GLVertexArrayObject* vao = vaoName != 0
                        ? impl_->objects->vertexArrays().get(vaoName)
                        : nullptr;
                    const GLuint elementBufferName =
                        vao != nullptr ? vao->elementArrayBuffer : 0;
                    if (elementBufferName != 0) {
                        GLBufferObject* elementBuffer =
                            impl_->objects->buffers().get(elementBufferName);
                        if (elementBuffer == nullptr ||
                            elementBuffer->shadowBytes.empty()) {
                            indexSourceOk = false;
                        } else {
                            const std::uintptr_t offset =
                                reinterpret_cast<std::uintptr_t>(indices);
                            if (offset > elementBuffer->shadowBytes.size()) {
                                pushError(GL_INVALID_OPERATION,
                                          debugLabel ? debugLabel : "glDrawElements",
                                          "element array buffer offset is outside buffer storage");
                                indexSourceOk = false;
                            } else {
                                // The storage of a persistent write mapping,
                                // else the shadow.
                                indexBase = impl_->bufferBytesForCpuRead(*elementBuffer) +
                                    static_cast<std::size_t>(offset);
                                indexAvailableBytes =
                                    elementBuffer->shadowBytes.size() -
                                    static_cast<std::size_t>(offset);
                            }
                        }
                    } else if (indices != nullptr) {
                        indexBase = static_cast<const std::uint8_t*>(indices);
                        indexAvailableBytes = static_cast<std::size_t>(-1);
                    } else {
                        pushError(GL_INVALID_OPERATION,
                                  debugLabel ? debugLabel : "glDrawElements",
                                  "client element indices are null");
                        indexSourceOk = false;
                    }
                }
            }

            const auto& colorArray = impl_->legacyColorArray;
            const auto& secondaryColorArray = impl_->legacySecondaryColorArray;
            const auto& normalArray = impl_->legacyNormalArray;
            const auto& fogCoordArray = impl_->legacyFogCoordArray;
            const auto& edgeFlagArray = impl_->legacyEdgeFlagArray;
            const auto& texCoordArrays = impl_->legacyTexCoordArrays;
            const bool withColor = hasSource(colorArray);
            const bool withTexCoord0 = hasSource(texCoordArrays[0]);
            std::uint32_t attributeMask = 0;
            if (hasSource(normalArray)) {
                attributeMask |= Command::kDrawNormal;
            }
            if (hasSource(secondaryColorArray)) {
                attributeMask |= Command::kDrawSecondaryColor;
            }
            if (hasSource(fogCoordArray)) {
                attributeMask |= Command::kDrawFogCoord;
            }
            for (unsigned int unit = 1; unit < texCoordArrays.size(); ++unit) {
                if (hasSource(texCoordArrays[unit])) {
                    attributeMask |= Command::drawTexCoordUnit(unit);
                }
            }
            if (hasSource(edgeFlagArray)) {
                attributeMask |= Command::kDrawEdgeFlag;
            }
            // A colour array of the size BGRA holds blue, green, red and
            // alpha in that order.
            auto readColor = [&](const Impl::LegacyClientArray& array,
                                 GLint plainSize, GLuint element,
                                 float out[4]) -> bool {
                const bool bgra = array.size == GL_BGRA;
                if (!impl_->readLegacyArrayElement(array, element,
                                                   bgra ? 4 : plainSize,
                                                   true, out)) {
                    return false;
                }
                if (bgra) {
                    std::swap(out[0], out[2]);
                }
                return true;
            };
            bool captureOk = indexSourceOk;

            auto indexAt = [&](GLsizei i, GLuint& out) -> bool {
                if (indexType == 0) {
                    const GLint logical = first + i;
                    if (logical < 0) {
                        return false;
                    }
                    out = static_cast<GLuint>(logical);
                    return true;
                }
                const std::size_t indexOffset =
                    static_cast<std::size_t>(i) * indexSize;
                if (indexOffset > indexAvailableBytes ||
                    indexSize > indexAvailableBytes - indexOffset) {
                    return false;
                }
                const auto* indexPtr = indexBase + indexOffset;
                switch (indexType) {
                    case GL_UNSIGNED_BYTE:
                        out = *reinterpret_cast<const GLubyte*>(indexPtr);
                        return true;
                    case GL_UNSIGNED_SHORT:
                        out = *reinterpret_cast<const GLushort*>(indexPtr);
                        return true;
                    case GL_UNSIGNED_INT:
                        out = *reinterpret_cast<const GLuint*>(indexPtr);
                        return true;
                    default:
                        return false;
                }
            };

            // Section 10.3.6 and the client state of the compile (section
            // 21.4: array data is dereferenced when the command is
            // compiled): an element equal to the primitive restart index
            // transfers no vertex and ends the primitive; the elements
            // after it begin another with the same mode.
            std::uint32_t restartValue = 0;
            const bool restartApplies = indexType != 0 &&
                primitiveRestartValueForIndexedDraw(*impl_->state, indexType,
                                                    restartValue);
            // The element number of each vertex kept, for the generic
            // arrays read below.
            std::vector<GLuint> capturedElements;
            if (captureOk) {
                command.drawVertices.reserve(static_cast<std::size_t>(count));
                capturedElements.reserve(static_cast<std::size_t>(count));
                command.drawAttributes.reserve(
                    static_cast<std::size_t>(count) *
                    Command::drawAttributeStride(attributeMask));
                for (GLsizei i = 0; i < count && captureOk; ++i) {
                    GLuint srcIndex = 0;
                    if (!indexAt(i, srcIndex)) {
                        captureOk = false;
                        break;
                    }
                    if (restartApplies && srcIndex == restartValue) {
                        captureSegmentEnds.push_back(command.drawVertices.size());
                        continue;
                    }
                    // Section 10.4: the element transferred is the index
                    // plus the base vertex, added after the restart
                    // comparison (section 10.3.6).
                    if (baseVertex != 0) {
                        const std::int64_t based =
                            static_cast<std::int64_t>(srcIndex) + baseVertex;
                        if (based < 0 ||
                            based > static_cast<std::int64_t>(
                                        std::numeric_limits<GLuint>::max())) {
                            captureOk = false;
                            break;
                        }
                        srcIndex = static_cast<GLuint>(based);
                    }
                    Impl::ImmediateModeVertex v{};
                    captureOk = impl_->readLegacyArrayElement(
                        vertexArray, srcIndex, vertexArray.size, false, v.position);
                    if (captureOk && withColor) {
                        captureOk = readColor(colorArray, colorArray.size, srcIndex, v.color);
                    }
                    if (captureOk && withTexCoord0) {
                        captureOk = impl_->readLegacyArrayElement(
                            texCoordArrays[0], srcIndex, texCoordArrays[0].size,
                            false, v.texcoord);
                    }
                    float value[4] = {};
                    auto keep = [&](std::size_t components) {
                        command.drawAttributes.insert(command.drawAttributes.end(),
                                                      value, value + components);
                    };
                    if (captureOk && (attributeMask & Command::kDrawNormal) != 0) {
                        captureOk = impl_->readLegacyArrayElement(
                            normalArray, srcIndex, 3, true, value);
                        keep(3);
                    }
                    if (captureOk && (attributeMask & Command::kDrawSecondaryColor) != 0) {
                        captureOk = readColor(secondaryColorArray, 3, srcIndex, value);
                        keep(3);
                    }
                    if (captureOk && (attributeMask & Command::kDrawFogCoord) != 0) {
                        captureOk = impl_->readLegacyArrayElement(
                            fogCoordArray, srcIndex, 1, false, value);
                        keep(1);
                    }
                    for (unsigned int unit = 1; captureOk && unit < texCoordArrays.size(); ++unit) {
                        if ((attributeMask & Command::drawTexCoordUnit(unit)) != 0) {
                            captureOk = impl_->readLegacyArrayElement(
                                texCoordArrays[unit], srcIndex,
                                texCoordArrays[unit].size, false, value);
                            keep(4);
                        }
                    }
                    if (captureOk && (attributeMask & Command::kDrawEdgeFlag) != 0) {
                        captureOk = impl_->readLegacyArrayElement(
                            edgeFlagArray, srcIndex, 1, false, value);
                        value[0] = value[0] != 0.0f ? 1.0f : 0.0f;
                        keep(1);
                    }
                    if (captureOk) {
                        command.drawVertices.push_back(v);
                        capturedElements.push_back(srcIndex);
                    }
                }
            }

            if (captureOk) {
                command.drawClientArrayValid = true;
                command.drawClientArrayHasColor = withColor;
                command.drawClientArrayHasTexCoord = withTexCoord0;
                command.drawAttributeMask = attributeMask;
                // Section 10.7.4: ArrayElement also transfers the element
                // of each enabled generic array, attribute 1 and up, with
                // VertexAttrib commands; section 21.4: their data is read
                // now as well, or the call would draw the attributes'
                // current values in place of the arrays.
                impl_->captureDisplayListGenericValues(capturedElements,
                                                       command.drawGenericArrays);
            } else {
                command.drawVertices.clear();
                command.drawAttributes.clear();
            }
            if (!command.drawGenericArrays.empty() &&
                std::getenv("APPGL_TRACE_DISPLAY_LISTS") != nullptr) {
                std::fprintf(stderr,
                             "[APPGL_DISPLAY_LISTS] compile %s fixed-function "
                             "vertices=%zu generic-arrays=%zu\n",
                             debugLabel ? debugLabel : "draw",
                             command.drawVertices.size(),
                             command.drawGenericArrays.size());
                std::fflush(stderr);
            }
        }
    }
    if (!legacyCaptureAttempted) {
        Impl::DisplayListCommand replayCommand;
        replayCommand.kind = (indexType == 0)
            ? Impl::DisplayListCommand::Kind::DrawArraysCall
            : Impl::DisplayListCommand::Kind::DrawElementsCall;
        replayCommand.enumValue = mode;
        replayCommand.enumValue2 = indexType;
        replayCommand.first = first;
        replayCommand.count = count;
        replayCommand.baseVertex = baseVertex;

        if (indexType != 0) {
            std::size_t indexSize = 0;
            switch (indexType) {
                case GL_UNSIGNED_BYTE:
                    indexSize = sizeof(GLubyte);
                    break;
                case GL_UNSIGNED_SHORT:
                    indexSize = sizeof(GLushort);
                    break;
                case GL_UNSIGNED_INT:
                    indexSize = sizeof(GLuint);
                    break;
                default:
                    return false;
            }

            // The element array buffer of the vertex array object the draw
            // reads: with zero bound, the default object's (GL 4.6
            // compatibility section 10.3.1), whose indices are an offset
            // into that buffer and not a pointer to client memory.
            const GLVertexArrayObject* vao = impl_->currentVertexArrayOrDefault();
            const GLuint elementBufferName =
                vao != nullptr ? vao->elementArrayBuffer : 0;
            if (elementBufferName != 0) {
                replayCommand.indexOffset =
                    reinterpret_cast<std::uintptr_t>(indices);
            } else {
                if (indices == nullptr) {
                    return false;
                }
                const auto byteCount =
                    static_cast<std::size_t>(count) * indexSize;
                replayCommand.drawIndices.resize(byteCount);
                std::memcpy(replayCommand.drawIndices.data(), indices, byteCount);
            }
        }

        // Section 21.4: the command keeps the elements it transfers from
        // its generic arrays, read now; its call draws them where the arrays
        // it then finds would transfer others. A patch keeps the replay with
        // the arrays bound at the call.
        if (mode != GL_PATCHES) {
            auto capture = std::make_shared<Impl::DisplayListDrawCapture>();
            const bool kept =
                impl_->captureDisplayListDraw(first, count, indices, indexType,
                                              /*readClientArrays=*/true,
                                              /*readClientIndices=*/true,
                                              *capture, baseVertex) &&
                !capture->arrays.empty();
            if (std::getenv("APPGL_TRACE_DISPLAY_LISTS") != nullptr) {
                std::fprintf(stderr,
                             "[APPGL_DISPLAY_LISTS] compile %s kept=%d "
                             "vertices=%zu arrays=%zu client=%d\n",
                             debugLabel ? debugLabel : "draw", kept ? 1 : 0,
                             kept ? capture->vertexCount : 0u,
                             kept ? capture->arrays.size() : 0u,
                             kept && capture->readClientMemory ? 1 : 0);
                std::fflush(stderr);
            }
            if (kept) {
                replayCommand.drawCapture = std::move(capture);
            }
        }

        impl_->displayLists.compileCommands.push_back(std::move(replayCommand));
        return !impl_->displayLists.compileAndExecute;
    }

    if (!captureSegmentEnds.empty() && command.drawClientArrayValid) {
        // One command for each primitive the restart indices delimit, each
        // replayed as its own Begin and End; a primitive with no vertex is
        // left out.
        captureSegmentEnds.push_back(command.drawVertices.size());
        std::size_t segmentStart = 0;
        for (const std::size_t segmentEnd : captureSegmentEnds) {
            if (segmentEnd > segmentStart) {
                Impl::DisplayListCommand segment = command;
                segment.drawVertices.assign(
                    command.drawVertices.begin() +
                        static_cast<std::ptrdiff_t>(segmentStart),
                    command.drawVertices.begin() +
                        static_cast<std::ptrdiff_t>(segmentEnd));
                const std::size_t stride =
                    Impl::DisplayListCommand::drawAttributeStride(command.drawAttributeMask);
                segment.drawAttributes.assign(
                    command.drawAttributes.begin() +
                        static_cast<std::ptrdiff_t>(segmentStart * stride),
                    command.drawAttributes.begin() +
                        static_cast<std::ptrdiff_t>(segmentEnd * stride));
                for (std::size_t g = 0; g < segment.drawGenericArrays.size(); ++g) {
                    const auto& values = command.drawGenericArrays[g].values;
                    segment.drawGenericArrays[g].values.assign(
                        values.begin() + static_cast<std::ptrdiff_t>(segmentStart),
                        values.begin() + static_cast<std::ptrdiff_t>(segmentEnd));
                }
                impl_->displayLists.compileCommands.push_back(std::move(segment));
            }
            segmentStart = segmentEnd;
        }
        return !impl_->displayLists.compileAndExecute;
    }
    impl_->displayLists.compileCommands.push_back(std::move(command));
    return !impl_->displayLists.compileAndExecute;
}

bool GLContext::rejectDisplayListCompileInstancedDraw(const char* debugLabel) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying) {
        return false;
    }
    pushError(GL_INVALID_OPERATION,
              debugLabel ? debugLabel : "glDrawArraysInstanced",
              "instanced draw commands are invalid during display list compilation");
    return true;
}

// GL 4.6 compatibility section 21.4.1: the indirect drawing commands
// called during display list compilation generate INVALID_OPERATION in
// either mode; the command is neither placed in the list nor executed.
bool GLContext::rejectDisplayListCompileIndirectDraw(const char* debugLabel) {
    if (!impl_->displayLists.compiling || impl_->displayLists.replaying) {
        return false;
    }
    pushError(GL_INVALID_OPERATION,
              debugLabel ? debugLabel : "glDrawArraysIndirect",
              "indirect draw commands are invalid during display list compilation");
    return true;
}

// GL 4.6 compatibility section 13.7: ClipPlane stored each plane transformed
// by the inverse of the model-view matrix current then; the model-view
// matrix current now takes it back to object coordinates, where a vertex's
// distance equals the distance of its eye position.
std::size_t GLContext::Impl::fixedFunctionUserClipPlanes(
    std::array<std::array<double, 4>, 8>& planes) const {
    std::size_t count = 0;
    const Matrix4 modelView = matrixState.modelView();
    for (std::size_t plane = 0;
         plane < clipPlanes.size() && plane < planes.size();
         ++plane) {
        if (!state->isEnabled(
                GL_CLIP_PLANE0 + static_cast<GLenum>(plane))) {
            continue;
        }
        const auto& eyePlane = clipPlanes[plane];
        auto& objectPlane = planes[count++];
        for (std::size_t col = 0; col < 4; ++col) {
            double sum = 0.0;
            for (std::size_t row = 0; row < 4; ++row) {
                sum += eyePlane[row] * static_cast<double>(
                    modelView.m[col * 4 + row]);
            }
            objectPlane[col] = sum;
        }
    }
    return count;
}

// A primitive keeps the part where every plane's distance is at least
// zero: a point outside a plane is discarded, a line segment or a triangle
// is cut, and a vertex the cut introduces takes its position, colours and
// texture coordinates interpolated with the same t (section 13.7.1).
void GLContext::Impl::clipFixedFunctionPrimitives(
    const std::array<std::array<double, 4>, 8>& planes,
    std::size_t planeCount,
    std::vector<ImmediateModeVertex>& triangles,
    std::vector<ImmediateModeVertex>& segments,
    std::vector<ImmediateModeVertex>& points) const {
    auto planeDistance = [](const std::array<double, 4>& plane,
                            const ImmediateModeVertex& v) {
        return plane[0] * static_cast<double>(v.position[0]) +
               plane[1] * static_cast<double>(v.position[1]) +
               plane[2] * static_cast<double>(v.position[2]) +
               plane[3] * static_cast<double>(v.position[3]);
    };
    // The point where the edge between a and b crosses a plane. Two
    // triangles that share an edge compute the crossing from the same
    // endpoint, so the cut leaves no seam between them.
    auto planeCrossing = [](const ImmediateModeVertex& a, double da,
                            const ImmediateModeVertex& b, double db) {
        const bool fromB = std::lexicographical_compare(
            b.position, b.position + 4, a.position, a.position + 4);
        const ImmediateModeVertex& p = fromB ? b : a;
        const ImmediateModeVertex& q = fromB ? a : b;
        const double dp = fromB ? db : da;
        const double dq = fromB ? da : db;
        const float t = static_cast<float>(dp / (dp - dq));
        ImmediateModeVertex out = p;
        for (int c = 0; c < 4; ++c) {
            out.position[c] = p.position[c] + t * (q.position[c] - p.position[c]);
            out.color[c] = p.color[c] + t * (q.color[c] - p.color[c]);
            out.texcoord[c] = p.texcoord[c] + t * (q.texcoord[c] - p.texcoord[c]);
            out.texcoord1[c] =
                p.texcoord1[c] + t * (q.texcoord1[c] - p.texcoord1[c]);
        }
        return out;
    };
    std::vector<ImmediateModeVertex> clipped;
    std::vector<ImmediateModeVertex> polygon;
    std::vector<ImmediateModeVertex> polygonNext;
    clipped.reserve(triangles.size());
    // GL_NV_fill_rectangle: in the FILL_RECTANGLE_NV mode a triangle a
    // plane would clip is culled rather than clipped (the extension's
    // changes to section 14.6.4); its rectangle is formed below.
    const bool cullWholeTriangles =
        state->fillRectangleRasterization();
    for (std::size_t i = 0; cullWholeTriangles && i + 2 < triangles.size();
         i += 3) {
        bool inside = true;
        for (std::size_t p = 0; p < planeCount && inside; ++p) {
            for (std::size_t k = 0; k < 3 && inside; ++k) {
                inside = planeDistance(planes[p], triangles[i + k]) >= 0.0;
            }
        }
        if (inside) {
            clipped.insert(clipped.end(),
                           triangles.begin() + static_cast<std::ptrdiff_t>(i),
                           triangles.begin() + static_cast<std::ptrdiff_t>(i + 3));
        }
    }
    for (std::size_t i = 0; !cullWholeTriangles && i + 2 < triangles.size();
         i += 3) {
        polygon.assign(triangles.begin() + static_cast<std::ptrdiff_t>(i),
                       triangles.begin() + static_cast<std::ptrdiff_t>(i + 3));
        for (std::size_t p = 0; p < planeCount && !polygon.empty(); ++p) {
            polygonNext.clear();
            const std::size_t n = polygon.size();
            for (std::size_t k = 0; k < n; ++k) {
                const auto& a = polygon[k];
                const auto& b = polygon[(k + 1) % n];
                const double da = planeDistance(planes[p], a);
                const double db = planeDistance(planes[p], b);
                if (da >= 0.0) {
                    polygonNext.push_back(a);
                }
                if ((da >= 0.0) != (db >= 0.0)) {
                    polygonNext.push_back(planeCrossing(a, da, b, db));
                }
            }
            polygon.swap(polygonNext);
        }
        // A triangle clipped by planes is convex: a fan in the triangle's
        // own vertex order keeps its winding.
        for (std::size_t k = 1; k + 1 < polygon.size(); ++k) {
            clipped.push_back(polygon[0]);
            clipped.push_back(polygon[k]);
            clipped.push_back(polygon[k + 1]);
        }
    }
    triangles.swap(clipped);
    clipped.clear();
    for (std::size_t i = 0; i + 1 < segments.size(); i += 2) {
        ImmediateModeVertex a = segments[i];
        ImmediateModeVertex b = segments[i + 1];
        bool inside = true;
        for (std::size_t p = 0; p < planeCount && inside; ++p) {
            const double da = planeDistance(planes[p], a);
            const double db = planeDistance(planes[p], b);
            if (da < 0.0 && db < 0.0) {
                inside = false;
            } else if (da < 0.0) {
                a = planeCrossing(a, da, b, db);
            } else if (db < 0.0) {
                b = planeCrossing(a, da, b, db);
            }
        }
        if (inside) {
            clipped.push_back(a);
            clipped.push_back(b);
        }
    }
    segments.swap(clipped);
    clipped.clear();
    for (const auto& v : points) {
        bool inside = true;
        for (std::size_t p = 0; p < planeCount && inside; ++p) {
            inside = planeDistance(planes[p], v) >= 0.0;
        }
        if (inside) {
            clipped.push_back(v);
        }
    }
    points.swap(clipped);
}

bool GLContext::encodeLegacyClientArrayDraw(GLenum mode,
                                            GLint first,
                                            GLsizei count,
                                            const void* indices,
                                            GLenum indexType,
                                            bool indicesAlreadyResolved,
                                            const char* debugLabel) {
    if (!appglCompatProfileEnabled() || count <= 0) {
        return false;
    }
    (void)debugLabel;
    const auto& vertexArray = impl_->legacyVertexArray;
    const auto& colorArray = impl_->legacyColorArray;
    const auto& secondaryColorArray = impl_->legacySecondaryColorArray;
    // Each texture unit takes its coordinates from its own coordinate
    // array (GL 4.6 compatibility section 10.7.4: MultiTexCoord(TEXTURE0
    // + j, texcoord(j, i)) for every enabled set j): unit 0's from array
    // 0, whichever unit CLIENT_ACTIVE_TEXTURE selects for the array
    // commands.
    const auto& texCoordArray = impl_->legacyTexCoordArrays[0];
    const bool colorArrayHasSource =
        colorArray.pointer != nullptr || colorArray.bufferName != 0;
    const bool colorArrayUsable =
        colorArray.enabled &&
        colorArrayHasSource &&
        appglLegacyClientArrayTypeConvertibleToFloat(colorArray.type) &&
        ((colorArray.size >= 3 && colorArray.size <= 4) ||
         appglVertexArraySizeIsBgra(colorArray.size));
    const bool secondaryColorArrayHasSource =
        secondaryColorArray.pointer != nullptr ||
        secondaryColorArray.bufferName != 0;
    const bool secondaryColorArrayUsable =
        secondaryColorArray.enabled &&
        secondaryColorArrayHasSource &&
        appglLegacyClientArrayTypeConvertibleToFloat(secondaryColorArray.type) &&
        (secondaryColorArray.size == 3 ||
         appglVertexArraySizeIsBgra(secondaryColorArray.size));
    const bool texCoordArrayHasSource =
        texCoordArray.pointer != nullptr || texCoordArray.bufferName != 0;
    const bool texCoordArrayUsable =
        texCoordArray.enabled &&
        texCoordArrayHasSource &&
        appglLegacyClientArrayTypeConvertibleToFloat(texCoordArray.type) &&
        texCoordArray.size >= 1 && texCoordArray.size <= 4;
    // Texture unit 1 has its own coordinate set: its own array when that
    // is enabled, its current coordinates otherwise. The array is read only
    // while unit 1 has texturing enabled, so an unused unit's pointer is
    // never dereferenced.
    const auto& texCoordArray1 = impl_->legacyTexCoordArrays[1];
    const bool texCoordArray1Usable =
        impl_->fixedFunctionTextureUnitEnabled(1) &&
        texCoordArray1.enabled &&
        (texCoordArray1.pointer != nullptr || texCoordArray1.bufferName != 0) &&
        appglLegacyClientArrayTypeConvertibleToFloat(texCoordArray1.type) &&
        texCoordArray1.size >= 1 && texCoordArray1.size <= 4;
    bool synthesizeFacingColors = false;
    if (!colorArrayUsable) {
        const GLuint programName = impl_->state->currentProgram();
        const GLProgramObject* program = programName != 0
            ? impl_->objects->programs().get(programName)
            : nullptr;
        if (program != nullptr) {
            if (program->fragmentMSL.find("front_facing") != std::string::npos ||
                program->fragmentMSL.find("[[front_facing]]") != std::string::npos) {
                synthesizeFacingColors = true;
            }
            for (GLuint shaderName : program->attachedShaders) {
                if (synthesizeFacingColors) {
                    break;
                }
                const GLShaderObject* shader = impl_->objects->shaders().get(shaderName);
                if (shader != nullptr &&
                    shader->source.find("gl_FrontFacing") != std::string::npos) {
                    synthesizeFacingColors = true;
                    break;
                }
            }
        }
    }
    if (!vertexArray.enabled ||
        (vertexArray.pointer == nullptr && vertexArray.bufferName == 0) ||
        !appglLegacyClientArrayTypeConvertibleToFloat(vertexArray.type) ||
        vertexArray.size < 2 || vertexArray.size > 4) {
        return false;
    }
    const std::uint8_t* indexBase = nullptr;
    std::size_t indexAvailableBytes = 0;
    std::size_t indexSize = 0;
    if (indexType != 0) {
        // The fixed-function client-array encoder does not segment indexed
        // streams on primitive-restart sentinels.  Let the main drawElements
        // path perform its restart expansion instead; otherwise a restart
        // index in an unbounded client vertex array can be misread as a real
        // source vertex index.
        //
        // An ALREADY-RESOLVED stream is the output of that expansion: the
        // sentinels are gone and the topology is already segmented into a
        // non-strip mode, so the hazard above cannot arise.  Declining it
        // here left the caller with no encoder at all -- the draw fell
        // through to the solid-color fallback, which rejects raw
        // fixed-function arrays (no VAO, no program, glVertexPointer size 2)
        // and skipped the draw entirely.
        if (!indicesAlreadyResolved &&
            (impl_->state->isEnabled(GL_PRIMITIVE_RESTART) ||
             impl_->state->isEnabled(GL_PRIMITIVE_RESTART_FIXED_INDEX))) {
            return false;
        }
        switch (indexType) {
            case GL_UNSIGNED_BYTE:
                indexSize = sizeof(GLubyte);
                break;
            case GL_UNSIGNED_SHORT:
                indexSize = sizeof(GLushort);
                break;
            case GL_UNSIGNED_INT:
                indexSize = sizeof(GLuint);
                break;
            default:
                return false;
        }
        if (indicesAlreadyResolved) {
            if (indices == nullptr) {
                return false;
            }
            const std::size_t indexCount =
                static_cast<std::size_t>(count);
            if (indexSize != 0 &&
                indexCount >
                    std::numeric_limits<std::size_t>::max() / indexSize) {
                return false;
            }
            indexBase = static_cast<const std::uint8_t*>(indices);
            indexAvailableBytes = indexCount * indexSize;
        } else {
            const GLuint vaoName = impl_->state->boundVertexArray();
            const GLVertexArrayObject* vao = vaoName != 0
                ? impl_->objects->vertexArrays().get(vaoName)
                : impl_->currentVertexArrayOrDefault();
            const GLuint elementBufferName =
                vao != nullptr ? vao->elementArrayBuffer : 0;
            if (elementBufferName != 0) {
                GLBufferObject* elementBuffer =
                    impl_->objects->buffers().get(elementBufferName);
                if (elementBuffer == nullptr ||
                    elementBuffer->shadowBytes.empty()) {
                    return false;
                }
                const std::uintptr_t offset =
                    reinterpret_cast<std::uintptr_t>(indices);
                if (offset > elementBuffer->shadowBytes.size()) {
                    pushError(GL_INVALID_OPERATION,
                              debugLabel ? debugLabel : "glDrawElements",
                              "element array buffer offset is outside buffer storage");
                    return false;
                }
                // The storage of a persistent write mapping, else the shadow.
                indexBase = impl_->bufferBytesForCpuRead(*elementBuffer) +
                    static_cast<std::size_t>(offset);
                indexAvailableBytes =
                    elementBuffer->shadowBytes.size() -
                    static_cast<std::size_t>(offset);
            } else if (indices != nullptr) {
                indexBase = static_cast<const std::uint8_t*>(indices);
                indexAvailableBytes = static_cast<std::size_t>(-1);
            } else {
                pushError(GL_INVALID_OPERATION,
                          debugLabel ? debugLabel : "glDrawElements",
                          "client element indices are null");
                return false;
            }
        }
    }

    void* fixedFunctionSamplerState = nullptr;
    void* fixedFunctionSamplerState1 = nullptr;
    GLenum fixedFunctionTextureInternalFormat = 0;
    GLenum fixedFunctionTextureInternalFormat1 = 0;
    GLenum fixedFunctionTextureTarget = 0;
    GLenum fixedFunctionTextureTarget1 = 0;
    GLTextureParameters fixedFunctionTextureParams;
    GLTextureParameters fixedFunctionTextureParams1;
    bool fixedFunctionTextureParamsValid = false;
    bool fixedFunctionTextureParamsValid1 = false;
    bool fixedFunctionTextureSampleYFlip = false;
    bool fixedFunctionTextureSampleYFlip1 = false;
    auto resolveFixedFunctionTexture = [&](GLuint unit,
                                           void*& samplerState,
                                           GLenum& internalFormat,
                                           GLenum& targetOut,
                                           GLTextureParameters& paramsOut,
                                           bool& paramsValid,
                                           bool& sampleYFlip,
                                           const Impl::ImmediateModeVertex* sampleVertices,
                                           std::size_t sampleVertexCount,
                                           const Matrix4& sampleMvp) -> void* {
        // GL 2.1 section 3.8.15 precedence when several targets are enabled on a
        // unit: CUBE_MAP > 3D > RECTANGLE > 2D > 1D.
        for (GLenum target : {GL_TEXTURE_CUBE_MAP, GL_TEXTURE_3D,
                              GL_TEXTURE_RECTANGLE, GL_TEXTURE_2D,
                              GL_TEXTURE_1D}) {
            // Texturing is enabled per texture unit (GL 4.6 compatibility
            // section 16.2), and name 0 is the default texture of the
            // target on every unit.
            if (!impl_->state->isTextureEnableIndexed(target, unit)) {
                continue;
            }
            const GLuint texName = impl_->state->boundTextureOnUnit(unit, target);
            GLTextureObject* tex = texName != 0
                ? impl_->objects->textures().get(texName)
                : impl_->compatDefaultTexture(target);
            // The enabled texture is applied when it is complete (GL 4.6
            // compatibility sections 8.17.2 and 16.2), also when a copy
            // into it released its Metal texture: the Metal texture is
            // rebuilt from the CPU copies before the lookup.
            if (tex == nullptr ||
                !impl_->rebuildReleasedTextureStorage(*tex, texName)) {
                continue;
            }
            const GLTextureParameters effectiveParams =
                impl_->effectiveFixedFunctionTextureParams(unit, *tex);
            if (!impl_->sampledTextureCompleteForSampler(*tex, effectiveParams)) {
                continue;
            }
            const GLuint samplerName = impl_->state->boundSampler(unit);
            GLSamplerObject* sampler = samplerName != 0
                ? impl_->objects->samplers().get(samplerName)
                : nullptr;
            if (sampler != nullptr && sampler->instantiated) {
                samplerState = impl_->samplerStateForTarget(*sampler, target);
            }
            if (samplerState == nullptr) {
                (void)impl_->rebuildTextureSamplerState(texName, *tex);
                samplerState = tex->metalSampler;
            }
            internalFormat = tex->desc.internalFormat;
            targetOut = target;
            paramsOut = effectiveParams;
            paramsValid = true;
            sampleYFlip =
                (target == GL_TEXTURE_2D || target == GL_TEXTURE_3D) &&
                isColorFormat(tex->desc.internalFormat) &&
                impl_->fixedFunctionTextureSampleYFlip(
                    unit, *tex, sampleVertices, sampleVertexCount, sampleMvp);
            return impl_->srgbDecodeSamplingTexture(
                *tex, impl_->resolveSwizzledTexture(*tex), effectiveParams);
        }
        targetOut = 0;
        paramsValid = false;
        sampleYFlip = false;
        return nullptr;
    };

    const std::size_t vertexStride = vertexArray.stride > 0
        ? static_cast<std::size_t>(vertexArray.stride)
        : appglLegacyClientArrayElementSize(vertexArray.type,
                                            vertexArray.size);
    const std::size_t colorStride = colorArray.stride > 0
        ? static_cast<std::size_t>(colorArray.stride)
        : appglLegacyClientArrayElementSize(colorArray.type, colorArray.size);
    const std::size_t secondaryColorStride = secondaryColorArray.stride > 0
        ? static_cast<std::size_t>(secondaryColorArray.stride)
        : appglLegacyClientArrayElementSize(secondaryColorArray.type,
                                            secondaryColorArray.size);
    const std::size_t texCoordStride = texCoordArray.stride > 0
        ? static_cast<std::size_t>(texCoordArray.stride)
        : appglLegacyClientArrayElementSize(texCoordArray.type,
                                            texCoordArray.size);
    const std::size_t texCoordStride1 = texCoordArray1.stride > 0
        ? static_cast<std::size_t>(texCoordArray1.stride)
        : appglLegacyClientArrayElementSize(texCoordArray1.type,
                                            texCoordArray1.size);
    auto resolveArraySource = [&](const Impl::LegacyClientArray& array,
                                  const char* label,
                                  const std::uint8_t*& base,
                                  std::size_t& availableBytes) -> bool {
        if (array.bufferName != 0) {
            GLBufferObject* buffer =
                impl_->objects->buffers().get(array.bufferName);
            if (buffer == nullptr || buffer->shadowBytes.empty()) {
                return false;
            }
            const std::uintptr_t offset =
                reinterpret_cast<std::uintptr_t>(array.pointer);
            if (offset > buffer->shadowBytes.size()) {
                pushError(GL_INVALID_OPERATION, label, "legacy client array VBO offset is outside buffer storage");
                return false;
            }
            // The storage of a persistent write mapping, else the shadow.
            base = impl_->bufferBytesForCpuRead(*buffer) + static_cast<std::size_t>(offset);
            availableBytes = buffer->shadowBytes.size() - static_cast<std::size_t>(offset);
            return true;
        }
        if (array.pointer == nullptr) {
            return false;
        }
        base = static_cast<const std::uint8_t*>(array.pointer);
        availableBytes = static_cast<std::size_t>(-1);
        return true;
    };
    const std::uint8_t* vertexBase = nullptr;
    std::size_t vertexAvailableBytes = 0;
    if (!resolveArraySource(vertexArray, "glVertexPointer", vertexBase, vertexAvailableBytes)) {
        return false;
    }
    const std::uint8_t* colorBase = nullptr;
    std::size_t colorAvailableBytes = 0;
    if (colorArrayUsable &&
        !resolveArraySource(colorArray, "glColorPointer", colorBase, colorAvailableBytes)) {
        return false;
    }
    const std::uint8_t* secondaryColorBase = nullptr;
    std::size_t secondaryColorAvailableBytes = 0;
    if (secondaryColorArrayUsable &&
        !resolveArraySource(secondaryColorArray,
                            "glSecondaryColorPointer",
                            secondaryColorBase,
                            secondaryColorAvailableBytes)) {
        return false;
    }
    const std::uint8_t* texCoordBase = nullptr;
    std::size_t texCoordAvailableBytes = 0;
    if (texCoordArrayUsable &&
        !resolveArraySource(texCoordArray, "glTexCoordPointer", texCoordBase, texCoordAvailableBytes)) {
        return false;
    }
    const std::uint8_t* texCoordBase1 = nullptr;
    std::size_t texCoordAvailableBytes1 = 0;
    if (texCoordArray1Usable &&
        !resolveArraySource(texCoordArray1, "glTexCoordPointer", texCoordBase1, texCoordAvailableBytes1)) {
        return false;
    }
    // GL 4.6 compatibility section 12.2.1.1 lights each vertex with its
    // normal: the normal array's element while that array is enabled
    // (integer normals normalized, table 10.4), the current normal
    // otherwise. The array is read only while lighting is enabled, so an
    // array an unlit draw leaves enabled is never dereferenced; an
    // element that cannot be read leaves the current normal.
    const bool clientArrayLit = impl_->state->isEnabled(GL_LIGHTING);
    // Section 16.3: the secondary colour each vertex carries is folded
    // into its colour for the colour sum only where the sum adds it.
    const bool foldSecondaryColor = impl_->colorSumFoldsSecondaryColor();
    const auto& normalArray = impl_->legacyNormalArray;
    const std::uint8_t* normalBase = nullptr;
    std::size_t normalAvailableBytes = 0;
    if (clientArrayLit && normalArray.enabled &&
        appglLegacyClientArrayTypeConvertibleToFloat(normalArray.type)) {
        if (normalArray.bufferName != 0) {
            GLBufferObject* buffer =
                impl_->objects->buffers().get(normalArray.bufferName);
            const std::uintptr_t offset =
                reinterpret_cast<std::uintptr_t>(normalArray.pointer);
            if (buffer != nullptr && !buffer->shadowBytes.empty() &&
                offset <= buffer->shadowBytes.size()) {
                normalBase = impl_->bufferBytesForCpuRead(*buffer) +
                    static_cast<std::size_t>(offset);
                normalAvailableBytes = buffer->shadowBytes.size() -
                    static_cast<std::size_t>(offset);
            }
        } else if (normalArray.pointer != nullptr) {
            normalBase = static_cast<const std::uint8_t*>(normalArray.pointer);
            normalAvailableBytes = static_cast<std::size_t>(-1);
        }
    }
    const std::size_t normalStride = normalArray.stride > 0
        ? static_cast<std::size_t>(normalArray.stride)
        : appglLegacyClientArrayElementSize(normalArray.type, 3);
    std::vector<std::array<float, 3>> sourceNormals;

    auto indexAt = [&](GLsizei i, GLuint& out) -> bool {
        if (indexType == 0) {
            const GLint logical = first + i;
            if (logical < 0) {
                return false;
            }
            out = static_cast<GLuint>(logical);
            return true;
        }
        const std::size_t indexOffset =
            static_cast<std::size_t>(i) * indexSize;
        if (indexOffset > indexAvailableBytes ||
            indexSize > indexAvailableBytes - indexOffset) {
            return false;
        }
        const auto* indexPtr = indexBase + indexOffset;
        switch (indexType) {
            case GL_UNSIGNED_BYTE:
                out = *reinterpret_cast<const GLubyte*>(indexPtr);
                return true;
            case GL_UNSIGNED_SHORT:
                out = *reinterpret_cast<const GLushort*>(indexPtr);
                return true;
            case GL_UNSIGNED_INT:
                out = *reinterpret_cast<const GLuint*>(indexPtr);
                return true;
            default:
                return false;
        }
    };

    // GL_EDGE_FLAG_ARRAY, gathered in lockstep with `source` so a polygon
    // decomposed below can look its boundary bits up by vertex index.
    // Unlike the colour/texcoord arrays there is no size/type to validate:
    // glEdgeFlagPointer elements are always a single GLboolean.
    const auto& edgeFlagArray = impl_->legacyEdgeFlagArray;
    const std::uint8_t* edgeFlagBase = nullptr;
    std::size_t edgeFlagAvailableBytes = 0;
    std::size_t edgeFlagStride = 0;
    bool edgeFlagArrayUsable = false;
    if (edgeFlagArray.enabled &&
        (edgeFlagArray.pointer != nullptr || edgeFlagArray.bufferName != 0)) {
        if (!resolveArraySource(edgeFlagArray, "glEdgeFlagPointer",
                                edgeFlagBase, edgeFlagAvailableBytes)) {
            return false;
        }
        edgeFlagStride = edgeFlagArray.stride > 0
            ? static_cast<std::size_t>(edgeFlagArray.stride)
            : sizeof(GLboolean);
        edgeFlagArrayUsable = edgeFlagBase != nullptr;
    }
    std::vector<std::uint8_t> sourceEdgeFlags;
    sourceEdgeFlags.reserve(static_cast<std::size_t>(count));

    std::vector<Impl::ImmediateModeVertex> source;
    source.reserve(static_cast<std::size_t>(count));
    for (GLsizei i = 0; i < count; ++i) {
        GLuint srcIndex = 0;
        if (!indexAt(i, srcIndex)) {
            return false;
        }
        const float positionDefaults[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        float position[4] = {};
        if (!appglLegacyClientArrayReadFloatVector(
                vertexBase, vertexAvailableBytes, srcIndex, vertexStride,
                vertexArray.size, vertexArray.type,
                /*normalizeIntegral=*/false, positionDefaults, position)) {
            return false;
        }
        float color[4] = {
            impl_->immediate.currentColor[0],
            impl_->immediate.currentColor[1],
            impl_->immediate.currentColor[2],
            impl_->immediate.currentColor[3],
        };
        if (colorArrayUsable) {
            if (!appglLegacyClientArrayReadFloatVector(
                    colorBase, colorAvailableBytes, srcIndex, colorStride,
                    colorArray.size, colorArray.type,
                    /*normalizeIntegral=*/true, color, color)) {
                return false;
            }
        }
        float secondaryColor[4] = {
            impl_->fixedFunctionCurrentSecondaryColor[0],
            impl_->fixedFunctionCurrentSecondaryColor[1],
            impl_->fixedFunctionCurrentSecondaryColor[2],
            1.0f,
        };
        if (secondaryColorArrayUsable) {
            if (!appglLegacyClientArrayReadFloatVector(
                    secondaryColorBase, secondaryColorAvailableBytes, srcIndex,
                    secondaryColorStride, secondaryColorArray.size,
                    secondaryColorArray.type,
                    /*normalizeIntegral=*/true, secondaryColor,
                    secondaryColor)) {
                return false;
            }
        }
        float texcoord[4] = {
            impl_->immediate.currentTexcoord[0],
            impl_->immediate.currentTexcoord[1],
            impl_->immediate.currentTexcoord[2],
            impl_->immediate.currentTexcoord[3],
        };
        if (texCoordArrayUsable) {
            if (!appglLegacyClientArrayReadFloatVector(
                    texCoordBase, texCoordAvailableBytes, srcIndex,
                    texCoordStride, texCoordArray.size, texCoordArray.type,
                    /*normalizeIntegral=*/false, texcoord, texcoord)) {
                return false;
            }
        }
        const auto& currentTexcoord1 = impl_->fixedFunctionCurrentTexcoords[1];
        float texcoord1[4] = {
            currentTexcoord1[0],
            currentTexcoord1[1],
            currentTexcoord1[2],
            currentTexcoord1[3],
        };
        if (texCoordArray1Usable) {
            if (!appglLegacyClientArrayReadFloatVector(
                    texCoordBase1, texCoordAvailableBytes1, srcIndex,
                    texCoordStride1, texCoordArray1.size, texCoordArray1.type,
                    /*normalizeIntegral=*/false, texcoord1, texcoord1)) {
                return false;
            }
        }
        Impl::ImmediateModeVertex v{};
        v.position[0] = position[0];
        v.position[1] = position[1];
        v.position[2] = position[2];
        v.position[3] = position[3];
        v.color[0] = color[0];
        v.color[1] = color[1];
        v.color[2] = color[2];
        v.color[3] = color[3];
        if (foldSecondaryColor) {
            for (std::size_t channel = 0; channel < 3; ++channel) {
                v.color[channel] = std::clamp(
                    v.color[channel] + secondaryColor[channel],
                    0.0f, 1.0f);
            }
        }
        v.texcoord[0] = texcoord[0];
        v.texcoord[1] = texcoord[1];
        v.texcoord[2] = texcoord[2];
        v.texcoord[3] = texcoord[3];
        v.texcoord1[0] = texcoord1[0];
        v.texcoord1[1] = texcoord1[1];
        v.texcoord1[2] = texcoord1[2];
        v.texcoord1[3] = texcoord1[3];
        source.push_back(v);
        if (clientArrayLit) {
            const float currentNormal[4] = {
                impl_->lighting.currentNormal[0],
                impl_->lighting.currentNormal[1],
                impl_->lighting.currentNormal[2],
                0.0f,
            };
            float normal[4] = {currentNormal[0], currentNormal[1],
                               currentNormal[2], 0.0f};
            if (normalBase != nullptr &&
                !appglLegacyClientArrayReadFloatVector(
                    normalBase, normalAvailableBytes, srcIndex, normalStride,
                    3, normalArray.type, /*normalizeIntegral=*/true,
                    currentNormal, normal)) {
                std::memcpy(normal, currentNormal, sizeof(normal));
            }
            sourceNormals.push_back({normal[0], normal[1], normal[2]});
        }
        std::uint8_t edgeFlag = 1u;
        if (edgeFlagArrayUsable) {
            const std::size_t edgeFlagOffset =
                static_cast<std::size_t>(srcIndex) * edgeFlagStride;
            if (edgeFlagOffset > edgeFlagAvailableBytes ||
                sizeof(GLboolean) > edgeFlagAvailableBytes - edgeFlagOffset) {
                return false;
            }
            edgeFlag = *reinterpret_cast<const GLboolean*>(
                           edgeFlagBase + edgeFlagOffset) != GL_FALSE
                ? 1u
                : 0u;
        }
        sourceEdgeFlags.push_back(edgeFlag);
    }

    auto recordSelectPrimitives = [&](GLenum primitiveMode,
                                      const Impl::ImmediateModeVertex* verts,
                                      std::size_t vertexCount) {
        if (verts == nullptr || vertexCount == 0 ||
            impl_->selection.renderMode != GL_SELECT) {
            return;
        }
        // GL_NV_viewport_swizzle: viewport 0's swizzle (selection sees the
        // primitives clipping sees).
        const Matrix4 mvp = impl_->viewportSwizzledClipMatrix(
            impl_->matrixState.modelViewProjection());
        const auto& dr = impl_->state->depthRange();
        struct SelectVertex {
            float x = 0.0f;
            float y = 0.0f;
            float z = 0.0f;
            bool ok = false;
        };
        auto toSelectVertex = [&](const Impl::ImmediateModeVertex& src) {
            SelectVertex out;
            float clip[4] = {};
            for (int row = 0; row < 4; ++row) {
                clip[row] =
                    mvp.m[0 * 4 + row] * src.position[0] +
                    mvp.m[1 * 4 + row] * src.position[1] +
                    mvp.m[2 * 4 + row] * src.position[2] +
                    mvp.m[3 * 4 + row] * src.position[3];
            }
            if (clip[3] == 0.0f ||
                !std::isfinite(clip[0]) ||
                !std::isfinite(clip[1]) ||
                !std::isfinite(clip[2]) ||
                !std::isfinite(clip[3])) {
                return out;
            }
            const float invW = 1.0f / clip[3];
            out.x = clip[0] * invW;
            out.y = clip[1] * invW;
            out.z = clip[2] * invW;
            out.ok = true;
            return out;
        };
        auto depthToUint = [&](float ndcZ) {
            const double windowZ =
                static_cast<double>(dr.nearValue) +
                (static_cast<double>(ndcZ) + 1.0) * 0.5 *
                    static_cast<double>(dr.farValue - dr.nearValue);
            const double clamped = std::clamp(windowZ, 0.0, 1.0);
            return static_cast<GLuint>(
                std::llround(clamped * 4294967294.0));
        };
        auto recordPrimitive = [&](std::initializer_list<const Impl::ImmediateModeVertex*> primitive) {
            float minX = std::numeric_limits<float>::infinity();
            float minY = std::numeric_limits<float>::infinity();
            float minZ = std::numeric_limits<float>::infinity();
            float maxX = -std::numeric_limits<float>::infinity();
            float maxY = -std::numeric_limits<float>::infinity();
            float maxZ = -std::numeric_limits<float>::infinity();
            for (const auto* v : primitive) {
                if (v == nullptr) {
                    return;
                }
                const SelectVertex sv = toSelectVertex(*v);
                if (!sv.ok) {
                    return;
                }
                minX = std::min(minX, sv.x);
                minY = std::min(minY, sv.y);
                minZ = std::min(minZ, sv.z);
                maxX = std::max(maxX, sv.x);
                maxY = std::max(maxY, sv.y);
                maxZ = std::max(maxZ, sv.z);
            }
            // GL 4.6 section 13.7: with depth clamping enabled the near and
            // far planes do not clip, and the hit's window depths are those
            // of the primitive clamped to [min(n, f), max(n, f)].
            // GL_AMD_depth_clamp_separate: a plane at which depth clamping is
            // disabled still clips.
            const bool selectDepthClamped =
                impl_->state->isEnabled(GL_DEPTH_CLAMP);
            const bool selectNearClamped =
                impl_->state->isEnabled(GL_DEPTH_CLAMP_NEAR_AMD);
            const bool selectFarClamped =
                impl_->state->isEnabled(GL_DEPTH_CLAMP_FAR_AMD);
            if (minX > 1.0f || maxX < -1.0f ||
                minY > 1.0f || maxY < -1.0f ||
                (!selectFarClamped && minZ > 1.0f) ||
                (!selectNearClamped && maxZ < -1.0f)) {
                return;
            }
            if (selectDepthClamped) {
                minZ = std::clamp(minZ, -1.0f, 1.0f);
                maxZ = std::clamp(maxZ, -1.0f, 1.0f);
            }
            recordSelectHitCompat(depthToUint(minZ), depthToUint(maxZ));
        };

        switch (primitiveMode) {
            case GL_POINTS:
                for (std::size_t i = 0; i < vertexCount; ++i) {
                    recordPrimitive({&verts[i]});
                }
                break;
            case GL_LINES:
                for (std::size_t i = 0; i + 1 < vertexCount; i += 2) {
                    recordPrimitive({&verts[i], &verts[i + 1]});
                }
                break;
            case GL_LINE_STRIP:
                for (std::size_t i = 0; i + 1 < vertexCount; ++i) {
                    recordPrimitive({&verts[i], &verts[i + 1]});
                }
                break;
            case GL_LINE_LOOP:
                for (std::size_t i = 0; i + 1 < vertexCount; ++i) {
                    recordPrimitive({&verts[i], &verts[i + 1]});
                }
                if (vertexCount > 2) {
                    recordPrimitive({&verts[vertexCount - 1], &verts[0]});
                }
                break;
            case GL_TRIANGLES:
                for (std::size_t i = 0; i + 2 < vertexCount; i += 3) {
                    recordPrimitive({&verts[i], &verts[i + 1], &verts[i + 2]});
                }
                break;
            case GL_TRIANGLE_STRIP:
                for (std::size_t i = 0; i + 2 < vertexCount; ++i) {
                    recordPrimitive({&verts[i], &verts[i + 1], &verts[i + 2]});
                }
                break;
            case GL_TRIANGLE_FAN:
                for (std::size_t i = 1; i + 1 < vertexCount; ++i) {
                    recordPrimitive({&verts[0], &verts[i], &verts[i + 1]});
                }
                break;
            case GL_QUADS:
                for (std::size_t i = 0; i + 3 < vertexCount; i += 4) {
                    recordPrimitive({&verts[i], &verts[i + 1],
                                     &verts[i + 2], &verts[i + 3]});
                }
                break;
            case GL_QUAD_STRIP:
                for (std::size_t i = 0; i + 3 < vertexCount; i += 2) {
                    recordPrimitive({&verts[i], &verts[i + 1],
                                     &verts[i + 3], &verts[i + 2]});
                }
                break;
            case GL_POLYGON:
                if (vertexCount >= 3) {
                    float minX = std::numeric_limits<float>::infinity();
                    float minY = std::numeric_limits<float>::infinity();
                    float minZ = std::numeric_limits<float>::infinity();
                    float maxX = -std::numeric_limits<float>::infinity();
                    float maxY = -std::numeric_limits<float>::infinity();
                    float maxZ = -std::numeric_limits<float>::infinity();
                    bool ok = true;
                    for (std::size_t i = 0; i < vertexCount; ++i) {
                        const SelectVertex sv = toSelectVertex(verts[i]);
                        if (!sv.ok) {
                            ok = false;
                            break;
                        }
                        minX = std::min(minX, sv.x);
                        minY = std::min(minY, sv.y);
                        minZ = std::min(minZ, sv.z);
                        maxX = std::max(maxX, sv.x);
                        maxY = std::max(maxY, sv.y);
                        maxZ = std::max(maxZ, sv.z);
                    }
                    if (ok &&
                        !(minX > 1.0f || maxX < -1.0f ||
                          minY > 1.0f || maxY < -1.0f ||
                          minZ > 1.0f || maxZ < -1.0f)) {
                        recordSelectHitCompat(depthToUint(minZ),
                                              depthToUint(maxZ));
                    }
                }
                break;
            default:
                break;
        }
    };
    if (impl_->selection.renderMode == GL_SELECT) {
        recordSelectPrimitives(mode, source.data(), source.size());
        return true;
    }
    // GL 4.6 compatibility sections 10.1.15 and 11.2: the vertices of a
    // patch are read by the tessellation stages of the current program,
    // which this encoder does not run (the primitive switch below declines
    // PATCHES). Rasterizer discard drops primitives only after those stages
    // (section 14.1), whose primitives a PRIMITIVES_GENERATED query counts
    // (section 13.4) and whose outputs are written whether or not the
    // primitives are discarded: a patch draw is left to the caller's route
    // under discard as it is without it.
    if (mode == GL_PATCHES) {
        return false;
    }
    if (impl_->state->isEnabled(GL_RASTERIZER_DISCARD)) {
        return true;
    }
    if (impl_->frameGraph == nullptr) {
        return false;
    }

    // GL 4.6 compatibility section 12.2.1.1: with lighting enabled a
    // vertex's colour is the colour lighting computes for it in eye
    // coordinates, from the front material and its normal n. Under
    // two-sided lighting the back colour is computed as well, from the
    // back material and -n: a polygon facing away takes its vertices'
    // back colours, points and lines the front colours. Each vertex is
    // lit once, before the primitives are assembled, so flat shading
    // copies the provoking vertex's colour (section 13.6).
    std::vector<Impl::ImmediateModeVertex> sourceBack;
    if (clientArrayLit && sourceNormals.size() == source.size()) {
        const Impl::FixedFunctionLightingFrame lightingFrame =
            impl_->fixedFunctionLightingFrame();
        if (impl_->lighting.twoSide) {
            sourceBack = source;
        }
        for (std::size_t i = 0; i < source.size(); ++i) {
            const std::array<float, 3> eyeNormal =
                impl_->fixedFunctionEyeNormal(lightingFrame,
                                              sourceNormals[i].data());
            float out[4] = {};
            if (!sourceBack.empty()) {
                Impl::FixedFunctionMaterial back = impl_->material.back;
                impl_->applyFixedFunctionColorMaterial(back, true,
                                                       source[i].color);
                const std::array<float, 3> backNormal = {
                    -eyeNormal[0], -eyeNormal[1], -eyeNormal[2]};
                impl_->fixedFunctionLightVertex(lightingFrame,
                                                source[i].position,
                                                backNormal, back, out);
                for (int c = 0; c < 4; ++c) {
                    sourceBack[i].color[c] = std::clamp(out[c], 0.0f, 1.0f);
                }
            }
            Impl::FixedFunctionMaterial front = impl_->material.front;
            impl_->applyFixedFunctionColorMaterial(front, false,
                                                   source[i].color);
            impl_->fixedFunctionLightVertex(lightingFrame, source[i].position,
                                            eyeNormal, front, out);
            for (int c = 0; c < 4; ++c) {
                source[i].color[c] = std::clamp(out[c], 0.0f, 1.0f);
            }
        }
    }
    auto backVertexAt = [&](std::size_t index) -> const Impl::ImmediateModeVertex* {
        return sourceBack.empty() ? nullptr : &sourceBack[index];
    };
    auto& fillVertices = impl_->legacyClientArrayVertices;
    fillVertices.clear();
    std::vector<Impl::ImmediateModeVertex> lineVertices;
    std::vector<Impl::ImmediateModeVertex> pointVertices;
    const bool flat = (impl_->fixedFunctionShadeModel == GL_FLAT);
    // GL 4.6 table 13.2: the provoking vertex is the last vertex of each
    // primitive, or the first under GL_FIRST_VERTEX_CONVENTION.
    const bool provokeFirst =
        impl_->state->provokingVertexMode() == GL_FIRST_VERTEX_CONVENTION;
    auto pv = [&](std::size_t first, std::size_t last) { return provokeFirst ? first : last; };
    // Quads and quad strips follow the convention only where the context exposes
    // QUADS_FOLLOW_PROVOKING_VERTEX_CONVENTION as TRUE; elsewhere they keep the last vertex.
    const bool quadsFollow = appglAdvertiseCompatProfile();
    auto pvq = [&](std::size_t first, std::size_t last) { return (provokeFirst && quadsFollow) ? first : last; };
    auto appendTriangle = [&](const Impl::ImmediateModeVertex& a,
                              const Impl::ImmediateModeVertex& b,
                              const Impl::ImmediateModeVertex& c,
                              const Impl::ImmediateModeVertex& provoking) {
        Impl::ImmediateModeVertex ta = a;
        Impl::ImmediateModeVertex tb = b;
        Impl::ImmediateModeVertex tc = c;
        if (flat) {
            std::memcpy(ta.color, provoking.color, sizeof(ta.color));
            std::memcpy(tb.color, provoking.color, sizeof(tb.color));
            std::memcpy(tc.color, provoking.color, sizeof(tc.color));
        }
        fillVertices.push_back(ta);
        fillVertices.push_back(tb);
        fillVertices.push_back(tc);
    };
    auto appendLine = [&](const Impl::ImmediateModeVertex& a,
                          const Impl::ImmediateModeVertex& b,
                          const Impl::ImmediateModeVertex& provoking) {
        Impl::ImmediateModeVertex ta = a;
        Impl::ImmediateModeVertex tb = b;
        if (flat) {
            std::memcpy(ta.color, provoking.color, sizeof(ta.color));
            std::memcpy(tb.color, provoking.color, sizeof(tb.color));
        }
        lineVertices.push_back(ta);
        lineVertices.push_back(tb);
    };
    auto appendPoint = [&](const Impl::ImmediateModeVertex& a,
                           const Impl::ImmediateModeVertex& provoking) {
        Impl::ImmediateModeVertex ta = a;
        if (flat) {
            std::memcpy(ta.color, provoking.color, sizeof(ta.color));
        }
        pointVertices.push_back(ta);
    };
    const auto& raster = impl_->state->rasterState();
    // Section 14.6.1: a polygon's facing, from its vertices' window
    // coordinates (the clip coordinates the draw below takes them to).
    const Matrix4 facingClipMatrix = impl_->viewportSwizzledClipMatrix(
        impl_->matrixState.modelViewProjection());
    auto polygonIsFrontFacing = [&](const Impl::ImmediateModeVertex* verts,
                                    std::size_t n) {
        return appglPolygonFrontFacing(
            facingClipMatrix, raster.frontFace, n,
            [&](std::size_t i) { return verts[i].position; });
    };
    auto polygonFaceCulled = [&](bool frontFacing) {
        if (!impl_->state->isEnabled(GL_CULL_FACE)) {
            return false;
        }
        switch (raster.cullFaceMode) {
            case GL_FRONT:
                return frontFacing;
            case GL_BACK:
                return !frontFacing;
            case GL_FRONT_AND_BACK:
                return true;
            default:
                return false;
        }
    };
    // `baseIndex` is the offset of verts[0] within `source`, used only to
    // look up GL_EDGE_FLAG_ARRAY bits. kNoEdgeFlags means "treat every edge
    // as a boundary edge" — passed by the strip/fan decompositions, which
    // hand in a reordered temporary whose indices no longer map to
    // `source` (and whose interior edges are not boundary edges anyway).
    static constexpr std::size_t kNoEdgeFlags =
        std::numeric_limits<std::size_t>::max();
    auto polygonEdgeIsBoundary = [&](std::size_t baseIndex, std::size_t i) {
        if (baseIndex == kNoEdgeFlags) {
            return true;
        }
        // An array draw transfers its vertices as Begin, ArrayElement and
        // End would (GL 2.1 section 2.8), and ArrayElement sets the edge
        // flag only from an enabled edge flag array (GL 4.6 compatibility
        // section 10.7.4): with that array disabled every vertex takes the
        // current edge flag.
        if (!edgeFlagArrayUsable) {
            return impl_->immediate.currentEdgeFlag;
        }
        const std::size_t index = baseIndex + i;
        return index >= sourceEdgeFlags.size() || sourceEdgeFlags[index] != 0;
    };
    auto appendPolygon = [&](const Impl::ImmediateModeVertex* frontVerts,
                             std::size_t n,
                             const Impl::ImmediateModeVertex& frontProvoking,
                             std::size_t baseIndex = kNoEdgeFlags,
                             const Impl::ImmediateModeVertex* backVerts = nullptr,
                             const Impl::ImmediateModeVertex* backProvoking = nullptr) {
        if (n < 3) {
            return;
        }
        const bool frontFacing = polygonIsFrontFacing(frontVerts, n);
        if (polygonFaceCulled(frontFacing)) {
            return;
        }
        // GL 4.6 compatibility section 12.2.1.1: a polygon facing away
        // takes the back colours two-sided lighting computed for its
        // vertices (`backVerts`: the same vertices with those colours).
        const bool takeBackColors = !frontFacing && backVerts != nullptr;
        const Impl::ImmediateModeVertex* verts =
            takeBackColors ? backVerts : frontVerts;
        const Impl::ImmediateModeVertex& provoking =
            takeBackColors && backProvoking != nullptr ? *backProvoking
                                                       : frontProvoking;
        const GLenum polygonMode = frontFacing
            ? raster.polygonModeFront
            : raster.polygonModeBack;
        auto withFacingColor = [&](Impl::ImmediateModeVertex v) {
            if (synthesizeFacingColors && !clientArrayLit) {
                const bool frontColor = frontFacing;
                v.color[0] = frontColor ? 1.0f : 0.0f;
                v.color[1] = frontColor ? 0.0f : 1.0f;
                v.color[2] = 0.0f;
                v.color[3] = 1.0f;
            }
            return v;
        };
        switch (polygonMode) {
            case GL_LINE:
                lineVertices.reserve(lineVertices.size() + n * 2);
                for (std::size_t i = 0; i + 1 < n; ++i) {
                    if (!polygonEdgeIsBoundary(baseIndex, i)) {
                        continue;
                    }
                    appendLine(withFacingColor(verts[i]),
                               withFacingColor(verts[i + 1]),
                               withFacingColor(provoking));
                }
                if (polygonEdgeIsBoundary(baseIndex, n - 1)) {
                    appendLine(withFacingColor(verts[n - 1]),
                               withFacingColor(verts[0]),
                               withFacingColor(provoking));
                }
                break;
            case GL_POINT:
                pointVertices.reserve(pointVertices.size() + n);
                for (std::size_t i = 0; i < n; ++i) {
                    if (!polygonEdgeIsBoundary(baseIndex, i)) {
                        continue;
                    }
                    appendPoint(withFacingColor(verts[i]), withFacingColor(provoking));
                }
                break;
            case GL_FILL:
            default:
                fillVertices.reserve(fillVertices.size() + (n - 2) * 3);
                for (std::size_t i = 1; i + 1 < n; ++i) {
                    appendTriangle(withFacingColor(verts[0]),
                                   withFacingColor(verts[i]),
                                   withFacingColor(verts[i + 1]),
                                   withFacingColor(provoking));
                }
                break;
        }
    };
    auto withNonPolygonFacingColor = [&](Impl::ImmediateModeVertex v) {
        if (synthesizeFacingColors && !clientArrayLit) {
            v.color[0] = 1.0f;
            v.color[1] = 0.0f;
            v.color[2] = 0.0f;
            v.color[3] = 1.0f;
        }
        return v;
    };

    switch (mode) {
        case GL_POINTS:
            pointVertices.reserve(source.size());
            for (const auto& v : source) {
                const auto front = withNonPolygonFacingColor(v);
                appendPoint(front, front);
            }
            break;
        case GL_LINES:
            lineVertices.reserve((source.size() / 2) * 2);
            for (std::size_t i = 0; i + 1 < source.size(); i += 2) {
                appendLine(withNonPolygonFacingColor(source[i]),
                           withNonPolygonFacingColor(source[i + 1]),
                           withNonPolygonFacingColor(source[pv(i, i + 1)]));
            }
            break;
        case GL_LINE_STRIP:
            if (source.size() >= 2) {
                lineVertices.reserve((source.size() - 1) * 2);
                for (std::size_t i = 0; i + 1 < source.size(); ++i) {
                    appendLine(withNonPolygonFacingColor(source[i]),
                               withNonPolygonFacingColor(source[i + 1]),
                               withNonPolygonFacingColor(source[pv(i, i + 1)]));
                }
            }
            break;
        case GL_LINE_LOOP:
            if (source.size() >= 2) {
                lineVertices.reserve(source.size() * 2);
                for (std::size_t i = 0; i + 1 < source.size(); ++i) {
                    appendLine(withNonPolygonFacingColor(source[i]),
                               withNonPolygonFacingColor(source[i + 1]),
                               withNonPolygonFacingColor(source[pv(i, i + 1)]));
                }
                appendLine(withNonPolygonFacingColor(source.back()),
                           withNonPolygonFacingColor(source.front()),
                           withNonPolygonFacingColor(provokeFirst ? source.back() : source.front()));
            }
            break;
        case GL_TRIANGLES:
            for (std::size_t i = 0; i + 2 < source.size(); i += 3) {
                appendPolygon(&source[i], 3, source[pv(i, i + 2)], i,
                              backVertexAt(i), backVertexAt(pv(i, i + 2)));
            }
            break;
        case GL_TRIANGLE_STRIP:
            // GL 4.6 section 10.1.6: each vertex after the second forms a
            // triangle from the stored vertices A and B and itself, in that
            // order, and replaces A and B in turn, so every second triangle
            // takes its first two vertices in swapped order (v2 v1 v3 after
            // v0 v1 v2). That order is the triangle's orientation, from
            // which appendPolygon decides its facing (section 14.6.1): the
            // face culled and the polygon mode of each face. The provoking
            // vertex stays the strip's vertex i or i + 2 (table 13.2).
            if (source.size() >= 3) {
                for (std::size_t i = 0; i + 2 < source.size(); ++i) {
                    const bool swapped = (i & 1u) != 0;
                    const Impl::ImmediateModeVertex tri[3] = {
                        source[swapped ? i + 1 : i],
                        source[swapped ? i : i + 1],
                        source[i + 2]
                    };
                    Impl::ImmediateModeVertex triBack[3] = {tri[0], tri[1], tri[2]};
                    if (!sourceBack.empty()) {
                        triBack[0] = sourceBack[swapped ? i + 1 : i];
                        triBack[1] = sourceBack[swapped ? i : i + 1];
                        triBack[2] = sourceBack[i + 2];
                    }
                    appendPolygon(tri, 3, source[pv(i, i + 2)], kNoEdgeFlags,
                                  sourceBack.empty() ? nullptr : triBack,
                                  backVertexAt(pv(i, i + 2)));
                }
            }
            break;
        case GL_TRIANGLE_FAN:
            if (source.size() >= 3) {
                for (std::size_t i = 1; i + 1 < source.size(); ++i) {
                    const Impl::ImmediateModeVertex tri[3] = {
                        source[0], source[i], source[i + 1]
                    };
                    Impl::ImmediateModeVertex triBack[3] = {tri[0], tri[1], tri[2]};
                    if (!sourceBack.empty()) {
                        triBack[0] = sourceBack[0];
                        triBack[1] = sourceBack[i];
                        triBack[2] = sourceBack[i + 1];
                    }
                    appendPolygon(tri, 3, source[pv(i, i + 1)], kNoEdgeFlags,
                                  sourceBack.empty() ? nullptr : triBack,
                                  backVertexAt(pv(i, i + 1)));
                }
            }
            break;
        case GL_QUADS:
            for (std::size_t i = 0; i + 3 < source.size(); i += 4) {
                appendPolygon(&source[i], 4, source[pvq(i, i + 3)], i,
                              backVertexAt(i), backVertexAt(pvq(i, i + 3)));
            }
            break;
        case GL_QUAD_STRIP:
            if (source.size() >= 4) {
                for (std::size_t i = 0; i + 3 < source.size(); i += 2) {
                    const Impl::ImmediateModeVertex quad[4] = {
                        source[i + 0], source[i + 1],
                        source[i + 3], source[i + 2]
                    };
                    Impl::ImmediateModeVertex quadBack[4] = {quad[0], quad[1], quad[2], quad[3]};
                    if (!sourceBack.empty()) {
                        quadBack[0] = sourceBack[i + 0];
                        quadBack[1] = sourceBack[i + 1];
                        quadBack[2] = sourceBack[i + 3];
                        quadBack[3] = sourceBack[i + 2];
                    }
                    appendPolygon(quad, 4, source[pvq(i, i + 3)], kNoEdgeFlags,
                                  sourceBack.empty() ? nullptr : quadBack,
                                  backVertexAt(pvq(i, i + 3)));
                }
            }
            break;
        case GL_POLYGON:
            if (source.size() >= 3) {
                appendPolygon(source.data(), source.size(), source[0], 0,
                              backVertexAt(0), backVertexAt(0));
            }
            break;
        default:
            return false;
    }
    // Fixed-function vertex processing, as in endImmediate: no program and no
    // pipeline, or a current program whose executable has no programmable
    // stage (GL 4.6 compatibility section 13.1).
    const bool fixedFunctionClampVertexColor = [&]() {
        const GLuint clampProgramName = impl_->state->currentProgram();
        if (clampProgramName == 0) {
            return impl_->state->currentProgramPipeline() == 0 &&
                   impl_->vertexColorClampActive();
        }
        const GLProgramObject* clampProgram =
            impl_->objects->programs().get(clampProgramName);
        return clampProgram != nullptr && clampProgram->hasExecutable() &&
               clampProgram->linkedStageBits == 0 &&
               impl_->vertexColorClampActive();
    }();
    // GL 4.6 compatibility section 16.4, as in endImmediate.
    const bool fixedFunctionClampFogBlend = impl_->fragmentColorClampActive();
    const bool needsCompatClientArrayState =
        fixedFunctionClampVertexColor ||
        impl_->state->isEnabled(GL_FOG) ||
        impl_->state->isEnabled(GL_TEXTURE_GEN_S) ||
        impl_->state->isEnabled(GL_TEXTURE_GEN_T);
    if (needsCompatClientArrayState) {
        auto applyCompatClientArrayState = [&](Impl::ImmediateModeVertex& v) {
            // Texture coordinate generation is per-unit state: a unit's
            // own enables and planes produce that unit's coordinate set.
            const auto applyTexGenCoord = [&](GLuint unit,
                                              GLenum cap,
                                              std::size_t index) {
                if (!impl_->state->isTextureEnableIndexed(cap, unit) ||
                    index >= 2) {
                    return;
                }
                const auto& coord = impl_->texGenUnits[unit][index];
                float* texcoord = unit == 1u ? v.texcoord1 : v.texcoord;
                const float* plane = coord.mode == GL_OBJECT_LINEAR
                    ? coord.objectPlane
                    : coord.eyePlane;
                texcoord[index] =
                    plane[0] * v.position[0] +
                    plane[1] * v.position[1] +
                    plane[2] * v.position[2] +
                    plane[3] * v.position[3];
            };
            for (GLuint unit = 0; unit < 2u; ++unit) {
                applyTexGenCoord(unit, GL_TEXTURE_GEN_S, 0);
                applyTexGenCoord(unit, GL_TEXTURE_GEN_T, 1);
            }
            // Lighting coloured each vertex before the primitives were
            // assembled (section 12.2.1.1, above).
            // Section 13.1: the vertex colour clamp before fog.
            if (fixedFunctionClampVertexColor) {
                impl_->applyVertexColorClamp(v.color);
            }
            if (impl_->state->isEnabled(GL_FOG)) {
                if (fixedFunctionClampFogBlend) {
                    for (int c = 0; c < 4; ++c) {
                        v.color[c] = std::clamp(v.color[c], 0.0f, 1.0f);
                    }
                }
                // Section 16.4: c is the fog coordinate when the fog source
                // is FOG_COORD, else the vertex's distance from the eye.
                // The array route takes the current fog coordinate for every
                // vertex; the elements of an enabled fog coordinate array
                // (section 10.7.4) are not read here.
                const float z = impl_->fog.coordSource == GL_FOG_COORD
                    ? impl_->fixedFunctionCurrentFogCoord
                    : impl_->fixedFunctionFogEyeDistance(v.position);
                float factor = 1.0f;
                switch (impl_->fog.mode) {
                    case GL_LINEAR:
                        if (impl_->fog.end != impl_->fog.start) {
                            factor = (impl_->fog.end - z) /
                                (impl_->fog.end - impl_->fog.start);
                        }
                        break;
                    case GL_EXP:
                        factor = std::exp(-(impl_->fog.density * z));
                        break;
                    case GL_EXP2: {
                        const float d = impl_->fog.density * z;
                        factor = std::exp(-(d * d));
                        break;
                    }
                    default:
                        break;
                }
                factor = std::clamp(factor, 0.0f, 1.0f);
                for (int c = 0; c < 3; ++c) {
                    const float fogColor = fixedFunctionClampFogBlend
                        ? std::clamp(impl_->fog.color[c], 0.0f, 1.0f)
                        : impl_->fog.color[c];
                    v.color[c] =
                        factor * v.color[c] + (1.0f - factor) * fogColor;
                }
            }
        };
        for (auto& v : fillVertices) {
            applyCompatClientArrayState(v);
        }
        for (auto& v : lineVertices) {
            applyCompatClientArrayState(v);
        }
        for (auto& v : pointVertices) {
            applyCompatClientArrayState(v);
        }
    }
    // GL 4.6 compatibility section 13.7: with no vertex shader the enabled
    // client-defined clip planes restrict the clip volume in eye coordinates
    // (Impl::fixedFunctionUserClipPlanes and clipFixedFunctionPrimitives).
    // The fixed-function vertex function writes no clip distance, so the cut
    // is made here, after the vertex colours are final. Segments and points a
    // polygon mode made from a polygon are cut as segments and points. With a
    // vertex shader active the planes test gl_ClipVertex or gl_Position
    // instead (the program's clip distances), and this route leaves the
    // primitives.
    bool userClipVertexFixedFunction = true;
    if (const GLuint userClipProgramName = impl_->state->currentProgram()) {
        const GLProgramObject* userClipProgram =
            impl_->objects->programs().get(userClipProgramName);
        userClipVertexFixedFunction =
            userClipProgram == nullptr || !userClipProgram->hasExecutable() ||
            (userClipProgram->linkedStageBits & GL_VERTEX_SHADER_BIT) == 0;
    } else if (const GLuint userClipPipelineName =
                   impl_->state->currentProgramPipeline()) {
        const GLProgramPipelineObject* userClipPipeline =
            impl_->objects->programPipelines().get(userClipPipelineName);
        userClipVertexFixedFunction =
            userClipPipeline == nullptr || userClipPipeline->vertexProgram == 0;
    }
    std::array<std::array<double, 4>, 8> userClipPlanes{};
    std::size_t userClipPlaneCount = 0;
    if (userClipVertexFixedFunction) {
        userClipPlaneCount = impl_->fixedFunctionUserClipPlanes(userClipPlanes);
    }
    if (userClipPlaneCount != 0) {
        impl_->clipFixedFunctionPrimitives(userClipPlanes, userClipPlaneCount,
                                           fillVertices, lineVertices,
                                           pointVertices);
    }
    // GL_NV_fill_rectangle (the extension's changes to section 14.6.4): in
    // the FILL_RECTANGLE_NV polygon mode each triangle is filled as its
    // window-aligned bounding box: the triangles of the draw are replaced by
    // their rectangles, with the matrix the draw takes the vertices to clip
    // coordinates with below.
    if (!fillVertices.empty() && impl_->state->fillRectangleRasterization()) {
        std::vector<Impl::ImmediateModeVertex> rectangles;
        const std::size_t culled = appglFillRectangleFixedFunctionTriangles(
            fillVertices.data(), fillVertices.size(),
            impl_->viewportSwizzledClipMatrix(
                impl_->matrixState.modelViewProjection()),
            impl_->state->clipDepthMode() == GL_ZERO_TO_ONE,
            impl_->state->isEnabled(GL_DEPTH_CLAMP) ||
                impl_->state->isEnabled(GL_DEPTH_CLAMP_NEAR_AMD),
            impl_->state->isEnabled(GL_DEPTH_CLAMP) ||
                impl_->state->isEnabled(GL_DEPTH_CLAMP_FAR_AMD),
            rectangles);
        appglTraceFillRectangle("fixed-function-arrays", fillVertices.size() / 3,
                                rectangles.size() / 6, culled);
        fillVertices.swap(rectangles);
    }
    if (fillVertices.empty() && lineVertices.empty() && pointVertices.empty()) {
        return true;
    }
    impl_->ensureDefaultDrawableForViewportExtent();
    impl_->encodePendingWork();

    // A point the fixed-function vertex stage processes (no vertex shader
    // of the application is current; this encoder also draws the arrays of
    // a program another route does not take, without the program) is drawn
    // as a square of its size with the point sprite coordinates of GL 4.6
    // compatibility section 14.4.1 in the coordinate sets whose
    // COORD_REPLACE is TRUE while POINT_SPRITE is enabled.
    const bool clientArrayFixedFunctionPoints = [&]() {
        const GLuint programName = impl_->immediateDrawProgramName();
        const GLProgramObject* program = programName != 0
            ? impl_->objects->programs().get(programName)
            : nullptr;
        return program == nullptr || !program->hasExecutable() ||
               (program->applicationStageBits() & GL_VERTEX_SHADER_BIT) == 0;
    }();
    const std::uint8_t clientArraySpriteUnits = clientArrayFixedFunctionPoints
        ? impl_->pointSpriteExpansionUnits()
        : std::uint8_t{0u};
    // Set when the encoder refuses a batch by name: the state that refuses
    // one refuses every batch of the draw, which then writes nothing.
    bool batchEncodedNothing = false;
    // The row order the batches store in the texture images of a
    // framebuffer object (fixedFunctionDrawStoresWindowOrderRows: each batch
    // takes the same, under the same state and images), which their CPU
    // copies and records follow.
    bool batchRowsInWindowOrder = false;
    auto encodeBatch = [&](GLenum batchMode,
                           const std::vector<Impl::ImmediateModeVertex>& vertices) {
        if (vertices.empty()) {
            return true;
        }
        std::vector<Impl::ImmediateModeVertex> screenExpanded;
        const Impl::ImmediateModeVertex* batchVerts = vertices.data();
        std::size_t batchCount = vertices.size();
        GLenum encodeMode = batchMode;
        // GL_NV_viewport_swizzle: the fixed-function draw, and the
        // window-space expansion of its points and lines, take viewport 0's
        // swizzle.
        Matrix4 encodeMvp = impl_->viewportSwizzledClipMatrix(
            impl_->matrixState.modelViewProjection());
        if (batchMode == GL_POINTS || batchMode == GL_LINES) {
            const auto& vp = impl_->state->viewport();
            const float viewportWidth = static_cast<float>(std::max<GLsizei>(1, vp.width));
            const float viewportHeight = static_cast<float>(std::max<GLsizei>(1, vp.height));
            const float pointSize = std::max(1.0f, raster.pointSize);
            const float lineWidth = std::max(1.0f, raster.lineWidth);
            struct ClipVertex {
                Impl::ImmediateModeVertex v;
                float x = 0.0f;
                float y = 0.0f;
                float z = 0.0f;
                bool ok = false;
            };
            auto toClip = [&](const Impl::ImmediateModeVertex& src) {
                ClipVertex out;
                out.v = src;
                float clip[4] = {};
                for (int row = 0; row < 4; ++row) {
                    clip[row] =
                        encodeMvp.m[0 * 4 + row] * src.position[0] +
                        encodeMvp.m[1 * 4 + row] * src.position[1] +
                        encodeMvp.m[2 * 4 + row] * src.position[2] +
                        encodeMvp.m[3 * 4 + row] * src.position[3];
                }
                if (clip[3] == 0.0f || !std::isfinite(clip[0]) ||
                    !std::isfinite(clip[1]) || !std::isfinite(clip[2]) ||
                    !std::isfinite(clip[3])) {
                    return out;
                }
                const float invW = 1.0f / clip[3];
                out.x = clip[0] * invW;
                out.y = clip[1] * invW;
                out.z = clip[2] * invW;
                out.ok = true;
                return out;
            };
            auto makeClipVertex = [](const ClipVertex& src, float x, float y) {
                Impl::ImmediateModeVertex out = src.v;
                out.position[0] = x;
                out.position[1] = y;
                out.position[2] = src.z;
                out.position[3] = 1.0f;
                return out;
            };
            auto appendPointQuad = [&](const Impl::ImmediateModeVertex& src) {
                const ClipVertex c = toClip(src);
                if (!c.ok) {
                    return;
                }
                const float hx = pointSize / viewportWidth;
                const float hy = pointSize / viewportHeight;
                const auto a = makeClipVertex(c, c.x - hx, c.y - hy);
                const auto b = makeClipVertex(c, c.x + hx, c.y - hy);
                const auto d = makeClipVertex(c, c.x - hx, c.y + hy);
                const auto e = makeClipVertex(c, c.x + hx, c.y + hy);
                screenExpanded.push_back(a);
                screenExpanded.push_back(b);
                screenExpanded.push_back(e);
                screenExpanded.push_back(a);
                screenExpanded.push_back(e);
                screenExpanded.push_back(d);
            };
            float firstClientSpriteSize = 0.0f;
            // A point of size 1 in the default state, with one sample, takes
            // the pixel the truncation names (appglMoveUnitPointOffPixelEdges).
            const bool truncatedUnitPoints =
                !impl_->state->isEnabled(GL_POINT_SPRITE) &&
                !impl_->state->isEnabled(GL_POINT_SMOOTH) &&
                drawFramebufferSampleCount() <= 1;
            const bool upperLeftPoints =
                impl_->state->clipOrigin() == GL_UPPER_LEFT;
            auto appendSpritePointQuad = [&](const Impl::ImmediateModeVertex& src) {
                const ClipVertex c = toClip(src);
                if (!c.ok) {
                    return;
                }
                const float clientSpriteSize = clientArrayFixedFunctionPoints
                    ? impl_->fixedFunctionDerivedPointSize(src.position)
                    : pointSize;
                if (firstClientSpriteSize == 0.0f) {
                    firstClientSpriteSize = clientSpriteSize;
                }
                float cx = c.x;
                float cy = c.y;
                if (truncatedUnitPoints && clientSpriteSize == 1.0f) {
                    appglMoveUnitPointOffPixelEdges(cx, cy, vp.x, vp.y,
                                                    vp.width, vp.height,
                                                    upperLeftPoints);
                }
                const float hx = clientSpriteSize / viewportWidth;
                const float hy = clientSpriteSize / viewportHeight;
                auto a = makeClipVertex(c, cx - hx, cy - hy);
                auto b = makeClipVertex(c, cx + hx, cy - hy);
                auto d = makeClipVertex(c, cx - hx, cy + hy);
                auto e = makeClipVertex(c, cx + hx, cy + hy);
                if (clientArraySpriteUnits != 0u) {
                    impl_->applyPointSpriteCorner(a, false, false, clientArraySpriteUnits);
                    impl_->applyPointSpriteCorner(b, true, false, clientArraySpriteUnits);
                    impl_->applyPointSpriteCorner(d, false, true, clientArraySpriteUnits);
                    impl_->applyPointSpriteCorner(e, true, true, clientArraySpriteUnits);
                }
                screenExpanded.push_back(a);
                screenExpanded.push_back(b);
                screenExpanded.push_back(e);
                screenExpanded.push_back(a);
                screenExpanded.push_back(e);
                screenExpanded.push_back(d);
            };
            auto appendLineQuad = [&](const Impl::ImmediateModeVertex& a,
                                      const Impl::ImmediateModeVertex& b) {
                const ClipVertex ca = toClip(a);
                const ClipVertex cb = toClip(b);
                if (!ca.ok || !cb.ok) {
                    return;
                }
                const float dxPixels = (cb.x - ca.x) * 0.5f * viewportWidth;
                const float dyPixels = (cb.y - ca.y) * 0.5f * viewportHeight;
                const float len = std::sqrt(dxPixels * dxPixels + dyPixels * dyPixels);
                if (!(len > 0.0f) || !std::isfinite(len)) {
                    appendPointQuad(a);
                    return;
                }
                const float halfWidth = lineWidth * 0.5f;
                const float nx = (-dyPixels / len) * halfWidth * 2.0f / viewportWidth;
                const float ny = ( dxPixels / len) * halfWidth * 2.0f / viewportHeight;
                const auto a0 = makeClipVertex(ca, ca.x + nx, ca.y + ny);
                const auto b0 = makeClipVertex(cb, cb.x + nx, cb.y + ny);
                const auto b1 = makeClipVertex(cb, cb.x - nx, cb.y - ny);
                const auto a1 = makeClipVertex(ca, ca.x - nx, ca.y - ny);
                screenExpanded.push_back(a0);
                screenExpanded.push_back(b0);
                screenExpanded.push_back(b1);
                screenExpanded.push_back(a0);
                screenExpanded.push_back(b1);
                screenExpanded.push_back(a1);
            };
            if (batchMode == GL_POINTS) {
                screenExpanded.reserve(vertices.size() * 6);
                for (const auto& src : vertices) {
                    appendSpritePointQuad(src);
                }
                appglTracePointDraw("squares", "client-arrays", vertices.size(),
                                    clientArraySpriteUnits, firstClientSpriteSize,
                                    !screenExpanded.empty());
            } else {
                screenExpanded.reserve((vertices.size() / 2) * 6);
                for (std::size_t i = 0; i + 1 < vertices.size(); i += 2) {
                    appendLineQuad(vertices[i], vertices[i + 1]);
                }
            }
            batchVerts = screenExpanded.data();
            batchCount = screenExpanded.size();
            encodeMode = GL_TRIANGLES;
            encodeMvp = Matrix4::identity();
        }
        if (batchCount == 0) {
            return true;
        }
        ImmediateDrawInfo info;
        info.mode = encodeMode;
        info.vertices = batchVerts;
        info.vertexCount = batchCount;
        info.vertexStride = sizeof(Impl::ImmediateModeVertex);
        info.mvp = encodeMvp;
        info.metalTexture = resolveFixedFunctionTexture(
            0, fixedFunctionSamplerState, fixedFunctionTextureInternalFormat,
            fixedFunctionTextureTarget, fixedFunctionTextureParams,
            fixedFunctionTextureParamsValid, fixedFunctionTextureSampleYFlip,
            batchVerts, batchCount, encodeMvp);
        info.metalTexture1 = resolveFixedFunctionTexture(
            1, fixedFunctionSamplerState1, fixedFunctionTextureInternalFormat1,
            fixedFunctionTextureTarget1, fixedFunctionTextureParams1,
            fixedFunctionTextureParamsValid1, fixedFunctionTextureSampleYFlip1,
            batchVerts, batchCount, encodeMvp);
        // Texture units are enabled and applied independently (GL 4.6
        // compatibility section 16.2): a unit with no texture to apply passes
        // the fragment on unaltered. When that is unit 0, unit 1's texture
        // takes the draw's first texture slot.
        if (info.metalTexture == nullptr && info.metalTexture1 != nullptr) {
            info.metalTexture = info.metalTexture1;
            info.metalTexture1 = nullptr;
            fixedFunctionSamplerState = fixedFunctionSamplerState1;
            fixedFunctionSamplerState1 = nullptr;
            fixedFunctionTextureInternalFormat =
                fixedFunctionTextureInternalFormat1;
            fixedFunctionTextureInternalFormat1 = 0;
            fixedFunctionTextureTarget = fixedFunctionTextureTarget1;
            fixedFunctionTextureTarget1 = 0;
            fixedFunctionTextureParams = fixedFunctionTextureParams1;
            fixedFunctionTextureParamsValid = true;
            fixedFunctionTextureParamsValid1 = false;
            fixedFunctionTextureSampleYFlip = fixedFunctionTextureSampleYFlip1;
            fixedFunctionTextureSampleYFlip1 = false;
            info.textureUnit = 1;
        }
        info.metalSamplerState = fixedFunctionSamplerState;
        info.metalSamplerState1 = fixedFunctionSamplerState1;
        info.textureTarget = fixedFunctionTextureTarget;
        info.textureTarget1 = fixedFunctionTextureTarget1;
        info.textureSampleYFlip = fixedFunctionTextureSampleYFlip;
        info.textureSampleYFlip1 = fixedFunctionTextureSampleYFlip1;
        if (fixedFunctionTextureParamsValid) {
            info.textureWrapS = fixedFunctionTextureParams.wrapS;
            info.textureWrapT = fixedFunctionTextureParams.wrapT;
            info.textureWrapR = fixedFunctionTextureParams.wrapR;
            // GL 4.6 compatibility section 8.13.1, as in glEnd's draw.
            info.textureCubeFaceClamp =
                fixedFunctionTextureTarget == GL_TEXTURE_CUBE_MAP &&
                !impl_->state->isEnabled(GL_TEXTURE_CUBE_MAP_SEAMLESS) &&
                fixedFunctionTextureParams.cubeMapSeamless == GL_FALSE &&
                fixedFunctionTextureParams.wrapS == GL_CLAMP_TO_EDGE &&
                fixedFunctionTextureParams.wrapT == GL_CLAMP_TO_EDGE;
            info.textureMinFilter = fixedFunctionTextureParams.minFilter;
            info.textureMagFilter = fixedFunctionTextureParams.magFilter;
            info.textureBorderColor = appglImmediateResolvedBorderColor(
                fixedFunctionTextureInternalFormat,
                fixedFunctionTextureParams);
            info.textureLodBias = impl_->fixedFunctionLodBias(
                info.textureUnit, fixedFunctionTextureParams);
        }
        if (fixedFunctionTextureParamsValid1) {
            info.textureWrapS1 = fixedFunctionTextureParams1.wrapS;
            info.textureWrapT1 = fixedFunctionTextureParams1.wrapT;
            info.textureWrapR1 = fixedFunctionTextureParams1.wrapR;
            info.textureMinFilter1 = fixedFunctionTextureParams1.minFilter;
            info.textureMagFilter1 = fixedFunctionTextureParams1.magFilter;
            info.textureBorderColor1 = appglImmediateResolvedBorderColor(
                fixedFunctionTextureInternalFormat1,
                fixedFunctionTextureParams1);
            info.textureLodBias1 = impl_->fixedFunctionLodBias(
                info.textureUnit1, fixedFunctionTextureParams1);
        }
        if (appglCompatProfileEnabled()) {
            // Each texture unit is paired with its own texture environment
            // (GL 4.6 compatibility section 16.2): a slot takes the environment
            // of the unit it serves, not the active unit's.
            const std::uint32_t textureBaseClass =
                appglImmediateTextureBaseClass(
                    fixedFunctionTextureInternalFormat,
                    fixedFunctionTextureParamsValid ? &fixedFunctionTextureParams : nullptr);
            if (textureBaseClass != 0u) {
                const auto& env = impl_->texEnvUnits[info.textureUnit];
                info.textureEnvMode = env.mode;
                info.textureBaseClass = textureBaseClass;
                info.textureSampleIsDepth =
                    appglImmediateTextureFormatIsDepth(fixedFunctionTextureInternalFormat);
                if (fixedFunctionTextureParamsValid) {
                    info.textureCompareFunc = appglImmediateTextureCompareFunc(
                        fixedFunctionTextureInternalFormat,
                        fixedFunctionTextureParams);
                    info.textureCompareClamp = appglImmediateTextureDepthIsFixedPoint(
                        fixedFunctionTextureInternalFormat);
                    info.textureCompareBorderDepth =
                        fixedFunctionTextureParams.borderColor[0];
                }
                info.textureEnvColor = {
                    env.color[0],
                    env.color[1],
                    env.color[2],
                    env.color[3],
                };
                info.textureCombineRGB = env.combineRGB;
                info.textureCombineAlpha = env.combineAlpha;
                info.textureSourceRGB = env.sourceRGB;
                info.textureSourceAlpha = env.sourceAlpha;
                info.textureOperandRGB = env.operandRGB;
                info.textureOperandAlpha = env.operandAlpha;
                info.textureRGBScale = env.rgbScale;
                info.textureAlphaScale = env.alphaScale;
                info.textureEnvExtension = env.extension;
            }
            if (fixedFunctionTextureParamsValid1) {
                info.textureBaseClass1 =
                    appglImmediateTextureBaseClass(
                        fixedFunctionTextureInternalFormat1,
                        &fixedFunctionTextureParams1);
                info.textureSampleIsDepth1 =
                    appglImmediateTextureFormatIsDepth(
                        fixedFunctionTextureInternalFormat1);
                info.textureCompareFunc1 = appglImmediateTextureCompareFunc(
                    fixedFunctionTextureInternalFormat1,
                    fixedFunctionTextureParams1);
                info.textureCompareClamp1 = appglImmediateTextureDepthIsFixedPoint(
                    fixedFunctionTextureInternalFormat1);
                info.textureCompareBorderDepth1 =
                    fixedFunctionTextureParams1.borderColor[0];
                if (info.textureBaseClass1 != 0u) {
                    const auto& env1 = impl_->texEnvUnits[info.textureUnit1];
                    info.textureEnvMode1 = env1.mode;
                    info.textureEnvColor1 = {
                        env1.color[0],
                        env1.color[1],
                        env1.color[2],
                        env1.color[3],
                    };
                    info.textureCombineRGB1 = env1.combineRGB;
                    info.textureCombineAlpha1 = env1.combineAlpha;
                    info.textureSourceRGB1 = env1.sourceRGB;
                    info.textureSourceAlpha1 = env1.sourceAlpha;
                    info.textureOperandRGB1 = env1.operandRGB;
                    info.textureOperandAlpha1 = env1.operandAlpha;
                    info.textureRGBScale1 = env1.rgbScale;
                    info.textureAlphaScale1 = env1.alphaScale;
                    info.textureEnvExtension1 = env1.extension;
                }
            }
        }
        info.fragmentShadingRate = GL_SHADING_RATE_1X1_PIXELS_EXT;
        GLsizei fboW = 0;
        GLsizei fboH = 0;
        void* fboDSTex = nullptr;
        std::uint32_t fboArrayLen = 0;
        std::uint32_t fboDSSlice = 0;
        std::uint32_t fboDSLevel = 0;
        std::array<void*, 7> extraColTex = {};
        std::array<std::uint32_t, 8> colSlices = {};
        std::array<std::uint32_t, 8> colLevels = {};
        std::array<TranslatedDrawInfo::FboColorAlphaMode, 8> colAlphaModes = {};
        void* fboColTex = impl_->resolveFBOColorTarget(
            fboW,
            fboH,
            fboDSTex,
            &fboArrayLen,
            &extraColTex,
            &colSlices,
            &colLevels,
            &colAlphaModes,
            &fboDSSlice,
            &fboDSLevel);
        info.fboColorTexture = fboColTex;
        info.fboDepthStencilTexture = fboDSTex;
        // Companion to the line above: when the FBO carries depth and
        // stencil in two different images, the single fboDepthStencilTexture
        // slot holds only the depth image and the stencil one is dropped.
        info.fboStencilTexture = impl_->resolveFBOSeparateStencilTarget(
            &info.fboStencilSlice, &info.fboStencilLevel);
        info.fboExtraColorTextures = extraColTex;
        info.fboColorSlices = colSlices;
        info.fboColorLevels = colLevels;
        info.fboColorAlphaModes = colAlphaModes;
        info.fboColorSlice = colSlices[0];
        info.fboColorLevel = colLevels[0];
        info.fboColorAlphaMode = colAlphaModes[0];
        info.fboDepthStencilSlice = fboDSSlice;
        info.fboDepthStencilLevel = fboDSLevel;
        info.fboWidth = fboW;
        info.fboHeight = fboH;
        const auto& vp = impl_->state->viewport();
        info.viewportX = vp.x;
        info.viewportY = vp.y;
        info.viewportWidth = vp.width;
        info.viewportHeight = vp.height;
        const auto& dr = impl_->state->depthRange();
        info.depthRangeNear = dr.nearValue;
        info.depthRangeFar = dr.farValue;
        info.clipOrigin = impl_->state->clipOrigin();
        info.clipDepthMode = impl_->state->clipDepthMode();
        // Multisample rasterization and the draw framebuffer's
        // programmable sample locations: the sample positions of the
        // draw's pass.
        info.multisampleRasterizationEnabled =
            impl_->state->isEnabled(GL_MULTISAMPLE);
        drawFramebufferSampleLocations(info.sampleLocations);
        // The window rectangles test (GL_EXT_window_rectangles), for a
        // framebuffer object.
        info.windowRectangles = impl_->state->boundDrawFramebuffer() != 0
            ? impl_->windowRectangles
            : WindowRectangles{};
        info.depthClampEnabled = impl_->state->isEnabled(GL_DEPTH_CLAMP);
        info.depthClampClippedPlane = appglDepthClampClippedPlane(
            impl_->state->isEnabled(GL_DEPTH_CLAMP_NEAR_AMD),
            impl_->state->isEnabled(GL_DEPTH_CLAMP_FAR_AMD));
        // GL_EXT_depth_bounds_test: the test and its bounds.
        info.depthBoundsTestEnabled = impl_->depthBoundsTestApplies();
        info.depthBoundsMin =
            static_cast<float>(impl_->state->depthBounds().zmin);
        info.depthBoundsMax =
            static_cast<float>(impl_->state->depthBounds().zmax);
        info.depthTestEnabled = impl_->state->isEnabled(GL_DEPTH_TEST);
        info.depthFunc = impl_->state->depthState().func;
        info.depthWriteMask = (impl_->state->depthState().writeMask != GL_FALSE);
        {
            const auto& stencil = impl_->state->stencilState();
            info.stencilTestEnabled = impl_->state->isEnabled(GL_STENCIL_TEST);
            info.stencilFrontFunc = stencil.front.func;
            info.stencilFrontRef = stencil.front.ref;
            info.stencilFrontValueMask = stencil.front.valueMask;
            info.stencilFrontFail = stencil.front.fail;
            info.stencilFrontDepthFail = stencil.front.depthFail;
            info.stencilFrontDepthPass = stencil.front.depthPass;
            info.stencilFrontWriteMask = stencil.front.writeMask;
            info.stencilBackFunc = stencil.back.func;
            info.stencilBackRef = stencil.back.ref;
            info.stencilBackValueMask = stencil.back.valueMask;
            info.stencilBackFail = stencil.back.fail;
            info.stencilBackDepthFail = stencil.back.depthFail;
            info.stencilBackDepthPass = stencil.back.depthPass;
            info.stencilBackWriteMask = stencil.back.writeMask;
        }
        maskMissingFboDepthStencilAttachmentsForDraw(*impl_, info);
        info.frontFace = impl_->state->rasterState().frontFace;
        info.polygonOffsetEnabled =
            (batchMode == GL_TRIANGLES &&
             impl_->state->isEnabled(GL_POLYGON_OFFSET_FILL)) ||
            (batchMode == GL_LINES &&
             impl_->state->isEnabled(GL_POLYGON_OFFSET_LINE)) ||
            (batchMode == GL_POINTS &&
             impl_->state->isEnabled(GL_POLYGON_OFFSET_POINT));
        info.polygonOffsetFactor = raster.polygonOffsetFactor;
        info.polygonOffsetUnits = raster.polygonOffsetUnits;
        info.polygonOffsetClamp = raster.polygonOffsetClamp;
        // Polygon stipple (GL 4.6 compatibility section 14.6.2): the
        // batch of polygons rasterized in FILL mode.
        info.polygonStippleEnabled =
            batchMode == GL_TRIANGLES &&
            impl_->state->isEnabled(GL_POLYGON_STIPPLE);
        if (info.polygonStippleEnabled) {
            info.polygonStipple = impl_->polygonStipple;
        }
        // Colour logical operation (GL 4.6 compatibility section 17.3.9).
        info.logicOpEnabled = impl_->state->isEnabled(GL_COLOR_LOGIC_OP);
        info.logicOp = impl_->fixedFunctionLogicOp;
        // Fragment colour clamping (GL 4.6 compatibility sections 15.2.3
        // and 18.1.1): the fragment functions clamp the final colour.
        info.clampFragmentColor = impl_->fragmentColorClampActive();
        // The fragment coverage mask the draw applies (GL 4.6 section
        // 14.9.3); all ones unless it removes a sample.
        info.sampleMask = impl_->fragmentCoverageSampleMaskForDraw();
        const auto& alphaTest = impl_->state->alphaTestState();
        info.alphaTestEnabled =
            appglCompatFeatureEnabled(AppGLCompatFeature::AlphaTest) &&
            impl_->state->isEnabled(GL_ALPHA_TEST);
        info.alphaTestFunc = alphaTest.func;
        // The stored reference is unclamped (ARB_color_buffer_float); §17.3.4 clamps
        // it for the comparison iff the draw buffer is fixed-point -- NOT the §6.1.2
        // query predicate this site used before (CLAMP_FRAGMENT_COLOR), which let a
        // FALSE clamp mode on an RGBA8 buffer compare alpha against 7.0.
        info.alphaTestRef = impl_->alphaTestReferenceForDraw();
        const auto& glBlend = impl_->state->blendState();
        info.blend.enabled =
            impl_->state->isEnabled(GL_BLEND) &&
            !impl_->state->isEnabled(GL_COLOR_LOGIC_OP);
        info.blend.srcRGB = glBlend.srcRGB;
        info.blend.dstRGB = glBlend.dstRGB;
        info.blend.srcAlpha = glBlend.srcAlpha;
        info.blend.dstAlpha = glBlend.dstAlpha;
        info.blend.equationRGB = glBlend.equationRGB;
        info.blend.equationAlpha = glBlend.equationAlpha;
        std::memcpy(info.blend.color, glBlend.color, sizeof(info.blend.color));
        info.blend.colorMaskR = (glBlend.colorMask[0] != GL_FALSE);
        info.blend.colorMaskG = (glBlend.colorMask[1] != GL_FALSE);
        info.blend.colorMaskB = (glBlend.colorMask[2] != GL_FALSE);
        info.blend.colorMaskA = (glBlend.colorMask[3] != GL_FALSE);
        info.drawBufferBlendDiffers = fillDrawBufferBlendStates(
            *impl_->state, info.blend,
            !impl_->state->isEnabled(GL_COLOR_LOGIC_OP),
            info.drawBufferBlend);
        info.scissorTestEnabled = impl_->state->isEnabled(GL_SCISSOR_TEST);
        const auto& sc = impl_->state->scissor();
        info.scissorX = sc.x;
        info.scissorY = sc.y;
        info.scissorWidth = sc.width;
        info.scissorHeight = sc.height;
        if (!impl_->materializeLazyFboCanonicalClearsForDrawFramebuffer()) {
            return false;
        }
        info.encodedNothingOut = &batchEncodedNothing;
        // Stored as the Begin/End draws store them: a framebuffer object's
        // colour rows in the order its images hold, every other target's
        // top-first under both clip origins.
        batchRowsInWindowOrder = impl_->fixedFunctionDrawStoresWindowOrderRows(
            info.depthTestEnabled, info.stencilTestEnabled,
            info.depthBoundsTestEnabled,
            info.blend.enabled && info.blend.advancedEquation);
        info.rowsInWindowOrder = batchRowsInWindowOrder;
        impl_->keepDrawFramebufferDepthStencilRowOrder(
            true,
            Impl::drawStateWritesDepth(info),
            Impl::drawStateWritesStencil(info),
            "fixed-function-draw");
        impl_->keepDrawFramebufferColorRowOrder(!batchRowsInWindowOrder,
                                                "fixed-function-draw");
        return impl_->frameGraph->encodeImmediateModeDraw(info);
    };

    auto paintSimpleRectToShadow = [&]() -> bool {
            // The copy holds one value a pixel and decides coverage at the
            // pixel's centre. A multisample framebuffer holds a value a
            // sample, and a primitive's edge covers some of a pixel's
            // samples (GL 4.6 section 14.3.1): with multisample
            // rasterization enabled only the GPU draw holds the result.
            if (impl_->state->isEnabled(GL_MULTISAMPLE) &&
                impl_->drawFramebufferSamples() > 1) {
                return false;
            }
            // The copy writes every sample of a pixel alike; a draw whose
            // sample mask removes a sample (GL 4.6 section 14.9.3) is
            // held by the GPU draw alone.
            if (impl_->fragmentCoverageSampleMaskForDraw() != 0xFFFFFFFFu) {
                return false;
            }
            // So is a draw under the depth bounds test
            // (GL_EXT_depth_bounds_test), whose fragment functions test the
            // stored depth.
            if (impl_->depthBoundsTestApplies()) {
                return false;
            }
            // So is a draw into a framebuffer object under window
            // rectangles that can fail a fragment (GL_EXT_window_rectangles).
            if (impl_->state->boundDrawFramebuffer() != 0 &&
                impl_->windowRectangles.restricts()) {
                return false;
            }
            auto hasFixedFunctionTextureForShadow = [&]() -> bool {
                void* probeSamplerState = nullptr;
                GLenum probeInternalFormat = 0;
                GLenum probeTarget = 0;
                GLTextureParameters probeParams;
                bool probeParamsValid = false;
                bool probeSampleYFlip = false;
                if (resolveFixedFunctionTexture(
                        0, probeSamplerState, probeInternalFormat,
                        probeTarget, probeParams, probeParamsValid,
                        probeSampleYFlip, source.data(), source.size(),
                        impl_->matrixState.modelViewProjection()) != nullptr) {
                    return true;
                }
                probeSamplerState = nullptr;
                probeInternalFormat = 0;
                probeTarget = 0;
                probeParamsValid = false;
                probeSampleYFlip = false;
                return resolveFixedFunctionTexture(
                    1, probeSamplerState, probeInternalFormat,
                    probeTarget, probeParams, probeParamsValid,
                    probeSampleYFlip, source.data(), source.size(),
                    impl_->matrixState.modelViewProjection()) != nullptr;
            };
            if ((mode != GL_TRIANGLE_STRIP &&
                 mode != GL_TRIANGLE_FAN &&
                 mode != GL_QUADS) ||
                source.size() != 4 ||
                fillVertices.empty() ||
                !lineVertices.empty() ||
                !pointVertices.empty() ||
	            impl_->state->isEnabled(GL_BLEND) ||
	            impl_->state->isEnabled(GL_COLOR_LOGIC_OP) ||
	            impl_->state->isEnabled(GL_POLYGON_STIPPLE) ||
	            hasFixedFunctionTextureForShadow()) {
	            return false;
        }
        // As in the glBegin mirror: when a framebuffer object's draw
        // buffers differ in blend state or write mask, only the GPU draw
        // holds the right result.
        if (impl_->state->boundDrawFramebuffer() != 0 &&
            impl_->state->drawBufferBlendStateDiffers()) {
            return false;
        }
        // A colour component outside [0, 1] that a floating-point or signed
        // normalized colour buffer keeps without fragment colour clamping
        // is beyond the mirror's 8-bit copies: only the GPU draw holds it.
        if (!impl_->fixedFunctionMirrorHoldsColors(fillVertices.data(),
                                                   fillVertices.size())) {
            return false;
        }
        const auto& blend = impl_->state->blendState();
	        const bool stencilTestEnabled =
	            impl_->state->isEnabled(GL_STENCIL_TEST);
	        const bool depthTestEnabled =
	            impl_->state->isEnabled(GL_DEPTH_TEST);
	        const GLuint drawFramebufferName =
	            impl_->state->boundDrawFramebuffer();
	        // Polygon offset moves the depth of every fragment of a filled
	        // primitive (GL 4.6 section 14.6.5), and this mirror paints the
	        // primitive's plane without it: under the depth test with a
	        // nonzero offset only the GPU draw holds the depth it writes and
	        // the colour its depth test lets through.
	        if (depthTestEnabled &&
	            impl_->state->isEnabled(GL_POLYGON_OFFSET_FILL) &&
	            (impl_->state->rasterState().polygonOffsetFactor != 0.0f ||
	             impl_->state->rasterState().polygonOffsetUnits != 0.0f)) {
	            return false;
	        }
		        if (depthTestEnabled) {
		            if (drawFramebufferName != 0) {
		                return false;
		            }
		            impl_->ensureDefaultFramebufferDepthStencilShadow();
		            if (!impl_->defaultFramebufferDepthShadowValid) {
		                return false;
		            }
		        }
		        if (stencilTestEnabled) {
	            if (drawFramebufferName == 0) {
		            impl_->ensureDefaultFramebufferDepthStencilShadow();
		            if (!impl_->defaultFramebufferStencilShadowValid) {
		                return false;
		            }
	            }
		        }

	        // GL_NV_viewport_swizzle: the rectangle the draw rasterizes.
	        const Matrix4 mvp = impl_->viewportSwizzledClipMatrix(
	            impl_->matrixState.modelViewProjection());
	        const auto& vp = impl_->state->viewport();
	        const auto& dr = impl_->state->depthRange();
        if (vp.width <= 0 || vp.height <= 0) {
            return false;
        }

	        struct WindowVertex {
	            float x = 0.0f;
	            float y = 0.0f;
	            float z = 0.0f;
	            bool ok = false;
                bool clippedByDepth = false;
	        };
        auto toWindow = [&](const Impl::ImmediateModeVertex& src) {
            WindowVertex out;
            float clip[4] = {};
            for (int row = 0; row < 4; ++row) {
                clip[row] =
                    mvp.m[0 * 4 + row] * src.position[0] +
                    mvp.m[1 * 4 + row] * src.position[1] +
                    mvp.m[2 * 4 + row] * src.position[2] +
                    mvp.m[3 * 4 + row] * src.position[3];
            }
	            if (clip[3] == 0.0f ||
	                !std::isfinite(clip[0]) ||
	                !std::isfinite(clip[1]) ||
	                !std::isfinite(clip[2]) ||
	                !std::isfinite(clip[3])) {
	                return out;
	            }
	            const float invW = 1.0f / clip[3];
	            const float ndcX = clip[0] * invW;
	            const float ndcY = clip[1] * invW;
	            const float ndcZ = clip[2] * invW;
            const GLenum clipDepthMode = impl_->state->clipDepthMode();
            const float zClipMin =
                clipDepthMode == GL_ZERO_TO_ONE ? 0.0f : -1.0f;
            if (ndcZ < zClipMin || ndcZ > 1.0f) {
                // GL 4.6 section 13.7: with depth clamping enabled the near
                // and far planes do not clip, and this mirror does not
                // clamp the depth it would write: the draw is left to the GPU.
                // GL_AMD_depth_clamp_separate: a plane at which depth
                // clamping is disabled still clips.
                if (impl_->state->isEnabled(ndcZ < zClipMin
                                                ? GL_DEPTH_CLAMP_NEAR_AMD
                                                : GL_DEPTH_CLAMP_FAR_AMD)) {
                    return out;
                }
                out.clippedByDepth = true;
                return out;
            }
            const double normalizedDepth =
                clipDepthMode == GL_ZERO_TO_ONE
                    ? static_cast<double>(ndcZ)
                    : (static_cast<double>(ndcZ) + 1.0) * 0.5;
            out.x = static_cast<float>(vp.x) +
                (ndcX + 1.0f) * 0.5f * static_cast<float>(vp.width);
            out.y = appglClipControlWindowY(impl_->state->clipOrigin(),
                                            vp.y,
                                            vp.height,
                                            ndcY);
            out.z = static_cast<float>(
                static_cast<double>(dr.nearValue) +
                normalizedDepth *
                    static_cast<double>(dr.farValue - dr.nearValue));
	            out.ok = true;
	            return out;
	        };

        WindowVertex wv[4];
        float minX = std::numeric_limits<float>::infinity();
        float minY = std::numeric_limits<float>::infinity();
        float maxX = -std::numeric_limits<float>::infinity();
        float maxY = -std::numeric_limits<float>::infinity();
        std::size_t depthClippedVertices = 0;
        for (std::size_t i = 0; i < source.size(); ++i) {
            wv[i] = toWindow(source[i]);
            if (wv[i].clippedByDepth) {
                ++depthClippedVertices;
                continue;
            }
            if (!wv[i].ok) {
                return false;
            }
            minX = std::min(minX, wv[i].x);
            minY = std::min(minY, wv[i].y);
            maxX = std::max(maxX, wv[i].x);
            maxY = std::max(maxY, wv[i].y);
        }
        if (depthClippedVertices != 0) {
            return depthClippedVertices == source.size();
        }

        GLint x0 = std::max<GLint>(
            vp.x,
            static_cast<GLint>(std::ceil(minX - 0.5f)));
        GLint y0 = std::max<GLint>(
            vp.y,
            static_cast<GLint>(std::ceil(minY - 0.5f)));
        GLint x1 = std::min<GLint>(
            vp.x + vp.width,
            static_cast<GLint>(std::ceil(maxX - 0.5f)));
        GLint y1 = std::min<GLint>(
            vp.y + vp.height,
            static_cast<GLint>(std::ceil(maxY - 0.5f)));
        if (impl_->state->isEnabled(GL_SCISSOR_TEST)) {
            const auto& sc = impl_->state->scissor();
            x0 = std::max<GLint>(x0, sc.x);
            y0 = std::max<GLint>(y0, sc.y);
            x1 = std::min<GLint>(x1, sc.x + sc.width);
            y1 = std::min<GLint>(y1, sc.y + sc.height);
        }
        if (x0 >= x1 || y0 >= y1) {
            return false;
        }
        const Impl::ImmediateModeVertex& colorVertex =
            !fillVertices.empty() ? fillVertices[0] : source[0];
        // Lighting gives each vertex its own colour (section 12.2.1.1),
        // as a colour array does, and fog blends each vertex by its own
        // distance (section 16.4): this mirror paints one colour, so it
        // paints a lit or fogged draw only when every vertex has the same.
        if (colorArrayUsable || clientArrayLit ||
            impl_->state->isEnabled(GL_FOG)) {
            const auto sameColor = [&](const Impl::ImmediateModeVertex& v) {
                for (int c = 0; c < 4; ++c) {
                    if (std::fabs(v.color[c] - colorVertex.color[c]) > 1.0e-6f) {
                        return false;
                    }
                }
                return true;
            };
            for (const auto& v : fillVertices) {
                if (!sameColor(v)) {
                    return false;
                }
            }
        }
        const bool alphaTestEnabled =
            appglCompatFeatureEnabled(AppGLCompatFeature::AlphaTest) &&
            impl_->state->isEnabled(GL_ALPHA_TEST);
        if (alphaTestEnabled) {
            const auto& alphaTest = impl_->state->alphaTestState();
            const GLfloat alpha = colorVertex.color[3];
            // §17.3.4: the reference the test sees, clamped iff the draw buffer is
            // fixed-point. Reading alphaTest.ref raw here discarded alpha-1.0
            // fragments whenever an application passed an out-of-range reference.
            const GLfloat ref = impl_->alphaTestReferenceForDraw();
            const bool alphaPasses = [&]() {
                switch (alphaTest.func) {
                    case GL_NEVER:    return false;
                    case GL_LESS:     return alpha < ref;
                    case GL_LEQUAL:   return alpha <= ref;
                    case GL_GREATER:  return alpha > ref;
                    case GL_GEQUAL:   return alpha >= ref;
                    case GL_EQUAL:    return alpha == ref;
                    case GL_NOTEQUAL: return alpha != ref;
                    case GL_ALWAYS:
                    default:          return true;
                }
            }();
            if (!alphaPasses) {
                return true;
            }
        }
        const std::uint8_t rgba[4] = {
            normalizedByte(colorVertex.color[0]),
            normalizedByte(colorVertex.color[1]),
            normalizedByte(colorVertex.color[2]),
            normalizedByte(colorVertex.color[3]),
        };
	        float depthA = 0.0f;
	        float depthB = 0.0f;
	        float depthC = wv[0].z;
	        bool hasDepthPlane = false;
	        for (int a = 0; a < 4 && !hasDepthPlane; ++a) {
	            for (int b = a + 1; b < 4 && !hasDepthPlane; ++b) {
	                for (int c = b + 1; c < 4 && !hasDepthPlane; ++c) {
	                    const float denom =
	                        wv[a].x * (wv[b].y - wv[c].y) +
	                        wv[b].x * (wv[c].y - wv[a].y) +
	                        wv[c].x * (wv[a].y - wv[b].y);
	                    if (std::fabs(denom) <= 1.0e-6f) {
	                        continue;
	                    }
	                    depthA = (wv[a].z * (wv[b].y - wv[c].y) +
	                              wv[b].z * (wv[c].y - wv[a].y) +
	                              wv[c].z * (wv[a].y - wv[b].y)) / denom;
	                    depthB = (wv[a].x * (wv[b].z - wv[c].z) +
	                              wv[b].x * (wv[c].z - wv[a].z) +
	                              wv[c].x * (wv[a].z - wv[b].z)) / denom;
	                    depthC = (wv[a].x * (wv[b].y * wv[c].z - wv[c].y * wv[b].z) +
	                              wv[b].x * (wv[c].y * wv[a].z - wv[a].y * wv[c].z) +
	                              wv[c].x * (wv[a].y * wv[b].z - wv[b].y * wv[a].z)) / denom;
	                    hasDepthPlane = true;
	                }
	            }
	        }
	        // A polygon's depth at a fragment is interpolated from its
	        // vertices' depths (GL 4.6 section 14.6.1, equation 14.10), so
	        // corners of one depth give that depth at every fragment. The
	        // plane above is solved from rounded window coordinates and can
	        // miss it by a unit in the last place, enough to fail an EQUAL
	        // test the GPU draw passes: corners of one depth keep it as it is.
	        if (wv[1].z == wv[0].z && wv[2].z == wv[0].z &&
	            wv[3].z == wv[0].z) {
	            hasDepthPlane = false;
	            depthC = wv[0].z;
	        }
	        auto incomingDepthAt = [&](GLint gx, GLint gy) {
	            const float px = static_cast<float>(gx) + 0.5f;
	            const float py = static_cast<float>(gy) + 0.5f;
	            const float z = hasDepthPlane
	                ? depthA * px + depthB * py + depthC
	                : depthC;
	            return std::clamp(z, 0.0f, 1.0f);
	        };
	        auto depthPasses = [&](GLfloat incoming, GLfloat current) {
	            if (!depthTestEnabled) {
	                return true;
	            }
	            switch (impl_->state->depthState().func) {
	                case GL_NEVER:    return false;
	                case GL_LESS:     return incoming < current;
	                case GL_LEQUAL:   return incoming <= current;
	                case GL_GREATER:  return incoming > current;
	                case GL_GEQUAL:   return incoming >= current;
	                case GL_EQUAL:    return incoming == current;
	                case GL_NOTEQUAL: return incoming != current;
	                case GL_ALWAYS:
	                default:          return true;
	            }
	        };
	        // A fragment of a back-facing polygon is tested, and its stencil
	        // value updated, with the back set of stencil state; every other
	        // fragment with the front set (GL 4.6 compatibility section
	        // 17.3.3). A polygon is front-facing when the sign of its area in
	        // window coordinates is positive, the sign negated for an
	        // UPPER_LEFT clip control origin and again under FrontFace(CW)
	        // (section 14.6.1, equation 14.8). A strip and a fan take the
	        // facing of their first triangle, vertices 0, 1 and 2; separate
	        // quadrilaterals that of vertices 0 to 3. A polygon of zero area
	        // produces no fragment; this copy keeps the front set for it.
	        const bool mirrorBackFacing = [&]() {
	            const std::size_t corners = mode == GL_QUADS ? 4u : 3u;
	            double twiceArea = 0.0;
	            for (std::size_t i = 0; i < corners; ++i) {
	                const WindowVertex& a = wv[i];
	                const WindowVertex& b = wv[(i + 1) % corners];
	                twiceArea += static_cast<double>(a.x) * static_cast<double>(b.y) -
	                             static_cast<double>(b.x) * static_cast<double>(a.y);
	            }
	            if (impl_->state->clipOrigin() == GL_UPPER_LEFT) {
	                twiceArea = -twiceArea;
	            }
	            if (impl_->state->rasterState().frontFace == GL_CW) {
	                twiceArea = -twiceArea;
	            }
	            return twiceArea < 0.0;
	        }();
	        const GLStencilFaceState& mirrorStencilFace = mirrorBackFacing
	            ? impl_->state->stencilState().back
	            : impl_->state->stencilState().front;
	        auto stencilValuePasses = [&](std::uint8_t current) {
            const auto& face = mirrorStencilFace;
            const GLuint mask = face.valueMask & 0xffu;
            const GLuint ref = static_cast<GLuint>(face.ref) & 0xffu;
            const GLuint value = static_cast<GLuint>(current) & 0xffu;
            const GLuint maskedRef = ref & mask;
            const GLuint maskedValue = value & mask;
            switch (face.func) {
                case GL_NEVER:    return false;
                case GL_LESS:     return maskedRef < maskedValue;
	                case GL_LEQUAL:   return maskedRef <= maskedValue;
	                case GL_GREATER:  return maskedRef > maskedValue;
	                case GL_GEQUAL:   return maskedRef >= maskedValue;
	                case GL_EQUAL:    return maskedRef == maskedValue;
	                case GL_NOTEQUAL: return maskedRef != maskedValue;
                case GL_ALWAYS:
	                default:          return true;
	            }
	        };
	        auto stencilPasses = [&](GLint gx, GLint gy) {
	            if (!stencilTestEnabled) {
	                return true;
	            }
            if (gx < 0 || gy < 0 ||
                gx >= impl_->defaultFramebufferDepthStencilShadowWidth ||
                gy >= impl_->defaultFramebufferDepthStencilShadowHeight) {
                return false;
            }
            const std::size_t stencilOffset =
                static_cast<std::size_t>(gy) *
                static_cast<std::size_t>(impl_->defaultFramebufferDepthStencilShadowWidth) +
                static_cast<std::size_t>(gx);
            return stencilValuePasses(
                impl_->defaultFramebufferStencil8[stencilOffset]);
	        };
		        auto applyStencilOp = [&](std::uint8_t current, GLenum op) {
		            const auto& face = mirrorStencilFace;
		            const std::uint8_t ref =
		                static_cast<std::uint8_t>(face.ref & 0xff);
		            switch (op) {
		                case GL_KEEP:
		                    return current;
		                case GL_ZERO:
		                    return static_cast<std::uint8_t>(0);
		                case GL_REPLACE:
		                    return ref;
		                case GL_INCR:
		                    return current == 0xffu
		                        ? current
		                        : static_cast<std::uint8_t>(current + 1u);
		                case GL_DECR:
		                    return current == 0u
		                        ? current
		                        : static_cast<std::uint8_t>(current - 1u);
		                case GL_INCR_WRAP:
		                    return static_cast<std::uint8_t>(current + 1u);
		                case GL_DECR_WRAP:
		                    return static_cast<std::uint8_t>(current - 1u);
		                case GL_INVERT:
		                    return static_cast<std::uint8_t>(~current);
		                default:
		                    return current;
		            }
	        };

	        if (impl_->state->boundDrawFramebuffer() == 0) {
            if (!impl_->defaultFramebufferShadowValid ||
                impl_->defaultFramebufferRGBA8.empty()) {
                return false;
            }
            impl_->materializeDefaultFbShadowClear();
            const GLint px0 = std::max<GLint>(0, x0);
            const GLint py0 = std::max<GLint>(0, y0);
            const GLint px1 = std::min<GLint>(
                impl_->defaultFramebufferShadowWidth, x1);
            const GLint py1 = std::min<GLint>(
                impl_->defaultFramebufferShadowHeight, y1);
            if (px0 >= px1 || py0 >= py1) {
                return false;
	            }
		            for (GLint gy = py0; gy < py1; ++gy) {
		                for (GLint gx = px0; gx < px1; ++gx) {
		                    const bool needsDepthStencil =
		                        depthTestEnabled || stencilTestEnabled;
		                    if (needsDepthStencil &&
		                        (gx >= impl_->defaultFramebufferDepthStencilShadowWidth ||
		                         gy >= impl_->defaultFramebufferDepthStencilShadowHeight)) {
		                        continue;
		                    }
		                    const std::size_t dsOffset =
		                        needsDepthStencil
		                            ? static_cast<std::size_t>(gy) *
		                                  static_cast<std::size_t>(
		                                      impl_->defaultFramebufferDepthStencilShadowWidth) +
		                                  static_cast<std::size_t>(gx)
		                            : 0u;
		                    bool stencilPassed = true;
		                    if (stencilTestEnabled) {
		                        stencilPassed = stencilPasses(gx, gy);
		                        if (!stencilPassed) {
		                            const auto& face =
		                                mirrorStencilFace;
		                            const std::uint8_t writeMask =
		                                static_cast<std::uint8_t>(
		                                    face.writeMask & 0xffu);
		                            const std::uint8_t updated =
		                                applyStencilOp(
		                                    impl_->defaultFramebufferStencil8[dsOffset],
		                                    face.fail);
		                            impl_->defaultFramebufferStencil8[dsOffset] =
		                                static_cast<std::uint8_t>(
		                                    (impl_->defaultFramebufferStencil8[dsOffset] &
		                                     ~writeMask) |
		                                    (updated & writeMask));
		                            continue;
		                        }
		                    }
		                    bool depthPassed = true;
		                    const GLfloat incomingDepth = incomingDepthAt(gx, gy);
		                    if (depthTestEnabled) {
		                        depthPassed = depthPasses(
		                            incomingDepth,
		                            impl_->defaultFramebufferDepth32[dsOffset]);
		                    }
		                    if (stencilTestEnabled) {
		                        const auto& face =
		                            mirrorStencilFace;
		                        const std::uint8_t writeMask =
		                            static_cast<std::uint8_t>(
		                                face.writeMask & 0xffu);
		                        const std::uint8_t updated =
		                            applyStencilOp(
		                                impl_->defaultFramebufferStencil8[dsOffset],
		                                depthPassed ? face.depthPass
		                                            : face.depthFail);
		                        impl_->defaultFramebufferStencil8[dsOffset] =
		                            static_cast<std::uint8_t>(
		                                (impl_->defaultFramebufferStencil8[dsOffset] &
		                                 ~writeMask) |
		                                (updated & writeMask));
		                    }
		                    if (!depthPassed) {
		                        continue;
		                    }
		                    if (depthTestEnabled &&
		                        impl_->state->depthState().writeMask != GL_FALSE) {
		                        impl_->defaultFramebufferDepth32[dsOffset] =
		                            incomingDepth;
		                    }
		                    const std::size_t offset =
		                        (static_cast<std::size_t>(gy) *
		                         static_cast<std::size_t>(impl_->defaultFramebufferShadowWidth) +
                         static_cast<std::size_t>(gx)) * 4u;
                    for (int c = 0; c < 4; ++c) {
                        if (blend.colorMask[c] != GL_FALSE) {
                            impl_->defaultFramebufferRGBA8[
                                offset + static_cast<std::size_t>(c)] = rgba[c];
                        }
                    }
                }
	            }
	            impl_->defaultFramebufferShadowValid = true;
	            if (depthTestEnabled) {
	                impl_->defaultFramebufferDepthShadowValid = true;
	            }
	            if (stencilTestEnabled) {
	                impl_->defaultFramebufferStencilShadowValid = true;
	            }
	            return true;
	        }

	        GLFramebufferObject* fbo =
	            impl_->objects->framebuffers().get(drawFramebufferName);
	        if (fbo == nullptr) {
	            return false;
	        }
	        if (stencilTestEnabled) {
	            // Metal has already executed this draw, and the attachment
	            // is GPU-authoritative. Reading it back and applying the
	            // stencil operation again would replay INCR/DECR/INVERT.
	            // Keep FBO stencil on the GPU; the default-framebuffer CPU
	            // mirror above still operates on its pre-draw shadow.
	            return false;
	        }
	        // As the GPU draw stores them: a renderbuffer's rows top-first under
	        // both clip origins, a texture image's top-first or in window order
	        // (batchRowsInWindowOrder).
	        const bool lowerLeft = true;
	        const bool textureRowsTopFirst = !batchRowsInWindowOrder;
	        bool painted = false;
        for (GLenum drawBuffer : fbo->drawBuffers) {
            if (drawBuffer == GL_NONE) {
                continue;
            }
            const GLFramebufferAttachment* attachment =
                impl_->framebufferAttachment(*fbo, drawBuffer);
            if (attachment == nullptr) {
                continue;
            }
            if (attachment->kind == GLFramebufferAttachment::Kind::Renderbuffer) {
                GLRenderbufferObject* rb =
                    impl_->objects->renderbuffers().get(attachment->object);
                if (rb == nullptr || !rb->storageDefined ||
                    rb->width <= 0 || rb->height <= 0) {
                    continue;
                }
                const GLint px0 = std::max<GLint>(0, x0);
                const GLint py0 = std::max<GLint>(0, y0);
                const GLint px1 = std::min<GLint>(rb->width, x1);
                const GLint py1 = std::min<GLint>(rb->height, y1);
                if (px0 >= px1 || py0 >= py1) {
                    continue;
                }
                const std::size_t bytes =
                    static_cast<std::size_t>(rb->width) *
                    static_cast<std::size_t>(rb->height) * 4u;
                if (rb->rgba8.size() < bytes) {
                    rb->rgba8.assign(bytes, 0);
                }
	                for (GLint gy = py0; gy < py1; ++gy) {
	                    const GLint sy = lowerLeft ? (rb->height - 1 - gy) : gy;
	                    for (GLint gx = px0; gx < px1; ++gx) {
	                        const std::size_t offset =
	                            (static_cast<std::size_t>(sy) *
	                             static_cast<std::size_t>(rb->width) +
	                             static_cast<std::size_t>(gx)) * 4u;
	                        std::uint8_t storagePixel[4] = {
	                            rgba[0], rgba[1], rgba[2], rgba[3]
	                        };
	                        Impl::canonicalizeFboStorageRGBA8(
	                            rb->internalFormat, storagePixel);
	                        for (int c = 0; c < 4; ++c) {
	                            if (blend.colorMask[c] != GL_FALSE) {
	                                rb->rgba8[offset + static_cast<std::size_t>(c)] =
	                                    storagePixel[c];
	                            }
	                        }
	                        if (rb->nativeBpp > 0) {
	                            const MTLPixelFormat nativeFormat =
	                                metalRenderbufferFormat(rb->internalFormat);
	                            const std::size_t nativeBytes =
	                                static_cast<std::size_t>(rb->width) *
	                                static_cast<std::size_t>(rb->height) *
	                                rb->nativeBpp;
	                            if (rb->nativeData.size() < nativeBytes) {
	                                rb->nativeData.resize(nativeBytes, 0);
	                            }
	                            const std::size_t nativeOffset =
	                                (static_cast<std::size_t>(sy) *
	                                 static_cast<std::size_t>(rb->width) +
	                                 static_cast<std::size_t>(gx)) *
	                                rb->nativeBpp;
	                            if (nativeOffset + rb->nativeBpp <=
	                                rb->nativeData.size()) {
	                                (void)impl_->encodeColorNativePixelFromRGBA8(
	                                    nativeFormat,
	                                    rb->rgba8.data() + offset,
	                                    rb->nativeData.data() + nativeOffset,
	                                    rb->nativeBpp);
	                            }
	                        }
	                    }
	                }
	                rb->rgba8ShadowClearPending = false;
	                rb->colorShadowAuthoritative = true;
                rb->framebufferReadbackYFlip = lowerLeft;
                painted = true;
            } else if (attachment->kind == GLFramebufferAttachment::Kind::Texture) {
                const auto resolved =
                    impl_->resolveTextureAttachmentStorage(*attachment);
                GLTextureObject* texture = resolved.storageTexture;
                if (!resolved.valid || texture == nullptr) {
                    continue;
                }
                auto level = texture->levels.find(resolved.level);
                if (level == texture->levels.end() || !level->second.defined) {
                    continue;
                }
                GLTextureImageLevel& image = level->second;
                GLTextureObject* attachedTexture = resolved.attachedTexture;
                // GL 4.6 core section 9.2.8: an attached layer of a
                // one-dimensional array texture is a one-dimensional image.
                // The array keeps its layer count in `height` and each
                // layer is one row: the layer's image is that row, one
                // texel high.
                const bool layerRows =
                    texture->target == GL_TEXTURE_1D_ARRAY;
                const GLsizei tw = std::max<GLsizei>(image.desc.width, 1);
                const GLsizei th =
                    (texture->target == GL_TEXTURE_1D || layerRows)
                    ? 1
                    : std::max<GLsizei>(image.desc.height, 1);
                const GLint px0 = std::max<GLint>(0, x0);
                const GLint py0 = std::max<GLint>(0, y0);
                const GLint px1 = std::min<GLint>(tw, x1);
                const GLint py1 = std::min<GLint>(th, y1);
                if (px0 >= px1 || py0 >= py1) {
                    continue;
                }
                const GLint layer = std::max<GLint>(resolved.layer, 0);
                const GLsizei depth = layerRows
                    ? std::max<GLsizei>(image.desc.height, 1)
                    : std::max<GLsizei>(image.desc.depth, 1);
                if (layer >= depth) {
                    continue;
                }
                if ((image.mipShadowEvicted ||
                     image.lazyFboCanonicalClearPending) &&
                    !impl_->materializeTextureMipShadowFromMetal(
                        *texture,
                        resolved.level,
                        Impl::TextureMipShadowMaterializeConsumer::UploadRebuild)) {
                    return false;
                }
                const std::size_t layerBytes =
                    static_cast<std::size_t>(tw) *
                    static_cast<std::size_t>(th) * 4u;
                const std::size_t bytes =
                    layerBytes * static_cast<std::size_t>(depth);
                if (image.rgba8.size() < bytes) {
                    image.rgba8.assign(bytes, 0);
                }
                const bool throughTextureView =
                    resolved.throughView &&
                    attachedTexture != nullptr &&
                    attachedTexture != texture;
                bool viewClassRawWrite = false;
                std::size_t viewClassBytes = 0;
                GLenum fboInternalFormat = image.desc.internalFormat;
                if (throughTextureView) {
                    const GLenum viewInternalFormat =
                        attachedTexture->desc.internalFormat != 0
                            ? attachedTexture->desc.internalFormat
                            : image.desc.internalFormat;
                    fboInternalFormat = viewInternalFormat;
                    const TextureViewClass storageClass =
                        textureViewClassForInternalFormat(
                            image.desc.internalFormat);
                    const TextureViewClass viewClass =
                        textureViewClassForInternalFormat(
                            viewInternalFormat);
                    viewClassBytes = static_cast<std::size_t>(
                        Impl::textureViewClassByteWidth(viewClass));
                    viewClassRawWrite =
                        storageClass != TextureViewClass::Undefined &&
                        storageClass == viewClass &&
                        viewClassBytes > 0u &&
                        viewClassBytes <= 4u &&
                        image.desc.internalFormat != viewInternalFormat;
                    if (viewClassRawWrite) {
                        const std::size_t rawBytes =
                            static_cast<std::size_t>(tw) *
                            static_cast<std::size_t>(th) *
                            static_cast<std::size_t>(depth) *
                            viewClassBytes;
                        if (image.nativeBpp != viewClassBytes) {
                            image.nativeBpp = viewClassBytes;
                            image.nativeData.assign(rawBytes, 0);
                        } else if (image.nativeData.size() < rawBytes) {
                            image.nativeData.resize(rawBytes, 0);
                        }
                        if (image.rawUploadBpp != viewClassBytes) {
                            image.rawUploadBpp = viewClassBytes;
                            image.rawUploadData.assign(rawBytes, 0);
                        } else if (image.rawUploadData.size() < rawBytes) {
                            image.rawUploadData.resize(rawBytes, 0);
                        }
                    }
                }
                for (GLint gy = py0; gy < py1; ++gy) {
                    const GLint sy = textureRowsTopFirst ? (th - 1 - gy) : gy;
                    for (GLint gx = px0; gx < px1; ++gx) {
                        const std::size_t offset =
                            static_cast<std::size_t>(layer) * layerBytes +
                            (static_cast<std::size_t>(sy) *
                             static_cast<std::size_t>(tw) +
                             static_cast<std::size_t>(gx)) * 4u;
                        std::uint8_t storagePixel[4] = {
                            rgba[0], rgba[1], rgba[2], rgba[3]
                        };
                        Impl::canonicalizeFboStorageRGBA8(
                            fboInternalFormat, storagePixel);
                        for (int c = 0; c < 4; ++c) {
                            if (blend.colorMask[c] != GL_FALSE) {
                                image.rgba8[offset + static_cast<std::size_t>(c)] =
                                    storagePixel[c];
                            }
                        }
                        if (viewClassRawWrite) {
                            const std::size_t rawOffset =
                                (static_cast<std::size_t>(layer) *
                                 static_cast<std::size_t>(tw) *
                                 static_cast<std::size_t>(th) +
                                 static_cast<std::size_t>(sy) *
                                 static_cast<std::size_t>(tw) +
                                 static_cast<std::size_t>(gx)) *
                                viewClassBytes;
                            if (rawOffset + viewClassBytes <=
                                image.nativeData.size()) {
                                std::memcpy(
                                    image.nativeData.data() + rawOffset,
                                    storagePixel,
                                    viewClassBytes);
                            }
                            if (rawOffset + viewClassBytes <=
                                image.rawUploadData.size()) {
                                std::memcpy(
                                    image.rawUploadData.data() + rawOffset,
                                    storagePixel,
                                    viewClassBytes);
                            }
                        } else if (image.nativeBpp > 0) {
                            (void)impl_->storeColorNativePixelFromRGBA8(
                                image,
                                tw,
                                th,
                                layer,
                                gx,
                                sy,
                                image.rgba8.data() + offset);
                        }
                    }
                }
                impl_->clearTextureLazyFboCanonicalClear(image);
                texture->colorShadowAuthoritative = true;
                setTextureLevelFramebufferYFlipped(
                    *texture, resolved.level, textureRowsTopFirst,
                    framebufferWriteCubeFace(*texture, *attachment,
                                             resolved.layer));
                if (textureRowsTopFirst) {
                    texture->wasFramebufferRenderedTo = true;
                }
                if (viewClassRawWrite) {
                    if (!impl_->replaceMetalTexture(
                            *texture, resolved.storageName)) {
                        return false;
                    }
                    if (attachedTexture != nullptr) {
                        attachedTexture->colorShadowAuthoritative =
                            texture->colorShadowAuthoritative;
                        setTextureLevelFramebufferYFlipped(
                            *attachedTexture, attachment->level, textureRowsTopFirst);
                        if (textureRowsTopFirst) {
                            attachedTexture->wasFramebufferRenderedTo = true;
                        }
                        if (!impl_->materializeTextureView(
                                *attachedTexture)) {
                            return false;
                        }
                    }
                }
                impl_->finishLazyFboCanonicalClearTextureCpuShadowWrite(
                    attachment->object,
                    "immediate-client-array-shadow-mirror");
                painted = true;
            }
        }
        return painted;
    };

    const bool ok = encodeBatch(GL_TRIANGLES, fillVertices) &&
                    encodeBatch(GL_LINES, lineVertices) &&
                    encodeBatch(GL_POINTS, pointVertices);
    const bool drawEncoded = ok && !batchEncodedNothing;
    bool shadowPainted = false;
    if (drawEncoded) {
        impl_->markBoundDrawFramebufferWrites(
            0,
            impl_->state->isEnabled(GL_DEPTH_TEST) &&
                impl_->state->depthState().writeMask != GL_FALSE,
            impl_->state->isEnabled(GL_STENCIL_TEST),
            true);
        // The encoder wrote draw buffer 0's target, draw buffer 1's when it
        // is set, and every other draw buffer's unless the colour logical
        // operation is enabled, if any batch held a vertex: their rows run
        // in the order the batches stored.
        if (!fillVertices.empty() || !lineVertices.empty() ||
            !pointVertices.empty()) {
            impl_->markImmediateDrawColorRows(
                impl_->state->isEnabled(GL_COLOR_LOGIC_OP) ? 2 : 8,
                !batchRowsInWindowOrder);
        }
        // The CPU copy paints the rectangle the four source vertices span;
        // with a client-defined clip plane enabled only the clipped part is
        // drawn, which the GPU draw holds alone.
        shadowPainted = userClipPlaneCount == 0 && paintSimpleRectToShadow();
    }
    if (drawEncoded && impl_->state->boundDrawFramebuffer() == 0 && !shadowPainted) {
        impl_->invalidateDefaultFramebufferShadow();
    }
    if (!ok) {
        emitDebugMessage(
            GL_DEBUG_SOURCE_API,
            GL_DEBUG_TYPE_ERROR,
            0,
            GL_DEBUG_SEVERITY_HIGH,
            "legacy client-array fixed-function draw failed to encode"
        );
    }
    return ok;
}

#else
#error "GLContextImmediate.inc.mm included without an immediate-mode section selector"
#endif
