#pragma once

#include "../../include/AppGL/glcorearb.h"

#import <Foundation/NSObjCRuntime.h>

#include <cstddef>

// EXT_texture_compression_latc and ATI_texture_compression_3dc: compressed
// luminance formats of the compatibility profile.
#ifndef GL_COMPRESSED_LUMINANCE_LATC1_EXT
#define GL_COMPRESSED_LUMINANCE_LATC1_EXT 0x8C70
#endif
#ifndef GL_COMPRESSED_SIGNED_LUMINANCE_LATC1_EXT
#define GL_COMPRESSED_SIGNED_LUMINANCE_LATC1_EXT 0x8C71
#endif
#ifndef GL_COMPRESSED_LUMINANCE_ALPHA_LATC2_EXT
#define GL_COMPRESSED_LUMINANCE_ALPHA_LATC2_EXT 0x8C72
#endif
#ifndef GL_COMPRESSED_SIGNED_LUMINANCE_ALPHA_LATC2_EXT
#define GL_COMPRESSED_SIGNED_LUMINANCE_ALPHA_LATC2_EXT 0x8C73
#endif
#ifndef GL_COMPRESSED_LUMINANCE_ALPHA_3DC_ATI
#define GL_COMPRESSED_LUMINANCE_ALPHA_3DC_ATI 0x8837
#endif

// OES_texture_compression_astc: the ASTC formats of three-dimensional blocks.
#ifndef GL_COMPRESSED_RGBA_ASTC_3x3x3_OES
#define GL_COMPRESSED_RGBA_ASTC_3x3x3_OES 0x93C0
#define GL_COMPRESSED_RGBA_ASTC_4x3x3_OES 0x93C1
#define GL_COMPRESSED_RGBA_ASTC_4x4x3_OES 0x93C2
#define GL_COMPRESSED_RGBA_ASTC_4x4x4_OES 0x93C3
#define GL_COMPRESSED_RGBA_ASTC_5x4x4_OES 0x93C4
#define GL_COMPRESSED_RGBA_ASTC_5x5x4_OES 0x93C5
#define GL_COMPRESSED_RGBA_ASTC_5x5x5_OES 0x93C6
#define GL_COMPRESSED_RGBA_ASTC_6x5x5_OES 0x93C7
#define GL_COMPRESSED_RGBA_ASTC_6x6x5_OES 0x93C8
#define GL_COMPRESSED_RGBA_ASTC_6x6x6_OES 0x93C9
#define GL_COMPRESSED_SRGB8_ALPHA8_ASTC_3x3x3_OES 0x93E0
#define GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x3x3_OES 0x93E1
#define GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4x3_OES 0x93E2
#define GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4x4_OES 0x93E3
#define GL_COMPRESSED_SRGB8_ALPHA8_ASTC_5x4x4_OES 0x93E4
#define GL_COMPRESSED_SRGB8_ALPHA8_ASTC_5x5x4_OES 0x93E5
#define GL_COMPRESSED_SRGB8_ALPHA8_ASTC_5x5x5_OES 0x93E6
#define GL_COMPRESSED_SRGB8_ALPHA8_ASTC_6x5x5_OES 0x93E7
#define GL_COMPRESSED_SRGB8_ALPHA8_ASTC_6x6x5_OES 0x93E8
#define GL_COMPRESSED_SRGB8_ALPHA8_ASTC_6x6x6_OES 0x93E9
#endif

// 3DFX_texture_compression_FXT1: blocks of 8x4 texels in 128 bits.
#ifndef GL_COMPRESSED_RGB_FXT1_3DFX
#define GL_COMPRESSED_RGB_FXT1_3DFX 0x86B0
#endif
#ifndef GL_COMPRESSED_RGBA_FXT1_3DFX
#define GL_COMPRESSED_RGBA_FXT1_3DFX 0x86B1
#endif

