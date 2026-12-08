// This file is textually included by GLContextTextureCore.inc.mm. Do not
// compile it directly.
//
// ---------------------------------------------------------------------------
// 3DFX_texture_compression_FXT1: COMPRESSED_RGB_FXT1_3DFX and
// COMPRESSED_RGBA_FXT1_3DFX, blocks of 8x4 texels in 128 bits.
//
// Metal has no pixel format for FXT1. A level of an FXT1 format keeps its
// blocks (compressedData) and holds the texels they decode to as an RGBA8
// image, which the texture's Metal texture holds as for any RGBA8 level; the
// GPU decodes the blocks (Fxt1Decode.h). So every way an image is specified
// ends in the same state:
// - CompressedTexImage2D/3D: the blocks given, decoded;
// - TexImage2D/3D, TexSubImage2D/3D: the texels given compressed to blocks
//   (Fxt1Codec.h), and the blocks decoded: the level holds the compressed
//   image, as section 8.5 has it ("the specified image is compressed using a
//   (possibly lossy) compression algorithm chosen by the GL");
// - CompressedTexSubImage2D/3D: the region's blocks replaced and decoded;
// - GenerateMipmap: each level derived from the base level's texels
//   compressed and decoded (Impl::fxt1EncodeGeneratedLevels).
// GetCompressedTexImage returns the blocks, GetTexImage the texels. The
// formats take two-dimensional images: TEXTURE_2D, the faces of a cube map
// and the layers of the two-dimensional and cube-map array targets. No GPU
// path writes such a level (the formats are not color-renderable, and the
// copies into them are refused), so its texels stay the decode of its
// blocks. The formats are known only while the extension is offered
// (fxt1FormatsActive).
// ---------------------------------------------------------------------------

namespace {

// The image CompressedTexImage* hands to texImage, which keeps it as the
// level instead of compressing the image it reads (fxt1PrepareImage).
struct Fxt1GivenImage {
    std::vector<std::uint8_t> blocks;
    std::vector<std::uint8_t> texels;
    bool hasData = false;
};

thread_local Fxt1GivenImage* gFxt1GivenImage = nullptr;

bool fxt1RgbOnly(GLenum internalFormat) {
    return internalFormat == GL_COMPRESSED_RGB_FXT1_3DFX;
}

// The images of a level along the third coordinate: the layers of an array
// texture, one for a two-dimensional image or a cube-map face.
std::size_t fxt1Layers(const GLTextureDesc& desc) {
    return static_cast<std::size_t>(std::max<GLsizei>(desc.depth, 1));
}

bool fxt1ArrayTarget(GLenum target) {
    return target == GL_TEXTURE_2D_ARRAY || target == GL_TEXTURE_CUBE_MAP_ARRAY ||
           target == GL_PROXY_TEXTURE_2D_ARRAY || target == GL_PROXY_TEXTURE_CUBE_MAP_ARRAY;
}

bool fxt1ProxyTarget(GLenum target) {
    return target == GL_PROXY_TEXTURE_2D || target == GL_PROXY_TEXTURE_CUBE_MAP ||
           target == GL_PROXY_TEXTURE_2D_ARRAY || target == GL_PROXY_TEXTURE_CUBE_MAP_ARRAY;
}

// The blocks of a level whose contents are unspecified: transparent black.
std::vector<std::uint8_t> fxt1UnspecifiedBlocks(std::size_t width, std::size_t height,
                                                std::size_t layers) {
    std::vector<std::uint8_t> blocks(fxt1::imageBytes(width, height, layers));
    const auto block = fxt1::transparentBlackBlock();
    for (std::size_t offset = 0; offset < blocks.size(); offset += fxt1::kBlockBytes) {
        std::memcpy(blocks.data() + offset, block.data(), fxt1::kBlockBytes);
    }
    return blocks;
}

// Copies a region of `regionBlocksX` x `regionBlocksY` blocks in each of
// `layers` images between a tight region and a level of `levelBlocksX` x
// `levelBlocksY` blocks, at the level's block (x0, y0) and image z0.
void fxt1CopyBlockRegion(const std::uint8_t* from, std::uint8_t* to, bool intoLevel,
                         std::size_t levelBlocksX, std::size_t levelBlocksY,
                         std::size_t x0, std::size_t y0, std::size_t z0,
                         std::size_t regionBlocksX, std::size_t regionBlocksY,
                         std::size_t layers) {
    const std::size_t rowBytes = regionBlocksX * fxt1::kBlockBytes;
    for (std::size_t z = 0; z < layers; ++z) {
        for (std::size_t y = 0; y < regionBlocksY; ++y) {
            const std::size_t levelOffset =
                (((z0 + z) * levelBlocksY + (y0 + y)) * levelBlocksX + x0) * fxt1::kBlockBytes;
            const std::size_t regionOffset = (z * regionBlocksY + y) * rowBytes;
            if (intoLevel) {
                std::memcpy(to + levelOffset, from + regionOffset, rowBytes);
            } else {
                std::memcpy(to + regionOffset, from + levelOffset, rowBytes);
            }
        }
    }
}

}  // namespace

