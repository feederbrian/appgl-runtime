// GLContextInternalFormatQuery.inc.mm — glGetInternalformativ / glGetInternalformati64v
// (GL 4.6 §22.3, ARB_internalformat_query2). Textually included by GLContext.mm.
//
// A resource is a (target, internalformat) pair. It is supported when the
// capabilities table carries the format and the target admits it the way the
// creation entry points do (buffer textures take the sized buffer formats,
// TEXTURE_3D refuses depth/stencil/RGTC, the 1D, rectangle and multisample
// targets refuse compressed formats, renderbuffers take the renderbuffer
// formats). An unsupported resource answers the Table 22.5 "unsupported" value
// of every pname (0 — GL_NONE and GL_FALSE are 0; SAMPLES writes nothing).
// Channel sizes and types mirror what GetTexLevelParameter reports for a
// texture of the format, so the two query paths agree.

#include <climits>
#include <cstdint>
#include <vector>

#ifndef GL_SRGB_DECODE_ARB
#define GL_SRGB_DECODE_ARB 0x8299
#endif
#ifndef GL_VIEW_CLASS_EAC_R11
#define GL_VIEW_CLASS_EAC_R11 0x9383
#define GL_VIEW_CLASS_EAC_RG11 0x9384
#define GL_VIEW_CLASS_ETC2_RGB 0x9385
#define GL_VIEW_CLASS_ETC2_RGBA 0x9386
#define GL_VIEW_CLASS_ETC2_EAC_RGBA 0x9387
#endif
#ifndef GL_COMPRESSED_SRGB_S3TC_DXT1_EXT
#define GL_COMPRESSED_SRGB_S3TC_DXT1_EXT 0x8C4C
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT 0x8C4D
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT 0x8C4E
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT 0x8C4F
#endif