// Compat-profile upload-format enums removed from the core glcorearb.h
// surface in GL 3.2. AppGL still accepts them as upload aliases via
// componentCountForFormat + buildRGBA8Upload; defining them here with
// #ifndef guards keeps the compat-profile texture path self-contained
// without polluting the public header surface or the codegen tables.
// See GLCapabilities.mm for the matching format-table registrations
// and the upload channel-fill rules in buildRGBA8Upload.
#ifndef GL_ALPHA8
#define GL_ALPHA8 0x803C
#endif
#ifndef GL_ALPHA4
#define GL_ALPHA4 0x803B
#endif
#ifndef GL_ALPHA12
#define GL_ALPHA12 0x803D
#endif
#ifndef GL_ALPHA16
#define GL_ALPHA16 0x803E
#endif
#ifndef GL_LUMINANCE
#define GL_LUMINANCE 0x1909
#endif
#ifndef GL_LUMINANCE_ALPHA
#define GL_LUMINANCE_ALPHA 0x190A
#endif
// R1.0-c item #10 — EXT_texture_integer external upload formats.
#ifndef GL_ALPHA_INTEGER_EXT
#define GL_ALPHA_INTEGER_EXT 0x8D97
#endif
#ifndef GL_LUMINANCE_INTEGER_EXT
#define GL_LUMINANCE_INTEGER_EXT 0x8D9C
#endif
#ifndef GL_LUMINANCE_ALPHA_INTEGER_EXT
#define GL_LUMINANCE_ALPHA_INTEGER_EXT 0x8D9D
#endif
#ifndef GL_LUMINANCE4
#define GL_LUMINANCE4 0x803F
#endif
#ifndef GL_LUMINANCE8
#define GL_LUMINANCE8 0x8040
#endif
#ifndef GL_LUMINANCE12
#define GL_LUMINANCE12 0x8041
#endif
#ifndef GL_LUMINANCE16
#define GL_LUMINANCE16 0x8042
#endif
#ifndef GL_LUMINANCE4_ALPHA4
#define GL_LUMINANCE4_ALPHA4 0x8043
#endif
#ifndef GL_LUMINANCE6_ALPHA2
#define GL_LUMINANCE6_ALPHA2 0x8044
#endif
#ifndef GL_LUMINANCE8_ALPHA8
#define GL_LUMINANCE8_ALPHA8 0x8045
#endif
#ifndef GL_LUMINANCE12_ALPHA4
#define GL_LUMINANCE12_ALPHA4 0x8046
#endif
#ifndef GL_LUMINANCE12_ALPHA12
#define GL_LUMINANCE12_ALPHA12 0x8047
#endif
#ifndef GL_LUMINANCE16_ALPHA16
#define GL_LUMINANCE16_ALPHA16 0x8048
#endif
#ifndef GL_INTENSITY
#define GL_INTENSITY 0x8049
#endif
#ifndef GL_INTENSITY4
#define GL_INTENSITY4 0x804A
#endif
#ifndef GL_INTENSITY8
#define GL_INTENSITY8 0x804B
#endif
#ifndef GL_INTENSITY12
#define GL_INTENSITY12 0x804C
#endif
#ifndef GL_INTENSITY16
#define GL_INTENSITY16 0x804D
#endif
#ifndef GL_TEXTURE_LUMINANCE_SIZE
#define GL_TEXTURE_LUMINANCE_SIZE 0x8060
#endif
#ifndef GL_TEXTURE_INTENSITY_SIZE
#define GL_TEXTURE_INTENSITY_SIZE 0x8061
#endif
#ifndef GL_TEXTURE_LUMINANCE_TYPE
#define GL_TEXTURE_LUMINANCE_TYPE 0x8C14
#endif
#ifndef GL_TEXTURE_INTENSITY_TYPE
#define GL_TEXTURE_INTENSITY_TYPE 0x8C15
#endif
#ifndef GL_ABGR_EXT
#define GL_ABGR_EXT 0x8000
#endif
#ifndef GL_SLUMINANCE
#define GL_SLUMINANCE 0x8C46
#endif
#ifndef GL_SLUMINANCE_ALPHA
#define GL_SLUMINANCE_ALPHA 0x8C44
#endif
#ifndef GL_SLUMINANCE8
#define GL_SLUMINANCE8 0x8C47
#endif
#ifndef GL_SLUMINANCE8_ALPHA8
#define GL_SLUMINANCE8_ALPHA8 0x8C45
#endif
// EXT_texture_sRGB_R8 and EXT_texture_sRGB_RG8.
#ifndef GL_SR8_EXT
#define GL_SR8_EXT 0x8FBD
#endif
#ifndef GL_SRG8_EXT
#define GL_SRG8_EXT 0x8FBE
#endif
// EXT_texture_sRGB's generic compressed sRGB luminance formats.
#ifndef GL_COMPRESSED_SLUMINANCE
#define GL_COMPRESSED_SLUMINANCE 0x8C4A
#endif
#ifndef GL_COMPRESSED_SLUMINANCE_ALPHA
#define GL_COMPRESSED_SLUMINANCE_ALPHA 0x8C4B
#endif