bool GLContext::fxt1FormatAccepted(GLenum internalFormat) const {
    return isFXT1InternalFormat(internalFormat) && fxt1FormatsActive();
}

// texImage, for a level of an FXT1 format: the image CompressedTexImage*
// gave, or the image read from the application compressed and decoded.
// Without texels (no data) the contents are unspecified and the level gets
// its blocks when it is first read or written.
void GLContext::fxt1PrepareImage(GLTextureImageLevel& image, bool hasPixels) {
    const std::size_t width = static_cast<std::size_t>(std::max<GLsizei>(image.desc.width, 0));
    const std::size_t height = static_cast<std::size_t>(std::max<GLsizei>(image.desc.height, 0));
    const std::size_t layers = fxt1Layers(image.desc);
    image.compressedData.clear();
    if (gFxt1GivenImage != nullptr) {
        Fxt1GivenImage& given = *gFxt1GivenImage;
        image.compressedData = std::move(given.blocks);
        if (given.texels.size() == image.rgba8.size()) {
            image.rgba8 = std::move(given.texels);
        }
        image.rowsOrderFree = !given.hasData;
        return;
    }
    if (!hasPixels || width == 0 || height == 0 ||
        image.rgba8.size() < width * height * layers * 4u) {
        return;
    }
    const bool rgbOnly = fxt1RgbOnly(image.desc.internalFormat);
    std::vector<std::uint8_t> blocks;
    if (!fxt1::encodeImage(image.rgba8.data(), width, height, layers, rgbOnly, blocks)) {
        return;
    }
    std::vector<std::uint8_t> decoded;
    if (impl_->fxt1Decode(blocks.data(), blocks.size(), static_cast<GLsizei>(width),
                          static_cast<GLsizei>(height), static_cast<GLsizei>(layers), rgbOnly,
                          decoded) &&
        decoded.size() == image.rgba8.size()) {
        image.rgba8 = std::move(decoded);
    }
    image.compressedData = std::move(blocks);
}

// texSubImage, for a level of an FXT1 format, after `upload` holds the
// region's texels and the region was checked to lie on whole blocks (or run
// to the level's right or bottom edge): the region's blocks are encoded from
// them and replace the level's, and `upload` becomes their decode, which the
// caller then writes into the level.
void GLContext::fxt1SubImageUpload(GLTextureImageLevel& image, GLint xoffset, GLint yoffset,
                                   GLint zoffset, GLsizei width, GLsizei height, GLsizei depth,
                                   std::vector<std::uint8_t>& upload) {
    if (width <= 0 || height <= 0 || depth <= 0 || xoffset < 0 || yoffset < 0 || zoffset < 0 ||
        upload.size() < static_cast<std::size_t>(width) * height * depth * 4u) {
        return;
    }
    const std::size_t levelWidth = static_cast<std::size_t>(std::max<GLsizei>(image.desc.width, 1));
    const std::size_t levelHeight = static_cast<std::size_t>(std::max<GLsizei>(image.desc.height, 1));
    const std::size_t layers = fxt1Layers(image.desc);
    if (image.compressedData.size() != fxt1::imageBytes(levelWidth, levelHeight, layers)) {
        image.compressedData = fxt1UnspecifiedBlocks(levelWidth, levelHeight, layers);
    }
    const bool rgbOnly = fxt1RgbOnly(image.desc.internalFormat);
    std::vector<std::uint8_t> regionBlocks;
    if (!fxt1::encodeImage(upload.data(), static_cast<std::size_t>(width),
                           static_cast<std::size_t>(height), static_cast<std::size_t>(depth),
                           rgbOnly, regionBlocks)) {
        return;
    }
    fxt1CopyBlockRegion(regionBlocks.data(), image.compressedData.data(), true,
                        (levelWidth + 7u) / 8u, (levelHeight + 3u) / 4u,
                        static_cast<std::size_t>(xoffset) / 8u,
                        static_cast<std::size_t>(yoffset) / 4u,
                        static_cast<std::size_t>(zoffset),
                        (static_cast<std::size_t>(width) + 7u) / 8u,
                        (static_cast<std::size_t>(height) + 3u) / 4u,
                        static_cast<std::size_t>(depth));
    std::vector<std::uint8_t> decoded;
    if (impl_->fxt1Decode(regionBlocks.data(), regionBlocks.size(), width, height, depth, rgbOnly,
                          decoded) &&
        decoded.size() == upload.size()) {
        upload = std::move(decoded);
    }
}