namespace {

struct IfqDescriptor {
    GLenum format;
    GLint r, g, b, a, d, s, shared;   // bits; the colour bits mirror GetTexLevelParameter
    GLenum colorType;                 // component class of the colour channels
    GLenum depthType;                 // GL_NONE without a depth component
    bool compressed;
    bool srgb;
};

constexpr GLenum kUN = GL_UNSIGNED_NORMALIZED, kSN = GL_SIGNED_NORMALIZED, kF = GL_FLOAT, kI = GL_INT, kUI = GL_UNSIGNED_INT;

const IfqDescriptor kIfqDescriptors[] = {
    // unsized base formats (resolved to 8-bit / 24-bit backings)
    {GL_RED,               8, 0, 0, 0, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RG,                8, 8, 0, 0, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RGB,               8, 8, 8, 0, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RGBA,              8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_SRGB,              8, 8, 8, 0, 0, 0, 0, kUN, GL_NONE, false, true},
    {GL_SRGB_ALPHA,        8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, false, true},
    {GL_DEPTH_COMPONENT,   0, 0, 0, 0, 32, 0, 0, kUN, kUN, false, false},
    {GL_DEPTH_STENCIL,     0, 0, 0, 0, 24, 8, 0, kUN, kUN, false, false},
    {GL_STENCIL_INDEX,     0, 0, 0, 0, 0, 8, 0, kUN, GL_NONE, false, false},
    // Legacy, still a valid renderbuffer format here and walked by the minmax test.
    {GL_ALPHA8,            0, 0, 0, 8, 0, 0, 0, kUN, GL_NONE, false, false},
    // Table 8.12 — sized colour formats
    {GL_R8,                8, 0, 0, 0, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_R8_SNORM,          8, 0, 0, 0, 0, 0, 0, kSN, GL_NONE, false, false},
    {GL_R16,              16, 0, 0, 0, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_R16_SNORM,        16, 0, 0, 0, 0, 0, 0, kSN, GL_NONE, false, false},
    {GL_RG8,               8, 8, 0, 0, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RG8_SNORM,         8, 8, 0, 0, 0, 0, 0, kSN, GL_NONE, false, false},
    {GL_RG16,             16,16, 0, 0, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RG16_SNORM,       16,16, 0, 0, 0, 0, 0, kSN, GL_NONE, false, false},
    {GL_R3_G3_B2,          3, 3, 2, 0, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RGB4,              4, 4, 4, 0, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RGB5,              5, 5, 5, 0, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RGB565,            5, 6, 5, 0, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RGB8,              8, 8, 8, 0, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RGB8_SNORM,        8, 8, 8, 0, 0, 0, 0, kSN, GL_NONE, false, false},
    {GL_RGB10,            10,10,10, 0, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RGB12,            12,12,12, 0, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RGB16,            16,16,16, 0, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RGB16_SNORM,      16,16,16, 0, 0, 0, 0, kSN, GL_NONE, false, false},
    {GL_RGBA2,             2, 2, 2, 2, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RGBA4,             4, 4, 4, 4, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RGB5_A1,           5, 5, 5, 1, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RGBA8,             8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RGBA8_SNORM,       8, 8, 8, 8, 0, 0, 0, kSN, GL_NONE, false, false},
    {GL_RGB10_A2,         10,10,10, 2, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RGB10_A2UI,       10,10,10, 2, 0, 0, 0, kUI, GL_NONE, false, false},
    {GL_RGBA12,           12,12,12,12, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RGBA16,           16,16,16,16, 0, 0, 0, kUN, GL_NONE, false, false},
    {GL_RGBA16_SNORM,     16,16,16,16, 0, 0, 0, kSN, GL_NONE, false, false},
    {GL_SRGB8,             8, 8, 8, 0, 0, 0, 0, kUN, GL_NONE, false, true},
    {GL_SRGB8_ALPHA8,      8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, false, true},
    {GL_SR8_EXT,           8, 0, 0, 0, 0, 0, 0, kUN, GL_NONE, false, true},
    {GL_SRG8_EXT,          8, 8, 0, 0, 0, 0, 0, kUN, GL_NONE, false, true},
    {GL_R16F,             16, 0, 0, 0, 0, 0, 0, kF,  GL_NONE, false, false},
    {GL_RG16F,            16,16, 0, 0, 0, 0, 0, kF,  GL_NONE, false, false},
    {GL_RGB16F,           16,16,16, 0, 0, 0, 0, kF,  GL_NONE, false, false},
    {GL_RGBA16F,          16,16,16,16, 0, 0, 0, kF,  GL_NONE, false, false},
    {GL_R32F,             32, 0, 0, 0, 0, 0, 0, kF,  GL_NONE, false, false},
    {GL_RG32F,            32,32, 0, 0, 0, 0, 0, kF,  GL_NONE, false, false},
    {GL_RGB32F,           32,32,32, 0, 0, 0, 0, kF,  GL_NONE, false, false},
    {GL_RGBA32F,          32,32,32,32, 0, 0, 0, kF,  GL_NONE, false, false},
    {GL_R11F_G11F_B10F,   11,11,10, 0, 0, 0, 0, kF,  GL_NONE, false, false},
    {GL_RGB9_E5,           9, 9, 9, 0, 0, 0, 5, kF,  GL_NONE, false, false},
    {GL_R8I,               8, 0, 0, 0, 0, 0, 0, kI,  GL_NONE, false, false},
    {GL_R8UI,              8, 0, 0, 0, 0, 0, 0, kUI, GL_NONE, false, false},
    {GL_R16I,             16, 0, 0, 0, 0, 0, 0, kI,  GL_NONE, false, false},
    {GL_R16UI,            16, 0, 0, 0, 0, 0, 0, kUI, GL_NONE, false, false},
    {GL_R32I,             32, 0, 0, 0, 0, 0, 0, kI,  GL_NONE, false, false},
    {GL_R32UI,            32, 0, 0, 0, 0, 0, 0, kUI, GL_NONE, false, false},
    {GL_RG8I,              8, 8, 0, 0, 0, 0, 0, kI,  GL_NONE, false, false},
    {GL_RG8UI,             8, 8, 0, 0, 0, 0, 0, kUI, GL_NONE, false, false},
    {GL_RG16I,            16,16, 0, 0, 0, 0, 0, kI,  GL_NONE, false, false},
    {GL_RG16UI,           16,16, 0, 0, 0, 0, 0, kUI, GL_NONE, false, false},
    {GL_RG32I,            32,32, 0, 0, 0, 0, 0, kI,  GL_NONE, false, false},
    {GL_RG32UI,           32,32, 0, 0, 0, 0, 0, kUI, GL_NONE, false, false},
    {GL_RGB8I,             8, 8, 8, 0, 0, 0, 0, kI,  GL_NONE, false, false},
    {GL_RGB8UI,            8, 8, 8, 0, 0, 0, 0, kUI, GL_NONE, false, false},
    {GL_RGB16I,           16,16,16, 0, 0, 0, 0, kI,  GL_NONE, false, false},
    {GL_RGB16UI,          16,16,16, 0, 0, 0, 0, kUI, GL_NONE, false, false},
    {GL_RGB32I,           32,32,32, 0, 0, 0, 0, kI,  GL_NONE, false, false},
    {GL_RGB32UI,          32,32,32, 0, 0, 0, 0, kUI, GL_NONE, false, false},
    {GL_RGBA8I,            8, 8, 8, 8, 0, 0, 0, kI,  GL_NONE, false, false},
    {GL_RGBA8UI,           8, 8, 8, 8, 0, 0, 0, kUI, GL_NONE, false, false},
    {GL_RGBA16I,          16,16,16,16, 0, 0, 0, kI,  GL_NONE, false, false},
    {GL_RGBA16UI,         16,16,16,16, 0, 0, 0, kUI, GL_NONE, false, false},
    {GL_RGBA32I,          32,32,32,32, 0, 0, 0, kI,  GL_NONE, false, false},
    {GL_RGBA32UI,         32,32,32,32, 0, 0, 0, kUI, GL_NONE, false, false},
    // Table 8.13 — depth / stencil
    {GL_DEPTH_COMPONENT16, 0, 0, 0, 0, 16, 0, 0, kUN, kUN, false, false},
    {GL_DEPTH_COMPONENT24, 0, 0, 0, 0, 24, 0, 0, kUN, kUN, false, false},
    {GL_DEPTH_COMPONENT32, 0, 0, 0, 0, 32, 0, 0, kUN, kUN, false, false},
    {GL_DEPTH_COMPONENT32F,0, 0, 0, 0, 32, 0, 0, kUN, kF,  false, false},
    {GL_DEPTH24_STENCIL8,  0, 0, 0, 0, 24, 8, 0, kUN, kUN, false, false},
    {GL_DEPTH32F_STENCIL8, 0, 0, 0, 0, 32, 8, 0, kUN, kF,  false, false},
    {GL_STENCIL_INDEX8,    0, 0, 0, 0, 0, 8, 0, kUN, GL_NONE, false, false},
    // Table 8.14 — compressed (the colour bits are what GetTexLevelParameter reports for these)
    {GL_COMPRESSED_RED,                       8, 0, 0, 0, 0, 0, 0, kUN, GL_NONE, true, false},
    {GL_COMPRESSED_RG,                        8, 8, 0, 0, 0, 0, 0, kUN, GL_NONE, true, false},
    {GL_COMPRESSED_RGB,                       8, 8, 8, 0, 0, 0, 0, kUN, GL_NONE, true, false},
    {GL_COMPRESSED_RGBA,                      8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, false},
    {GL_COMPRESSED_SRGB,                      8, 8, 8, 0, 0, 0, 0, kUN, GL_NONE, true, true},
    {GL_COMPRESSED_SRGB_ALPHA,                8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, true},
    {GL_COMPRESSED_RED_RGTC1,                 8, 0, 0, 0, 0, 0, 0, kUN, GL_NONE, true, false},
    {GL_COMPRESSED_SIGNED_RED_RGTC1,          8, 0, 0, 0, 0, 0, 0, kSN, GL_NONE, true, false},
    {GL_COMPRESSED_RG_RGTC2,                  8, 8, 0, 0, 0, 0, 0, kUN, GL_NONE, true, false},
    {GL_COMPRESSED_SIGNED_RG_RGTC2,           8, 8, 0, 0, 0, 0, 0, kSN, GL_NONE, true, false},
    {GL_COMPRESSED_RGBA_BPTC_UNORM,           8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, false},
    {GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM,     8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, true},
    {GL_COMPRESSED_RGB_BPTC_SIGNED_FLOAT,     8, 8, 8, 0, 0, 0, 0, kF,  GL_NONE, true, false},
    {GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT,   8, 8, 8, 0, 0, 0, 0, kF,  GL_NONE, true, false},
    {GL_COMPRESSED_RGB8_ETC2,                 8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, false},
    {GL_COMPRESSED_SRGB8_ETC2,                8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, true},
    {GL_COMPRESSED_RGB8_PUNCHTHROUGH_ALPHA1_ETC2,  8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, false},
    {GL_COMPRESSED_SRGB8_PUNCHTHROUGH_ALPHA1_ETC2, 8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, true},
    {GL_COMPRESSED_RGBA8_ETC2_EAC,            8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, false},
    {GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC,     8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, true},
    {GL_COMPRESSED_R11_EAC,                   8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, false},
    {GL_COMPRESSED_SIGNED_R11_EAC,            8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, false},
    {GL_COMPRESSED_RG11_EAC,                  8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, false},
    {GL_COMPRESSED_SIGNED_RG11_EAC,           8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, false},
    {GL_COMPRESSED_RGB_S3TC_DXT1_EXT,         8, 8, 8, 0, 0, 0, 0, kUN, GL_NONE, true, false},
    {GL_COMPRESSED_RGBA_S3TC_DXT1_EXT,        8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, false},
    {GL_COMPRESSED_RGBA_S3TC_DXT3_EXT,        8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, false},
    {GL_COMPRESSED_RGBA_S3TC_DXT5_EXT,        8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, false},
    {GL_COMPRESSED_SRGB_S3TC_DXT1_EXT,        8, 8, 8, 0, 0, 0, 0, kUN, GL_NONE, true, true},
    {GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT,  8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, true},
    {GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT,  8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, true},
    {GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT,  8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, true},
    // 3DFX_texture_compression_FXT1 (supported only while offered).
    {GL_COMPRESSED_RGB_FXT1_3DFX,             8, 8, 8, 0, 0, 0, 0, kUN, GL_NONE, true, false},
    {GL_COMPRESSED_RGBA_FXT1_3DFX,            8, 8, 8, 8, 0, 0, 0, kUN, GL_NONE, true, false},
};

// Table 8.26 — the image (load/store) formats: texel size, pixel format/type, class.
struct IfqImageFormat { GLenum format; GLint texelBits; GLenum pixelFormat; GLenum pixelType; GLenum imageClass; };
const IfqImageFormat kIfqImageFormats[] = {
    {GL_RGBA32F, 128, GL_RGBA, GL_FLOAT, GL_IMAGE_CLASS_4_X_32},
    {GL_RGBA16F, 64, GL_RGBA, GL_HALF_FLOAT, GL_IMAGE_CLASS_4_X_16},
    {GL_RG32F, 64, GL_RG, GL_FLOAT, GL_IMAGE_CLASS_2_X_32},
    {GL_RG16F, 32, GL_RG, GL_HALF_FLOAT, GL_IMAGE_CLASS_2_X_16},
    {GL_R11F_G11F_B10F, 32, GL_RGB, GL_UNSIGNED_INT_10F_11F_11F_REV, GL_IMAGE_CLASS_11_11_10},
    {GL_R32F, 32, GL_RED, GL_FLOAT, GL_IMAGE_CLASS_1_X_32},
    {GL_R16F, 16, GL_RED, GL_HALF_FLOAT, GL_IMAGE_CLASS_1_X_16},
    {GL_RGBA32UI, 128, GL_RGBA_INTEGER, GL_UNSIGNED_INT, GL_IMAGE_CLASS_4_X_32},
    {GL_RGBA16UI, 64, GL_RGBA_INTEGER, GL_UNSIGNED_SHORT, GL_IMAGE_CLASS_4_X_16},
    {GL_RGB10_A2UI, 32, GL_RGBA_INTEGER, GL_UNSIGNED_INT_2_10_10_10_REV, GL_IMAGE_CLASS_10_10_10_2},
    {GL_RGBA8UI, 32, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, GL_IMAGE_CLASS_4_X_8},
    {GL_RG32UI, 64, GL_RG_INTEGER, GL_UNSIGNED_INT, GL_IMAGE_CLASS_2_X_32},
    {GL_RG16UI, 32, GL_RG_INTEGER, GL_UNSIGNED_SHORT, GL_IMAGE_CLASS_2_X_16},
    {GL_RG8UI, 16, GL_RG_INTEGER, GL_UNSIGNED_BYTE, GL_IMAGE_CLASS_2_X_8},
    {GL_R32UI, 32, GL_RED_INTEGER, GL_UNSIGNED_INT, GL_IMAGE_CLASS_1_X_32},
    {GL_R16UI, 16, GL_RED_INTEGER, GL_UNSIGNED_SHORT, GL_IMAGE_CLASS_1_X_16},
    {GL_R8UI, 8, GL_RED_INTEGER, GL_UNSIGNED_BYTE, GL_IMAGE_CLASS_1_X_8},
    {GL_RGBA32I, 128, GL_RGBA_INTEGER, GL_INT, GL_IMAGE_CLASS_4_X_32},
    {GL_RGBA16I, 64, GL_RGBA_INTEGER, GL_SHORT, GL_IMAGE_CLASS_4_X_16},
    {GL_RGBA8I, 32, GL_RGBA_INTEGER, GL_BYTE, GL_IMAGE_CLASS_4_X_8},
    {GL_RG32I, 64, GL_RG_INTEGER, GL_INT, GL_IMAGE_CLASS_2_X_32},
    {GL_RG16I, 32, GL_RG_INTEGER, GL_SHORT, GL_IMAGE_CLASS_2_X_16},
    {GL_RG8I, 16, GL_RG_INTEGER, GL_BYTE, GL_IMAGE_CLASS_2_X_8},
    {GL_R32I, 32, GL_RED_INTEGER, GL_INT, GL_IMAGE_CLASS_1_X_32},
    {GL_R16I, 16, GL_RED_INTEGER, GL_SHORT, GL_IMAGE_CLASS_1_X_16},
    {GL_R8I, 8, GL_RED_INTEGER, GL_BYTE, GL_IMAGE_CLASS_1_X_8},
    {GL_RGBA16, 64, GL_RGBA, GL_UNSIGNED_SHORT, GL_IMAGE_CLASS_4_X_16},
    {GL_RGB10_A2, 32, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV, GL_IMAGE_CLASS_10_10_10_2},
    {GL_RGBA8, 32, GL_RGBA, GL_UNSIGNED_BYTE, GL_IMAGE_CLASS_4_X_8},
    {GL_RG16, 32, GL_RG, GL_UNSIGNED_SHORT, GL_IMAGE_CLASS_2_X_16},
    {GL_RG8, 16, GL_RG, GL_UNSIGNED_BYTE, GL_IMAGE_CLASS_2_X_8},
    {GL_R16, 16, GL_RED, GL_UNSIGNED_SHORT, GL_IMAGE_CLASS_1_X_16},
    {GL_R8, 8, GL_RED, GL_UNSIGNED_BYTE, GL_IMAGE_CLASS_1_X_8},
    {GL_RGBA16_SNORM, 64, GL_RGBA, GL_SHORT, GL_IMAGE_CLASS_4_X_16},
    {GL_RGBA8_SNORM, 32, GL_RGBA, GL_BYTE, GL_IMAGE_CLASS_4_X_8},
    {GL_RG16_SNORM, 32, GL_RG, GL_SHORT, GL_IMAGE_CLASS_2_X_16},
    {GL_RG8_SNORM, 16, GL_RG, GL_BYTE, GL_IMAGE_CLASS_2_X_8},
    {GL_R16_SNORM, 16, GL_RED, GL_SHORT, GL_IMAGE_CLASS_1_X_16},
    {GL_R8_SNORM, 8, GL_RED, GL_BYTE, GL_IMAGE_CLASS_1_X_8},
};

const IfqDescriptor* ifqDescriptor(GLenum format) {
    for (const auto& d : kIfqDescriptors) if (d.format == format) return &d;
    return nullptr;
}
const IfqImageFormat* ifqImageFormat(GLenum format) {
    for (const auto& f : kIfqImageFormats) if (f.format == format) return &f;
    return nullptr;
}

bool ifqValidTarget(GLenum target) {
    switch (target) {
        case GL_TEXTURE_1D: case GL_TEXTURE_1D_ARRAY: case GL_TEXTURE_2D: case GL_TEXTURE_2D_ARRAY: case GL_TEXTURE_3D:
        case GL_TEXTURE_CUBE_MAP: case GL_TEXTURE_CUBE_MAP_ARRAY: case GL_TEXTURE_RECTANGLE: case GL_TEXTURE_BUFFER:
        case GL_RENDERBUFFER: case GL_TEXTURE_2D_MULTISAMPLE: case GL_TEXTURE_2D_MULTISAMPLE_ARRAY:
            return true;
        default:
            return false;
    }
}

bool ifqValidPname(GLenum pname) {
    switch (pname) {
        case GL_SAMPLES: case GL_NUM_SAMPLE_COUNTS: case GL_INTERNALFORMAT_SUPPORTED: case GL_INTERNALFORMAT_PREFERRED:
        case GL_INTERNALFORMAT_RED_SIZE: case GL_INTERNALFORMAT_GREEN_SIZE: case GL_INTERNALFORMAT_BLUE_SIZE:
        case GL_INTERNALFORMAT_ALPHA_SIZE: case GL_INTERNALFORMAT_DEPTH_SIZE: case GL_INTERNALFORMAT_STENCIL_SIZE:
        case GL_INTERNALFORMAT_SHARED_SIZE: case GL_INTERNALFORMAT_RED_TYPE: case GL_INTERNALFORMAT_GREEN_TYPE:
        case GL_INTERNALFORMAT_BLUE_TYPE: case GL_INTERNALFORMAT_ALPHA_TYPE: case GL_INTERNALFORMAT_DEPTH_TYPE:
        case GL_INTERNALFORMAT_STENCIL_TYPE: case GL_MAX_WIDTH: case GL_MAX_HEIGHT: case GL_MAX_DEPTH: case GL_MAX_LAYERS:
        case GL_MAX_COMBINED_DIMENSIONS: case GL_COLOR_COMPONENTS: case GL_DEPTH_COMPONENTS: case GL_STENCIL_COMPONENTS:
        case GL_COLOR_RENDERABLE: case GL_DEPTH_RENDERABLE: case GL_STENCIL_RENDERABLE: case GL_FRAMEBUFFER_RENDERABLE:
        case GL_FRAMEBUFFER_RENDERABLE_LAYERED: case GL_FRAMEBUFFER_BLEND: case GL_READ_PIXELS: case GL_READ_PIXELS_FORMAT:
        case GL_READ_PIXELS_TYPE: case GL_TEXTURE_IMAGE_FORMAT: case GL_TEXTURE_IMAGE_TYPE: case GL_GET_TEXTURE_IMAGE_FORMAT:
        case GL_GET_TEXTURE_IMAGE_TYPE: case GL_MIPMAP: case GL_MANUAL_GENERATE_MIPMAP: case GL_AUTO_GENERATE_MIPMAP:
        case GL_COLOR_ENCODING: case GL_SRGB_READ: case GL_SRGB_WRITE: case GL_SRGB_DECODE_ARB: case GL_FILTER:
        case GL_VERTEX_TEXTURE: case GL_TESS_CONTROL_TEXTURE: case GL_TESS_EVALUATION_TEXTURE: case GL_GEOMETRY_TEXTURE:
        case GL_FRAGMENT_TEXTURE: case GL_COMPUTE_TEXTURE: case GL_TEXTURE_SHADOW: case GL_TEXTURE_GATHER:
        case GL_TEXTURE_GATHER_SHADOW: case GL_SHADER_IMAGE_LOAD: case GL_SHADER_IMAGE_STORE: case GL_SHADER_IMAGE_ATOMIC:
        case GL_IMAGE_TEXEL_SIZE: case GL_IMAGE_COMPATIBILITY_CLASS: case GL_IMAGE_PIXEL_FORMAT: case GL_IMAGE_PIXEL_TYPE:
        case GL_IMAGE_FORMAT_COMPATIBILITY_TYPE: case GL_SIMULTANEOUS_TEXTURE_AND_DEPTH_TEST:
        case GL_SIMULTANEOUS_TEXTURE_AND_STENCIL_TEST: case GL_SIMULTANEOUS_TEXTURE_AND_DEPTH_WRITE:
        case GL_SIMULTANEOUS_TEXTURE_AND_STENCIL_WRITE: case GL_TEXTURE_COMPRESSED: case GL_TEXTURE_COMPRESSED_BLOCK_WIDTH:
        case GL_TEXTURE_COMPRESSED_BLOCK_HEIGHT: case GL_TEXTURE_COMPRESSED_BLOCK_SIZE: case GL_CLEAR_BUFFER: case GL_TEXTURE_VIEW:
        case GL_VIEW_COMPATIBILITY_CLASS:
        case GL_CLEAR_TEXTURE:
        // ARB_sparse_texture / ARB_texture_filter_minmax additions
        case GL_NUM_VIRTUAL_PAGE_SIZES_ARB: case GL_VIRTUAL_PAGE_SIZE_X_ARB: case GL_VIRTUAL_PAGE_SIZE_Y_ARB:
        case GL_VIRTUAL_PAGE_SIZE_Z_ARB: case GL_TEXTURE_REDUCTION_MODE_ARB:
            return true;
        default:
            return false;
    }
}

bool ifqIsMultisampleTarget(GLenum t) { return t == GL_TEXTURE_2D_MULTISAMPLE || t == GL_TEXTURE_2D_MULTISAMPLE_ARRAY; }
// GL 4.6 Table 8.11 — the unsized base internal formats. Multisample allocation refuses them.
bool ifqIsUnsizedBaseFormat(GLenum f) {
    switch (f) {
        case GL_RED: case GL_RG: case GL_RGB: case GL_RGBA: case GL_SRGB: case GL_SRGB_ALPHA:
        case GL_DEPTH_COMPONENT: case GL_DEPTH_STENCIL: case GL_STENCIL_INDEX:
            return true;
        default:
            return false;
    }
}
bool ifqIsLayeredTarget(GLenum t) {
    return t == GL_TEXTURE_1D_ARRAY || t == GL_TEXTURE_2D_ARRAY || t == GL_TEXTURE_2D_MULTISAMPLE_ARRAY ||
           t == GL_TEXTURE_CUBE_MAP_ARRAY || t == GL_TEXTURE_3D || t == GL_TEXTURE_CUBE_MAP;
}
bool ifqIsArrayTarget(GLenum t) {
    return t == GL_TEXTURE_1D_ARRAY || t == GL_TEXTURE_2D_ARRAY || t == GL_TEXTURE_2D_MULTISAMPLE_ARRAY || t == GL_TEXTURE_CUBE_MAP_ARRAY;
}
bool ifqIsMipmapTarget(GLenum t) {
    return t != GL_TEXTURE_RECTANGLE && t != GL_TEXTURE_BUFFER && t != GL_RENDERBUFFER && !ifqIsMultisampleTarget(t);
}
bool ifqIsGatherTarget(GLenum t) {
    return t == GL_TEXTURE_2D || t == GL_TEXTURE_2D_ARRAY || t == GL_TEXTURE_CUBE_MAP || t == GL_TEXTURE_CUBE_MAP_ARRAY || t == GL_TEXTURE_RECTANGLE;
}

// The target admits the format the way the creation entry points do.
bool ifqSupported(const GLCapabilities* caps, GLenum target, GLenum format, const IfqDescriptor* d) {
    // Support is decided by the capability table and the target's admission rules;
    // the descriptor only supplies channel sizes and types, so its absence is not
    // "unsupported" (the legacy ALPHA / INTENSITY / LUMINANCE families and their
    // float variants are registered capabilities without a descriptor).
    if (caps == nullptr) return false;
    const bool compressed = (d != nullptr && d->compressed) || isCompressedInternalFormat(format);
    // A renderbuffer never takes a compressed format; glRenderbufferStorage refuses one, and the
    // conformance tests read that refusal as "resource unsupported" and expect zeroed answers.
    if (target == GL_RENDERBUFFER) return isSupportedRenderbufferFormat(format) && !compressed;
    if (!isSupportedInternalTextureFormat(*caps, format)) return false;
    // 3DFX_texture_compression_FXT1: two-dimensional images only, the targets
    // the texture commands take the formats for (GLContextTextureFxt1.inc.mm).
    if (isFXT1InternalFormat(format)) {
        return target == GL_TEXTURE_2D || target == GL_TEXTURE_CUBE_MAP ||
               target == GL_TEXTURE_2D_ARRAY || target == GL_TEXTURE_CUBE_MAP_ARRAY;
    }
    switch (target) {
        case GL_TEXTURE_BUFFER: return isBufferTextureInternalFormat(format);
        case GL_TEXTURE_3D: return !(isDepthFormat(format) || isStencilFormat(format) || isTexture3DRGTCFormat(format));
        case GL_TEXTURE_1D: case GL_TEXTURE_RECTANGLE:
            return !compressed;
        case GL_TEXTURE_2D_MULTISAMPLE: case GL_TEXTURE_2D_MULTISAMPLE_ARRAY:
            // The sRGB red and red-green formats are not color-renderable:
            // they hold no multisample image.
            return !compressed && !ifqIsUnsizedBaseFormat(format) &&
                   format != GL_SR8_EXT && format != GL_SRG8_EXT;
        default: return true;
    }
}

// Sized alias the capability flags are read from when the format is unsized.
GLenum ifqCapabilityAlias(GLenum format) {
    switch (format) {
        case GL_RED: return GL_R8; case GL_RG: return GL_RG8; case GL_RGB: return GL_RGB8; case GL_RGBA: return GL_RGBA8;
        case GL_SRGB: return GL_SRGB8; case GL_SRGB_ALPHA: return GL_SRGB8_ALPHA8;
        case GL_DEPTH_COMPONENT: return GL_DEPTH_COMPONENT24; case GL_DEPTH_STENCIL: return GL_DEPTH24_STENCIL8;
        case GL_STENCIL_INDEX: return GL_STENCIL_INDEX8;
        default: return format;
    }
}

void ifqBlock(GLenum format, GLint& w, GLint& h, GLint& bytes) {
    w = h = bytes = 0;
    switch (format) {
        case GL_COMPRESSED_RED_RGTC1: case GL_COMPRESSED_SIGNED_RED_RGTC1: case GL_COMPRESSED_RGB_S3TC_DXT1_EXT:
        case GL_COMPRESSED_RGBA_S3TC_DXT1_EXT: case GL_COMPRESSED_SRGB_S3TC_DXT1_EXT: case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT:
        case GL_COMPRESSED_RGB8_ETC2: case GL_COMPRESSED_SRGB8_ETC2: case GL_COMPRESSED_RGB8_PUNCHTHROUGH_ALPHA1_ETC2:
        case GL_COMPRESSED_SRGB8_PUNCHTHROUGH_ALPHA1_ETC2: case GL_COMPRESSED_R11_EAC: case GL_COMPRESSED_SIGNED_R11_EAC:
            w = h = 4; bytes = 8; return;
        case GL_COMPRESSED_RG_RGTC2: case GL_COMPRESSED_SIGNED_RG_RGTC2: case GL_COMPRESSED_RGBA_S3TC_DXT3_EXT:
        case GL_COMPRESSED_RGBA_S3TC_DXT5_EXT: case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT: case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT:
        case GL_COMPRESSED_RGBA_BPTC_UNORM: case GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM: case GL_COMPRESSED_RGB_BPTC_SIGNED_FLOAT:
        case GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT: case GL_COMPRESSED_RGBA8_ETC2_EAC: case GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC:
        case GL_COMPRESSED_RG11_EAC: case GL_COMPRESSED_SIGNED_RG11_EAC:
            w = h = 4; bytes = 16; return;
        // 3DFX_texture_compression_FXT1: 8x4 texels in 16 bytes.
        case GL_COMPRESSED_RGB_FXT1_3DFX: case GL_COMPRESSED_RGBA_FXT1_3DFX:
            w = 8; h = 4; bytes = 16; return;
        default: return;
    }
}

GLenum ifqViewClass(const IfqDescriptor& d) {
    switch (d.format) {
        case GL_COMPRESSED_RED_RGTC1: case GL_COMPRESSED_SIGNED_RED_RGTC1: return GL_VIEW_CLASS_RGTC1_RED;
        case GL_COMPRESSED_RG_RGTC2: case GL_COMPRESSED_SIGNED_RG_RGTC2: return GL_VIEW_CLASS_RGTC2_RG;
        case GL_COMPRESSED_RGBA_BPTC_UNORM: case GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM: return GL_VIEW_CLASS_BPTC_UNORM;
        case GL_COMPRESSED_RGB_BPTC_SIGNED_FLOAT: case GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT: return GL_VIEW_CLASS_BPTC_FLOAT;
        case GL_COMPRESSED_RGB_S3TC_DXT1_EXT: case GL_COMPRESSED_SRGB_S3TC_DXT1_EXT: return GL_VIEW_CLASS_S3TC_DXT1_RGB;
        case GL_COMPRESSED_RGBA_S3TC_DXT1_EXT: case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT: return GL_VIEW_CLASS_S3TC_DXT1_RGBA;
        case GL_COMPRESSED_RGBA_S3TC_DXT3_EXT: case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT: return GL_VIEW_CLASS_S3TC_DXT3_RGBA;
        case GL_COMPRESSED_RGBA_S3TC_DXT5_EXT: case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT: return GL_VIEW_CLASS_S3TC_DXT5_RGBA;
        case GL_COMPRESSED_R11_EAC: case GL_COMPRESSED_SIGNED_R11_EAC: return GL_VIEW_CLASS_EAC_R11;
        case GL_COMPRESSED_RG11_EAC: case GL_COMPRESSED_SIGNED_RG11_EAC: return GL_VIEW_CLASS_EAC_RG11;
        case GL_COMPRESSED_RGB8_ETC2: case GL_COMPRESSED_SRGB8_ETC2: return GL_VIEW_CLASS_ETC2_RGB;
        case GL_COMPRESSED_RGB8_PUNCHTHROUGH_ALPHA1_ETC2: case GL_COMPRESSED_SRGB8_PUNCHTHROUGH_ALPHA1_ETC2: return GL_VIEW_CLASS_ETC2_RGBA;
        case GL_COMPRESSED_RGBA8_ETC2_EAC: case GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC: return GL_VIEW_CLASS_ETC2_EAC_RGBA;
        case GL_RGB10_A2: case GL_RGB10_A2UI: case GL_R11F_G11F_B10F: case GL_RGB9_E5: return GL_VIEW_CLASS_32_BITS;
        default: break;
    }
    if (d.compressed || d.d > 0 || d.s > 0) return GL_NONE;
    // Regular formats: every present channel has the same 8/16/32 bits.
    GLint per = 0, total = 0;
    for (GLint bits : {d.r, d.g, d.b, d.a}) {
        if (bits == 0) continue;
        if (per == 0) per = bits; else if (per != bits) return GL_NONE;
        total += bits;
    }
    if (per != 8 && per != 16 && per != 32) return GL_NONE;
    switch (total) {
        case 128: return GL_VIEW_CLASS_128_BITS; case 96: return GL_VIEW_CLASS_96_BITS; case 64: return GL_VIEW_CLASS_64_BITS;
        case 48: return GL_VIEW_CLASS_48_BITS; case 32: return GL_VIEW_CLASS_32_BITS; case 24: return GL_VIEW_CLASS_24_BITS;
        case 16: return GL_VIEW_CLASS_16_BITS; case 8: return GL_VIEW_CLASS_8_BITS; default: return GL_NONE;
    }
}

// Pixel format / type an application would use to upload (or read back) the
// format. `stencilIndexAllowed` is false for TEXTURE_IMAGE_FORMAT (Table 8.3
// without STENCIL_INDEX).
void ifqPixelFormatType(const IfqDescriptor& d, bool stencilIndexAllowed, GLenum& format, GLenum& type) {
    format = GL_NONE; type = GL_NONE;
    if (d.d > 0 && d.s > 0) { format = GL_DEPTH_STENCIL; type = d.depthType == kF ? GL_FLOAT_32_UNSIGNED_INT_24_8_REV : GL_UNSIGNED_INT_24_8; return; }
    if (d.d > 0) { format = GL_DEPTH_COMPONENT; type = d.depthType == kF ? GL_FLOAT : (d.d == 16 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT); return; }
    if (d.s > 0) {
        if (d.format == GL_DEPTH_STENCIL) { format = GL_DEPTH_STENCIL; type = GL_UNSIGNED_INT_24_8; return; }
        if (stencilIndexAllowed) { format = GL_STENCIL_INDEX; type = GL_UNSIGNED_BYTE; }
        return;
    }
    const int channels = (d.r > 0) + (d.g > 0) + (d.b > 0) + (d.a > 0);
    const bool integer = d.colorType == kI || d.colorType == kUI;
    switch (channels) {
        case 1: format = integer ? GL_RED_INTEGER : GL_RED; break;
        case 2: format = integer ? GL_RG_INTEGER : GL_RG; break;
        case 3: format = integer ? GL_RGB_INTEGER : GL_RGB; break;
        default: format = integer ? GL_RGBA_INTEGER : GL_RGBA; break;
    }
    switch (d.format) {
        case GL_R3_G3_B2: type = GL_UNSIGNED_BYTE_3_3_2; return;
        case GL_RGB565: type = GL_UNSIGNED_SHORT_5_6_5; return;
        case GL_RGB5_A1: type = GL_UNSIGNED_SHORT_5_5_5_1; return;
        case GL_RGBA4: type = GL_UNSIGNED_SHORT_4_4_4_4; return;
        case GL_RGB10_A2: case GL_RGB10_A2UI: type = GL_UNSIGNED_INT_2_10_10_10_REV; return;
        case GL_R11F_G11F_B10F: type = GL_UNSIGNED_INT_10F_11F_11F_REV; return;
        case GL_RGB9_E5: type = GL_UNSIGNED_INT_5_9_9_9_REV; return;
        default: break;
    }
    GLint bits = 0;
    for (GLint v : {d.r, d.g, d.b, d.a}) bits = v > bits ? v : bits;
    switch (d.colorType) {
        case kF: type = bits <= 16 ? GL_HALF_FLOAT : GL_FLOAT; return;
        case kI: type = bits <= 8 ? GL_BYTE : (bits <= 16 ? GL_SHORT : GL_INT); return;
        case kUI: type = bits <= 8 ? GL_UNSIGNED_BYTE : (bits <= 16 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT); return;
        case kSN: type = bits <= 8 ? GL_BYTE : GL_SHORT; return;
        default: type = bits <= 8 ? GL_UNSIGNED_BYTE : (bits <= 16 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT); return;
    }
}

GLint ifqLimit(const GLCapabilities* caps, GLenum pname) {
    GLint v = 0;
    if (caps != nullptr) caps->queryInteger(pname, &v);
    return v;
}

// MAX_WIDTH / MAX_HEIGHT / MAX_DEPTH / MAX_LAYERS for a supported resource.
void ifqMaxDimensions(const GLCapabilities* caps, GLenum target, GLint64& w, GLint64& h, GLint64& d, GLint64& layers) {
    const GLint tex = ifqLimit(caps, GL_MAX_TEXTURE_SIZE), tex3D = ifqLimit(caps, GL_MAX_3D_TEXTURE_SIZE),
                arr = ifqLimit(caps, GL_MAX_ARRAY_TEXTURE_LAYERS), cube = ifqLimit(caps, GL_MAX_CUBE_MAP_TEXTURE_SIZE),
                rect = ifqLimit(caps, GL_MAX_RECTANGLE_TEXTURE_SIZE), rb = ifqLimit(caps, GL_MAX_RENDERBUFFER_SIZE);
    GLint64 buf = 0;
    if (caps != nullptr) caps->queryInteger64(GL_MAX_TEXTURE_BUFFER_SIZE, &buf);
    w = h = d = layers = 0;
    switch (target) {
        case GL_TEXTURE_1D: w = tex; break;
        case GL_TEXTURE_BUFFER: w = buf; break;
        case GL_TEXTURE_1D_ARRAY: w = tex; h = arr; layers = arr; break;
        case GL_TEXTURE_2D: case GL_TEXTURE_2D_MULTISAMPLE: w = h = tex; break;
        case GL_TEXTURE_2D_ARRAY: case GL_TEXTURE_2D_MULTISAMPLE_ARRAY: w = h = tex; d = arr; layers = arr; break;
        case GL_TEXTURE_3D: w = h = d = tex3D; break;
        case GL_TEXTURE_CUBE_MAP: w = h = cube; break;
        case GL_TEXTURE_CUBE_MAP_ARRAY: w = h = cube; d = arr; layers = arr; break;
        case GL_TEXTURE_RECTANGLE: w = h = rect; break;
        case GL_RENDERBUFFER: w = h = rb; break;
        default: break;
    }
}

// Sample counts (descending) a supported, renderable resource offers on a
// multisample target. Metal has no 1-sample multisample texture; AppGL stores a
// GL samples=1 multisample texture with 2 samples (its TEXTURE_SAMPLES stays
// 1), and a shader's textureSamples() and imageSamples() read the stored
// count, so the texture targets omit 1. The counts above the device's that
// the sample-count-emulation option offers are listed for every format, the
// integer formats included (MAX_INTEGER_SAMPLES is MAX_SAMPLES).
void ifqSampleCounts(const GLCapabilities* caps, GLenum target, std::vector<GLint>& out) {
    out.clear();
    if (!ifqIsMultisampleTarget(target) && target != GL_RENDERBUFFER) return;
    const GLint maxSamples = ifqLimit(caps, GL_MAX_SAMPLES);
    // 6 is supported where the option stores a request of 6 as exactly 6
    // (GL 4.6 core section 22.3.2: SAMPLES lists every supported count).
    bool six = false;
    if (caps != nullptr) {
        const sample_emulation::StoragePlan plan = caps->planSampleStorage(6);
        six = plan.accepted() && plan.samples == 6;
    }
    for (GLint n : {32, 16, 8, 6, 4, 2, 1}) {
        if (n > maxSamples) continue;
        if (n == 6 && !six) continue;
        if (n == 1 && ifqIsMultisampleTarget(target)) continue;
        out.push_back(n);
    }
}

}  // namespace