// EXT_texture_sRGB's S3TC formats (with EXT_texture_compression_s3tc).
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

namespace appgl {

struct CompressedBlockInfo {
    NSUInteger width = 0;
    NSUInteger height = 0;
    NSUInteger depth = 0;
    NSUInteger bytes = 0;
};

enum class TextureViewClass {
    Undefined,
    Bits128,
    Bits96,
    Bits64,
    Bits48,
    Bits32,
    Bits24,
    Bits16,
    Bits8,
    Rgtc1Red,
    Rgtc2Rg,
    BptcUnorm,
    BptcFloat,
};

// The compressed luminance formats. LATC1 has the LUMINANCE base format;
// LATC2 and the 3DC format have the LUMINANCE_ALPHA base format. Their blocks
// are those of RGTC: luminance in the first (red) block, alpha in the second.
inline bool isCompressedLuminanceBlockFormat(GLenum internalFormat) {
    return internalFormat == GL_COMPRESSED_LUMINANCE_LATC1_EXT ||
           internalFormat == GL_COMPRESSED_SIGNED_LUMINANCE_LATC1_EXT;
}
inline bool isCompressedLuminanceAlphaBlockFormat(GLenum internalFormat) {
    return internalFormat == GL_COMPRESSED_LUMINANCE_ALPHA_LATC2_EXT ||
           internalFormat == GL_COMPRESSED_SIGNED_LUMINANCE_ALPHA_LATC2_EXT ||
           internalFormat == GL_COMPRESSED_LUMINANCE_ALPHA_3DC_ATI;
}

bool isDepthFormat(GLenum internalFormat);
bool isStencilFormat(GLenum internalFormat);
bool isASTCCompressedInternalFormat(GLenum internalFormat);
// The twenty formats of OES_texture_compression_astc with a block depth
// above one, whether or not they are offered; the sRGB ten among them.
bool isASTCVolumeInternalFormat(GLenum internalFormat);
bool isASTCVolumeSRGBInternalFormat(GLenum internalFormat);
// Whether those formats are offered (the extension is in the extension
// string). While they are not, compressedBlockInfoForInternalFormat gives
// them no block and every entry point treats them as any format it does not
// know.
bool astcVolumeFormatsActive();
// The two formats of 3DFX_texture_compression_FXT1, whether or not they are
// offered; and whether they are (the extension is in the extension string).
// While they are not, compressedBlockInfoForInternalFormat gives them no
// block and every entry point treats them as any format it does not know.
inline bool isFXT1InternalFormat(GLenum internalFormat) {
    return internalFormat == GL_COMPRESSED_RGB_FXT1_3DFX ||
           internalFormat == GL_COMPRESSED_RGBA_FXT1_3DFX;
}
// The targets an image of an FXT1 format is specified for: the extension's
// two-dimensional images, which are TEXTURE_2D, the faces of a cube map and
// the layers of the two array targets, and their proxies.
inline bool isFXT1ImageTarget(GLenum target) {
    return target == GL_TEXTURE_2D || target == GL_PROXY_TEXTURE_2D ||
           (target >= GL_TEXTURE_CUBE_MAP_POSITIVE_X &&
            target <= GL_TEXTURE_CUBE_MAP_NEGATIVE_Z) ||
           target == GL_PROXY_TEXTURE_CUBE_MAP ||
           target == GL_TEXTURE_2D_ARRAY || target == GL_PROXY_TEXTURE_2D_ARRAY ||
           target == GL_TEXTURE_CUBE_MAP_ARRAY || target == GL_PROXY_TEXTURE_CUBE_MAP_ARRAY;
}
bool fxt1FormatsActive();
CompressedBlockInfo compressedBlockInfoForInternalFormat(GLenum internalFormat);
bool isSRGBTextureFormat(GLenum internalFormat);
TextureViewClass textureViewClassForInternalFormat(GLenum internalFormat);
std::size_t componentCountForFormat(GLenum format);
std::size_t bytesPerComponent(GLenum type);
bool isPackedPixelType(GLenum type);
std::size_t bytesPerPixel(GLenum format, GLenum type);

}  // namespace appgl