// CompressedTexImage2D/3D with an FXT1 format (GL 4.6 core section 8.7 and
// the extension): the blocks are read as the compressed pixel storage
// places them, decoded, and given to texImage, which validates the call as
// TexImage* with that format and keeps them as the level.
void GLContext::fxt1CompressedImage(GLenum target, GLint level, GLenum internalformat,
                                    GLsizei width, GLsizei height, GLsizei depth,
                                    GLsizei imageSize, const void* data) {
    // Section 8.7: no compressed image of a rectangle texture.
    if (target == GL_TEXTURE_RECTANGLE || target == GL_PROXY_TEXTURE_RECTANGLE) {
        pushError(GL_INVALID_ENUM);
        return;
    }
    // The formats' restriction to two-dimensional images (a format-specific
    // one, section 8.7) is checked before the image's size: imageSize is
    // read against the layers of the targets that have them.
    if (!isFXT1ImageTarget(target)) {
        pushError(GL_INVALID_OPERATION);
        return;
    }
    if (fxt1ProxyTarget(target)) {
        (void)texImage(target, level, static_cast<GLint>(internalformat), width, height, depth,
                       0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        return;
    }
    const std::size_t layers =
        fxt1ArrayTarget(target) ? static_cast<std::size_t>(std::max<GLsizei>(depth, 0)) : 1u;
    const std::size_t blocksX = (static_cast<std::size_t>(std::max<GLsizei>(width, 0)) + 7u) / 8u;
    const std::size_t blocksY = (static_cast<std::size_t>(std::max<GLsizei>(height, 0)) + 3u) / 4u;
    // Section 8.7: imageSize is the size of the image's blocks.
    if (imageSize < 0 ||
        static_cast<std::size_t>(imageSize) != blocksX * blocksY * layers * fxt1::kBlockBytes) {
        pushError(GL_INVALID_VALUE);
        return;
    }
    const AstcVolumeUnpackLayout layout = astcVolumeUnpackLayout(
        impl_->state->pixelStore(), static_cast<std::size_t>(width),
        static_cast<std::size_t>(height), blocksX, blocksY, layers);
    auto [source, sourceOk] = impl_->resolveUnpackPBO(data, layout.extentBytes, 1);
    if (!sourceOk) {
        pushError(GL_INVALID_OPERATION);
        return;
    }
    Fxt1GivenImage given;
    given.hasData = source != nullptr;
    if (source != nullptr) {
        astcVolumeGatherBlocks(static_cast<const std::uint8_t*>(source), layout, blocksX, blocksY,
                               layers, given.blocks);
        (void)impl_->fxt1Decode(given.blocks.data(), given.blocks.size(), width, height,
                                static_cast<GLsizei>(layers), fxt1RgbOnly(internalformat),
                                given.texels);
    } else {
        // No data: an image of unspecified contents (section 8.7).
        given.blocks = fxt1UnspecifiedBlocks(static_cast<std::size_t>(width),
                                             static_cast<std::size_t>(height), layers);
    }
    // texImage reads no texels from the call (null data): the pixel unpack
    // buffer, whose offset `data` named, is set aside while it runs.
    const GLuint unpackBuffer = impl_->state->boundBuffer(GL_PIXEL_UNPACK_BUFFER);
    impl_->state->bindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    gFxt1GivenImage = &given;
    (void)texImage(target, level, static_cast<GLint>(internalformat), width, height, depth, 0,
                   GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    gFxt1GivenImage = nullptr;
    impl_->state->bindBuffer(GL_PIXEL_UNPACK_BUFFER, unpackBuffer);
}

// CompressedTexSubImage2D/3D and CompressedTextureSubImage2D/3D on a level
// of an FXT1 format (section 8.7): whole blocks, the region starting on a
// block and running to the level's edge where its size is not whole blocks;
// for a cube map the 3D form's zoffset and depth name faces. The region's
// blocks replace the level's and the region holds their decode.
bool GLContext::fxt1CompressedSubImage(GLTextureObject& object, GLuint texture, GLint level,
                                       GLint xoffset, GLint yoffset, GLint zoffset,
                                       GLsizei width, GLsizei height, GLsizei depth,
                                       GLenum format, GLsizei imageSize, const void* data,
                                       int dimensions) {
    const GLenum target = object.target != 0 ? object.target : object.desc.target;
    const bool cube = target == GL_TEXTURE_CUBE_MAP;
    const bool targetOk = dimensions == 2
        ? target == GL_TEXTURE_2D
        : (target == GL_TEXTURE_2D_ARRAY || target == GL_TEXTURE_CUBE_MAP_ARRAY || cube);
    if (!targetOk) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (level < 0 || xoffset < 0 || yoffset < 0 || zoffset < 0 || width < 0 || height < 0 ||
        depth < 0 || imageSize < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // Table 8.15: a cube map's faces are written through the 3D form only
    // while the texture is cube complete.
    if (cube && (object.cubeFacesDefined & 0x3F) != 0x3F) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const auto levelImage = [&](GLint image) -> GLTextureImageLevel* {
        auto& levels = cube ? object.cubeFaceLevels[static_cast<std::size_t>(image)] : object.levels;
        auto it = levels.find(level);
        return (it != levels.end() && it->second.defined) ? &it->second : nullptr;
    };
    if (cube && (zoffset > 6 || depth > 6 - zoffset)) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    GLTextureImageLevel* first = levelImage(cube ? std::min<GLint>(zoffset, 5) : 0);
    if (first == nullptr) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // Section 8.7: no conversion; format is the image's own.
    if (format != first->desc.internalFormat) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const GLsizei levelWidth = std::max<GLsizei>(first->desc.width, 1);
    const GLsizei levelHeight = std::max<GLsizei>(first->desc.height, 1);
    const GLsizei levelLayers = cube ? 6 : static_cast<GLsizei>(fxt1Layers(first->desc));
    if (xoffset + width > levelWidth || yoffset + height > levelHeight ||
        zoffset + depth > levelLayers) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if ((xoffset % 8) != 0 || (yoffset % 4) != 0 ||
        ((width % 8) != 0 && xoffset + width != levelWidth) ||
        ((height % 4) != 0 && yoffset + height != levelHeight)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const std::size_t blocksX = (static_cast<std::size_t>(width) + 7u) / 8u;
    const std::size_t blocksY = (static_cast<std::size_t>(height) + 3u) / 4u;
    const std::size_t layers = static_cast<std::size_t>(depth);
    if (static_cast<std::size_t>(imageSize) != blocksX * blocksY * layers * fxt1::kBlockBytes) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (width == 0 || height == 0 || depth == 0) {
        return true;
    }
    const AstcVolumeUnpackLayout layout = astcVolumeUnpackLayout(
        impl_->state->pixelStore(), static_cast<std::size_t>(width),
        static_cast<std::size_t>(height), blocksX, blocksY, layers);
    auto [source, sourceOk] = impl_->resolveUnpackPBO(data, layout.extentBytes, 1);
    if (!sourceOk) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (source == nullptr) {
        return true;
    }
    std::vector<std::uint8_t> blocks;
    astcVolumeGatherBlocks(static_cast<const std::uint8_t*>(source), layout, blocksX, blocksY,
                           layers, blocks);
    const bool rgbOnly = fxt1RgbOnly(first->desc.internalFormat);
    std::vector<std::uint8_t> texels;
    if (!impl_->fxt1Decode(blocks.data(), blocks.size(), width, height, depth, rgbOnly, texels)) {
        texels.assign(static_cast<std::size_t>(width) * height * layers * 4u, 0u);
    }
    if (impl_->frameGraph != nullptr) {
        impl_->frameGraph->flushParallelEncodeBoundary();
    }
    // The level's copies take the region below and the Metal texture is made
    // again from them, as for TexSubImage*: their texels must be current.
    if (!impl_->materializeCubeFaceShadowsFromMetal(object)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    (void)impl_->refreshTextureColorShadowsFromMetal(object, level, level);
    if (!impl_->materializeTextureMipShadowFromMetal(
            object, level, Impl::TextureMipShadowMaterializeConsumer::TexSubImage)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const std::size_t levelBlocksX = (static_cast<std::size_t>(levelWidth) + 7u) / 8u;
    const std::size_t levelBlocksY = (static_cast<std::size_t>(levelHeight) + 3u) / 4u;
    for (std::size_t k = 0; k < layers; ++k) {
        GLTextureImageLevel* image =
            levelImage(cube ? zoffset + static_cast<GLint>(k) : 0);
        if (image == nullptr) {
            continue;
        }
        const std::size_t imageLayers = cube ? 1u : fxt1Layers(image->desc);
        const std::size_t layer = cube ? 0u : static_cast<std::size_t>(zoffset) + k;
        if (image->compressedData.size() !=
            fxt1::imageBytes(static_cast<std::size_t>(levelWidth),
                             static_cast<std::size_t>(levelHeight), imageLayers)) {
            image->compressedData = fxt1UnspecifiedBlocks(static_cast<std::size_t>(levelWidth),
                                                          static_cast<std::size_t>(levelHeight),
                                                          imageLayers);
        }
        fxt1CopyBlockRegion(blocks.data() + k * blocksX * blocksY * fxt1::kBlockBytes,
                            image->compressedData.data(), true, levelBlocksX, levelBlocksY,
                            static_cast<std::size_t>(xoffset) / 8u,
                            static_cast<std::size_t>(yoffset) / 4u, layer, blocksX, blocksY, 1u);
        const std::size_t levelBytes = static_cast<std::size_t>(levelWidth) * levelHeight *
                                       imageLayers * 4u;
        if (image->rgba8.size() < levelBytes) {
            image->rgba8.resize(levelBytes, 0u);
        }
        const std::size_t rowBytes = static_cast<std::size_t>(width) * 4u;
        for (GLsizei y = 0; y < height; ++y) {
            std::memcpy(image->rgba8.data() +
                            ((layer * levelHeight + static_cast<std::size_t>(yoffset + y)) *
                                 levelWidth +
                             static_cast<std::size_t>(xoffset)) *
                                4u,
                        texels.data() + (k * height + static_cast<std::size_t>(y)) * rowBytes,
                        rowBytes);
        }
        image->generatedMipLevel = false;
        image->rowsOrderFree = false;
        image->framebufferYFlipped = false;
        if (cube) {
            object.levels[level] = *image;
        }
    }
    impl_->finishLazyFboCanonicalClearTextureCpuShadowWrite(texture, "fxt1-compressed-sub-image");
    if (!impl_->replaceMetalTexture(object, texture)) {
        pushError(GL_OUT_OF_MEMORY);
        return false;
    }
    return true;
}

// GetCompressedTextureImage, GetCompressedTexImage and
// GetCompressedTextureSubImage on a level of an FXT1 format (section
// 8.11.4): the blocks of the region (the whole level when width is
// negative), image by image: the layers of an array texture, the faces of a
// cube map in their layer order, or the one face cubeFace names. Pushes the
// error and returns false when the region does not lie on whole blocks or an
// image it reads is not defined.
bool GLContext::fxt1CompressedBlocks(const GLTextureObject& object, GLint level, GLint cubeFace,
                                     GLint xoffset, GLint yoffset, GLint zoffset,
                                     GLsizei width, GLsizei height, GLsizei depth,
                                     std::vector<std::uint8_t>& blocks, GLsizei& regionWidth,
                                     GLsizei& regionHeight, std::size_t& rowBytes,
                                     std::size_t& rows, std::size_t& images) {
    const GLenum target = object.target != 0 ? object.target : object.desc.target;
    const bool cube = target == GL_TEXTURE_CUBE_MAP;
    const auto levelImage = [&](GLint image) -> const GLTextureImageLevel* {
        const auto& levels =
            cube ? object.cubeFaceLevels[static_cast<std::size_t>(image)] : object.levels;
        const auto it = levels.find(level);
        return (it != levels.end() && it->second.defined) ? &it->second : nullptr;
    };
    const GLint firstImage = cube ? (cubeFace >= 0 ? cubeFace : (width < 0 ? 0 : zoffset)) : 0;
    const GLTextureImageLevel* first = levelImage(std::clamp<GLint>(firstImage, 0, cube ? 5 : 0));
    if (first == nullptr) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const GLsizei levelWidth = std::max<GLsizei>(first->desc.width, 1);
    const GLsizei levelHeight = std::max<GLsizei>(first->desc.height, 1);
    const std::size_t levelLayers = cube ? 1u : fxt1Layers(first->desc);
    std::size_t imageCount = 0;
    if (width < 0) {
        xoffset = 0;
        yoffset = 0;
        zoffset = 0;
        width = levelWidth;
        height = levelHeight;
        imageCount = cube ? (cubeFace >= 0 ? 1u : 6u) : levelLayers;
    } else {
        // Section 8.11.4: the region of GetCompressedTextureSubImage lies on
        // whole blocks, or runs to the image's edge from offset 0.
        if ((xoffset % 8) != 0 || (yoffset % 4) != 0 ||
            ((width % 8) != 0 && !(xoffset == 0 && width == levelWidth)) ||
            ((height % 4) != 0 && !(yoffset == 0 && height == levelHeight))) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
        imageCount = static_cast<std::size_t>(std::max<GLsizei>(depth, 0));
    }
    const std::size_t blocksX = (static_cast<std::size_t>(width) + 7u) / 8u;
    const std::size_t blocksY = (static_cast<std::size_t>(height) + 3u) / 4u;
    const std::size_t levelBlocksX = (static_cast<std::size_t>(levelWidth) + 7u) / 8u;
    const std::size_t levelBlocksY = (static_cast<std::size_t>(levelHeight) + 3u) / 4u;
    blocks.assign(blocksX * blocksY * imageCount * fxt1::kBlockBytes, 0u);
    for (std::size_t k = 0; k < imageCount; ++k) {
        const GLint imageIndex =
            cube ? (cubeFace >= 0 ? cubeFace : zoffset + static_cast<GLint>(k)) : 0;
        const GLTextureImageLevel* image = levelImage(imageIndex);
        if (image == nullptr) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        const std::size_t imageLayers = cube ? 1u : fxt1Layers(image->desc);
        const std::size_t layer = cube ? 0u : static_cast<std::size_t>(zoffset) + k;
        std::vector<std::uint8_t> unspecified;
        const std::uint8_t* levelBlocks = image->compressedData.data();
        if (image->compressedData.size() !=
            fxt1::imageBytes(static_cast<std::size_t>(levelWidth),
                             static_cast<std::size_t>(levelHeight), imageLayers)) {
            unspecified = fxt1UnspecifiedBlocks(static_cast<std::size_t>(levelWidth),
                                                static_cast<std::size_t>(levelHeight),
                                                imageLayers);
            levelBlocks = unspecified.data();
        }
        fxt1CopyBlockRegion(levelBlocks, blocks.data() + k * blocksX * blocksY * fxt1::kBlockBytes,
                            false, levelBlocksX, levelBlocksY,
                            static_cast<std::size_t>(xoffset) / 8u,
                            static_cast<std::size_t>(yoffset) / 4u, layer, blocksX, blocksY, 1u);
    }
    regionWidth = width;
    regionHeight = height;
    rowBytes = blocksX * fxt1::kBlockBytes;
    rows = blocksY;
    images = imageCount;
    return true;
}