bool GLContext::getInternalformativ(GLenum target, GLenum internalformat, GLenum pname, GLsizei count, GLint* params) {
    if (count < 0 || params == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (!ifqValidTarget(target) || !ifqValidPname(pname)) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    if (count == 0) {
        return true;
    }
    {
        ExtensionContext extensionContext(*this);
        const auto& sparseHooks = extensions::ExtensionRegistry::sparseTextureHooks();
        bool handled = false;
        if (sparseHooks.handleInternalFormatQuery != nullptr &&
            !sparseHooks.handleInternalFormatQuery(extensionContext, target, internalformat, pname, count, params, handled)) {
            return false;
        }
        if (handled) {
            return true;
        }
    }
    const GLCapabilities* caps = impl_->capabilities.get();
    const IfqDescriptor* desc = ifqDescriptor(internalformat);
    // A registered format without a descriptor answers the size / type pnames
    // with 0 / NONE and everything else from the capability table.
    const IfqDescriptor fallbackDesc{internalformat, 0, 0, 0, 0, 0, 0, 0, GL_NONE, GL_NONE,
                                     isCompressedInternalFormat(internalformat),
                                     isSRGBTextureFormat(internalformat)};
    if (desc == nullptr) {
        desc = &fallbackDesc;
    }
    std::optional<GLFormatCapability> capability = caps != nullptr ? caps->format(ifqCapabilityAlias(internalformat)) : std::nullopt;
    const bool supported = ifqSupported(caps, target, internalformat, desc);
    const bool renderable = supported && capability.has_value() && capability->renderable;
    const bool filterable = supported && capability.has_value() && capability->filterable;
    const bool blendable = supported && capability.has_value() && capability->blendable;
    const bool compressed = supported && (desc->compressed || isCompressedInternalFormat(internalformat));
    const bool srgb = supported && desc->srgb;
    const bool depth = supported && desc->d > 0;
    const bool stencil = supported && desc->s > 0;
    const bool color = supported && !depth && !stencil && desc->format != GL_DEPTH_STENCIL;
    const bool textureTarget = target != GL_RENDERBUFFER;
    const IfqImageFormat* image = supported ? ifqImageFormat(internalformat) : nullptr;
    const auto support = [](bool full) -> GLint { return full ? GL_FULL_SUPPORT : GL_NONE; };
    const auto boolean = [](bool v) -> GLint { return v ? GL_TRUE : GL_FALSE; };

    // The pnames the sparse / minmax extensions add keep their previous answers.
    switch (pname) {
        case GL_TEXTURE_REDUCTION_MODE_ARB: {
            const bool supportedTarget =
                target == GL_TEXTURE_1D || target == GL_TEXTURE_1D_ARRAY || target == GL_TEXTURE_2D ||
                target == GL_TEXTURE_2D_ARRAY || target == GL_TEXTURE_3D || target == GL_TEXTURE_CUBE_MAP;
            bool ok = supportedTarget;
            if (ok && internalformat == GL_DEPTH_COMPONENT) ok = target != GL_TEXTURE_3D && target != GL_TEXTURE_CUBE_MAP;
            else if (ok && internalformat != GL_RED) ok = caps != nullptr && caps->format(internalformat).has_value();
            params[0] = boolean(ok);
            return true;
        }
        case GL_NUM_VIRTUAL_PAGE_SIZES_ARB: {
            const MTLSize tile = sparsePageSizeForFormat(impl_->device, target, internalformat);
            params[0] = (tile.width > 0 && caps != nullptr && caps->format(internalformat).has_value()) ? 1 : 0;
            return true;
        }
        case GL_VIRTUAL_PAGE_SIZE_X_ARB:
        case GL_VIRTUAL_PAGE_SIZE_Y_ARB:
        case GL_VIRTUAL_PAGE_SIZE_Z_ARB: {
            for (GLsizei i = 0; i < count; ++i) params[i] = 0;
            if (caps == nullptr || !caps->format(internalformat).has_value()) return true;
            const MTLSize tile = sparsePageSizeForFormat(impl_->device, target, internalformat);
            if (tile.width == 0) return true;
            const NSUInteger value = (pname == GL_VIRTUAL_PAGE_SIZE_X_ARB) ? tile.width :
                                     (pname == GL_VIRTUAL_PAGE_SIZE_Y_ARB) ? tile.height : tile.depth;
            params[0] = static_cast<GLint>(value);
            return true;
        }
        default:
            break;
    }

    if (pname == GL_INTERNALFORMAT_SUPPORTED) {
        params[0] = boolean(supported);
        return true;
    }
    if (!supported) {
        // Table 22.5: an unsupported resource answers 0 / NONE / FALSE; SAMPLES writes nothing.
        if (pname != GL_SAMPLES) params[0] = 0;
        return true;
    }

    GLint64 maxW = 0, maxH = 0, maxD = 0, maxLayers = 0;
    ifqMaxDimensions(caps, target, maxW, maxH, maxD, maxLayers);
    std::vector<GLint> samples;
    if (renderable) ifqSampleCounts(caps, target, samples);
    const auto clamp32 = [](GLint64 v) -> GLint { return v > INT_MAX ? INT_MAX : (v < INT_MIN ? INT_MIN : static_cast<GLint>(v)); };
    const auto channelType = [&](GLint bits) -> GLint { return bits > 0 ? static_cast<GLint>(desc->colorType) : GL_NONE; };

    switch (pname) {
        case GL_INTERNALFORMAT_PREFERRED: params[0] = static_cast<GLint>(internalformat); return true;
        case GL_INTERNALFORMAT_RED_SIZE: params[0] = desc->r; return true;
        case GL_INTERNALFORMAT_GREEN_SIZE: params[0] = desc->g; return true;
        case GL_INTERNALFORMAT_BLUE_SIZE: params[0] = desc->b; return true;
        case GL_INTERNALFORMAT_ALPHA_SIZE: params[0] = desc->a; return true;
        case GL_INTERNALFORMAT_DEPTH_SIZE: params[0] = desc->d; return true;
        case GL_INTERNALFORMAT_STENCIL_SIZE: params[0] = desc->s; return true;
        case GL_INTERNALFORMAT_SHARED_SIZE: params[0] = desc->shared; return true;
        case GL_INTERNALFORMAT_RED_TYPE: params[0] = channelType(desc->r); return true;
        case GL_INTERNALFORMAT_GREEN_TYPE: params[0] = channelType(desc->g); return true;
        case GL_INTERNALFORMAT_BLUE_TYPE: params[0] = channelType(desc->b); return true;
        case GL_INTERNALFORMAT_ALPHA_TYPE: params[0] = channelType(desc->a); return true;
        case GL_INTERNALFORMAT_DEPTH_TYPE: params[0] = static_cast<GLint>(desc->depthType); return true;
        case GL_INTERNALFORMAT_STENCIL_TYPE: params[0] = desc->s > 0 ? GL_UNSIGNED_INT : GL_NONE; return true;
        case GL_MAX_WIDTH: params[0] = clamp32(maxW); return true;
        case GL_MAX_HEIGHT: params[0] = clamp32(maxH); return true;
        case GL_MAX_DEPTH: params[0] = clamp32(maxD); return true;
        case GL_MAX_LAYERS: params[0] = clamp32(maxLayers); return true;
        case GL_MAX_COMBINED_DIMENSIONS: {
            GLint64 combined = maxW;
            if (maxH > 0) combined *= maxH;
            if (maxD > 0) combined *= maxD;
            if (ifqIsMultisampleTarget(target) && !samples.empty()) combined *= samples.front();
            if (target == GL_TEXTURE_CUBE_MAP || target == GL_TEXTURE_CUBE_MAP_ARRAY) combined *= 6;
            params[0] = clamp32(combined);
            return true;
        }
        case GL_COLOR_COMPONENTS: params[0] = boolean(color); return true;
        case GL_DEPTH_COMPONENTS: params[0] = boolean(depth); return true;
        case GL_STENCIL_COMPONENTS: params[0] = boolean(stencil); return true;
        case GL_COLOR_RENDERABLE: params[0] = boolean(renderable && color); return true;
        case GL_DEPTH_RENDERABLE: params[0] = boolean(renderable && depth); return true;
        case GL_STENCIL_RENDERABLE: params[0] = boolean(renderable && stencil); return true;
        case GL_FRAMEBUFFER_RENDERABLE: params[0] = renderable ? GL_FULL_SUPPORT : (capability.has_value() ? GL_CAVEAT_SUPPORT : GL_NONE); return true;
        case GL_FRAMEBUFFER_RENDERABLE_LAYERED: params[0] = support(renderable && ifqIsLayeredTarget(target)); return true;
        case GL_FRAMEBUFFER_BLEND: params[0] = blendable ? GL_FULL_SUPPORT : (renderable ? GL_CAVEAT_SUPPORT : GL_NONE); return true;
        case GL_READ_PIXELS: params[0] = support(renderable); return true;
        case GL_READ_PIXELS_FORMAT: case GL_GET_TEXTURE_IMAGE_FORMAT: case GL_TEXTURE_IMAGE_FORMAT: {
            GLenum f, t; ifqPixelFormatType(*desc, pname != GL_TEXTURE_IMAGE_FORMAT, f, t); params[0] = static_cast<GLint>(f); return true;
        }
        case GL_READ_PIXELS_TYPE: case GL_GET_TEXTURE_IMAGE_TYPE: case GL_TEXTURE_IMAGE_TYPE: {
            GLenum f, t; ifqPixelFormatType(*desc, pname != GL_TEXTURE_IMAGE_TYPE, f, t); params[0] = static_cast<GLint>(t); return true;
        }
        case GL_MIPMAP: params[0] = boolean(ifqIsMipmapTarget(target)); return true;
        case GL_MANUAL_GENERATE_MIPMAP: params[0] = support(ifqIsMipmapTarget(target) && !compressed); return true;
        case GL_AUTO_GENERATE_MIPMAP: params[0] = GL_NONE; return true;
        case GL_COLOR_ENCODING: params[0] = color ? (srgb ? GL_SRGB : GL_LINEAR) : GL_NONE; return true;
        case GL_SRGB_READ: params[0] = support(srgb && textureTarget); return true;
        case GL_SRGB_WRITE: params[0] = support(srgb && renderable); return true;
        case GL_SRGB_DECODE_ARB:
            // GL_EXT_texture_sRGB_decode: TEXTURE_SRGB_DECODE_EXT applies to a texture of an sRGB
            // format that lookups filter; a multisample or buffer texture is only fetched. While
            // the name is not advertised the answer is NONE, whatever the format is.
            params[0] = extensions::extTextureSRGBDecodeRequested()
                ? support(srgb && textureTarget && target != GL_TEXTURE_BUFFER &&
                          !ifqIsMultisampleTarget(target))
                : GL_NONE;
            return true;
        case GL_FILTER: params[0] = support(filterable && textureTarget && target != GL_TEXTURE_BUFFER && !ifqIsMultisampleTarget(target)); return true;
        case GL_VERTEX_TEXTURE: case GL_TESS_CONTROL_TEXTURE: case GL_TESS_EVALUATION_TEXTURE: case GL_GEOMETRY_TEXTURE:
        case GL_FRAGMENT_TEXTURE: case GL_COMPUTE_TEXTURE:
            params[0] = support(textureTarget); return true;
        case GL_TEXTURE_SHADOW: params[0] = support(depth && textureTarget && target != GL_TEXTURE_BUFFER && !ifqIsMultisampleTarget(target) && target != GL_TEXTURE_3D); return true;
        case GL_TEXTURE_GATHER: params[0] = support(ifqIsGatherTarget(target)); return true;
        case GL_TEXTURE_GATHER_SHADOW: params[0] = support(depth && ifqIsGatherTarget(target)); return true;
        case GL_SHADER_IMAGE_LOAD: case GL_SHADER_IMAGE_STORE: params[0] = support(image != nullptr && textureTarget); return true;
        case GL_SHADER_IMAGE_ATOMIC: params[0] = support(textureTarget && (internalformat == GL_R32I || internalformat == GL_R32UI)); return true;
        case GL_IMAGE_TEXEL_SIZE: params[0] = (image != nullptr && textureTarget) ? image->texelBits : 0; return true;
        case GL_IMAGE_COMPATIBILITY_CLASS: params[0] = (image != nullptr && textureTarget) ? static_cast<GLint>(image->imageClass) : GL_NONE; return true;
        case GL_IMAGE_PIXEL_FORMAT: params[0] = (image != nullptr && textureTarget) ? static_cast<GLint>(image->pixelFormat) : GL_NONE; return true;
        case GL_IMAGE_PIXEL_TYPE: params[0] = (image != nullptr && textureTarget) ? static_cast<GLint>(image->pixelType) : GL_NONE; return true;
        case GL_IMAGE_FORMAT_COMPATIBILITY_TYPE:
            // Mirrors GetTexParameter(IMAGE_FORMAT_COMPATIBILITY_TYPE), which
            // always reports BY_SIZE for a texture; the unsupported column and
            // the targets GetTexParameter cannot address answer NONE.
            params[0] = (supported && textureTarget && target != GL_TEXTURE_BUFFER)
                ? GL_IMAGE_FORMAT_COMPATIBILITY_BY_SIZE : GL_NONE;
            return true;
        case GL_SIMULTANEOUS_TEXTURE_AND_DEPTH_TEST: case GL_SIMULTANEOUS_TEXTURE_AND_DEPTH_WRITE:
            params[0] = support(depth && textureTarget); return true;
        case GL_SIMULTANEOUS_TEXTURE_AND_STENCIL_TEST: case GL_SIMULTANEOUS_TEXTURE_AND_STENCIL_WRITE:
            params[0] = support(stencil && textureTarget); return true;
        case GL_TEXTURE_COMPRESSED: params[0] = boolean(compressed); return true;
        case GL_TEXTURE_COMPRESSED_BLOCK_WIDTH: case GL_TEXTURE_COMPRESSED_BLOCK_HEIGHT: case GL_TEXTURE_COMPRESSED_BLOCK_SIZE: {
            GLint w, h, bytes; ifqBlock(internalformat, w, h, bytes);
            params[0] = !compressed ? 0 : (pname == GL_TEXTURE_COMPRESSED_BLOCK_WIDTH ? w : pname == GL_TEXTURE_COMPRESSED_BLOCK_HEIGHT ? h : bytes);
            return true;
        }
        case GL_CLEAR_BUFFER: params[0] = support(target == GL_TEXTURE_BUFFER); return true;
        // ClearTexImage / ClearTexSubImage take every texture except a buffer
        // texture and one with a compressed internal format (§8.21).
        case GL_CLEAR_TEXTURE: params[0] = support(textureTarget && target != GL_TEXTURE_BUFFER && !compressed); return true;
        // TextureView takes a texture of immutable format alone (§8.18), and
        // no immutable texture has an internal format TexStorage* refuses,
        // a generic compressed or an unsized one (§8.19): no view of such a
        // format can be made.
        case GL_TEXTURE_VIEW:
            params[0] = support(textureTarget && target != GL_TEXTURE_BUFFER &&
                                appglIsTextureStorageSizedInternalFormat(internalformat));
            return true;
        case GL_VIEW_COMPATIBILITY_CLASS: params[0] = static_cast<GLint>(textureTarget && target != GL_TEXTURE_BUFFER ? ifqViewClass(*desc) : GL_NONE); return true;
        case GL_NUM_SAMPLE_COUNTS: params[0] = static_cast<GLint>(samples.size()); return true;
        case GL_SAMPLES: {
            const GLsizei n = static_cast<GLsizei>(samples.size());
            for (GLsizei i = 0; i < count && i < n; ++i) params[i] = samples[static_cast<size_t>(i)];
            return true;
        }
        default:
            pushError(GL_INVALID_ENUM);
            return false;
    }
}

bool GLContext::getInternalformati64v(GLenum target, GLenum internalformat, GLenum pname, GLsizei count, GLint64* params) {
    if (count < 0 || params == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (count == 0) {
        // Still validates the enums.
        GLint probe = 0;
        return getInternalformativ(target, internalformat, pname, 0, &probe);
    }
    if (pname == GL_MAX_COMBINED_DIMENSIONS) {
        // The product overflows GLint for the 3D and array targets; compute it here.
        GLint supported = GL_FALSE;
        if (!getInternalformativ(target, internalformat, GL_INTERNALFORMAT_SUPPORTED, 1, &supported)) return false;
        if (supported != GL_TRUE) { params[0] = 0; return true; }
        GLint w = 0, h = 0, d = 0, s = 0;
        getInternalformativ(target, internalformat, GL_MAX_WIDTH, 1, &w);
        getInternalformativ(target, internalformat, GL_MAX_HEIGHT, 1, &h);
        getInternalformativ(target, internalformat, GL_MAX_DEPTH, 1, &d);
        if (ifqIsMultisampleTarget(target)) getInternalformativ(target, internalformat, GL_SAMPLES, 1, &s);
        GLint64 combined = w;
        if (h > 0) combined *= h;
        if (d > 0) combined *= d;
        if (s > 0) combined *= s;
        if (target == GL_TEXTURE_CUBE_MAP || target == GL_TEXTURE_CUBE_MAP_ARRAY) combined *= 6;
        params[0] = combined;
        return true;
    }
    // Every other answer fits a GLint; entries the 32-bit path leaves untouched
    // (SAMPLES of an unsupported resource) stay untouched here too.
    constexpr GLint kUntouched = INT_MIN;
    std::vector<GLint> temp(static_cast<std::size_t>(count), kUntouched);
    if (!getInternalformativ(target, internalformat, pname, count, temp.data())) return false;
    for (GLsizei i = 0; i < count; ++i) {
        const GLint v = temp[static_cast<std::size_t>(i)];
        if (v != kUntouched) params[i] = static_cast<GLint64>(v);
    }
    return true;
}
