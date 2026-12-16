// This file is textually included by GLContext.mm. Do not compile it directly.
// It contains GLContext texture-domain method definitions split out for navigation only.

#if defined(APPGL_GLCONTEXT_TEXTURE_CORE)
#include "GLContextTextureCore.inc.mm"
#elif defined(APPGL_GLCONTEXT_TEXTURE_SAMPLERS)
#include "GLContextTextureSamplers.inc.mm"
#elif defined(APPGL_GLCONTEXT_TEXTURE_BIND_IMAGE)
#include "GLContextTextureBindImage.inc.mm"
#elif defined(APPGL_GLCONTEXT_TEXTURE_COPY_VIEW_INVALIDATE)
#include "GLContextTextureCopyViewInvalidate.inc.mm"
#elif defined(APPGL_GLCONTEXT_TEXTURE_MULTIBIND)
#include "GLContextTextureMultibind.inc.mm"
#elif defined(APPGL_GLCONTEXT_TEXTURE_CLEAR)
bool GLContext::clearTexImage(GLuint texture, GLint level, GLenum format, GLenum type, const void* data) {
    auto* tex = impl_->objects->textures().get(texture);
    if (!tex) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // R4 — retarget a texture-view name onto the storage it aliases.
    GLint viewLayerBase = 0;
    GLint viewLayerCount = 0;
    if (tex->viewSourceTexture != 0 && level >= 0) {
        bool viewOutOfRange = false;
        auto* resolved = resolveTextureViewClearTarget_T(
            [&](GLuint n) { return impl_->objects->textures().get(n); },
            texture, tex, level, nullptr, viewOutOfRange,
            &viewLayerBase, &viewLayerCount);
        if (viewOutOfRange || resolved == nullptr) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        tex = resolved;
    }
    if (impl_->frameGraph != nullptr) {
        impl_->frameGraph->flushParallelEncodeBoundary();
        const bool materialized =
            impl_->frameGraph->materializePendingFboClearsForTexture(
                tex->metalTexture);
        if (materialized) {
            impl_->frameGraph->flushForReadback();
        }
    }
    auto ensureClearShadowBacking = [&](GLTextureImageLevel& img,
                                        GLint shadowLevel) -> bool {
        if (!isColorFormat(img.desc.internalFormat)) {
            std::size_t nativeBpp = 0;
            switch (img.desc.internalFormat) {
                case GL_DEPTH_COMPONENT16:
                case GL_DEPTH_COMPONENT:
                case GL_DEPTH_COMPONENT24:
                case GL_DEPTH_COMPONENT32:
                case GL_DEPTH_COMPONENT32F:
                case GL_DEPTH24_STENCIL8:
                    nativeBpp = 4u;
                    break;
                case GL_DEPTH32F_STENCIL8:
                    nativeBpp = 8u;
                    break;
                case GL_STENCIL_INDEX:
                case GL_STENCIL_INDEX8:
                    nativeBpp = 1u;
                    break;
                default:
                    break;
            }
            if (nativeBpp == 0u) {
                return true;
            }
            // R6: metalRenderbufferFormat() picks the actual Metal layout for
            // this internal format, and on Apple silicon GL_DEPTH24_STENCIL8
            // is backed by MTLPixelFormatDepth32Float_Stencil8 -> 8 bytes per
            // texel (GLContext.mm:13096 sets outBpp accordingly). The static
            // table above assumes 4. Trusting the table clobbered an already
            // populated 8-bpp native buffer and zero-filled the whole level,
            // destroying data glClearTexSubImage was never asked to touch.
            // An existing non-zero nativeBpp is the authority.
            if (img.nativeBpp != 0u) {
                nativeBpp = img.nativeBpp;
            }
            const std::size_t texelCount =
                static_cast<std::size_t>(std::max<GLsizei>(img.desc.width, 1)) *
                static_cast<std::size_t>(std::max<GLsizei>(img.desc.height, 1)) *
                static_cast<std::size_t>(std::max<GLsizei>(img.desc.depth, 1));
            const std::size_t requiredBytes = texelCount * nativeBpp;
            if (img.nativeBpp != nativeBpp) {
                img.nativeBpp = nativeBpp;
                img.nativeData.assign(requiredBytes, 0);
            } else if (img.nativeData.size() < requiredBytes) {
                img.nativeData.resize(requiredBytes, 0);
            }
            img.exactReadbackData.clear();
            img.exactReadbackBpp = 0;
            img.mipShadowEvicted = false;
            img.mipShadowEvictedRgba8Bytes = 0;
            img.mipShadowEvictedNativeBytes = 0;
            impl_->clearTextureLazyFboCanonicalClear(img);
            return true;
        }
        if (!isColorFormat(img.desc.internalFormat)) {
            return true;
        }
        const std::size_t rgba8Bytes =
            rgba8ByteCount(img.desc.width, img.desc.height, img.desc.depth);
        if (img.rgba8.size() >= rgba8Bytes ||
            (img.nativeBpp > 0 && !img.nativeData.empty())) {
            return true;
        }
        if (tex->metalTexture != nullptr) {
            impl_->markTextureMipShadowNeedsMetalMaterialize(*tex, img);
            if (!impl_->materializeTextureMipShadowFromMetal(
                    *tex,
                    shadowLevel,
                    Impl::TextureMipShadowMaterializeConsumer::ClearTex)) {
                return false;
            }
            if (img.rgba8.size() >= rgba8Bytes ||
                (img.nativeBpp > 0 && !img.nativeData.empty())) {
                return true;
            }
        }
        img.rgba8.assign(rgba8Bytes, 0);
        img.nativeData.clear();
        img.nativeBpp = 0;
        img.exactReadbackData.clear();
        img.exactReadbackBpp = 0;
        img.mipShadowEvicted = false;
        img.mipShadowEvictedRgba8Bytes = 0;
        img.mipShadowEvictedNativeBytes = 0;
        impl_->clearTextureLazyFboCanonicalClear(img);
        return true;
    };
    auto clearMultisampleColorRegionFromShadow =
        [&](GLTextureImageLevel& img,
            GLint clearLevel,
            GLint regionX,
            GLint regionY,
            GLint firstSlice,
            GLsizei sliceCount,
            GLsizei regionWidth,
            GLsizei regionHeight) -> bool {
            if (impl_->frameGraph == nullptr ||
                !isColorFormat(img.desc.internalFormat) ||
                Impl::isIntegerInternalFormat(img.desc.internalFormat) ||
                (tex->target != GL_TEXTURE_2D_MULTISAMPLE &&
                 tex->target != GL_TEXTURE_2D_MULTISAMPLE_ARRAY) ||
                regionWidth <= 0 || regionHeight <= 0 || sliceCount <= 0) {
                return false;
            }
            if (tex->metalTexture == nullptr &&
                !impl_->replaceMetalTexture(*tex, texture)) {
                return false;
            }
            if (tex->metalTexture == nullptr) {
                return false;
            }
            const GLsizei imageWidth =
                std::max<GLsizei>(img.desc.width, 1);
            const GLsizei imageHeight =
                std::max<GLsizei>(img.desc.height, 1);
            const GLsizei imageDepth =
                std::max<GLsizei>(img.desc.depth, 1);
            if (regionX < 0 || regionY < 0 ||
                firstSlice < 0 ||
                regionX + regionWidth > imageWidth ||
                regionY + regionHeight > imageHeight ||
                firstSlice + sliceCount > imageDepth) {
                return false;
            }
            const GLint metalRegionY =
                imageHeight - (regionY + regionHeight);
            const std::size_t required =
                rgba8ByteCount(imageWidth, imageHeight, imageDepth);
            if (img.rgba8.size() < required) {
                return false;
            }
            const std::size_t srcOffset =
                ((static_cast<std::size_t>(firstSlice) *
                  static_cast<std::size_t>(imageHeight) +
                  static_cast<std::size_t>(regionY)) *
                  static_cast<std::size_t>(imageWidth) +
                  static_cast<std::size_t>(regionX)) * 4u;
            if (srcOffset + 4u > img.rgba8.size()) {
                return false;
            }
            const float rgbaF[4] = {
                static_cast<float>(img.rgba8[srcOffset + 0]) / 255.0f,
                static_cast<float>(img.rgba8[srcOffset + 1]) / 255.0f,
                static_cast<float>(img.rgba8[srcOffset + 2]) / 255.0f,
                static_cast<float>(img.rgba8[srcOffset + 3]) / 255.0f,
            };
            for (GLsizei slice = 0; slice < sliceCount; ++slice) {
                if (!impl_->frameGraph->clearMultisampleTextureColorRegion(
                        tex->metalTexture,
                        static_cast<std::uint32_t>(
                            std::max<GLint>(clearLevel, 0)),
                        static_cast<std::uint32_t>(firstSlice + slice),
                        regionX,
                        metalRegionY,
                        regionWidth,
                        regionHeight,
                        rgbaF)) {
                    return false;
                }
            }
            return true;
        };
    // If level is -1, clear all defined levels to zero.
    if (level < 0) {
        for (auto& [lvl, img] : tex->levels) {
            if (img.defined) {
                if (!impl_->materializeTextureMipShadowFromMetal(
                        *tex,
                        lvl,
                        Impl::TextureMipShadowMaterializeConsumer::ClearTex)) {
                    pushError(GL_INVALID_OPERATION);
                    return false;
                }
                if (!ensureClearShadowBacking(img, lvl)) {
                    pushError(GL_INVALID_OPERATION);
                    return false;
                }
                img.generatedMipLevel = false;
                fillLevelWithClearValue_T(impl_.get(), *tex, img,
                                          0, 0, 0,
                                          img.desc.width, img.desc.height, img.desc.depth,
                                          format, type, data);
            }
        }
        tex->colorShadowAuthoritative = true;
        tex->depthStencilShadowAuthoritative = true;
        if (tex->target == GL_TEXTURE_2D_MULTISAMPLE ||
            tex->target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY) {
            bool wroteAllMsLevels = true;
            for (auto& [lvl, img] : tex->levels) {
                if (!img.defined ||
                    !isColorFormat(img.desc.internalFormat)) {
                    continue;
                }
                if (!clearMultisampleColorRegionFromShadow(
                        img, lvl,
                        0, 0, 0,
                        std::max<GLsizei>(img.desc.depth, 1),
                        img.desc.width,
                        img.desc.height)) {
                    wroteAllMsLevels = false;
                    break;
                }
            }
            if (wroteAllMsLevels) {
                impl_->markGpuResourceWrites({
                    {Impl::GpuResourceAccess::Kind::Texture,
                     texture,
                     kProducerClearWrite}
                });
                return true;
            }
        }
        if (tex->metalTexture != nullptr) {
            if (impl_->replaceMetalTexture(*tex, texture)) {
                impl_->finishLazyFboCanonicalClearTextureCpuShadowWrite(
                    texture, "clear-tex-image-all-levels");
            }
        }
        impl_->markGpuResourceWrites({
            {Impl::GpuResourceAccess::Kind::Texture,
             texture,
             kProducerClearWrite}
        });
        return true;
    }
    auto it = tex->levels.find(level);
    if (it == tex->levels.end() || !it->second.defined) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const GLenum internalFormat = it->second.desc.internalFormat;
    // GL 4.6 §8.20: ClearTexImage/ClearTexSubImage on a compressed texture
    // is INVALID_OPERATION. A generic GL_COMPRESSED_* request is stored
    // in an uncompressed format (see
    // appglGenericCompressedFallbackInternalFormat), so the stored format
    // alone answers "not compressed" for a texture the application asked to
    // have compressed — which is the texture CTS clear_tex_image.
    // negative_gl_clear_tex_and_sub_image_compressed_texture builds.
    if (isCompressedInternalFormat(internalFormat) ||
        isCompressedInternalFormat(it->second.desc.requestedInternalFormat) ||
        !clearTexFormatCompatible(internalFormat, format)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (impl_->frameGraph != nullptr) {
        impl_->frameGraph->flushParallelEncodeBoundary();
    }
    if (!impl_->materializeTextureMipShadowFromMetal(
            *tex,
            level,
            Impl::TextureMipShadowMaterializeConsumer::ClearTex)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (!ensureClearShadowBacking(it->second, level)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    it->second.generatedMipLevel = false;
    const GLsizei clearImageFullDepth = it->second.desc.depth;
    const GLint clearImageZBase = viewLayerCount > 0 ? viewLayerBase : 0;
    const GLsizei clearImageZCount = viewLayerCount > 0
        ? std::min<GLsizei>(
              viewLayerCount,
              std::max<GLsizei>(clearImageFullDepth - clearImageZBase, 0))
        : clearImageFullDepth;
    {
        fillLevelWithClearValue_T(impl_.get(), *tex, it->second,
                                0, 0, clearImageZBase,
                                it->second.desc.width,
                                it->second.desc.height,
                                clearImageZCount,
                                format, type, data);
    }
    // GL 4.6 core section 8.21: ClearTexImage is ClearTexSubImage of the
    // whole image, and a cube map is six slices in z, one per face. Each
    // face keeps its own CPU copy in cubeFaceLevels, which is what the Metal
    // cube map is made from and what GetTexImage reads (ClearTexSubImage
    // above routes its faces the same way); the level's copy cleared above
    // only mirrors the face specified last. Every face of the level takes
    // the clear, or the faces of the view's range for a view.
    if (tex->target == GL_TEXTURE_CUBE_MAP) {
        const GLint firstFace = viewLayerCount > 0 ? viewLayerBase : 0;
        const GLint endFace = viewLayerCount > 0
            ? std::min<GLint>(6, viewLayerBase + viewLayerCount)
            : 6;
        bool clearedFace = false;
        for (GLint f = std::max<GLint>(firstFace, 0); f < endFace; ++f) {
            auto& faceLevels = tex->cubeFaceLevels[static_cast<std::size_t>(f)];
            auto faceIt = faceLevels.find(level);
            if (faceIt == faceLevels.end() || !faceIt->second.defined) {
                continue;
            }
            GLTextureImageLevel& face = faceIt->second;
            if (!ensureClearShadowBacking(face, level)) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            face.generatedMipLevel = false;
            fillLevelWithClearValue_T(impl_.get(), *tex, face,
                                    0, 0, 0,
                                    face.desc.width, face.desc.height, 1,
                                    format, type, data);
            clearedFace = true;
        }
        if (clearedFace) {
            tex->cubeFaceShadowsAuthoritative = true;
        }
    }
    tex->colorShadowAuthoritative = true;
    if (!isColorFormat(internalFormat)) {
        tex->depthStencilShadowAuthoritative = true;
    }
    if (clearMultisampleColorRegionFromShadow(
            it->second,
            level,
            0, 0, clearImageZBase,
            clearImageZCount,
            it->second.desc.width,
            it->second.desc.height)) {
        impl_->markGpuResourceWrites({
            {Impl::GpuResourceAccess::Kind::Texture,
             texture,
             kProducerClearWrite}
        });
        return true;
    }
    if (tex->metalTexture != nullptr) {
        if (impl_->replaceMetalTexture(*tex, texture)) {
            impl_->finishLazyFboCanonicalClearTextureCpuShadowWrite(
                texture, "clear-tex-image");
        }
    }
    impl_->markGpuResourceWrites({
        {Impl::GpuResourceAccess::Kind::Texture,
         texture,
         kProducerClearWrite}
    });
    return true;
}

bool GLContext::clearTexSubImage(GLuint texture, GLint level,
                                 GLint xoffset, GLint yoffset, GLint zoffset,
                                 GLsizei width, GLsizei height, GLsizei depth,
                                 GLenum format, GLenum type, const void* data) {
    auto* tex = impl_->objects->textures().get(texture);
    if (!tex) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (width < 0 || height < 0 || depth < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // R4 — retarget a texture-view name onto the storage it aliases.
    const GLenum requestTarget = tex->target;
    if (tex->viewSourceTexture != 0 && level >= 0) {
        bool viewOutOfRange = false;
        auto* resolved = resolveTextureViewClearTarget_T(
            [&](GLuint n) { return impl_->objects->textures().get(n); },
            texture, tex, level, &zoffset, viewOutOfRange);
        if (viewOutOfRange || resolved == nullptr) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        tex = resolved;
    }
    auto it = tex->levels.find(level);
    if (it == tex->levels.end() || !it->second.defined) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const GLenum internalFormat = it->second.desc.internalFormat;
    // GL 4.6 §8.20: ClearTexImage/ClearTexSubImage on a compressed texture
    // is INVALID_OPERATION. A generic GL_COMPRESSED_* request is stored
    // in an uncompressed format (see
    // appglGenericCompressedFallbackInternalFormat), so the stored format
    // alone answers "not compressed" for a texture the application asked to
    // have compressed — which is the texture CTS clear_tex_image.
    // negative_gl_clear_tex_and_sub_image_compressed_texture builds.
    if (isCompressedInternalFormat(internalFormat) ||
        isCompressedInternalFormat(it->second.desc.requestedInternalFormat) ||
        !clearTexFormatCompatible(internalFormat, format)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // R3 — GL 4.6 §8.20: out-of-range region -> GL_INVALID_OPERATION.
    if (!clearTexSubRegionInRange(requestTarget != 0 ? requestTarget : tex->target,
                                  it->second,
                                  xoffset, yoffset, zoffset,
                                  width, height, depth)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // Zero-dimension sub-image is a validated no-op per GL spec.
    if (width == 0 || height == 0 || depth == 0) return true;
    // A clear of part of a level leaves texels of more than one value in
    // it, whose row order then matters (GLTextureImageLevel::rowsOrderFree).
    if (xoffset != 0 || yoffset != 0 || zoffset != 0 ||
        width != it->second.desc.width ||
        height != it->second.desc.height ||
        depth != it->second.desc.depth) {
        it->second.rowsOrderFree = false;
    }
    if (impl_->frameGraph != nullptr) {
        impl_->frameGraph->flushParallelEncodeBoundary();
        const bool materialized =
            impl_->frameGraph->materializePendingFboClearsForTexture(
                tex->metalTexture);
        if (materialized) {
            impl_->frameGraph->flushForReadback();
        }
    }
    auto ensureClearShadowBacking = [&](GLTextureImageLevel& img,
                                        GLint shadowLevel) -> bool {
        if (!isColorFormat(img.desc.internalFormat)) {
            std::size_t nativeBpp = 0;
            switch (img.desc.internalFormat) {
                case GL_DEPTH_COMPONENT16:
                case GL_DEPTH_COMPONENT:
                case GL_DEPTH_COMPONENT24:
                case GL_DEPTH_COMPONENT32:
                case GL_DEPTH_COMPONENT32F:
                case GL_DEPTH24_STENCIL8:
                    nativeBpp = 4u;
                    break;
                case GL_DEPTH32F_STENCIL8:
                    nativeBpp = 8u;
                    break;
                case GL_STENCIL_INDEX:
                case GL_STENCIL_INDEX8:
                    nativeBpp = 1u;
                    break;
                default:
                    break;
            }
            if (nativeBpp == 0u) {
                return true;
            }
            // R6: metalRenderbufferFormat() picks the actual Metal layout for
            // this internal format, and on Apple silicon GL_DEPTH24_STENCIL8
            // is backed by MTLPixelFormatDepth32Float_Stencil8 -> 8 bytes per
            // texel (GLContext.mm:13096 sets outBpp accordingly). The static
            // table above assumes 4. Trusting the table clobbered an already
            // populated 8-bpp native buffer and zero-filled the whole level,
            // destroying data glClearTexSubImage was never asked to touch.
            // An existing non-zero nativeBpp is the authority.
            if (img.nativeBpp != 0u) {
                nativeBpp = img.nativeBpp;
            }
            const std::size_t texelCount =
                static_cast<std::size_t>(std::max<GLsizei>(img.desc.width, 1)) *
                static_cast<std::size_t>(std::max<GLsizei>(img.desc.height, 1)) *
                static_cast<std::size_t>(std::max<GLsizei>(img.desc.depth, 1));
            const std::size_t requiredBytes = texelCount * nativeBpp;
            if (img.nativeBpp != nativeBpp) {
                img.nativeBpp = nativeBpp;
                img.nativeData.assign(requiredBytes, 0);
            } else if (img.nativeData.size() < requiredBytes) {
                img.nativeData.resize(requiredBytes, 0);
            }
            img.exactReadbackData.clear();
            img.exactReadbackBpp = 0;
            img.mipShadowEvicted = false;
            img.mipShadowEvictedRgba8Bytes = 0;
            img.mipShadowEvictedNativeBytes = 0;
            impl_->clearTextureLazyFboCanonicalClear(img);
            return true;
        }
        if (!isColorFormat(img.desc.internalFormat)) {
            return true;
        }
        const std::size_t rgba8Bytes =
            rgba8ByteCount(img.desc.width, img.desc.height, img.desc.depth);
        if (img.rgba8.size() >= rgba8Bytes ||
            (img.nativeBpp > 0 && !img.nativeData.empty())) {
            return true;
        }
        if (tex->metalTexture != nullptr) {
            impl_->markTextureMipShadowNeedsMetalMaterialize(*tex, img);
            if (!impl_->materializeTextureMipShadowFromMetal(
                    *tex,
                    shadowLevel,
                    Impl::TextureMipShadowMaterializeConsumer::ClearTex)) {
                return false;
            }
            if (img.rgba8.size() >= rgba8Bytes ||
                (img.nativeBpp > 0 && !img.nativeData.empty())) {
                return true;
            }
        }
        img.rgba8.assign(rgba8Bytes, 0);
        img.nativeData.clear();
        img.nativeBpp = 0;
        img.exactReadbackData.clear();
        img.exactReadbackBpp = 0;
        img.mipShadowEvicted = false;
        img.mipShadowEvictedRgba8Bytes = 0;
        img.mipShadowEvictedNativeBytes = 0;
        impl_->clearTextureLazyFboCanonicalClear(img);
        return true;
    };
    auto clearMultisampleColorRegionFromShadow =
        [&](GLTextureImageLevel& img,
            GLint clearLevel,
            GLint regionX,
            GLint regionY,
            GLint firstSlice,
            GLsizei sliceCount,
            GLsizei regionWidth,
            GLsizei regionHeight) -> bool {
            if (impl_->frameGraph == nullptr ||
                !isColorFormat(img.desc.internalFormat) ||
                Impl::isIntegerInternalFormat(img.desc.internalFormat) ||
                (tex->target != GL_TEXTURE_2D_MULTISAMPLE &&
                 tex->target != GL_TEXTURE_2D_MULTISAMPLE_ARRAY) ||
                regionWidth <= 0 || regionHeight <= 0 || sliceCount <= 0) {
                return false;
            }
            if (tex->metalTexture == nullptr &&
                !impl_->replaceMetalTexture(*tex, texture)) {
                return false;
            }
            if (tex->metalTexture == nullptr) {
                return false;
            }
            const GLsizei imageWidth =
                std::max<GLsizei>(img.desc.width, 1);
            const GLsizei imageHeight =
                std::max<GLsizei>(img.desc.height, 1);
            const GLsizei imageDepth =
                std::max<GLsizei>(img.desc.depth, 1);
            if (regionX < 0 || regionY < 0 ||
                firstSlice < 0 ||
                regionX + regionWidth > imageWidth ||
                regionY + regionHeight > imageHeight ||
                firstSlice + sliceCount > imageDepth) {
                return false;
            }
            const GLint metalRegionY =
                imageHeight - (regionY + regionHeight);
            const std::size_t required =
                rgba8ByteCount(imageWidth, imageHeight, imageDepth);
            if (img.rgba8.size() < required) {
                return false;
            }
            const std::size_t srcOffset =
                ((static_cast<std::size_t>(firstSlice) *
                  static_cast<std::size_t>(imageHeight) +
                  static_cast<std::size_t>(regionY)) *
                  static_cast<std::size_t>(imageWidth) +
                  static_cast<std::size_t>(regionX)) * 4u;
            if (srcOffset + 4u > img.rgba8.size()) {
                return false;
            }
            const float rgbaF[4] = {
                static_cast<float>(img.rgba8[srcOffset + 0]) / 255.0f,
                static_cast<float>(img.rgba8[srcOffset + 1]) / 255.0f,
                static_cast<float>(img.rgba8[srcOffset + 2]) / 255.0f,
                static_cast<float>(img.rgba8[srcOffset + 3]) / 255.0f,
            };
            for (GLsizei slice = 0; slice < sliceCount; ++slice) {
                if (!impl_->frameGraph->clearMultisampleTextureColorRegion(
                        tex->metalTexture,
                        static_cast<std::uint32_t>(
                            std::max<GLint>(clearLevel, 0)),
                        static_cast<std::uint32_t>(firstSlice + slice),
                        regionX,
                        metalRegionY,
                        regionWidth,
                        regionHeight,
                        rgbaF)) {
                    return false;
                }
            }
            return true;
        };
    if (!impl_->materializeTextureMipShadowFromMetal(
            *tex,
            level,
            Impl::TextureMipShadowMaterializeConsumer::ClearTex)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // R5 — a cube map keeps one CPU shadow per face in `cubeFaceLevels`, and
    // that is what replaceMetalTexture uploads (GLContext.mm:14820-14828) and
    // what the copy paths read (GLContextTextureCopyViewInvalidate.inc.mm:459).
    // `levels[level]` is only a mirror of the *last* face uploaded, and its
    // desc.depth is 1. Clearing through it wrote the six faces on top of each
    // other into a one-slice buffer and never reached the sampled storage
    // (measured: all six probes read 0,0,0 while six clears reported success).
    // GL 4.6 §8.20 addresses cube faces through zoffset in the order
    // +X, -X, +Y, -Y, +Z, -Z.
    std::vector<std::pair<GLTextureImageLevel*, GLint>> targets;
    if (tex->target == GL_TEXTURE_CUBE_MAP) {
        for (GLint f = zoffset; f < zoffset + depth; ++f) {
            if (f < 0 || f >= 6) continue;
            auto& faceLevels = tex->cubeFaceLevels[static_cast<std::size_t>(f)];
            auto faceIt = faceLevels.find(level);
            if (faceIt != faceLevels.end() && faceIt->second.defined) {
                targets.emplace_back(&faceIt->second, 0);
            }
        }
    }
    const bool cubeFaceRouted = !targets.empty();
    if (!cubeFaceRouted) {
        targets.emplace_back(&it->second, zoffset);
    }
    for (auto& [img, zOrigin] : targets) {
        if (!ensureClearShadowBacking(*img, level)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        img->generatedMipLevel = false;
        fillLevelWithClearValue_T(impl_.get(), *tex, *img,
                                xoffset, yoffset, zOrigin,
                                width, height,
                                cubeFaceRouted ? 1 : depth,
                                format, type, data);
    }
    if (cubeFaceRouted) {
        tex->cubeFaceShadowsAuthoritative = true;
    }
    tex->colorShadowAuthoritative = true;
    if (!isColorFormat(internalFormat)) {
        tex->depthStencilShadowAuthoritative = true;
    }
    if (!cubeFaceRouted &&
        !targets.empty() &&
        clearMultisampleColorRegionFromShadow(
            *targets.front().first,
            level,
            xoffset,
            yoffset,
            targets.front().second,
            depth,
            width,
            height)) {
        impl_->markGpuResourceWrites({
            {Impl::GpuResourceAccess::Kind::Texture,
             texture,
             kProducerClearWrite}
        });
        return true;
    }
    if (tex->metalTexture != nullptr) {
        if (impl_->replaceMetalTexture(*tex, texture)) {
            impl_->finishLazyFboCanonicalClearTextureCpuShadowWrite(
                texture, "clear-tex-sub-image");
        }
    }
    impl_->markGpuResourceWrites({
        {Impl::GpuResourceAccess::Kind::Texture,
         texture,
         kProducerClearWrite}
    });
    return true;
}

#elif defined(APPGL_GLCONTEXT_TEXTURE_CREATE)
bool GLContext::createTextures(GLenum target, GLsizei n, GLuint* textures) {
    // GL 4.5 §8.1: target must be one of the allowed texture-object
    // target enums. CTS `direct_state_access.textures_creation_errors`
    // plants an invalid target and expects INVALID_ENUM.
    switch (target) {
        case GL_TEXTURE_1D: case GL_TEXTURE_2D: case GL_TEXTURE_3D:
        case GL_TEXTURE_1D_ARRAY: case GL_TEXTURE_2D_ARRAY:
        case GL_TEXTURE_RECTANGLE: case GL_TEXTURE_BUFFER:
        case GL_TEXTURE_CUBE_MAP: case GL_TEXTURE_CUBE_MAP_ARRAY:
        case GL_TEXTURE_2D_MULTISAMPLE:
        case GL_TEXTURE_2D_MULTISAMPLE_ARRAY:
            break;
        default:
            pushError(GL_INVALID_ENUM);
            return false;
    }
    if (n < 0) { pushError(GL_INVALID_VALUE); return false; }
    for (GLsizei i = 0; i < n; ++i) {
        textures[i] = impl_->objects->textures().reserveName();
        // DSA textures know their target from creation and are immediately usable.
        auto* obj = impl_->objects->textures().get(textures[i]);
        if (obj) {
            appglApplyInitialTextureParametersForTarget(obj->params, target);
            obj->target = target;
            obj->instantiated = true;
        }
    }
    return true;
}

bool GLContext::createSamplers(GLsizei n, GLuint* samplers) {
    if (n < 0) { pushError(GL_INVALID_VALUE); return false; }
    // DSA createSamplers immediately allocates an object — `instantiated`
    // must be true so glSamplerParameter / glGetSamplerParameter don't
    // raise GL_INVALID_OPERATION (unlike glGenSamplers which only reserves
    // the name and requires a subsequent glBindSampler to materialise).
    for (GLsizei i = 0; i < n; ++i) {
        samplers[i] = impl_->objects->samplers().reserveName();
        if (auto* obj = impl_->objects->samplers().get(samplers[i])) {
            obj->instantiated = true;
        }
    }
    return true;
}

#elif defined(APPGL_GLCONTEXT_TEXTURE_DSA)
bool GLContext::textureStorage1D(GLuint texture, GLsizei levels, GLenum internalformat, GLsizei width) {
    DSA_TEX_WRAP(texture, {
        if (!targetIsValidForTexStorage1D(_target)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        if (levels > log2Floor(width) + 1) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        bool ok = texStorage(GL_TEXTURE_1D, levels, internalformat, width, 1, 1);
        return ok;
    })
}

bool GLContext::textureStorage2D(GLuint texture, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height) {
    DSA_TEX_WRAP(texture, {
        if (!targetIsValidForTexStorage2D(_target)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        // TEXTURE_1D_ARRAY uses height as layer-count — levels limit
        // is log2(width)+1 only. Other 2D targets use log2(max(w,h))+1.
        const GLsizei maxDim = (_target == GL_TEXTURE_1D_ARRAY)
            ? width : std::max(width, height);
        if (levels > log2Floor(maxDim) + 1) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        bool ok = texStorage(_target, levels, internalformat, width, height, 1);
        return ok;
    })
}

bool GLContext::textureStorage3D(GLuint texture, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth) {
    DSA_TEX_WRAP(texture, {
        if (!targetIsValidForTexStorage3D(_target)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        // TEXTURE_2D_ARRAY/CUBE_MAP_ARRAY treat depth as layers —
        // level limit is log2(max(w,h))+1. TEXTURE_3D uses
        // log2(max(w,h,d))+1.
        const GLsizei maxDim = (_target == GL_TEXTURE_3D)
            ? std::max({width, height, depth})
            : std::max(width, height);
        if (levels > log2Floor(maxDim) + 1) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        bool ok = texStorage(_target, levels, internalformat, width, height, depth);
        return ok;
    })
}

bool GLContext::textureStorage2DMultisample(GLuint texture, GLsizei samples, GLenum internalformat, GLsizei width, GLsizei height, GLboolean fixedsamplelocations) {
    DSA_TEX_WRAP(texture, {
        if (!targetIsValidForTexStorage2DMultisample(_target)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        bool ok = texStorageMultisample(_target, samples, internalformat, width, height, 1, fixedsamplelocations);
        return ok;
    })
}

bool GLContext::textureStorage3DMultisample(GLuint texture, GLsizei samples, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth, GLboolean fixedsamplelocations) {
    DSA_TEX_WRAP(texture, {
        if (!targetIsValidForTexStorage3DMultisample(_target)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        bool ok = texStorageMultisample(GL_TEXTURE_2D_MULTISAMPLE_ARRAY, samples, internalformat, width, height, depth, fixedsamplelocations);
        return ok;
    })
}

bool GLContext::textureSubImage1D(GLuint texture, GLint level, GLint xoffset, GLsizei width, GLenum format, GLenum type, const void* pixels) {
    DSA_TEX_WRAP(texture, {
        bool ok = texSubImage(GL_TEXTURE_1D, level, xoffset, 0, 0, width, 1, 1, format, type, pixels);
        return ok;
    })
}

bool GLContext::textureSubImage2D(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const void* pixels) {
    DSA_TEX_WRAP(texture, {
        bool ok = texSubImage(_target, level, xoffset, yoffset, 0, width, height, 1, format, type, pixels);
        return ok;
    })
}

bool GLContext::textureSubImage3D(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLenum type, const void* pixels) {
    DSA_TEX_WRAP(texture, {
        if (!targetIsValidForTextureSubImage3D(_target)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        if (_target == GL_TEXTURE_CUBE_MAP) {
            // GL 4.6 core section 8.6 and table 8.15: TextureSubImage3D
            // takes a cube map texture. zoffset is then the first face, in
            // the layer order of table 9.3, and depth the number of
            // successive faces. The texture must be cube complete, and the
            // faces must lie within the six (equation 8.6 with a depth of
            // six).
            if ((_obj->cubeFacesDefined & 0x3F) != 0x3F) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            if (zoffset < 0 || depth < 0 || zoffset > 6 ||
                depth > 6 - zoffset) {
                pushError(GL_INVALID_VALUE);
                return false;
            }
            if (depth == 0) {
                // Nothing is written; the other arguments are checked as
                // for one face.
                return texSubImage(
                    static_cast<GLenum>(GL_TEXTURE_CUBE_MAP_POSITIVE_X +
                                        std::min<GLint>(zoffset, 5)),
                    level, xoffset, yoffset, 0, width, height, 0,
                    format, type, pixels);
            }
            // Each face is written as the two-dimensional image it is. Its
            // source is where the three-dimensional image layout of section
            // 8.5, which section 8.6 applies to this command, places image
            // k of the region: UNPACK_SKIP_IMAGES plus k image strides from
            // the start, an image stride being UNPACK_IMAGE_HEIGHT rows, or
            // the region's height when that is zero. The skipped images are
            // counted here, so the per-face writes run with
            // UNPACK_SKIP_IMAGES at zero and its value is put back
            // afterwards.
            const GLPixelStoreState store = impl_->state->pixelStore();
            const std::size_t groupBytes = bytesPerPixel(format, type);
            const std::size_t rowPixels = static_cast<std::size_t>(
                store.unpackRowLength > 0 ? store.unpackRowLength
                                          : std::max<GLsizei>(width, 0));
            const std::size_t imageRows = static_cast<std::size_t>(
                store.unpackImageHeight > 0 ? store.unpackImageHeight
                                            : std::max<GLsizei>(height, 0));
            const std::size_t imageStride =
                alignByteCount(rowPixels * groupBytes, store.unpackAlignment) *
                imageRows;
            const std::size_t skipImages = static_cast<std::size_t>(
                std::max<GLint>(store.unpackSkipImages, 0));
            const bool unpackBufferBound =
                impl_->state->boundBuffer(GL_PIXEL_UNPACK_BUFFER) != 0;
            const auto faceSource = [&](GLsizei k) -> const void* {
                if (pixels == nullptr && !unpackBufferBound) {
                    return nullptr;
                }
                return reinterpret_cast<const void*>(
                    reinterpret_cast<std::uintptr_t>(pixels) +
                    (skipImages + static_cast<std::size_t>(k)) * imageStride);
            };
            if (unpackBufferBound && groupBytes > 0) {
                // The last face's source must lie in the buffer before any
                // face is written: the command has no effect when it fails.
                const std::size_t typeBytes = isPackedPixelType(type)
                    ? groupBytes : bytesPerComponent(type);
                const bool lastFaceInBuffer =
                    impl_->resolveUnpackPBO(
                        faceSource(depth - 1),
                        static_cast<std::size_t>(width) *
                            static_cast<std::size_t>(height) * groupBytes,
                        typeBytes > 0 ? typeBytes : 1).second;
                if (!lastFaceInBuffer) {
                    pushError(GL_INVALID_OPERATION);
                    return false;
                }
            }
            if (store.unpackSkipImages != 0) {
                impl_->state->setPixelStore(GL_UNPACK_SKIP_IMAGES, 0);
            }
            bool facesWritten = true;
            for (GLsizei k = 0; k < depth && facesWritten; ++k) {
                facesWritten = texSubImage(
                    static_cast<GLenum>(GL_TEXTURE_CUBE_MAP_POSITIVE_X +
                                        zoffset + k),
                    level, xoffset, yoffset, 0, width, height, 1,
                    format, type, faceSource(k));
            }
            if (store.unpackSkipImages != 0) {
                impl_->state->setPixelStore(GL_UNPACK_SKIP_IMAGES,
                                            store.unpackSkipImages);
            }
            return facesWritten;
        }
        bool ok = texSubImage(_target, level, xoffset, yoffset, zoffset, width, height, depth, format, type, pixels);
        return ok;
    })
}

bool GLContext::textureBuffer(GLuint texture, GLenum internalformat, GLuint buffer) {
    DSA_TEX_WRAP(texture, {
        // GL 4.6 §8.9: texture's effective target must be GL_TEXTURE_BUFFER.
        if (_target != GL_TEXTURE_BUFFER) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        // GL 4.6 section 8.9: internalformat must be a buffer-texture
        // format, the same table TexBuffer decides with.
        if (!isBufferTextureInternalFormat(internalformat)) {
            pushError(GL_INVALID_ENUM);
            return false;
        }
        // GL 4.6 §8.9: if `buffer` is non-zero and doesn't name an
        // existing buffer, raise GL_INVALID_OPERATION.
        auto* bufObj = impl_->objects->buffers().get(buffer);
        if (buffer != 0 && bufObj == nullptr) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        GLsizeiptr bufSize = bufObj ? bufObj->size : 0;
        // GL 4.6 §8.9: a zero buffer detaches any buffer object and resets
        // the offset and size to zero.
        if (buffer == 0) {
            return texBufferRange(GL_TEXTURE_BUFFER, internalformat, 0, 0, 0, true);
        }
        bool ok = texBufferRange(GL_TEXTURE_BUFFER, internalformat, buffer, 0, bufSize, true);
        return ok;
    })
}

bool GLContext::textureBufferRange(GLuint texture, GLenum internalformat, GLuint buffer, GLintptr offset, GLsizeiptr size) {
    DSA_TEX_WRAP(texture, {
        if (_target != GL_TEXTURE_BUFFER) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        if (!isBufferTextureInternalFormat(internalformat)) {
            pushError(GL_INVALID_ENUM);
            return false;
        }
        auto* bufObj = impl_->objects->buffers().get(buffer);
        if (buffer != 0 && bufObj == nullptr) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        // GL 4.6 §8.9: a zero buffer detaches any buffer object; offset
        // and size are ignored (no error from them) and reset to zero.
        if (buffer == 0) {
            return texBufferRange(GL_TEXTURE_BUFFER, internalformat, 0, 0, 0, false);
        }
        // GL 4.6 §8.9 additional constraints on offset / size:
        //   - offset < 0 → INVALID_VALUE
        //   - size ≤ 0 → INVALID_VALUE
        //   - offset is not a multiple of
        //     TEXTURE_BUFFER_OFFSET_ALIGNMENT → INVALID_VALUE
        //   - offset + size > buffer size → INVALID_VALUE
        if (offset < 0 || size <= 0) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
        if (bufObj != nullptr) {
            GLint64 alignment = 16;
            if (impl_->capabilities != nullptr) {
                impl_->capabilities->queryInteger64(
                    GL_TEXTURE_BUFFER_OFFSET_ALIGNMENT, &alignment);
            }
            if ((offset % alignment) != 0) {
                pushError(GL_INVALID_VALUE);
                return false;
            }
            if (offset + size > bufObj->size) {
                pushError(GL_INVALID_VALUE);
                return false;
            }
        }
        bool ok = texBufferRange(GL_TEXTURE_BUFFER, internalformat, buffer, offset, size, false);
        return ok;
    })
}

bool GLContext::compressedTextureSubImage1D(GLuint texture, GLint level, GLint xoffset, GLsizei width, GLenum format, GLsizei imageSize, const void* data) {
    auto* obj = impl_->objects->textures().get(texture);
    if (!obj) { pushError(GL_INVALID_OPERATION); return false; }
    // 3DFX_texture_compression_FXT1: INVALID_ENUM for an FXT1 format.
    if (fxt1FormatAccepted(format)) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    (void)level; (void)xoffset; (void)width; (void)format; (void)imageSize; (void)data;
    warnBypassOnce("compressedTextureSubImage1D", texture);
    // Accepted — compressed sub-image upload deferred to Metal texture instantiation.
    return true;
}

bool GLContext::compressedTextureSubImage2D(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLsizei imageSize, const void* data) {
    auto* obj = impl_->objects->textures().get(texture);
    if (!obj) { pushError(GL_INVALID_OPERATION); return false; }
    // 3DFX_texture_compression_FXT1: the region's blocks are decoded on the
    // GPU (GLContextTextureFxt1.inc.mm).
    if (fxt1FormatAccepted(obj->desc.internalFormat)) {
        return fxt1CompressedSubImage(*obj, texture, level, xoffset, yoffset, 0, width, height,
                                      1, format, imageSize, data, 2);
    }
    if (level < 0 || xoffset < 0 || yoffset < 0 ||
        width < 0 || height < 0 || imageSize < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (width == 0 || height == 0) {
        return true;
    }
    const GLenum effectiveTarget = obj->target != 0 ? obj->target : obj->desc.target;
    if (effectiveTarget != GL_TEXTURE_2D &&
        effectiveTarget != GL_TEXTURE_1D_ARRAY &&
        effectiveTarget != GL_TEXTURE_RECTANGLE) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (!isCompressedInternalFormat(obj->desc.internalFormat)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const CompressedBlockInfo block =
        compressedBlockInfoForInternalFormat(obj->desc.internalFormat);
    const CompressedBlockInfo uploadBlock =
        compressedBlockInfoForInternalFormat(format);
    if (block.bytes == 0 || block.width == 0 || block.height == 0 ||
        uploadBlock.bytes == 0 || uploadBlock.width == 0 ||
        uploadBlock.height == 0) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    if (uploadBlock.width != block.width ||
        uploadBlock.height != block.height ||
        uploadBlock.bytes != block.bytes) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // GL 4.6 §8.7: "INVALID_OPERATION is generated if format does not match
    // the internal format of the texture image being modified." The block
    // geometry comparison above is necessary but not sufficient — two
    // distinct S3TC enums can share a 4x4x8 block, so
    // GL_COMPRESSED_RGB_S3TC_DXT1_EXT slipped into a
    // GL_COMPRESSED_RGBA_S3TC_DXT1_EXT texture without an error.
    // `texturing@s3tc-errors` line 372 asserts exactly that case (it is the
    // one of the test's four format iterations the geometry check missed).
    if (format != obj->desc.internalFormat) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    auto levelIt = obj->levels.find(level);
    if (levelIt == obj->levels.end() || !levelIt->second.defined) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    GLTextureImageLevel& image = levelIt->second;
    const GLsizei texW = std::max<GLsizei>(
        image.desc.width > 0 ? image.desc.width :
            glMipDimensionAtLevel(std::max<GLsizei>(obj->desc.width, 1), level),
        1);
    const GLsizei texH = std::max<GLsizei>(
        image.desc.height > 0 ? image.desc.height :
            glMipDimensionAtLevel(std::max<GLsizei>(obj->desc.height, 1), level),
        1);
    if (xoffset + width > texW || yoffset + height > texH) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    const NSUInteger blockW = block.width;
    const NSUInteger blockH = block.height;
    const NSUInteger blockBytes = block.bytes;
    if ((static_cast<NSUInteger>(xoffset) % blockW) != 0 ||
        (static_cast<NSUInteger>(yoffset) % blockH) != 0) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const bool widthAligned =
        (static_cast<NSUInteger>(width) % blockW) == 0 ||
        (xoffset + width) == texW;
    const bool heightAligned =
        (static_cast<NSUInteger>(height) % blockH) == 0 ||
        (yoffset + height) == texH;
    if (!widthAligned || !heightAligned) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const NSUInteger blockX0 = static_cast<NSUInteger>(xoffset) / blockW;
    const NSUInteger blockY0 = static_cast<NSUInteger>(yoffset) / blockH;
    const NSUInteger blockX1 = ceilDivBlocks(
        static_cast<NSUInteger>(xoffset + width), blockW);
    const NSUInteger blockY1 = ceilDivBlocks(
        static_cast<NSUInteger>(yoffset + height), blockH);
    const NSUInteger subBlocksX = blockX1 > blockX0 ? blockX1 - blockX0 : 0u;
    const NSUInteger subBlocksY = blockY1 > blockY0 ? blockY1 - blockY0 : 0u;
    const NSUInteger tightRowBytes = subBlocksX * blockBytes;
    const NSUInteger tightImageBytes = tightRowBytes * subBlocksY;
    if (static_cast<NSUInteger>(imageSize) < tightImageBytes) {
        return true;
    }
    // R1.0-c item #19 — GL 4.6 §8.5: with GL_PIXEL_UNPACK_BUFFER bound,
    // `data` is a BYTE OFFSET into the bound buffer, not a client pointer,
    // and offset 0 is legal. Dereferencing it directly segfaults; the crash
    // was latent until glCompressedTexSubImage2D/3D started routing here
    // (`ext_texture_array@compressed texsubimage pbo` reproduces it).
    {
        auto [resolvedData, pboOk] = impl_->resolveUnpackPBO(
            data, static_cast<std::size_t>(std::max<GLsizei>(imageSize, 0)), 1);
        if (!pboOk) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        data = resolvedData;
    }
    if (data == nullptr) {
        return true;
    }

    const GLPixelStoreState& store = impl_->state->pixelStore();
    const NSUInteger layoutBlockW = store.unpackCompressedBlockWidth > 0
        ? static_cast<NSUInteger>(store.unpackCompressedBlockWidth)
        : blockW;
    const NSUInteger layoutBlockH = store.unpackCompressedBlockHeight > 0
        ? static_cast<NSUInteger>(store.unpackCompressedBlockHeight)
        : blockH;
    const NSUInteger layoutBlockBytes = store.unpackCompressedBlockSize > 0
        ? static_cast<NSUInteger>(store.unpackCompressedBlockSize)
        : blockBytes;
    if (layoutBlockW == 0 || layoutBlockH == 0 || layoutBlockBytes == 0) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const NSUInteger srcWidth = static_cast<NSUInteger>(
        store.unpackRowLength > 0 ? store.unpackRowLength : width);
    const NSUInteger srcBlocksX = ceilDivBlocks(srcWidth, layoutBlockW);
    const NSUInteger srcRowBytes = srcBlocksX * layoutBlockBytes;
    const NSUInteger skipBlockX =
        static_cast<NSUInteger>(store.unpackSkipPixels) / layoutBlockW;
    const NSUInteger skipBlockY =
        static_cast<NSUInteger>(store.unpackSkipRows) / layoutBlockH;
    const NSUInteger srcStart =
        skipBlockY * srcRowBytes + skipBlockX * layoutBlockBytes;
    const NSUInteger srcNeeded = srcStart +
        (subBlocksY > 0 ? (subBlocksY - 1u) * srcRowBytes + tightRowBytes : 0u);
    if (srcNeeded > static_cast<NSUInteger>(imageSize) ||
        srcRowBytes < tightRowBytes) {
        return true;
    }

    const NSUInteger texBlocksX =
        ceilDivBlocks(static_cast<NSUInteger>(texW), blockW);
    const NSUInteger texBlocksY =
        ceilDivBlocks(static_cast<NSUInteger>(texH), blockH);
    const NSUInteger dstRowBytes = texBlocksX * blockBytes;
    const NSUInteger dstImageBytes = dstRowBytes * texBlocksY;
    if (image.compressedData.size() < dstImageBytes) {
        image.compressedData.resize(dstImageBytes, 0);
    }
    image.desc.internalFormat = obj->desc.internalFormat;
    image.mipShadowEvicted = false;
    image.mipShadowEvictedRgba8Bytes = 0;
    image.mipShadowEvictedNativeBytes = 0;
    impl_->clearTextureLazyFboCanonicalClear(image);
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    for (NSUInteger row = 0; row < subBlocksY; ++row) {
        const NSUInteger srcOffset = srcStart + row * srcRowBytes;
        const NSUInteger dstOffset =
            (blockY0 + row) * dstRowBytes + blockX0 * blockBytes;
        std::memcpy(image.compressedData.data() + dstOffset,
                    bytes + srcOffset,
                    tightRowBytes);
    }
    image.framebufferYFlipped = false;

    // A texture whose images hold these blocks or nothing samples them from
    // a Metal texture of the format's block pixel format.
    (void)impl_->adoptCompressedBlockStorage(*obj, texture);
    id<MTLTexture> metalTex = (__bridge id<MTLTexture>)obj->metalTexture;
    if (metalTex != nil && impl_->capabilities != nullptr) {
        auto fmtCap = impl_->capabilities->format(obj->desc.internalFormat);
        const MTLPixelFormat expectedFormat =
            fmtCap.has_value()
                ? static_cast<MTLPixelFormat>(fmtCap->metalPixelFormat)
                : MTLPixelFormatInvalid;
        if (expectedFormat != MTLPixelFormatInvalid &&
            metalTex.pixelFormat == expectedFormat &&
            static_cast<NSUInteger>(level) <
                nonZeroMipLevelCount(metalTex.mipmapLevelCount)) {
            const NSUInteger mipLevel = static_cast<NSUInteger>(level);
            const NSUInteger mipW = mipDimensionAtLevel(metalTex.width, mipLevel);
            const NSUInteger mipH = mipDimensionAtLevel(metalTex.height, mipLevel);
            MTLRegion region = MTLRegionMake2D(
                static_cast<NSUInteger>(xoffset),
                static_cast<NSUInteger>(yoffset),
                std::min<NSUInteger>(static_cast<NSUInteger>(width),
                    mipW > static_cast<NSUInteger>(xoffset)
                        ? mipW - static_cast<NSUInteger>(xoffset) : 0u),
                std::min<NSUInteger>(static_cast<NSUInteger>(height),
                    mipH > static_cast<NSUInteger>(yoffset)
                        ? mipH - static_cast<NSUInteger>(yoffset) : 0u));
            if (region.size.width != 0 && region.size.height != 0) {
                [metalTex replaceRegion:region
                            mipmapLevel:mipLevel
                              withBytes:bytes + srcStart
                            bytesPerRow:srcRowBytes];
                if (obj->metalSwizzledView != nullptr) {
                    obj->swizzleDirty = true;
                }
            }
        }
    }
    return true;
}

// GL 4.6 core section 8.7 with table 8.15: a compressed sub-image of a cube
// map, given by CompressedTexSubImage2D with a face target or by
// CompressedTextureSubImage3D, whose zoffset is then the first face and depth
// the number of faces. A cube map keeps each face's image and blocks in the
// face's own record (cubeFaceLevels); the faces' blocks are written there.
bool GLContext::compressedCubeFacesSubImage(GLTextureObject& object, GLint level,
                                            GLint xoffset, GLint yoffset, GLint zoffset,
                                            GLsizei width, GLsizei height, GLsizei depth,
                                            GLenum format, GLsizei imageSize,
                                            const void* data) {
    if (zoffset + depth > 6) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (!isCompressedInternalFormat(object.desc.internalFormat)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const CompressedBlockInfo block =
        compressedBlockInfoForInternalFormat(object.desc.internalFormat);
    const CompressedBlockInfo uploadBlock =
        compressedBlockInfoForInternalFormat(format);
    if (block.bytes == 0 || block.width == 0 || block.height == 0 ||
        uploadBlock.bytes == 0 || uploadBlock.width == 0 ||
        uploadBlock.height == 0) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    // As for the other targets: the format names the internal format of the
    // image being modified.
    if (format != object.desc.internalFormat) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    std::array<GLTextureImageLevel*, 6> faces{};
    for (GLint face = zoffset; face < zoffset + depth; ++face) {
        auto& faceLevels = object.cubeFaceLevels[static_cast<std::size_t>(face)];
        auto it = faceLevels.find(level);
        if (it == faceLevels.end() || !it->second.defined) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        faces[static_cast<std::size_t>(face)] = &it->second;
    }
    const GLTextureImageLevel& first = *faces[static_cast<std::size_t>(zoffset)];
    const GLsizei texW = std::max<GLsizei>(
        first.desc.width > 0 ? first.desc.width :
            glMipDimensionAtLevel(std::max<GLsizei>(object.desc.width, 1), level), 1);
    const GLsizei texH = std::max<GLsizei>(
        first.desc.height > 0 ? first.desc.height :
            glMipDimensionAtLevel(std::max<GLsizei>(object.desc.height, 1), level), 1);
    if (xoffset + width > texW || yoffset + height > texH) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    const NSUInteger blockW = block.width;
    const NSUInteger blockH = block.height;
    const NSUInteger blockBytes = block.bytes;
    if ((static_cast<NSUInteger>(xoffset) % blockW) != 0 ||
        (static_cast<NSUInteger>(yoffset) % blockH) != 0 ||
        ((static_cast<NSUInteger>(width) % blockW) != 0 && xoffset + width != texW) ||
        ((static_cast<NSUInteger>(height) % blockH) != 0 && yoffset + height != texH)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const NSUInteger blockX0 = static_cast<NSUInteger>(xoffset) / blockW;
    const NSUInteger blockY0 = static_cast<NSUInteger>(yoffset) / blockH;
    const NSUInteger subBlocksX =
        ceilDivBlocks(static_cast<NSUInteger>(xoffset + width), blockW) - blockX0;
    const NSUInteger subBlocksY =
        ceilDivBlocks(static_cast<NSUInteger>(yoffset + height), blockH) - blockY0;
    const NSUInteger tightRowBytes = subBlocksX * blockBytes;
    const NSUInteger tightImageBytes = tightRowBytes * subBlocksY;
    if (static_cast<NSUInteger>(imageSize) <
        tightImageBytes * static_cast<NSUInteger>(depth)) {
        return true;
    }
    {
        auto [resolvedData, pboOk] = impl_->resolveUnpackPBO(
            data, static_cast<std::size_t>(std::max<GLsizei>(imageSize, 0)), 1);
        if (!pboOk) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        data = resolvedData;
    }
    if (data == nullptr) {
        return true;
    }
    const GLPixelStoreState& store = impl_->state->pixelStore();
    const NSUInteger layoutBlockW = store.unpackCompressedBlockWidth > 0
        ? static_cast<NSUInteger>(store.unpackCompressedBlockWidth) : blockW;
    const NSUInteger layoutBlockH = store.unpackCompressedBlockHeight > 0
        ? static_cast<NSUInteger>(store.unpackCompressedBlockHeight) : blockH;
    const NSUInteger layoutBlockBytes = store.unpackCompressedBlockSize > 0
        ? static_cast<NSUInteger>(store.unpackCompressedBlockSize) : blockBytes;
    const NSUInteger srcWidth = static_cast<NSUInteger>(
        store.unpackRowLength > 0 ? store.unpackRowLength : width);
    const NSUInteger srcHeight = static_cast<NSUInteger>(
        store.unpackImageHeight > 0 ? store.unpackImageHeight : height);
    const NSUInteger srcRowBytes = ceilDivBlocks(srcWidth, layoutBlockW) * layoutBlockBytes;
    const NSUInteger srcImageBytes = srcRowBytes * ceilDivBlocks(srcHeight, layoutBlockH);
    const NSUInteger srcStart =
        (static_cast<NSUInteger>(store.unpackSkipRows) / layoutBlockH) * srcRowBytes +
        (static_cast<NSUInteger>(store.unpackSkipPixels) / layoutBlockW) * layoutBlockBytes;
    const NSUInteger srcNeeded = srcStart +
        static_cast<NSUInteger>(depth - 1) * srcImageBytes +
        (subBlocksY - 1u) * srcRowBytes + tightRowBytes;
    if (srcNeeded > static_cast<NSUInteger>(imageSize) ||
        srcRowBytes < tightRowBytes || srcImageBytes < tightImageBytes) {
        return true;
    }
    const NSUInteger dstRowBytes =
        ceilDivBlocks(static_cast<NSUInteger>(texW), blockW) * blockBytes;
    const NSUInteger dstImageBytes =
        dstRowBytes * ceilDivBlocks(static_cast<NSUInteger>(texH), blockH);
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    for (GLint face = zoffset; face < zoffset + depth; ++face) {
        GLTextureImageLevel& image = *faces[static_cast<std::size_t>(face)];
        if (image.compressedData.size() != dstImageBytes) {
            image.compressedData.assign(dstImageBytes, 0);
        }
        image.desc.internalFormat = object.desc.internalFormat;
        image.mipShadowEvicted = false;
        image.mipShadowEvictedRgba8Bytes = 0;
        image.mipShadowEvictedNativeBytes = 0;
        impl_->clearTextureLazyFboCanonicalClear(image);
        const NSUInteger faceStart =
            srcStart + static_cast<NSUInteger>(face - zoffset) * srcImageBytes;
        for (NSUInteger row = 0; row < subBlocksY; ++row) {
            std::memcpy(image.compressedData.data() +
                            (blockY0 + row) * dstRowBytes + blockX0 * blockBytes,
                        bytes + faceStart + row * srcRowBytes, tightRowBytes);
        }
        image.framebufferYFlipped = false;
    }
    // A cube map whose faces hold these blocks or nothing samples them from
    // a cube texture of the format's block pixel format; a cube map whose
    // Metal texture holds the format's blocks takes the faces' regions as
    // they are written, as the other targets do.
    (void)impl_->adoptCompressedBlockStorage(object, 0);
    id<MTLTexture> metalTex = (__bridge id<MTLTexture>)object.metalTexture;
    if (metalTex != nil && impl_->capabilities != nullptr &&
        metalTex.textureType == MTLTextureTypeCube) {
        auto fmtCap = impl_->capabilities->format(object.desc.internalFormat);
        const MTLPixelFormat expectedFormat = fmtCap.has_value()
            ? static_cast<MTLPixelFormat>(fmtCap->metalPixelFormat)
            : MTLPixelFormatInvalid;
        if (expectedFormat != MTLPixelFormatInvalid &&
            metalTex.pixelFormat == expectedFormat &&
            static_cast<NSUInteger>(level) <
                nonZeroMipLevelCount(metalTex.mipmapLevelCount)) {
            const NSUInteger mipLevel = static_cast<NSUInteger>(level);
            const NSUInteger mipW = mipDimensionAtLevel(metalTex.width, mipLevel);
            const NSUInteger mipH = mipDimensionAtLevel(metalTex.height, mipLevel);
            const NSUInteger regionW = std::min<NSUInteger>(
                static_cast<NSUInteger>(width),
                mipW > static_cast<NSUInteger>(xoffset) ? mipW - static_cast<NSUInteger>(xoffset) : 0u);
            const NSUInteger regionH = std::min<NSUInteger>(
                static_cast<NSUInteger>(height),
                mipH > static_cast<NSUInteger>(yoffset) ? mipH - static_cast<NSUInteger>(yoffset) : 0u);
            if (regionW != 0 && regionH != 0) {
                for (GLint face = zoffset; face < zoffset + depth; ++face) {
                    [metalTex replaceRegion:MTLRegionMake2D(static_cast<NSUInteger>(xoffset),
                                                            static_cast<NSUInteger>(yoffset),
                                                            regionW, regionH)
                                mipmapLevel:mipLevel
                                      slice:static_cast<NSUInteger>(face)
                                  withBytes:bytes + srcStart +
                                                static_cast<NSUInteger>(face - zoffset) * srcImageBytes
                                bytesPerRow:srcRowBytes
                              bytesPerImage:0];
                }
                if (object.metalSwizzledView != nullptr) {
                    object.swizzleDirty = true;
                }
            }
        }
    }
    return true;
}

bool GLContext::compressedTextureSubImage3D(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLsizei imageSize, const void* data) {
    auto* obj = impl_->objects->textures().get(texture);
    if (!obj) { pushError(GL_INVALID_OPERATION); return false; }
    // 3DFX_texture_compression_FXT1: the layers or cube faces of the region
    // (GLContextTextureFxt1.inc.mm).
    if (fxt1FormatAccepted(obj->desc.internalFormat)) {
        return fxt1CompressedSubImage(*obj, texture, level, xoffset, yoffset, zoffset, width,
                                      height, depth, format, imageSize, data, 3);
    }
    if (level < 0 || xoffset < 0 || yoffset < 0 || zoffset < 0 ||
        width < 0 || height < 0 || depth < 0 || imageSize < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (width == 0 || height == 0 || depth == 0) {
        return true;
    }
    const GLenum effectiveTarget = obj->target != 0 ? obj->target : obj->desc.target;
    if (effectiveTarget == GL_TEXTURE_CUBE_MAP) {
        return compressedCubeFacesSubImage(*obj, level, xoffset, yoffset, zoffset,
                                           width, height, depth, format,
                                           imageSize, data);
    }
    if (effectiveTarget != GL_TEXTURE_3D &&
        effectiveTarget != GL_TEXTURE_2D_ARRAY &&
        effectiveTarget != GL_TEXTURE_CUBE_MAP_ARRAY) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // OES_texture_compression_astc: a region of a three-dimensional ASTC
    // image, its blocks kept and decoded on the GPU (astcVolumeSubImage).
    if (isASTCVolumeInternalFormat(obj->desc.internalFormat) && astcVolumeFormatsActive()) {
        astcVolumeSubImage(*obj, level, xoffset, yoffset, zoffset, width, height, depth,
                           format, imageSize, data);
        return true;
    }
    if (!isCompressedInternalFormat(obj->desc.internalFormat)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const CompressedBlockInfo block =
        compressedBlockInfoForInternalFormat(obj->desc.internalFormat);
    const CompressedBlockInfo uploadBlock =
        compressedBlockInfoForInternalFormat(format);
    if (block.bytes == 0 || block.width == 0 || block.height == 0 ||
        block.depth == 0 || uploadBlock.bytes == 0 ||
        uploadBlock.width == 0 || uploadBlock.height == 0 ||
        uploadBlock.depth == 0) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    if (uploadBlock.width != block.width ||
        uploadBlock.height != block.height ||
        uploadBlock.depth != block.depth ||
        uploadBlock.bytes != block.bytes) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    auto levelIt = obj->levels.find(level);
    if (levelIt == obj->levels.end() || !levelIt->second.defined) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    GLTextureImageLevel& image = levelIt->second;
    const GLsizei texW = std::max<GLsizei>(
        image.desc.width > 0 ? image.desc.width :
            glMipDimensionAtLevel(std::max<GLsizei>(obj->desc.width, 1), level),
        1);
    const GLsizei texH = std::max<GLsizei>(
        image.desc.height > 0 ? image.desc.height :
            glMipDimensionAtLevel(std::max<GLsizei>(obj->desc.height, 1), level),
        1);
    GLsizei texD = std::max<GLsizei>(image.desc.depth, 1);
    if (effectiveTarget == GL_TEXTURE_2D_ARRAY ||
        effectiveTarget == GL_TEXTURE_CUBE_MAP_ARRAY) {
        texD = std::max<GLsizei>(
            std::max<GLsizei>(image.desc.depth, image.desc.layers),
            std::max<GLsizei>(obj->desc.depth, obj->desc.layers));
        texD = std::max<GLsizei>(texD, 1);
    } else if (image.desc.depth <= 0) {
        texD = glMipDimensionAtLevel(std::max<GLsizei>(obj->desc.depth, 1), level);
    }
    if (xoffset + width > texW ||
        yoffset + height > texH ||
        zoffset + depth > texD) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    const NSUInteger blockW = block.width;
    const NSUInteger blockH = block.height;
    const NSUInteger blockD = block.depth;
    const NSUInteger blockBytes = block.bytes;
    if ((static_cast<NSUInteger>(xoffset) % blockW) != 0 ||
        (static_cast<NSUInteger>(yoffset) % blockH) != 0 ||
        (static_cast<NSUInteger>(zoffset) % blockD) != 0) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const bool widthAligned =
        (static_cast<NSUInteger>(width) % blockW) == 0 ||
        (xoffset + width) == texW;
    const bool heightAligned =
        (static_cast<NSUInteger>(height) % blockH) == 0 ||
        (yoffset + height) == texH;
    const bool depthAligned =
        (static_cast<NSUInteger>(depth) % blockD) == 0 ||
        (zoffset + depth) == texD;
    if (!widthAligned || !heightAligned || !depthAligned) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const NSUInteger blockX0 = static_cast<NSUInteger>(xoffset) / blockW;
    const NSUInteger blockY0 = static_cast<NSUInteger>(yoffset) / blockH;
    const NSUInteger blockZ0 = static_cast<NSUInteger>(zoffset) / blockD;
    const NSUInteger blockX1 = ceilDivBlocks(
        static_cast<NSUInteger>(xoffset + width), blockW);
    const NSUInteger blockY1 = ceilDivBlocks(
        static_cast<NSUInteger>(yoffset + height), blockH);
    const NSUInteger blockZ1 = ceilDivBlocks(
        static_cast<NSUInteger>(zoffset + depth), blockD);
    const NSUInteger subBlocksX = blockX1 > blockX0 ? blockX1 - blockX0 : 0u;
    const NSUInteger subBlocksY = blockY1 > blockY0 ? blockY1 - blockY0 : 0u;
    const NSUInteger subBlocksZ = blockZ1 > blockZ0 ? blockZ1 - blockZ0 : 0u;
    const NSUInteger tightRowBytes = subBlocksX * blockBytes;
    const NSUInteger tightImageBytes = tightRowBytes * subBlocksY;
    const NSUInteger tightVolumeBytes = tightImageBytes * subBlocksZ;
    if (static_cast<NSUInteger>(imageSize) < tightVolumeBytes) {
        return true;
    }
    // R1.0-c item #19 — see the matching comment in
    // compressedTextureSubImage2D. `data` is a PBO byte offset whenever
    // GL_PIXEL_UNPACK_BUFFER is bound.
    {
        auto [resolvedData, pboOk] = impl_->resolveUnpackPBO(
            data, static_cast<std::size_t>(std::max<GLsizei>(imageSize, 0)), 1);
        if (!pboOk) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        data = resolvedData;
    }
    if (data == nullptr) {
        return true;
    }

    const GLPixelStoreState& store = impl_->state->pixelStore();
    const NSUInteger layoutBlockW = store.unpackCompressedBlockWidth > 0
        ? static_cast<NSUInteger>(store.unpackCompressedBlockWidth)
        : blockW;
    const NSUInteger layoutBlockH = store.unpackCompressedBlockHeight > 0
        ? static_cast<NSUInteger>(store.unpackCompressedBlockHeight)
        : blockH;
    const NSUInteger layoutBlockD = store.unpackCompressedBlockDepth > 0
        ? static_cast<NSUInteger>(store.unpackCompressedBlockDepth)
        : blockD;
    const NSUInteger layoutBlockBytes = store.unpackCompressedBlockSize > 0
        ? static_cast<NSUInteger>(store.unpackCompressedBlockSize)
        : blockBytes;
    if (layoutBlockW == 0 || layoutBlockH == 0 ||
        layoutBlockD == 0 || layoutBlockBytes == 0) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const NSUInteger srcWidth = static_cast<NSUInteger>(
        store.unpackRowLength > 0 ? store.unpackRowLength : width);
    const NSUInteger srcHeight = static_cast<NSUInteger>(
        store.unpackImageHeight > 0 ? store.unpackImageHeight : height);
    const NSUInteger srcBlocksX = ceilDivBlocks(srcWidth, layoutBlockW);
    const NSUInteger srcBlocksY = ceilDivBlocks(srcHeight, layoutBlockH);
    const NSUInteger srcRowBytes = srcBlocksX * layoutBlockBytes;
    const NSUInteger srcImageBytes = srcRowBytes * srcBlocksY;
    const NSUInteger skipBlockX =
        static_cast<NSUInteger>(store.unpackSkipPixels) / layoutBlockW;
    const NSUInteger skipBlockY =
        static_cast<NSUInteger>(store.unpackSkipRows) / layoutBlockH;
    const NSUInteger skipBlockZ =
        static_cast<NSUInteger>(store.unpackSkipImages) / layoutBlockD;
    const NSUInteger srcStart =
        skipBlockZ * srcImageBytes +
        skipBlockY * srcRowBytes +
        skipBlockX * layoutBlockBytes;
    const NSUInteger srcNeeded = srcStart +
        (subBlocksZ > 0 ? (subBlocksZ - 1u) * srcImageBytes : 0u) +
        (subBlocksY > 0 ? (subBlocksY - 1u) * srcRowBytes : 0u) +
        tightRowBytes;
    if (srcNeeded > static_cast<NSUInteger>(imageSize) ||
        srcRowBytes < tightRowBytes ||
        srcImageBytes < tightImageBytes) {
        return true;
    }

    const NSUInteger texBlocksX =
        ceilDivBlocks(static_cast<NSUInteger>(texW), blockW);
    const NSUInteger texBlocksY =
        ceilDivBlocks(static_cast<NSUInteger>(texH), blockH);
    const NSUInteger texBlocksZ =
        ceilDivBlocks(static_cast<NSUInteger>(texD), blockD);
    const NSUInteger dstRowBytes = texBlocksX * blockBytes;
    const NSUInteger dstImageBytes = dstRowBytes * texBlocksY;
    const NSUInteger dstTotalBytes = dstImageBytes * texBlocksZ;
    if (image.compressedData.size() < dstTotalBytes) {
        image.compressedData.resize(dstTotalBytes, 0);
    }
    image.desc.internalFormat = obj->desc.internalFormat;
    image.mipShadowEvicted = false;
    image.mipShadowEvictedRgba8Bytes = 0;
    image.mipShadowEvictedNativeBytes = 0;
    impl_->clearTextureLazyFboCanonicalClear(image);
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    for (NSUInteger slice = 0; slice < subBlocksZ; ++slice) {
        for (NSUInteger row = 0; row < subBlocksY; ++row) {
            const NSUInteger srcOffset =
                srcStart + slice * srcImageBytes + row * srcRowBytes;
            const NSUInteger dstOffset =
                (blockZ0 + slice) * dstImageBytes +
                (blockY0 + row) * dstRowBytes +
                blockX0 * blockBytes;
            std::memcpy(image.compressedData.data() + dstOffset,
                        bytes + srcOffset,
                        tightRowBytes);
        }
    }
    image.framebufferYFlipped = false;

    // A texture whose images hold these blocks or nothing samples them from
    // a Metal texture of the format's block pixel format.
    (void)impl_->adoptCompressedBlockStorage(*obj, texture);
    id<MTLTexture> metalTex = (__bridge id<MTLTexture>)obj->metalTexture;
    if (metalTex != nil && impl_->capabilities != nullptr) {
        auto fmtCap = impl_->capabilities->format(obj->desc.internalFormat);
        const MTLPixelFormat expectedFormat =
            fmtCap.has_value()
                ? static_cast<MTLPixelFormat>(fmtCap->metalPixelFormat)
                : MTLPixelFormatInvalid;
        if (expectedFormat != MTLPixelFormatInvalid &&
            metalTex.pixelFormat == expectedFormat &&
            static_cast<NSUInteger>(level) <
                nonZeroMipLevelCount(metalTex.mipmapLevelCount)) {
            const NSUInteger mipLevel = static_cast<NSUInteger>(level);
            const NSUInteger mipW = mipDimensionAtLevel(metalTex.width, mipLevel);
            const NSUInteger mipH = mipDimensionAtLevel(metalTex.height, mipLevel);
            const NSUInteger regionX = static_cast<NSUInteger>(xoffset);
            const NSUInteger regionY = static_cast<NSUInteger>(yoffset);
            const NSUInteger regionW = std::min<NSUInteger>(
                static_cast<NSUInteger>(width),
                mipW > regionX ? mipW - regionX : 0u);
            const NSUInteger regionH = std::min<NSUInteger>(
                static_cast<NSUInteger>(height),
                mipH > regionY ? mipH - regionY : 0u);
            if (regionW != 0 && regionH != 0) {
                if (metalTex.textureType == MTLTextureType3D) {
                    const NSUInteger mipD = mipDimensionAtLevel(
                        metalTex.depth, mipLevel);
                    const NSUInteger firstSlice = static_cast<NSUInteger>(zoffset);
                    const NSUInteger uploadSlices = std::min<NSUInteger>(
                        static_cast<NSUInteger>(depth),
                        mipD > firstSlice ? mipD - firstSlice : 0u);
                    for (NSUInteger slice = 0; slice < uploadSlices; ++slice) {
                        MTLRegion region = MTLRegionMake3D(
                            regionX, regionY, firstSlice + slice,
                            regionW, regionH, 1u);
                        const std::uint8_t* sliceBytes =
                            bytes + srcStart + slice * srcImageBytes;
                        [metalTex replaceRegion:region
                                    mipmapLevel:mipLevel
                                      withBytes:sliceBytes
                                    bytesPerRow:srcRowBytes];
                    }
                } else {
                    const bool slicedTexture =
                        metalTex.textureType == MTLTextureType2DArray ||
                        metalTex.textureType == MTLTextureTypeCube ||
                        metalTex.textureType == MTLTextureTypeCubeArray;
                    if (slicedTexture) {
                        const NSUInteger metalSlices =
                            metalTex.textureType == MTLTextureTypeCubeArray
                                ? metalTex.arrayLength * 6u
                                : metalTex.arrayLength;
                        const NSUInteger firstSlice =
                            static_cast<NSUInteger>(zoffset);
                        const NSUInteger uploadSlices = std::min<NSUInteger>(
                            static_cast<NSUInteger>(depth),
                            metalSlices > firstSlice
                                ? metalSlices - firstSlice : 0u);
                        MTLRegion region = MTLRegionMake2D(
                            regionX, regionY, regionW, regionH);
                        for (NSUInteger slice = 0; slice < uploadSlices; ++slice) {
                            const std::uint8_t* sliceBytes =
                                bytes + srcStart + slice * srcImageBytes;
                            [metalTex replaceRegion:region
                                        mipmapLevel:mipLevel
                                              slice:firstSlice + slice
                                          withBytes:sliceBytes
                                        bytesPerRow:srcRowBytes
                                      bytesPerImage:srcImageBytes];
                        }
                    }
                }
                if (obj->metalSwizzledView != nullptr) {
                    obj->swizzleDirty = true;
                }
            }
        }
    }
    return true;
}

// Shared GL 4.6 §8.6 validation for glCopyTextureSubImage{1,2,3}D.
// `dim` selects the variant (1/2/3). CTS
// `direct_state_access.textures_copy_errors` asserts each spec
// violation individually.
bool GLContext::validateCopyTextureSubImage(
    GLuint texture, int dim, GLint level,
    GLint xoffset, GLint yoffset, GLint zoffset,
    GLsizei width, GLsizei height,
    GLTextureObject* boundFallback) {
    if (level < 0 || width < 0 || height < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (xoffset < 0 || (dim >= 2 && yoffset < 0) || (dim >= 3 && zoffset < 0)) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    auto* obj = impl_->objects->textures().get(texture);
    if (obj == nullptr && texture == 0 && boundFallback != nullptr) {
        obj = boundFallback;
    }
    if (!obj) { pushError(GL_INVALID_OPERATION); return false; }
    // GL 4.6 §8.6: effective target must match the call's dim.
    const GLenum effectiveTarget = obj->target != 0 ? obj->target : GL_TEXTURE_2D;
    bool targetOk = false;
    switch (dim) {
        case 1: targetOk = (effectiveTarget == GL_TEXTURE_1D); break;
        case 2:
            targetOk = (effectiveTarget == GL_TEXTURE_2D ||
                        effectiveTarget == GL_TEXTURE_1D_ARRAY ||
                        effectiveTarget == GL_TEXTURE_RECTANGLE ||
                        effectiveTarget == GL_TEXTURE_CUBE_MAP);
            break;
        case 3:
            targetOk = (effectiveTarget == GL_TEXTURE_3D ||
                        effectiveTarget == GL_TEXTURE_2D_ARRAY ||
                        effectiveTarget == GL_TEXTURE_CUBE_MAP_ARRAY);
            break;
        default: break;
    }
    if (!targetOk) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // GL 4.6 §8.6: the destination level must already have been defined by
    // TexImage*/TexStorage* -- INVALID_OPERATION, raised before the extent
    // checks, which have nothing to measure against on an undefined level
    // (texture-errors.c: CopyTextureSubImage2D at level 2 of a one-level
    // texture must be INVALID_OPERATION, not a silent no-op). Cube maps keep
    // their faces in cubeFaceLevels; views answer from their source and are
    // not judged here.
    if (obj->viewSourceTexture == 0) {
        bool levelDefined = false;
        if (effectiveTarget == GL_TEXTURE_CUBE_MAP) {
            for (const auto& face : obj->cubeFaceLevels) {
                const auto faceIt = face.find(level);
                if (faceIt != face.end() && faceIt->second.defined) { levelDefined = true; break; }
            }
        } else {
            const auto it = obj->levels.find(level);
            levelDefined = it != obj->levels.end() && it->second.defined;
        }
        if (!levelDefined) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
    }
    // 3DFX_texture_compression_FXT1: a copy into an FXT1 image is not
    // implemented (its blocks would be encoded from texels the GPU copies).
    if (fxt1FormatAccepted(obj->desc.internalFormat)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // Target-max width/height/depth bounds per §8.6.
    const auto levelIt = obj->levels.find(level);
    if (levelIt != obj->levels.end() && levelIt->second.defined) {
        const auto& desc = levelIt->second.desc;
        if (xoffset + width > desc.width) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
        if (dim >= 2 && yoffset + height > desc.height) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
        if (dim >= 3 && zoffset + 1 > desc.depth) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
    }
    // GL 4.6 §8.6: read-framebuffer completeness + read-buffer
    // attachment checks. Default framebuffer (read-FB name = 0) is
    // always complete and has a default color read buffer.
    const GLuint readFbName = impl_->state->boundReadFramebuffer();
    if (readFbName != 0) {
        // User-FBO: must be framebuffer complete.
        if (checkFramebufferStatus(GL_READ_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            pushError(GL_INVALID_FRAMEBUFFER_OPERATION);
            return false;
        }
        // User-FBO: read buffer must not be GL_NONE, and the
        // referenced attachment must exist.
        const GLFramebufferObject* fbo = impl_->objects->framebuffers().get(readFbName);
        if (fbo != nullptr) {
            if (fbo->readBuffer == GL_NONE) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            // GL 4.6 §8.6: SAMPLE_BUFFERS for the read FB must be 0
            // (no multisampling). Check the bound color attachment's
            // sample count.
            const GLFramebufferAttachment* colorAtt =
                impl_->framebufferAttachment(*fbo, fbo->readBuffer);
            if (colorAtt != nullptr) {
                GLsizei attSamples = 0;
                if (colorAtt->kind == GLFramebufferAttachment::Kind::Renderbuffer) {
                    const GLRenderbufferObject* rb =
                        impl_->objects->renderbuffers().get(colorAtt->object);
                    if (rb != nullptr) attSamples = rb->samples;
                } else if (colorAtt->kind == GLFramebufferAttachment::Kind::Texture) {
                    const GLTextureObject* t =
                        impl_->objects->textures().get(colorAtt->object);
                    if (t != nullptr) attSamples = t->desc.samples;
                }
                if (attSamples > 0) {
                    pushError(GL_INVALID_OPERATION);
                    return false;
                }
            }
        }
    }
    return true;
}

// Sprint 17 Day 7+ Bank-Group-F: shared Metal-blit helper for the three
// glCopyTextureSubImage*D entry points. CTS
// `direct_state_access.textures_copy` populates a source texture +
// binds it to a framebuffer color attachment, then asks for a region-
// copy into a destination texture. Pre-fix all three entry points
// validated then `(void)args; return true;` — no Metal copy was issued
// and the destination stayed at its initialised zeros.
//
// Source: current READ_FRAMEBUFFER's read-buffer attachment. The 3D
// test sets glReadBuffer(COLOR_ATTACHMENT0+zoffset) before each layer
// copy so this naturally lands on the right slice. Destination: the
// named texture's level + (xoffset, yoffset, zoffset) origin.
//
// For 3D destinations the GL `zoffset` is a depth offset into the
// dest texture's volume; for array/cube destinations it's a slice
// index; for plain 2D it's ignored. The `srcReadBuffer` argument is
// passed for explicit override but defaults to honouring the FBO's
// current read-buffer.
bool GLContext::blitReadFBOToTextureSubImage(
    GLuint dstTextureName, GLint level,
    GLint xoffset, GLint yoffset, GLint zoffset,
    GLint x, GLint y, GLsizei width, GLsizei height,
    GLenum srcReadBuffer) {
    auto* dstObj = impl_->objects->textures().get(dstTextureName);
    // A destination, or a read attachment below, whose Metal texture a
    // copy released is rebuilt from its CPU copies before the blit, so the
    // blit writes and reads the texels the copy wrote (GL 4.6 sections 2.1
    // and 18.3.2).
    if (dstObj != nullptr) {
        (void)impl_->rebuildReleasedTextureStorage(*dstObj, dstTextureName);
    }
    if (!dstObj || dstObj->metalTexture == nullptr) return false;
    // Get source FBO + attachment.
    const GLuint readFbName = impl_->state->boundReadFramebuffer();
    if (readFbName == 0) return false;  // default FB; not exercised by CTS test
    const GLFramebufferObject* readFb = impl_->objects->framebuffers().get(readFbName);
    if (readFb == nullptr) return false;
    // Honour the explicit override if the caller provided one (used by
    // the 3D path which targets COLOR_ATTACHMENT0+zoffset directly).
    // Otherwise fall back to the FBO's currently selected read-buffer.
    const GLenum readEnum = (srcReadBuffer != 0) ? srcReadBuffer : readFb->readBuffer;
    const GLFramebufferAttachment* srcAttach =
        impl_->framebufferAttachment(*readFb, readEnum);
    if (srcAttach == nullptr) return false;
    // Resolve src to MTLTexture + slice/level info.
    id<MTLTexture> srcTex = nil;
    NSUInteger srcMipLevel = 0;
    NSUInteger srcSlice = 0;
    NSUInteger srcZ = 0;
    if (srcAttach->kind == GLFramebufferAttachment::Kind::Texture) {
        auto* srcGl = impl_->objects->textures().get(srcAttach->object);
        if (srcGl != nullptr) {
            (void)impl_->rebuildReleasedTextureStorage(*srcGl,
                                                       srcAttach->object);
        }
        if (!srcGl || srcGl->metalTexture == nullptr) return false;
        srcTex = (__bridge id<MTLTexture>)srcGl->metalTexture;
        srcMipLevel = static_cast<NSUInteger>(std::max<GLint>(srcAttach->level, 0));
        if (srcGl->target == GL_TEXTURE_3D) {
            srcZ = static_cast<NSUInteger>(std::max<GLint>(srcAttach->layer, 0));
        } else {
            srcSlice = static_cast<NSUInteger>(std::max<GLint>(srcAttach->layer, 0));
        }
    } else if (srcAttach->kind == GLFramebufferAttachment::Kind::Renderbuffer) {
        auto* srcRb = impl_->objects->renderbuffers().get(srcAttach->object);
        if (!srcRb || srcRb->metalTexture == nullptr) return false;
        srcTex = (__bridge id<MTLTexture>)srcRb->metalTexture;
    } else {
        return false;
    }
    if (srcTex == nil) return false;
    id<MTLTexture> dstTex = (__bridge id<MTLTexture>)dstObj->metalTexture;
    impl_->drainFramebufferAttachmentProducer(*srcAttach);
    id<MTLDevice> mtlDevice = impl_->device;
    id<MTLCommandQueue> mtlQueue = impl_->commandQueue;
    if (mtlDevice == nil || mtlQueue == nil) return false;
    // C48: the blit writes into dstTex — land any deferred FBO clear on
    // it first so the clear cannot overwrite the copy.
    if (impl_->frameGraph != nullptr) {
        impl_->frameGraph->materializePendingFboClearsForTexture(
            dstObj->metalTexture);
    }
    auto lease = impl_->makeCommandBuffer(AppGLCommandReason::CopyTextureSubImage);
    id<MTLCommandBuffer> cmd = lease.get();
    if (cmd == nil) return false;
    id<MTLBlitCommandEncoder> blit = [cmd blitCommandEncoder];
    if (blit == nil) return false;
    // Sister-pattern: GLContext.mm:7217 / 7406 + MetalFrameGraph.mm:4726
    // already use copyFromTexture in the readback paths. Same shape here
    // but writing into a destination texture rather than a buffer.
    const NSUInteger dstSlice = (dstObj->target == GL_TEXTURE_3D)
        ? 0 : static_cast<NSUInteger>(std::max<GLint>(zoffset, 0));
    const NSUInteger dstZ = (dstObj->target == GL_TEXTURE_3D)
        ? static_cast<NSUInteger>(std::max<GLint>(zoffset, 0)) : 0;
    [blit copyFromTexture:srcTex
              sourceSlice:srcSlice
              sourceLevel:srcMipLevel
             sourceOrigin:MTLOriginMake(
                 static_cast<NSUInteger>(std::max<GLint>(x, 0)),
                 static_cast<NSUInteger>(std::max<GLint>(y, 0)),
                 srcZ)
               sourceSize:MTLSizeMake(
                 static_cast<NSUInteger>(std::max<GLsizei>(width, 0)),
                 static_cast<NSUInteger>(std::max<GLsizei>(height, 1)),
                 1)
                toTexture:dstTex
         destinationSlice:dstSlice
         destinationLevel:static_cast<NSUInteger>(std::max<GLint>(level, 0))
        destinationOrigin:MTLOriginMake(
                 static_cast<NSUInteger>(std::max<GLint>(xoffset, 0)),
                 static_cast<NSUInteger>(std::max<GLint>(yoffset, 0)),
                 dstZ)];
    [blit endEncoding];
    lease.commitAndWait(AppGLCommandReason::CopyTextureSubImage);
    // The copied texels are stored in the level (in the face zoffset names
    // of a cube map): their row order matters there now.
    markTextureLevelTexelsStored(
        *dstObj, level,
        dstObj->target == GL_TEXTURE_CUBE_MAP ? zoffset : -1);
    impl_->finishLazyFboCanonicalClearTextureGpuWrite(
        dstTextureName, "copy-texture-sub-image");
    impl_->markGpuResourceWrites({
        {Impl::GpuResourceAccess::Kind::Texture,
         dstTextureName,
         kProducerCopyWrite}
    });
    return true;
}

bool GLContext::copyTextureSubImage1D(GLuint texture, GLint level, GLint xoffset, GLint x, GLint y, GLsizei width) {
    if (!validateCopyTextureSubImage(texture, 1, level, xoffset, 0, 0, width, 0)) {
        return false;
    }
    DSA_TEX_WRAP(texture, {
        // 1D: blit from current read buffer at (x, y, w=width, h=1)
        // to the destination 1D texture at (xoffset, 0, level).
        if (!blitReadFBOToTextureSubImage(texture, level,
                                          xoffset, 0, 0,
                                          x, y, width, 1,
                                          GL_COLOR_ATTACHMENT0)) {
            // The blit copies between Metal textures of a framebuffer
            // object. A read from the default framebuffer, or a texture
            // without a Metal texture yet, takes the route of
            // CopyTexSubImage1D on the named texture: the two commands
            // differ only in how the texture is named (GL 4.6 core
            // section 8.6).
            return copyTexSubImage1D(_target, level, xoffset, x, y, width);
        }
        return true;
    })
}

bool GLContext::copyTextureSubImage2D(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint x, GLint y, GLsizei width, GLsizei height) {
    if (!validateCopyTextureSubImage(texture, 2, level, xoffset, yoffset, 0, width, height)) {
        return false;
    }
    DSA_TEX_WRAP(texture, {
        if (!blitReadFBOToTextureSubImage(texture, level,
                                          xoffset, yoffset, 0,
                                          x, y, width, height,
                                          GL_COLOR_ATTACHMENT0)) {
            // The blit copies between Metal textures of a framebuffer
            // object. A read from the default framebuffer, or a texture
            // without a Metal texture yet, takes the route of
            // CopyTexSubImage2D on the named texture: the two commands
            // differ only in how the texture is named (GL 4.6 core
            // section 8.6). A cube map is not a target of
            // CopyTexSubImage2D and keeps the path it had.
            if (_target != GL_TEXTURE_CUBE_MAP) {
                return copyTexSubImage2D(_target, level, xoffset, yoffset,
                                         x, y, width, height);
            }
            warnBypassOnce("copyTextureSubImage2D", texture);
        }
        return true;
    })
}

bool GLContext::copyTextureSubImage3D(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLint x, GLint y, GLsizei width, GLsizei height) {
    if (!validateCopyTextureSubImage(texture, 3, level, xoffset, yoffset, zoffset, width, height)) {
        return false;
    }
    DSA_TEX_WRAP(texture, {
        // 3D: source attachment is COLOR_ATTACHMENT0+zoffset (per CTS
        // gl_glCopyTextureSubImage3D usage; see CopyTest::CopyTextureSub-
        // Image3DAndCheckErrors at gl4cDirectStateAccessTexturesTests.cpp:
        // 5417-5424 which calls glReadBuffer(COLOR_ATTACHMENT0 + zoffset)
        // before the copy so subsequent reads land on the right layer).
        if (!blitReadFBOToTextureSubImage(texture, level,
                                          xoffset, yoffset, zoffset,
                                          x, y, width, height,
                                          GL_COLOR_ATTACHMENT0 + zoffset)) {
            // The blit copies between Metal textures of a framebuffer
            // object. A read from the default framebuffer, or a texture
            // without a Metal texture yet, takes the route of
            // CopyTexSubImage3D on the named texture: the two commands
            // differ only in how the texture is named (GL 4.6 core
            // section 8.6).
            return copyTexSubImage3D(_target, level, xoffset, yoffset,
                                     zoffset, x, y, width, height);
        }
        return true;
    })
}

// GL 4.6 §8.10: scalar glTextureParameter{f,i} entry points are not
// valid for the non-scalar pnames GL_TEXTURE_BORDER_COLOR and
// GL_TEXTURE_SWIZZLE_RGBA — callers must use the vector form.
// Violations raise INVALID_ENUM. CTS
// `direct_state_access.textures_parameter_setup_errors` asserts this.
static bool isNonScalarTexParameter(GLenum pname) {
    return pname == GL_TEXTURE_BORDER_COLOR ||
           pname == GL_TEXTURE_SWIZZLE_RGBA;
}

bool GLContext::textureParameterf(GLuint texture, GLenum pname, GLfloat param) {
    DSA_TEX_WRAP(texture, {
        if (dsaIsSamplerStateOnMultisampleTarget(_target, pname)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        if (isNonScalarTexParameter(pname)) {
            pushError(GL_INVALID_ENUM);
            return false;
        }
        const GLfloat v = param;
        bool ok = texParameterFloat(_target, pname, &v);
        return ok;
    })
}

bool GLContext::textureParameterfv(GLuint texture, GLenum pname, const GLfloat* param) {
    DSA_TEX_WRAP(texture, {
        if (dsaIsSamplerStateOnMultisampleTarget(_target, pname)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        bool ok = texParameterFloat(_target, pname, param);
        return ok;
    })
}

bool GLContext::textureParameteri(GLuint texture, GLenum pname, GLint param) {
    DSA_TEX_WRAP(texture, {
        if (dsaIsSamplerStateOnMultisampleTarget(_target, pname)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        if (isNonScalarTexParameter(pname)) {
            pushError(GL_INVALID_ENUM);
            return false;
        }
        const GLint v = param;
        bool ok = texParameterInteger(_target, pname, &v);
        return ok;
    })
}

bool GLContext::textureParameteriv(GLuint texture, GLenum pname, const GLint* param) {
    DSA_TEX_WRAP(texture, {
        if (dsaIsSamplerStateOnMultisampleTarget(_target, pname)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        bool ok = texParameterInteger(_target, pname, param, /*normalizedBorderColor=*/true);
        return ok;
    })
}

bool GLContext::textureParameterIiv(GLuint texture, GLenum pname, const GLint* params) {
    DSA_TEX_WRAP(texture, {
        if (dsaIsSamplerStateOnMultisampleTarget(_target, pname)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        bool ok = texParameterInteger(_target, pname, params);
        return ok;
    })
}

bool GLContext::textureParameterIuiv(GLuint texture, GLenum pname, const GLuint* params) {
    DSA_TEX_WRAP(texture, {
        if (dsaIsSamplerStateOnMultisampleTarget(_target, pname)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        bool ok = texParameterUnsignedInteger(_target, pname, params);
        return ok;
    })
}

// GL 4.6 §8.11: glGetTextureParameter* is defined for all texture
// targets EXCEPT GL_TEXTURE_BUFFER. For a DSA call whose texture's
// effective target is TEXTURE_BUFFER, spec says INVALID_OPERATION
// (not INVALID_ENUM). CTS
// `direct_state_access.textures_parameter_errors` asserts this.
static bool isParameterQueryableTarget(GLenum target) {
    switch (target) {
        case GL_TEXTURE_1D: case GL_TEXTURE_2D: case GL_TEXTURE_3D:
        case GL_TEXTURE_1D_ARRAY: case GL_TEXTURE_2D_ARRAY:
        case GL_TEXTURE_RECTANGLE:
        case GL_TEXTURE_CUBE_MAP: case GL_TEXTURE_CUBE_MAP_ARRAY:
        case GL_TEXTURE_2D_MULTISAMPLE:
        case GL_TEXTURE_2D_MULTISAMPLE_ARRAY:
            return true;
        default:
            return false;
    }
}

static bool appglIsProxyTextureLevelTarget(GLenum target) {
    switch (target) {
        case GL_PROXY_TEXTURE_1D:
        case GL_PROXY_TEXTURE_2D:
        case GL_PROXY_TEXTURE_3D:
        case GL_PROXY_TEXTURE_1D_ARRAY:
        case GL_PROXY_TEXTURE_2D_ARRAY:
        case GL_PROXY_TEXTURE_RECTANGLE:
        case GL_PROXY_TEXTURE_CUBE_MAP:
        case GL_PROXY_TEXTURE_CUBE_MAP_ARRAY:
        case GL_PROXY_TEXTURE_2D_MULTISAMPLE:
        case GL_PROXY_TEXTURE_2D_MULTISAMPLE_ARRAY:
            return true;
        default:
            return false;
    }
}

static bool appglIsMiplessTextureLevelTarget(GLenum target) {
    switch (target) {
        case GL_TEXTURE_BUFFER:
        case GL_TEXTURE_RECTANGLE:
        case GL_TEXTURE_2D_MULTISAMPLE:
        case GL_TEXTURE_2D_MULTISAMPLE_ARRAY:
        case GL_PROXY_TEXTURE_RECTANGLE:
        case GL_PROXY_TEXTURE_2D_MULTISAMPLE:
        case GL_PROXY_TEXTURE_2D_MULTISAMPLE_ARRAY:
            return true;
        default:
            return false;
    }
}

bool GLContext::getTextureParameterfv(GLuint texture, GLenum pname, GLfloat* params) {
    DSA_TEX_WRAP(texture, {
        if (!isParameterQueryableTarget(_target)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        bool ok = getTexParameterFloat(_target, pname, params);
        return ok;
    })
}

bool GLContext::getTextureParameteriv(GLuint texture, GLenum pname, GLint* params) {
    DSA_TEX_WRAP(texture, {
        if (!isParameterQueryableTarget(_target)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        bool ok = getTexParameterInteger(_target, pname, params, /*normalizedBorderColor=*/true);
        return ok;
    })
}

bool GLContext::getTextureParameterIiv(GLuint texture, GLenum pname, GLint* params) {
    DSA_TEX_WRAP(texture, {
        if (!isParameterQueryableTarget(_target)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        bool ok = getTexParameterInteger(_target, pname, params);
        return ok;
    })
}

bool GLContext::getTextureParameterIuiv(GLuint texture, GLenum pname, GLuint* params) {
    DSA_TEX_WRAP(texture, {
        if (!isParameterQueryableTarget(_target)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        bool ok = getTexParameterUnsignedInteger(_target, pname, params);
        return ok;
    })
}

bool GLContext::getTextureLevelParameteriv(GLuint texture, GLint level, GLenum pname, GLint* params,
                                           GLenum requestTarget) {
    GLTextureObject* obj = nullptr;
    if (texture == 0 && requestTarget != 0 &&
        (appglCompatProfileEnabled() || appglIsProxyTextureLevelTarget(requestTarget))) {
        obj = impl_->compatDefaultTexture(requestTarget);
    } else {
        obj = impl_->objects->textures().get(texture);
    }
    if (!obj) { pushError(GL_INVALID_OPERATION); return false; }
    // GL 4.6 §8.11: level < 0 or level > log2(MAX_TEXTURE_SIZE) is
    // INVALID_VALUE. CTS
    // `direct_state_access.textures_level_parameter_errors` walks
    // both endpoints.
    if (level < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (appglIsMiplessTextureLevelTarget(obj->target) && level != 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    {
        GLint64 maxTexSize = 16384;
        if (impl_->capabilities != nullptr) {
            impl_->capabilities->queryInteger64(GL_MAX_TEXTURE_SIZE, &maxTexSize);
        }
        GLsizei logMax = 0;
        for (GLint64 v = maxTexSize; v > 1; v >>= 1) ++logMax;
        if (level > logMax) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
    }
    // GL 4.6 §8.11: TEXTURE_COMPRESSED_IMAGE_SIZE on uncompressed
    // textures is INVALID_OPERATION. Compressed textures have a
    // GL_COMPRESSED_* internal format; everything else is uncompressed.
    if (pname == GL_TEXTURE_COMPRESSED_IMAGE_SIZE &&
        !isCompressedInternalFormat(obj->desc.internalFormat)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (!params) return true;

    // GL 4.6 §8.11 Table 8.23 — mirror the legacy glGetTexLevelParameteriv
    // handler in AppGLGroup8.cpp so the DSA path returns the same values
    // for width/height/depth/internalformat/*SIZE/*TYPE/samples/compressed.
    // CTS textures_get_level_parameter cross-checks legacy vs DSA and
    // fails unless both paths agree.
    GLTextureDesc viewImage;
    const GLTextureDesc* levelDesc = appglTextureLevelDescForQuery(
        *obj, impl_->objects->textures(), requestTarget, level, viewImage);
    const bool hasMip = (levelDesc != nullptr);
    const auto& desc = hasMip ? *levelDesc : obj->desc;
    const bool isBufferTexture =
        obj->target == GL_TEXTURE_BUFFER || desc.target == GL_TEXTURE_BUFFER;
    auto textureBufferWidth = [&]() -> GLint {
        if (!isBufferTexture) return 0;
        GLint64 maxTexels = 0;
        if (impl_->capabilities != nullptr) {
            impl_->capabilities->queryInteger64(GL_MAX_TEXTURE_BUFFER_SIZE, &maxTexels);
        }
        const GLint bytesPerTexel = textureBufferBytesPerTexelForFormat(desc.internalFormat);
        if (bytesPerTexel <= 0 || desc.bufferSize <= 0 || maxTexels <= 0) {
            return 0;
        }
        const GLint64 texels =
            static_cast<GLint64>(desc.bufferSize) / bytesPerTexel;
        return static_cast<GLint>(std::min<GLint64>(texels, maxTexels));
    };

    const auto componentType = [](GLenum fmt) -> GLint {
        // A compressed format reports how its components are interpreted
        // after decompression (GL 4.6 core section 8.11.3): BPTC float
        // blocks decode to half floats.
        if (fmt == GL_COMPRESSED_RGB_BPTC_SIGNED_FLOAT ||
            fmt == GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT) {
            return GL_FLOAT;
        }
        if (fmt == GL_R32F || fmt == GL_RG32F || fmt == GL_RGB32F || fmt == GL_RGBA32F
            || fmt == GL_R16F || fmt == GL_RG16F || fmt == GL_RGB16F || fmt == GL_RGBA16F
            || fmt == GL_R11F_G11F_B10F || fmt == GL_RGB9_E5
            || fmt == GL_ALPHA16F_ARB || fmt == GL_ALPHA32F_ARB
            || fmt == GL_LUMINANCE16F_ARB || fmt == GL_LUMINANCE32F_ARB
            || fmt == GL_LUMINANCE_ALPHA16F_ARB || fmt == GL_LUMINANCE_ALPHA32F_ARB
            || fmt == GL_INTENSITY16F_ARB || fmt == GL_INTENSITY32F_ARB) {
            return GL_FLOAT;
        }
        if (fmt == GL_R8I || fmt == GL_RG8I || fmt == GL_RGB8I || fmt == GL_RGBA8I
            || fmt == GL_R16I || fmt == GL_RG16I || fmt == GL_RGB16I || fmt == GL_RGBA16I
            || fmt == GL_R32I || fmt == GL_RG32I || fmt == GL_RGB32I || fmt == GL_RGBA32I
            || fmt == GL_ALPHA8I_EXT || fmt == GL_ALPHA16I_EXT || fmt == GL_ALPHA32I_EXT
            || fmt == GL_LUMINANCE8I_EXT || fmt == GL_LUMINANCE16I_EXT || fmt == GL_LUMINANCE32I_EXT
            || fmt == GL_INTENSITY8I_EXT || fmt == GL_INTENSITY16I_EXT || fmt == GL_INTENSITY32I_EXT
            || fmt == GL_LUMINANCE_ALPHA8I_EXT || fmt == GL_LUMINANCE_ALPHA16I_EXT || fmt == GL_LUMINANCE_ALPHA32I_EXT) {
            return GL_INT;
        }
        if (fmt == GL_R8UI || fmt == GL_RG8UI || fmt == GL_RGB8UI || fmt == GL_RGBA8UI
            || fmt == GL_R16UI || fmt == GL_RG16UI || fmt == GL_RGB16UI || fmt == GL_RGBA16UI
            || fmt == GL_R32UI || fmt == GL_RG32UI || fmt == GL_RGB32UI || fmt == GL_RGBA32UI
            || fmt == GL_RGB10_A2UI
            || fmt == GL_ALPHA8UI_EXT || fmt == GL_ALPHA16UI_EXT || fmt == GL_ALPHA32UI_EXT
            || fmt == GL_LUMINANCE8UI_EXT || fmt == GL_LUMINANCE16UI_EXT || fmt == GL_LUMINANCE32UI_EXT
            || fmt == GL_INTENSITY8UI_EXT || fmt == GL_INTENSITY16UI_EXT || fmt == GL_INTENSITY32UI_EXT
            || fmt == GL_LUMINANCE_ALPHA8UI_EXT || fmt == GL_LUMINANCE_ALPHA16UI_EXT || fmt == GL_LUMINANCE_ALPHA32UI_EXT) {
            return GL_UNSIGNED_INT;
        }
        if (fmt == GL_R8_SNORM || fmt == GL_RG8_SNORM || fmt == GL_RGB8_SNORM || fmt == GL_RGBA8_SNORM
            || fmt == GL_R16_SNORM || fmt == GL_RG16_SNORM || fmt == GL_RGB16_SNORM || fmt == GL_RGBA16_SNORM
            || fmt == GL_RED_SNORM || fmt == GL_RG_SNORM || fmt == GL_RGB_SNORM || fmt == GL_RGBA_SNORM
            || fmt == GL_ALPHA_SNORM || fmt == GL_ALPHA8_SNORM || fmt == GL_ALPHA16_SNORM
            || fmt == GL_LUMINANCE_SNORM || fmt == GL_LUMINANCE8_SNORM || fmt == GL_LUMINANCE16_SNORM
            || fmt == GL_LUMINANCE_ALPHA_SNORM || fmt == GL_LUMINANCE8_ALPHA8_SNORM || fmt == GL_LUMINANCE16_ALPHA16_SNORM
            || fmt == GL_INTENSITY_SNORM || fmt == GL_INTENSITY8_SNORM || fmt == GL_INTENSITY16_SNORM
            || fmt == GL_COMPRESSED_SIGNED_RED_RGTC1 || fmt == GL_COMPRESSED_SIGNED_RG_RGTC2
            || fmt == GL_COMPRESSED_SIGNED_LUMINANCE_LATC1_EXT
            || fmt == GL_COMPRESSED_SIGNED_LUMINANCE_ALPHA_LATC2_EXT) {
            return GL_SIGNED_NORMALIZED;
        }
        return GL_UNSIGNED_NORMALIZED;
    };

    switch (pname) {
        case GL_TEXTURE_WIDTH:           *params = isBufferTexture ? textureBufferWidth() : (hasMip ? desc.width : 0); return true;
        case GL_TEXTURE_HEIGHT:          *params = hasMip ? desc.height : 0; return true;
        case GL_TEXTURE_DEPTH:           *params = hasMip ? desc.depth  : 0; return true;
        case GL_TEXTURE_INTERNAL_FORMAT: *params = (hasMip || isBufferTexture) ? static_cast<GLint>(reportedTextureInternalFormat(desc.internalFormat, desc.requestedInternalFormat)) : static_cast<GLint>(GL_RGBA8); return true;
        case GL_TEXTURE_RED_SIZE:
        case GL_TEXTURE_GREEN_SIZE:
        case GL_TEXTURE_BLUE_SIZE:
        case GL_TEXTURE_ALPHA_SIZE:
        case GL_TEXTURE_LUMINANCE_SIZE:
        case GL_TEXTURE_INTENSITY_SIZE: {
            // GL 4.6 Table 8.12 / §8.11.2. Reports per-channel bit
            // counts of the promoted internal format — NOT the
            // Metal backing format. CTS `texture_size_promotion`
            // creates an R8 texture and expects red=8, green=0,
            // blue=0, alpha=0. Previously we hard-coded 8 across
            // all four channels, which reported R8 as having
            // red=8 green=8 blue=8 alpha=8 (wrong).
            const GLenum fmt = desc.internalFormat;
            auto legacyCompatBackedByRGBA8 = [fmt]() -> bool {
                switch (fmt) {
                    case GL_ALPHA:
                    case GL_ALPHA4:
                    case GL_ALPHA8:
                    case GL_ALPHA12:
                    case GL_ALPHA16:
                    case GL_LUMINANCE:
                    case GL_LUMINANCE4:
                    case GL_LUMINANCE8:
                    case GL_LUMINANCE12:
                    case GL_LUMINANCE16:
                    case GL_LUMINANCE_ALPHA:
                    case GL_LUMINANCE4_ALPHA4:
                    case GL_LUMINANCE6_ALPHA2:
                    case GL_LUMINANCE8_ALPHA8:
                    case GL_LUMINANCE12_ALPHA4:
                    case GL_LUMINANCE12_ALPHA12:
                    case GL_LUMINANCE16_ALPHA16:
                    case GL_INTENSITY:
                    case GL_INTENSITY4:
                    case GL_INTENSITY8:
                    case GL_INTENSITY12:
                    case GL_INTENSITY16:
                    case GL_COMPRESSED_ALPHA:
                    case GL_COMPRESSED_LUMINANCE:
                    case GL_COMPRESSED_LUMINANCE_ALPHA:
                    case GL_COMPRESSED_INTENSITY:
                        return appglCompatProfileEnabled();
                    default:
                        return false;
                }
            };
            auto reportedCompatBits = [legacyCompatBackedByRGBA8]() -> GLint {
                return legacyCompatBackedByRGBA8() ? 8 : 0;
            };
            auto legacyLuminanceSize = [fmt, reportedCompatBits]() -> GLint {
                if (appglCompatProfileEnabled()) {
                    switch (fmt) {
                        case GL_SLUMINANCE:
                        case GL_SLUMINANCE8:
                        case GL_SLUMINANCE_ALPHA:
                        case GL_SLUMINANCE8_ALPHA8:
                            return 8;
                        default:
                            break;
                    }
                }
                switch (fmt) {
                    case 1:
                    case 2:
                    case GL_LUMINANCE:
                    case GL_LUMINANCE8:
                    case GL_LUMINANCE_ALPHA:
                    case GL_LUMINANCE8_ALPHA8:
                    case GL_LUMINANCE8I_EXT:
                    case GL_LUMINANCE8UI_EXT:
                    case GL_LUMINANCE_ALPHA8I_EXT:
                    case GL_LUMINANCE_ALPHA8UI_EXT:
                    case GL_LUMINANCE_SNORM:
                    case GL_LUMINANCE8_SNORM:
                    case GL_LUMINANCE_ALPHA_SNORM:
                    case GL_LUMINANCE8_ALPHA8_SNORM:
                    case GL_COMPRESSED_LUMINANCE:
                    case GL_COMPRESSED_LUMINANCE_ALPHA:
                    case GL_COMPRESSED_LUMINANCE_LATC1_EXT:
                    case GL_COMPRESSED_SIGNED_LUMINANCE_LATC1_EXT:
                    case GL_COMPRESSED_LUMINANCE_ALPHA_LATC2_EXT:
                    case GL_COMPRESSED_SIGNED_LUMINANCE_ALPHA_LATC2_EXT:
                    case GL_COMPRESSED_LUMINANCE_ALPHA_3DC_ATI:
                        return 8;
                    case GL_LUMINANCE4:
                    case GL_LUMINANCE4_ALPHA4:
                        return reportedCompatBits();
                    case GL_LUMINANCE6_ALPHA2:
                        return reportedCompatBits();
                    case GL_LUMINANCE12:
                    case GL_LUMINANCE12_ALPHA4:
                    case GL_LUMINANCE12_ALPHA12:
                        return reportedCompatBits();
                    case GL_LUMINANCE16:
                    case GL_LUMINANCE16_ALPHA16:
                        return reportedCompatBits();
                    case GL_LUMINANCE16F_ARB:
                    case GL_LUMINANCE_ALPHA16F_ARB:
                    case GL_LUMINANCE16I_EXT:
                    case GL_LUMINANCE16UI_EXT:
                    case GL_LUMINANCE_ALPHA16I_EXT:
                    case GL_LUMINANCE_ALPHA16UI_EXT:
                    case GL_LUMINANCE16_SNORM:
                    case GL_LUMINANCE16_ALPHA16_SNORM:
                        return 16;
                    case GL_LUMINANCE32F_ARB:
                    case GL_LUMINANCE_ALPHA32F_ARB:
                    case GL_LUMINANCE32I_EXT:
                    case GL_LUMINANCE32UI_EXT:
                    case GL_LUMINANCE_ALPHA32I_EXT:
                    case GL_LUMINANCE_ALPHA32UI_EXT:
                        return 32;
                    default:
                        return 0;
                }
            };
            auto legacyIntensitySize = [fmt, reportedCompatBits]() -> GLint {
                switch (fmt) {
                    case GL_INTENSITY:
                    case GL_INTENSITY8:
                    case GL_INTENSITY8I_EXT:
                    case GL_INTENSITY8UI_EXT:
                    case GL_INTENSITY_SNORM:
                    case GL_INTENSITY8_SNORM:
                    case GL_COMPRESSED_INTENSITY:
                        return 8;
                    case GL_INTENSITY4:
                        return reportedCompatBits();
                    case GL_INTENSITY12:
                        return reportedCompatBits();
                    case GL_INTENSITY16:
                        return reportedCompatBits();
                    case GL_INTENSITY16F_ARB:
                    case GL_INTENSITY16I_EXT:
                    case GL_INTENSITY16UI_EXT:
                    case GL_INTENSITY16_SNORM:
                        return 16;
                    case GL_INTENSITY32F_ARB:
                    case GL_INTENSITY32I_EXT:
                    case GL_INTENSITY32UI_EXT:
                        return 32;
                    default:
                        return 0;
                }
            };
            auto channelSize = [&](int channel) -> GLint {
                // channel: 0=R, 1=G, 2=B, 3=A
                auto match = [fmt](std::initializer_list<GLenum> lst) {
                    for (GLenum f : lst) if (f == fmt) return true;
                    return false;
                };
                if (fmt == GL_ALPHA || fmt == GL_ALPHA8 ||
                    fmt == GL_ALPHA8I_EXT || fmt == GL_ALPHA8UI_EXT ||
                    fmt == GL_ALPHA_SNORM || fmt == GL_ALPHA8_SNORM ||
                    fmt == GL_COMPRESSED_ALPHA) {
                    return channel == 3 ? 8 : 0;
                }
                if (fmt == GL_ALPHA4) {
                    return channel == 3 ? reportedCompatBits() : 0;
                }
                if (fmt == GL_ALPHA12) {
                    return channel == 3 ? reportedCompatBits() : 0;
                }
                if (fmt == GL_ALPHA16) {
                    return channel == 3 ? reportedCompatBits() : 0;
                }
                if (fmt == GL_ALPHA16F_ARB) {
                    return channel == 3 ? 16 : 0;
                }
                if (fmt == GL_ALPHA16I_EXT || fmt == GL_ALPHA16UI_EXT || fmt == GL_ALPHA16_SNORM) {
                    return channel == 3 ? 16 : 0;
                }
                if (fmt == GL_ALPHA32F_ARB) {
                    return channel == 3 ? 32 : 0;
                }
                if (fmt == GL_ALPHA32I_EXT || fmt == GL_ALPHA32UI_EXT) {
                    return channel == 3 ? 32 : 0;
                }
                const GLint luminanceBits = legacyLuminanceSize();
                if (luminanceBits > 0) {
                    if (channel == 3) {
                        switch (fmt) {
                            case 2:
                            case GL_LUMINANCE_ALPHA:
                            case GL_LUMINANCE8_ALPHA8:
                            case GL_LUMINANCE_ALPHA8I_EXT:
                            case GL_LUMINANCE_ALPHA8UI_EXT:
                            case GL_LUMINANCE_ALPHA_SNORM:
                            case GL_LUMINANCE8_ALPHA8_SNORM:
                            case GL_COMPRESSED_LUMINANCE_ALPHA:
                            case GL_COMPRESSED_LUMINANCE_ALPHA_LATC2_EXT:
                            case GL_COMPRESSED_SIGNED_LUMINANCE_ALPHA_LATC2_EXT:
                            case GL_COMPRESSED_LUMINANCE_ALPHA_3DC_ATI:
                                return 8;
                            case GL_SLUMINANCE_ALPHA:
                            case GL_SLUMINANCE8_ALPHA8:
                                return appglCompatProfileEnabled() ? 8 : 0;
                            case GL_LUMINANCE4_ALPHA4:
                            case GL_LUMINANCE12_ALPHA4:
                                return reportedCompatBits();
                            case GL_LUMINANCE6_ALPHA2:
                                return reportedCompatBits();
                            case GL_LUMINANCE12_ALPHA12:
                                return reportedCompatBits();
                            case GL_LUMINANCE16_ALPHA16:
                                return reportedCompatBits();
                            case GL_LUMINANCE_ALPHA16F_ARB:
                            case GL_LUMINANCE_ALPHA16I_EXT:
                            case GL_LUMINANCE_ALPHA16UI_EXT:
                            case GL_LUMINANCE16_ALPHA16_SNORM:
                                return 16;
                            case GL_LUMINANCE_ALPHA32F_ARB:
                            case GL_LUMINANCE_ALPHA32I_EXT:
                            case GL_LUMINANCE_ALPHA32UI_EXT:
                                return 32;
                            default:
                                return 0;
                        }
                    }
                    return 0;
                }
                if (legacyIntensitySize() > 0) {
                    return 0;
                }
                if (fmt == 3) {
                    return (channel < 3) ? 8 : 0;
                }
                if (fmt == 4) {
                    return 8;
                }
                // Red-only formats: R8/R16/R8I/R8UI/R16I/R16UI/R16F/R32F/R32I/R32UI/R8_SNORM/R16_SNORM.
                // GL_RED / GL_RG are the unsized base formats; they belong with
                // the 8-bit sized ones, as bare GL_RGB already does below.
                // Omitting them does not yield 0 — it falls to the generic tail
                // that answers 8 on every channel, so a GL_RG texture claims
                // blue and alpha it does not have.
                if (match({GL_RED, GL_R8, GL_R8_SNORM, GL_RED_SNORM, GL_R8I, GL_R8UI,
                           GL_SR8_EXT})) {
                    return channel == 0 ? 8 : 0;
                }
                if (match({GL_R16, GL_R16_SNORM, GL_R16I, GL_R16UI, GL_R16F})) {
                    return channel == 0 ? 16 : 0;
                }
                if (match({GL_R32F, GL_R32I, GL_R32UI})) {
                    return channel == 0 ? 32 : 0;
                }
                // Red+green formats.
                if (match({GL_RG, GL_RG8, GL_RG8_SNORM, GL_RG_SNORM, GL_RG8I, GL_RG8UI,
                           GL_SRG8_EXT})) {
                    return (channel < 2) ? 8 : 0;
                }
                if (match({GL_RG16, GL_RG16_SNORM, GL_RG16I, GL_RG16UI, GL_RG16F})) {
                    return (channel < 2) ? 16 : 0;
                }
                if (match({GL_RG32F, GL_RG32I, GL_RG32UI})) {
                    return (channel < 2) ? 32 : 0;
                }
                if (match({GL_COMPRESSED_RED_RGTC1,
                           GL_COMPRESSED_SIGNED_RED_RGTC1})) {
                    return channel == 0 ? 8 : 0;
                }
                if (match({GL_COMPRESSED_RG_RGTC2,
                           GL_COMPRESSED_SIGNED_RG_RGTC2})) {
                    return channel < 2 ? 8 : 0;
                }
                // The BPTC float formats have the RGB base format: no alpha.
                if (match({GL_COMPRESSED_RGB_BPTC_SIGNED_FLOAT,
                           GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT})) {
                    return channel < 3 ? 8 : 0;
                }
                // R+G+B formats.
                if (match({GL_RGB8, GL_RGB8_SNORM, GL_RGB_SNORM, GL_RGB8I, GL_RGB8UI, GL_SRGB, GL_SRGB8, GL_RGB,
                           GL_COMPRESSED_RGB, GL_COMPRESSED_RGB_S3TC_DXT1_EXT,
                           GL_COMPRESSED_SRGB_S3TC_DXT1_EXT})) {
                    return (channel < 3) ? 8 : 0;
                }
                // 3DFX_texture_compression_FXT1: the RGB format has no alpha.
                if (fmt == GL_COMPRESSED_RGB_FXT1_3DFX && fxt1FormatsActive()) {
                    return (channel < 3) ? 8 : 0;
                }
                if (match({GL_RGB16, GL_RGB16_SNORM, GL_RGB16I, GL_RGB16UI, GL_RGB16F})) {
                    return (channel < 3) ? 16 : 0;
                }
                if (match({GL_RGB32F, GL_RGB32I, GL_RGB32UI})) {
                    return (channel < 3) ? 32 : 0;
                }
                // R+G+B+A formats.
                if (match({GL_RGBA8, GL_RGBA8_SNORM, GL_RGBA_SNORM, GL_RGBA8I, GL_RGBA8UI,
                           GL_SRGB8_ALPHA8, GL_SRGB_ALPHA, GL_RGBA,
                           GL_COMPRESSED_RGBA, GL_COMPRESSED_RGBA_S3TC_DXT1_EXT,
                           GL_COMPRESSED_RGBA_S3TC_DXT3_EXT,
                           GL_COMPRESSED_RGBA_S3TC_DXT5_EXT,
                           GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT,
                           GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT,
                           GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT})) {
                    return 8;
                }
                if (match({GL_RGBA16, GL_RGBA16_SNORM, GL_RGBA16I, GL_RGBA16UI, GL_RGBA16F})) {
                    return 16;
                }
                if (match({GL_RGBA32F, GL_RGBA32I, GL_RGBA32UI})) {
                    return 32;
                }
                // Packed RGB / RGBA variants.
                if (fmt == GL_RGB565) {
                    if (channel == 0) return 5;
                    if (channel == 1) return 6;
                    if (channel == 2) return 5;
                    return 0;
                }
                if (fmt == GL_RGB5_A1) {
                    if (channel < 3) return 5;
                    return 1;
                }
                if (fmt == GL_RGBA4) return 4;
                if (fmt == GL_RGB10_A2 || fmt == GL_RGB10_A2UI) {
                    if (channel < 3) return 10;
                    return 2;
                }
                if (fmt == GL_RGB10) {
                    return (channel < 3) ? 10 : 0;
                }
                if (fmt == GL_R11F_G11F_B10F) {
                    if (channel == 0 || channel == 1) return 11;
                    if (channel == 2) return 10;
                    return 0;
                }
                if (fmt == GL_RGB9_E5) {
                    return (channel < 3) ? 9 : 0;
                }
                if (fmt == GL_R3_G3_B2) {
                    if (channel == 0 || channel == 1) return 3;
                    if (channel == 2) return 2;
                    return 0;
                }
                if (fmt == GL_RGB4) {
                    return (channel < 3) ? 4 : 0;
                }
                if (fmt == GL_RGB5) {
                    return (channel < 3) ? 5 : 0;
                }
                if (fmt == GL_RGB12) {
                    return (channel < 3) ? 12 : 0;
                }
                if (fmt == GL_RGBA2) {
                    return 2;
                }
                if (fmt == GL_RGBA12) {
                    return 12;
                }
                // Depth-only / stencil-only: no color channels.
                if (isDepthFormat(fmt) || isStencilFormat(fmt)) {
                    return 0;
                }
                // Unknown / unrecognised — default to 8 on all
                // channels for Phase A compatibility (matches the
                // old behaviour).
                return 8;
            };
            switch (pname) {
                case GL_TEXTURE_RED_SIZE:   *params = channelSize(0); break;
                case GL_TEXTURE_GREEN_SIZE: *params = channelSize(1); break;
                case GL_TEXTURE_BLUE_SIZE:  *params = channelSize(2); break;
                case GL_TEXTURE_ALPHA_SIZE: *params = channelSize(3); break;
                case GL_TEXTURE_LUMINANCE_SIZE: *params = legacyLuminanceSize(); break;
                case GL_TEXTURE_INTENSITY_SIZE: *params = legacyIntensitySize(); break;
                default: *params = 0; break;
            }
            return true;
        }
        case GL_TEXTURE_DEPTH_SIZE: {
            const GLenum fmt = desc.internalFormat;
            if (fmt == GL_DEPTH_COMPONENT16) { *params = 16; return true; }
            if (fmt == GL_DEPTH_COMPONENT24 || fmt == GL_DEPTH24_STENCIL8) { *params = 24; return true; }
            if (fmt == GL_DEPTH_COMPONENT || fmt == GL_DEPTH_COMPONENT32
                || fmt == GL_DEPTH_COMPONENT32F
                || fmt == GL_DEPTH32F_STENCIL8) { *params = 32; return true; }
            *params = 0;
            return true;
        }
        case GL_TEXTURE_STENCIL_SIZE: {
            const GLenum fmt = desc.internalFormat;
            if (fmt == GL_STENCIL_INDEX8 || fmt == GL_STENCIL_INDEX
                || fmt == GL_DEPTH24_STENCIL8 || fmt == GL_DEPTH32F_STENCIL8
                || fmt == GL_DEPTH_STENCIL) { *params = 8; return true; }
            *params = 0;
            return true;
        }
        case GL_TEXTURE_SHARED_SIZE:
            *params = (desc.internalFormat == GL_RGB9_E5) ? 5 : 0;
            return true;
        case GL_TEXTURE_RED_TYPE:
        case GL_TEXTURE_GREEN_TYPE:
        case GL_TEXTURE_BLUE_TYPE:
        case GL_TEXTURE_ALPHA_TYPE: {
            // GL 4.6 Table 8.12 / §8.11.2. Reports the component
            // type of the channel (UNSIGNED_NORMALIZED, FLOAT,
            // INT, …) — but only for channels the internal format
            // actually provides. Non-present channels return 0.
            const GLenum fmt = desc.internalFormat;
            auto channelIdx = [pname]() -> int {
                switch (pname) {
                    case GL_TEXTURE_RED_TYPE:   return 0;
                    case GL_TEXTURE_GREEN_TYPE: return 1;
                    case GL_TEXTURE_BLUE_TYPE:  return 2;
                    case GL_TEXTURE_ALPHA_TYPE: return 3;
                    default: return 0;
                }
            }();
            GLenum sizePname = GL_TEXTURE_RED_SIZE;
            switch (pname) {
                case GL_TEXTURE_RED_TYPE:   sizePname = GL_TEXTURE_RED_SIZE; break;
                case GL_TEXTURE_GREEN_TYPE: sizePname = GL_TEXTURE_GREEN_SIZE; break;
                case GL_TEXTURE_BLUE_TYPE:  sizePname = GL_TEXTURE_BLUE_SIZE; break;
                case GL_TEXTURE_ALPHA_TYPE: sizePname = GL_TEXTURE_ALPHA_SIZE; break;
                default: break;
            }
            GLint channelBits = 0;
            if (!getTextureLevelParameteriv(texture, level, sizePname,
                                            &channelBits, requestTarget)) {
                return false;
            }
            if (channelBits <= 0) {
                *params = GL_NONE;
                return true;
            }
            // Determine how many channels this format provides.
            auto match = [fmt](std::initializer_list<GLenum> lst) {
                for (GLenum f : lst) if (f == fmt) return true;
                return false;
            };
            if (isDepthFormat(fmt) || isStencilFormat(fmt)) {
                *params = GL_NONE;
                return true;
            }
            int nChannels = 4;  // default (RGBA)
            if (match({GL_R8, GL_SR8_EXT, GL_R8_SNORM, GL_R16, GL_R16_SNORM, GL_R16F, GL_R32F,
                       GL_R8I, GL_R8UI, GL_R16I, GL_R16UI, GL_R32I, GL_R32UI,
                       GL_COMPRESSED_RED_RGTC1, GL_COMPRESSED_SIGNED_RED_RGTC1})) {
                nChannels = 1;
            } else if (match({GL_RG8, GL_SRG8_EXT, GL_RG8_SNORM, GL_RG16, GL_RG16_SNORM, GL_RG16F, GL_RG32F,
                              GL_RG8I, GL_RG8UI, GL_RG16I, GL_RG16UI, GL_RG32I, GL_RG32UI,
                              GL_COMPRESSED_RG_RGTC2, GL_COMPRESSED_SIGNED_RG_RGTC2})) {
                nChannels = 2;
            } else if (match({GL_RGB8, GL_RGB8_SNORM, GL_RGB16, GL_RGB16_SNORM, GL_RGB16F, GL_RGB32F,
                              GL_RGB8I, GL_RGB8UI, GL_RGB16I, GL_RGB16UI, GL_RGB32I, GL_RGB32UI,
                              GL_SRGB, GL_SRGB8, GL_RGB, GL_RGB565,
                              GL_R11F_G11F_B10F, GL_RGB9_E5, GL_R3_G3_B2, GL_RGB4, GL_RGB5,
                              GL_RGB10, GL_RGB12})) {
                nChannels = 3;
            }
            if (channelIdx >= nChannels) {
                *params = 0;
                return true;
            }
            *params = componentType(fmt);
            return true;
        }
        case GL_TEXTURE_LUMINANCE_TYPE:
        case GL_TEXTURE_INTENSITY_TYPE: {
            const GLenum sizePname = (pname == GL_TEXTURE_LUMINANCE_TYPE)
                ? GL_TEXTURE_LUMINANCE_SIZE
                : GL_TEXTURE_INTENSITY_SIZE;
            GLint channelBits = 0;
            if (!getTextureLevelParameteriv(texture, level, sizePname,
                                            &channelBits, requestTarget)) {
                return false;
            }
            *params = (channelBits > 0) ? componentType(desc.internalFormat)
                                        : GL_NONE;
            return true;
        }
        case GL_TEXTURE_DEPTH_TYPE: {
            GLenum fmt = desc.internalFormat;
            if (fmt == GL_DEPTH_COMPONENT32F || fmt == GL_DEPTH32F_STENCIL8) {
                *params = GL_FLOAT;
            } else if (fmt == GL_DEPTH_COMPONENT16 || fmt == GL_DEPTH_COMPONENT24
                       || fmt == GL_DEPTH_COMPONENT32 || fmt == GL_DEPTH_COMPONENT
                       || fmt == GL_DEPTH24_STENCIL8 || fmt == GL_DEPTH_STENCIL) {
                *params = GL_UNSIGNED_NORMALIZED;
            } else {
                *params = GL_NONE;
            }
            return true;
        }
        case GL_TEXTURE_SAMPLES:                 *params = desc.samples; return true;
        // GL 4.6 core section 8.11: whether the multisample image uses fixed
        // sample locations; the initial TRUE for any other image.
        case GL_TEXTURE_FIXED_SAMPLE_LOCATIONS:
            *params = static_cast<GLint>(desc.fixedSampleLocations);
            return true;
        case GL_TEXTURE_COMPRESSED:
            *params = isCompressedInternalFormat(desc.internalFormat) ? GL_TRUE : GL_FALSE;
            return true;
        case GL_TEXTURE_COMPRESSED_IMAGE_SIZE: {
            const CompressedBlockInfo block = compressedBlockInfoForInternalFormat(desc.internalFormat);
            if (block.bytes == 0) {
                *params = 0;
                return true;
            }
            const NSUInteger blocksX = ceilDivBlocks(static_cast<NSUInteger>(std::max<GLsizei>(desc.width, 1)), block.width);
            const NSUInteger blocksY = ceilDivBlocks(static_cast<NSUInteger>(std::max<GLsizei>(desc.height, 1)), block.height);
            const NSUInteger blocksZ = ceilDivBlocks(static_cast<NSUInteger>(std::max<GLsizei>(desc.depth, 1)), block.depth);
            *params = static_cast<GLint>(blocksX * blocksY * blocksZ * block.bytes);
            return true;
        }
        case GL_TEXTURE_BUFFER_DATA_STORE_BINDING:
            // Per GL 4.6 Table 8.23 — returns the name of the buffer
            // object used as the data store for this texture.
            *params = static_cast<GLint>(desc.sourceBuffer);
            return true;
        case GL_TEXTURE_BUFFER_OFFSET:
            *params = static_cast<GLint>(desc.bufferOffset);
            return true;
        case GL_TEXTURE_BUFFER_SIZE:
            // CTS `texture_buffer.texture_buffer_max_size` allocates a
            // 128MB buffer texture and asserts this query returns the
            // allocated size (134217728 bytes on the stock corpus).
            *params = static_cast<GLint>(desc.bufferSize);
            return true;
        default:
            pushError(GL_INVALID_ENUM);
            return false;
    }
}

bool GLContext::getTextureLevelParameterfv(GLuint texture, GLint level, GLenum pname, GLfloat* params) {
    if (!params) { pushError(GL_INVALID_VALUE); return false; }
    GLint intVal = 0;
    if (!getTextureLevelParameteriv(texture, level, pname, &intVal)) {
        return false;
    }
    *params = static_cast<GLfloat>(intVal);
    return true;
}

// GetTexImage, GetnTexImage, GetTextureImage and their EXT forms. The level
// is packed bottom to top by getTextureImageRows; while PACK_INVERT_MESA is
// TRUE (GL_MESA_pack_invert) the rows of each image are then put in
// top-to-bottom order, the images of a three-dimensional, array or whole
// cube map level each on their own, as the pack laid them out.
bool GLContext::getTextureImage(GLuint texture, GLint level, GLenum format,
                                GLenum type, GLsizei bufSize, void* pixels,
                                GLenum requestTarget) {
    if (!getTextureImageRows(texture, level, format, type, bufSize, pixels,
                             requestTarget)) {
        return false;
    }
    const GLPixelStoreState& pack = impl_->state->pixelStore();
    if (pack.packInvertMesa != GL_TRUE) {
        return true;
    }
    const bool packPBOBound =
        impl_->state->boundBuffer(GL_PIXEL_PACK_BUFFER) != 0;
    if (pixels == nullptr && !packPBOBound) {
        return true;
    }
    GLTextureObject* obj = nullptr;
    if (texture == 0 && requestTarget != 0 && appglCompatProfileEnabled()) {
        obj = impl_->compatDefaultTexture(requestTarget);
    } else {
        obj = impl_->objects->textures().get(texture);
    }
    if (obj == nullptr) {
        return true;
    }
    const int face = Impl::cubeFaceIndexForTarget(requestTarget);
    const bool wholeCube = obj->target == GL_TEXTURE_CUBE_MAP && face < 0;
    const GLTextureImageLevel* image = nullptr;
    if (obj->target == GL_TEXTURE_CUBE_MAP && !obj->sparseTexture) {
        const auto& faceLevels =
            obj->cubeFaceLevels[static_cast<std::size_t>(face >= 0 ? face : 0)];
        const auto it = faceLevels.find(level);
        if (it != faceLevels.end() && it->second.defined) {
            image = &it->second;
        }
    } else {
        const auto it = obj->levels.find(level);
        if (it != obj->levels.end() && it->second.defined) {
            image = &it->second;
        }
    }
    if (image == nullptr) {
        return true;
    }
    const std::size_t width =
        static_cast<std::size_t>(std::max<GLsizei>(image->desc.width, 1));
    const std::size_t height =
        static_cast<std::size_t>(std::max<GLsizei>(image->desc.height, 1));
    std::size_t depth = 1;
    switch (obj->target) {
        case GL_TEXTURE_3D:
            depth = static_cast<std::size_t>(std::max<GLsizei>(image->desc.depth, 1));
            break;
        case GL_TEXTURE_2D_ARRAY:
        case GL_TEXTURE_CUBE_MAP_ARRAY:
            depth = static_cast<std::size_t>(std::max<GLsizei>(
                std::max<GLsizei>(image->desc.depth, image->desc.layers), 1));
            break;
        case GL_TEXTURE_CUBE_MAP:
            depth = wholeCube ? 6u : 1u;
            break;
        default:
            break;
    }
    const std::size_t elementBytes = bytesPerPixel(format, type);
    if (elementBytes == 0 || height < 2) {
        return true;
    }
    void* destination = pixels;
    if (packPBOBound) {
        auto [resolved, resolvedOk] = impl_->resolvePackPBO(
            pixels, packedImageBytes(width, height, depth, elementBytes, pack),
            std::max<std::size_t>(bytesPerComponent(type), 1));
        if (!resolvedOk) {
            return true;
        }
        destination = resolved;
    }
    appglInvertPackedRows(static_cast<std::uint8_t*>(destination), width, height,
                          depth, elementBytes, pack, true);
    return true;
}

bool GLContext::getTextureImageRows(GLuint texture, GLint level, GLenum format,
                                    GLenum type, GLsizei bufSize, void* pixels,
                                    GLenum requestTarget) {
    GLTextureObject* obj = nullptr;
    if (texture == 0 && requestTarget != 0 && appglCompatProfileEnabled()) {
        obj = impl_->compatDefaultTexture(requestTarget);
    } else {
        obj = impl_->objects->textures().get(texture);
    }
    if (!obj) { pushError(GL_INVALID_OPERATION); return false; }
    // GL 4.6 §8.11.4: multisample textures can't be read via GetTextureImage.
    if (obj->target == GL_TEXTURE_2D_MULTISAMPLE ||
        obj->target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // GL 4.6 core section 8.11.4: GetTextureImage returns all six faces
    // of a cube map texture, which must then be cube complete
    // (INVALID_OPERATION). GetTexImage and GetnTexImage name one face
    // through a face target and return that face's image alone: the rule
    // is not theirs. Cube completeness is tracked by the cubeFacesDefined
    // bitmask (0x3F == all six).
    if (obj->target == GL_TEXTURE_CUBE_MAP &&
        Impl::cubeFaceIndexForTarget(requestTarget) < 0 &&
        (obj->cubeFacesDefined & 0x3F) != 0x3F) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // GL 4.6 §8.11.4: format-vs-internalFormat compatibility.
    //  - color format ←→ non-color base internal format: INVALID_OPERATION
    //  - DEPTH_COMPONENT / DEPTH_STENCIL / STENCIL_INDEX requested on a
    //    texture whose base internal format doesn't match: INVALID_OPERATION
    //  - integer-format ←→ non-integer-internal mismatch (either way):
    //    INVALID_OPERATION
    {
        const GLenum internalFmt = obj->desc.internalFormat;
        const bool formatIsDepth = (format == GL_DEPTH_COMPONENT);
        const bool formatIsStencil = (format == GL_STENCIL_INDEX);
        const bool formatIsDS = (format == GL_DEPTH_STENCIL);
        // EXT_texture_integer also defines ALPHA_INTEGER_EXT,
        // LUMINANCE_INTEGER_EXT and LUMINANCE_ALPHA_INTEGER_EXT as integer
        // *external* formats (new Table 3.6 rows). Leaving them out made the
        // integer/non-integer agreement test below reject every legal
        // single-channel integer readback: glGetTexImage(GL_RGBA32I,
        // GL_ALPHA_INTEGER) returned GL_INVALID_OPERATION and left the
        // destination untouched, and the A/L/LA integer textures could not be
        // read back in their own base format at all.
        const bool formatIsIntegerChannel =
            (format == GL_RED_INTEGER
             || format == GL_GREEN_INTEGER || format == GL_BLUE_INTEGER
             || format == GL_RG_INTEGER
             || format == GL_RGB_INTEGER || format == GL_BGR_INTEGER
             || format == GL_RGBA_INTEGER || format == GL_BGRA_INTEGER
             || format == GL_ALPHA_INTEGER_EXT
             || format == GL_LUMINANCE_INTEGER_EXT
             || format == GL_LUMINANCE_ALPHA_INTEGER_EXT);
        const bool formatIsColor =
            !formatIsDepth && !formatIsStencil && !formatIsDS;
        const bool internalIsDepth = isDepthFormat(internalFmt);
        const bool internalIsStencil = isStencilFormat(internalFmt);
        const bool internalIsDS =
            (internalFmt == GL_DEPTH_STENCIL ||
             internalFmt == GL_DEPTH24_STENCIL8 ||
             internalFmt == GL_DEPTH32F_STENCIL8);
        const bool internalIsColor = !internalIsDepth && !internalIsStencil;
        // Same table as the glReadPixels admission check — share the one
        // predicate. The inline copy this replaces omitted every
        // EXT_texture_integer A/L/I format, so glGetTexImage(
        // GL_RGBA_INTEGER) off an INTENSITY32I texture was rejected with
        // GL_INVALID_OPERATION.
        const bool internalIsInteger = Impl::isIntegerInternalFormat(internalFmt);

        // format is color but internal isn't
        if (formatIsColor && !internalIsColor) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        // DEPTH_COMPONENT requires depth (combined DS counts)
        if (formatIsDepth && !(internalIsDepth || internalIsDS)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        // DEPTH_STENCIL requires combined DS
        if (formatIsDS && !internalIsDS) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        // STENCIL_INDEX requires stencil (combined DS counts)
        if (formatIsStencil && !(internalIsStencil || internalIsDS)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        // Integer / non-integer mismatch on color formats
        if (internalIsColor && (formatIsIntegerChannel != internalIsInteger)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
    }
    // GL 4.6 §8.11.4 + Table 8.8: the (format, type) pair must be a
    // spec-legal combination even at readback. Silent-accept of e.g.
    // (GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT_5_6_5) surfaces as CTS's
    // "Expected error but got no GL error" on every depth_component*
    // test, since CTS's isFormatValid rejects packed-type mismatches.
    if (!isFormatTypeCompatible_extern(format, type)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // GL 4.6 §8.11.4: negative level is INVALID_VALUE. Must run BEFORE
    // the `static_cast<NSUInteger>(level)` below or the wrap-to-huge will
    // both mis-compute texture extents AND crash AGX inside `getBytes`.
    if (level < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // Rectangle textures carry no mipmap chain (GL 4.6 §8.11.4).
    if (obj->target == GL_TEXTURE_RECTANGLE && level != 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // Sprint 15 Day 26 (CKPT199): GL 4.6 §8.5 / §18.3.1 — when
    // GL_PIXEL_PACK_BUFFER is bound, `pixels` is a BYTE OFFSET into the
    // bound PBO, NOT a client pointer. Offset 0 is perfectly legal.
    // Sister to `readPixels` PBO handling at line 8906-8942 (Cowork
    // TARGET 1 root-cause finding: getTextureImage lacked the PBO arm
    // that readPixels has, so all `gl.getTexImage(..., 0)` calls under
    // a bound PBO silently no-op'd at the `pixels == nullptr` early-
    // return below — leaving the PBO at its 0xaa CTS sentinel fill,
    // which on UNorm8 readback decodes to 0xaa/255.0 = 0.666667 and
    // produces the test's "expected 0 got 0.666667" gradient mismatch.
    // Affects packed_pixels.pbo_rectangle.* family — 15+ test cluster
    // win path.
    const bool packPBOBound =
        impl_->state->boundBuffer(GL_PIXEL_PACK_BUFFER) != 0;
    // Null-pixel early-out only when no PBO is bound — otherwise null
    // (== offset 0) is a valid PBO destination.
    if (pixels == nullptr && !packPBOBound) return true;

    const int requestedCubeFaceIndex =
        Impl::cubeFaceIndexForTarget(requestTarget);
    // GetTexImage returns texel row 0 first (GL 4.6 core section 8.11.4).
    // The rows of the image a request reads run in the order the writer of
    // THAT image recorded (GLTextureImageLevel::framebufferYFlipped: the
    // level's own record, a cube map face's own record, the storage level a
    // view names), not in an order a framebuffer writer of another level or
    // face of the texture stored. The texture's two flags still bound the
    // reversal: a draw that samples its own attachment under the lower-left
    // origin keeps the rows it found and clears them.
    const auto imageRowsFlipped = [&](GLint layer) -> bool {
        return (obj->wasFramebufferRenderedTo || obj->wasViewportRenderedTo) &&
            impl_->textureLevelRowsFlipped(*obj, level, layer);
    };
    const GLint requestedImageLayer =
        requestedCubeFaceIndex >= 0 ? requestedCubeFaceIndex : 0;
    const auto levelImageForReadback = [&]() -> const GLTextureImageLevel* {
        if (obj->target == GL_TEXTURE_CUBE_MAP &&
            !obj->sparseTexture &&
            requestedCubeFaceIndex >= 0) {
            const auto& faceLevels = obj->cubeFaceLevels[
                static_cast<std::size_t>(requestedCubeFaceIndex)];
            const auto faceIt = faceLevels.find(level);
            if (faceIt != faceLevels.end() && faceIt->second.defined) {
                return &faceIt->second;
            }
            return nullptr;
        }
        const auto levelIt = obj->levels.find(level);
        if (levelIt != obj->levels.end() && levelIt->second.defined) {
            return &levelIt->second;
        }
        return nullptr;
    };
    const auto isDecompressibleS3TCInternalFormat = [](GLenum internalFormat) -> bool {
        switch (appgl::s3tc::linearFormat(internalFormat)) {
            case GL_COMPRESSED_RGB_S3TC_DXT1_EXT:
            case GL_COMPRESSED_RGBA_S3TC_DXT1_EXT:
            case GL_COMPRESSED_RGBA_S3TC_DXT3_EXT:
            case GL_COMPRESSED_RGBA_S3TC_DXT5_EXT:
                return true;
            default:
                return false;
        }
    };
    const auto textureDepthForReadback = [&](const GLTextureDesc& desc) -> GLsizei {
        switch (obj->target) {
            case GL_TEXTURE_3D:
                return std::max<GLsizei>(desc.depth, 1);
            case GL_TEXTURE_1D_ARRAY:
            case GL_TEXTURE_2D_ARRAY:
            case GL_TEXTURE_CUBE_MAP_ARRAY:
                return std::max<GLsizei>(
                    std::max<GLsizei>(desc.depth, desc.layers), 1);
            default:
                return 1;
        }
    };
    const auto packRequiredBytesForReadback =
        [&](const GLTextureDesc& desc, std::size_t dstPixelBytes) -> std::size_t {
            return packedImageBytes(
                static_cast<std::size_t>(std::max<GLsizei>(desc.width, 1)),
                static_cast<std::size_t>(std::max<GLsizei>(desc.height, 1)),
                static_cast<std::size_t>(textureDepthForReadback(desc)),
                dstPixelBytes, impl_->state->pixelStore());
        };
    const auto decodeS3TCLevelToRGBA8 =
        [&](const GLTextureImageLevel& image,
            std::vector<std::uint8_t>& outRGBA8) -> bool {
            if (!isDecompressibleS3TCInternalFormat(image.desc.internalFormat) ||
                image.compressedData.empty()) {
                return false;
            }
            // An sRGB S3TC level holds its linear sibling's blocks; the
            // stored (sRGB-encoded) values are returned without conversion.
            const GLenum s3tcFormat =
                appgl::s3tc::linearFormat(image.desc.internalFormat);
            const CompressedBlockInfo block =
                compressedBlockInfoForInternalFormat(image.desc.internalFormat);
            if (block.width != 4u || block.height != 4u ||
                block.depth != 1u ||
                (block.bytes != 8u && block.bytes != 16u)) {
                return false;
            }

            const std::size_t width =
                static_cast<std::size_t>(std::max<GLsizei>(image.desc.width, 1));
            const std::size_t height =
                static_cast<std::size_t>(std::max<GLsizei>(image.desc.height, 1));
            const std::size_t depth =
                static_cast<std::size_t>(textureDepthForReadback(image.desc));
            const std::size_t blocksX =
                static_cast<std::size_t>(ceilDivBlocks(
                    static_cast<NSUInteger>(width), block.width));
            const std::size_t blocksY =
                static_cast<std::size_t>(ceilDivBlocks(
                    static_cast<NSUInteger>(height), block.height));
            const std::size_t bytesPerSlice = blocksX * blocksY * block.bytes;
            const std::size_t requiredBytes = bytesPerSlice * depth;
            if (image.compressedData.size() < requiredBytes) {
                return false;
            }

            outRGBA8.assign(width * height * depth * 4u, 0u);
            const auto readLE16 = [](const std::uint8_t* bytes) -> std::uint16_t {
                return static_cast<std::uint16_t>(
                    static_cast<std::uint16_t>(bytes[0]) |
                    (static_cast<std::uint16_t>(bytes[1]) << 8));
            };
            const auto expand565 = [](std::uint16_t packed,
                                      std::uint8_t rgba[4]) {
                const std::uint8_t r =
                    static_cast<std::uint8_t>(((packed >> 11) & 0x1fu) * 255u / 31u);
                const std::uint8_t g =
                    static_cast<std::uint8_t>(((packed >> 5) & 0x3fu) * 255u / 63u);
                const std::uint8_t b =
                    static_cast<std::uint8_t>((packed & 0x1fu) * 255u / 31u);
                rgba[0] = r;
                rgba[1] = g;
                rgba[2] = b;
                rgba[3] = 255u;
            };
            const auto buildColorTable = [&](const std::uint8_t* colorBlock,
                                             GLenum internalFormat,
                                             std::uint8_t colors[4][4]) {
                const std::uint16_t c0 = readLE16(colorBlock);
                const std::uint16_t c1 = readLE16(colorBlock + 2);
                expand565(c0, colors[0]);
                expand565(c1, colors[1]);
                // DXT3/DXT5 carry alpha separately and always use the
                // 4-colour ramp. BOTH DXT1 variants pick their mode from the
                // c0/c1 ordering: c0 <= c1 selects the 3-colour ramp whose
                // index 3 is black. The variants differ only in that index
                // 3's alpha is 1.0 for the RGB format (whose alpha is defined
                // to be 1.0 everywhere) and 0.0 for the RGBA format, where it
                // is the one-bit punch-through. Forcing RGB_DXT1 to four
                // colours here decoded that black texel as the c0/c1 endpoint
                // colour instead.
                const bool forceFourColor =
                    internalFormat == GL_COMPRESSED_RGBA_S3TC_DXT3_EXT ||
                    internalFormat == GL_COMPRESSED_RGBA_S3TC_DXT5_EXT ||
                    c0 > c1;
                if (forceFourColor) {
                    for (std::size_t c = 0; c < 3u; ++c) {
                        colors[2][c] = static_cast<std::uint8_t>(
                            (2u * colors[0][c] + colors[1][c]) / 3u);
                        colors[3][c] = static_cast<std::uint8_t>(
                            (colors[0][c] + 2u * colors[1][c]) / 3u);
                    }
                    colors[2][3] = 255u;
                    colors[3][3] = 255u;
                    return;
                }
                for (std::size_t c = 0; c < 3u; ++c) {
                    colors[2][c] = static_cast<std::uint8_t>(
                        (static_cast<unsigned>(colors[0][c]) +
                         static_cast<unsigned>(colors[1][c])) / 2u);
                    colors[3][c] = 0u;
                }
                colors[2][3] = 255u;
                colors[3][3] =
                    internalFormat == GL_COMPRESSED_RGB_S3TC_DXT1_EXT
                        ? 255u
                        : 0u;
            };
            const auto decodeExplicitAlphaDXT3 =
                [](const std::uint8_t* blockBytes, std::uint8_t alphas[16]) {
                    for (std::size_t i = 0; i < 16u; ++i) {
                        const std::uint8_t packed = blockBytes[i / 2u];
                        const std::uint8_t nibble = (i & 1u) != 0u
                            ? static_cast<std::uint8_t>(packed >> 4)
                            : static_cast<std::uint8_t>(packed & 0x0fu);
                        alphas[i] = static_cast<std::uint8_t>(nibble * 17u);
                    }
                };
            const auto decodeInterpolatedAlphaDXT5 =
                [](const std::uint8_t* blockBytes, std::uint8_t alphas[16]) {
                    std::uint8_t table[8] = {};
                    table[0] = blockBytes[0];
                    table[1] = blockBytes[1];
                    if (table[0] > table[1]) {
                        table[2] = static_cast<std::uint8_t>((6u * table[0] + table[1]) / 7u);
                        table[3] = static_cast<std::uint8_t>((5u * table[0] + 2u * table[1]) / 7u);
                        table[4] = static_cast<std::uint8_t>((4u * table[0] + 3u * table[1]) / 7u);
                        table[5] = static_cast<std::uint8_t>((3u * table[0] + 4u * table[1]) / 7u);
                        table[6] = static_cast<std::uint8_t>((2u * table[0] + 5u * table[1]) / 7u);
                        table[7] = static_cast<std::uint8_t>((table[0] + 6u * table[1]) / 7u);
                    } else {
                        table[2] = static_cast<std::uint8_t>((4u * table[0] + table[1]) / 5u);
                        table[3] = static_cast<std::uint8_t>((3u * table[0] + 2u * table[1]) / 5u);
                        table[4] = static_cast<std::uint8_t>((2u * table[0] + 3u * table[1]) / 5u);
                        table[5] = static_cast<std::uint8_t>((table[0] + 4u * table[1]) / 5u);
                        table[6] = 0u;
                        table[7] = 255u;
                    }
                    std::uint64_t alphaBits = 0;
                    for (std::size_t byte = 0; byte < 6u; ++byte) {
                        alphaBits |=
                            static_cast<std::uint64_t>(blockBytes[2u + byte]) <<
                            (8u * byte);
                    }
                    for (std::size_t i = 0; i < 16u; ++i) {
                        const std::size_t index =
                            static_cast<std::size_t>((alphaBits >> (3u * i)) & 0x7u);
                        alphas[i] = table[index];
                    }
                };

            for (std::size_t z = 0; z < depth; ++z) {
                const std::uint8_t* sliceBase =
                    image.compressedData.data() + z * bytesPerSlice;
                for (std::size_t blockY = 0; blockY < blocksY; ++blockY) {
                    for (std::size_t blockX = 0; blockX < blocksX; ++blockX) {
                        const std::uint8_t* blockBytes =
                            sliceBase + (blockY * blocksX + blockX) * block.bytes;
                        const std::uint8_t* colorBlock = blockBytes;
                        std::uint8_t alphas[16] = {};
                        for (std::size_t i = 0; i < 16u; ++i) {
                            alphas[i] = 255u;
                        }
                        if (s3tcFormat ==
                            GL_COMPRESSED_RGBA_S3TC_DXT3_EXT) {
                            decodeExplicitAlphaDXT3(blockBytes, alphas);
                            colorBlock = blockBytes + 8u;
                        } else if (s3tcFormat ==
                                   GL_COMPRESSED_RGBA_S3TC_DXT5_EXT) {
                            decodeInterpolatedAlphaDXT5(blockBytes, alphas);
                            colorBlock = blockBytes + 8u;
                        }

                        std::uint8_t colors[4][4] = {};
                        buildColorTable(
                            colorBlock, s3tcFormat, colors);
                        const std::uint32_t colorBits =
                            static_cast<std::uint32_t>(colorBlock[4]) |
                            (static_cast<std::uint32_t>(colorBlock[5]) << 8u) |
                            (static_cast<std::uint32_t>(colorBlock[6]) << 16u) |
                            (static_cast<std::uint32_t>(colorBlock[7]) << 24u);
                        for (std::size_t localY = 0; localY < 4u; ++localY) {
                            const std::size_t y = blockY * 4u + localY;
                            if (y >= height) {
                                continue;
                            }
                            for (std::size_t localX = 0; localX < 4u; ++localX) {
                                const std::size_t x = blockX * 4u + localX;
                                if (x >= width) {
                                    continue;
                                }
                                const std::size_t localIndex = localY * 4u + localX;
                                const std::size_t colorIndex =
                                    static_cast<std::size_t>(
                                        (colorBits >> (2u * localIndex)) & 0x3u);
                                std::uint8_t* dst =
                                    outRGBA8.data() +
                                    (((z * height + y) * width + x) * 4u);
                                dst[0] = colors[colorIndex][0];
                                dst[1] = colors[colorIndex][1];
                                dst[2] = colors[colorIndex][2];
                                dst[3] =
                                    (s3tcFormat ==
                                         GL_COMPRESSED_RGBA_S3TC_DXT3_EXT ||
                                     s3tcFormat ==
                                         GL_COMPRESSED_RGBA_S3TC_DXT5_EXT)
                                    ? alphas[localIndex]
                                    : colors[colorIndex][3];
                            }
                        }
                    }
                }
            }
            return true;
        };
    // Pack one decoded RGBA8 texel into a packed destination type. Field i of
    // the packed word takes RGBA component order[i], per the base format.
    // Returns false for any format/type combination this helper does not
    // implement, so the caller can fall through unchanged.
    const auto packedTexelFromRGBA8 =
        [&](const std::uint8_t rgba[4], std::uint8_t* dp) -> bool {
            int order[4] = {0, 1, 2, 3};
            std::size_t fields = 0;
            switch (format) {
                case GL_RGB:
                    order[0] = 0; order[1] = 1; order[2] = 2; fields = 3; break;
                case GL_BGR:
                    order[0] = 2; order[1] = 1; order[2] = 0; fields = 3; break;
                case GL_RGBA:
                    order[0] = 0; order[1] = 1; order[2] = 2; order[3] = 3;
                    fields = 4; break;
                case GL_BGRA:
                    order[0] = 2; order[1] = 1; order[2] = 0; order[3] = 3;
                    fields = 4; break;
                default:
                    return false;
            }
            const auto q = [&](std::size_t field, unsigned bits) -> std::uint32_t {
                const unsigned maxVal = (1u << bits) - 1u;
                const unsigned v = rgba[order[field]];
                return static_cast<std::uint32_t>((v * maxVal + 127u) / 255u);
            };
            const auto put16 = [&](std::uint16_t v) { std::memcpy(dp, &v, 2); };
            const auto put32 = [&](std::uint32_t v) { std::memcpy(dp, &v, 4); };
            switch (type) {
                case GL_UNSIGNED_BYTE_3_3_2:
                    if (fields != 3) return false;
                    dp[0] = static_cast<std::uint8_t>(
                        (q(0, 3) << 5) | (q(1, 3) << 2) | q(2, 2));
                    return true;
                case GL_UNSIGNED_BYTE_2_3_3_REV:
                    if (fields != 3) return false;
                    dp[0] = static_cast<std::uint8_t>(
                        (q(2, 2) << 6) | (q(1, 3) << 3) | q(0, 3));
                    return true;
                case GL_UNSIGNED_SHORT_5_6_5:
                    if (fields != 3) return false;
                    put16(static_cast<std::uint16_t>(
                        (q(0, 5) << 11) | (q(1, 6) << 5) | q(2, 5)));
                    return true;
                case GL_UNSIGNED_SHORT_5_6_5_REV:
                    if (fields != 3) return false;
                    put16(static_cast<std::uint16_t>(
                        (q(2, 5) << 11) | (q(1, 6) << 5) | q(0, 5)));
                    return true;
                case GL_UNSIGNED_SHORT_4_4_4_4:
                    if (fields != 4) return false;
                    put16(static_cast<std::uint16_t>(
                        (q(0, 4) << 12) | (q(1, 4) << 8) |
                        (q(2, 4) << 4) | q(3, 4)));
                    return true;
                case GL_UNSIGNED_SHORT_4_4_4_4_REV:
                    if (fields != 4) return false;
                    put16(static_cast<std::uint16_t>(
                        (q(3, 4) << 12) | (q(2, 4) << 8) |
                        (q(1, 4) << 4) | q(0, 4)));
                    return true;
                case GL_UNSIGNED_SHORT_5_5_5_1:
                    if (fields != 4) return false;
                    put16(static_cast<std::uint16_t>(
                        (q(0, 5) << 11) | (q(1, 5) << 6) |
                        (q(2, 5) << 1) | q(3, 1)));
                    return true;
                case GL_UNSIGNED_SHORT_1_5_5_5_REV:
                    if (fields != 4) return false;
                    put16(static_cast<std::uint16_t>(
                        (q(3, 1) << 15) | (q(2, 5) << 10) |
                        (q(1, 5) << 5) | q(0, 5)));
                    return true;
                case GL_UNSIGNED_INT_8_8_8_8:
                    if (fields != 4) return false;
                    put32((q(0, 8) << 24) | (q(1, 8) << 16) |
                          (q(2, 8) << 8) | q(3, 8));
                    return true;
                case GL_UNSIGNED_INT_8_8_8_8_REV:
                    if (fields != 4) return false;
                    put32((q(3, 8) << 24) | (q(2, 8) << 16) |
                          (q(1, 8) << 8) | q(0, 8));
                    return true;
                case GL_UNSIGNED_INT_10_10_10_2:
                    if (fields != 4) return false;
                    put32((q(0, 10) << 22) | (q(1, 10) << 12) |
                          (q(2, 10) << 2) | q(3, 2));
                    return true;
                case GL_UNSIGNED_INT_2_10_10_10_REV:
                    if (fields != 4) return false;
                    put32((q(3, 2) << 30) | (q(2, 10) << 20) |
                          (q(1, 10) << 10) | q(0, 10));
                    return true;
                default:
                    return false;
            }
        };
    // glGetTexImage of a compressed level into a *packed* destination type.
    // The decoded RGBA8 cannot go through copySimpleTextureLevelShadow: that
    // helper is component-oriented and rejects packed types outright (see the
    // `if (isPackedPixelType(type)) return false;` guard in GLContext.mm), so
    // the readback used to write nothing at all — which is exactly why
    // `s3tc-targeted` read back its own 0xBEEF poison from all four probes.
    // Pack here instead, scoped to this S3TC decode path.
    const auto writeDecodedRGBA8AsPackedType =
        [&](const std::vector<std::uint8_t>& rgba8,
            const GLTextureDesc& desc,
            void* dstPixels) -> bool {
            const GLPixelStoreState& packStore = impl_->state->pixelStore();
            if (dstPixels == nullptr || packStore.packSwapBytes == GL_TRUE) {
                return false;
            }
            const std::size_t dstPixelBytes = bytesPerPixel(format, type);
            if (dstPixelBytes == 0 || dstPixelBytes > 4u) {
                return false;
            }
            // Probe before writing anything: packedTexelFromRGBA8 depends only
            // on format/type, so this either succeeds for every texel or for
            // none, and no partial destination is ever left behind.
            std::uint8_t probe[4] = {};
            const std::uint8_t zeroTexel[4] = {0u, 0u, 0u, 0u};
            if (!packedTexelFromRGBA8(zeroTexel, probe)) {
                return false;
            }
            const std::size_t texW =
                static_cast<std::size_t>(std::max<GLsizei>(desc.width, 1));
            const std::size_t texH =
                static_cast<std::size_t>(std::max<GLsizei>(desc.height, 1));
            const std::size_t texD =
                static_cast<std::size_t>(textureDepthForReadback(desc));
            if (rgba8.size() < texW * texH * texD * 4u) {
                return false;
            }
            const std::size_t dstRowStridePixels = packStore.packRowLength > 0
                ? static_cast<std::size_t>(packStore.packRowLength)
                : texW;
            const std::size_t dstRowBytes = alignByteCount(
                dstRowStridePixels * dstPixelBytes, packStore.packAlignment);
            const std::size_t dstImageHeight = packStore.packImageHeight > 0
                ? static_cast<std::size_t>(packStore.packImageHeight)
                : texH;
            const std::size_t dstSliceBytes = dstRowBytes * dstImageHeight;
            const std::size_t dstSkipBytes =
                static_cast<std::size_t>(packStore.packSkipImages) * dstSliceBytes +
                static_cast<std::size_t>(packStore.packSkipRows) * dstRowBytes +
                static_cast<std::size_t>(packStore.packSkipPixels) * dstPixelBytes;
            const std::size_t lastByte =
                dstSkipBytes +
                (texD - 1u) * dstSliceBytes +
                (texH - 1u) * dstRowBytes +
                texW * dstPixelBytes;
            if (bufSize > 0 && static_cast<std::size_t>(bufSize) < lastByte) {
                return false;
            }
            auto* dstBase = static_cast<std::uint8_t*>(dstPixels) + dstSkipBytes;
            for (std::size_t z = 0; z < texD; ++z) {
                for (std::size_t y = 0; y < texH; ++y) {
                    std::uint8_t* dstRow =
                        dstBase + z * dstSliceBytes + y * dstRowBytes;
                    for (std::size_t x = 0; x < texW; ++x) {
                        const std::uint8_t* srcTexel = rgba8.data() +
                            (((z * texH + y) * texW + x) * 4u);
                        packedTexelFromRGBA8(srcTexel, dstRow + x * dstPixelBytes);
                    }
                }
            }
            return true;
        };
    const auto tryCompressedDataDecompressedReadback =
        [&]() -> std::pair<bool, bool> {
            const GLTextureImageLevel* image = levelImageForReadback();
            // A level that still holds its pristine uncompressed upload is
            // read back from that, not by decoding the blocks. Both describe
            // the same image, but rgba8 is the one the application handed us
            // and decoding is strictly lossier. This matters now that
            // glTexImage* with an S3TC internal format also attaches encoded
            // blocks (GLContextTextureCore.inc.mm): without this clause the
            // three `getteximage-targets … s3tc` rows regress pass -> fail on
            // "byte 11 … channel 3, expected 0, got 255" — DXT1's one-bit
            // alpha coming back through a round trip that used to not happen.
            // Levels created by glCompressedTexImage* carry no rgba8, so they
            // still decode, which is the path this helper exists for.
            if (image == nullptr ||
                !isCompressedInternalFormat(image->desc.internalFormat) ||
                !isDecompressibleS3TCInternalFormat(image->desc.internalFormat) ||
                image->compressedData.empty() ||
                // An immutable level's kept image is only the zero-filled
                // placeholder glTexStorage* allocates for every level; the
                // blocks glCompressedTexSubImage* wrote into it are the
                // data, so such a level decodes whenever it has blocks.
                (!image->rgba8.empty() && !image->immutableStorageLevel) ||
                obj->target == GL_TEXTURE_RECTANGLE ||
                format == GL_DEPTH_COMPONENT ||
                format == GL_DEPTH_STENCIL ||
                format == GL_STENCIL_INDEX) {
                return {false, false};
            }

            const std::size_t dstPixelBytes = bytesPerPixel(format, type);
            if (dstPixelBytes == 0) {
                pushError(GL_INVALID_ENUM);
                return {true, false};
            }
            std::vector<std::uint8_t> decodedRGBA8;
            if (!decodeS3TCLevelToRGBA8(*image, decodedRGBA8)) {
                return {false, false};
            }

            void* dst = pixels;
            if (packPBOBound) {
                const std::size_t requiredBytes =
                    packRequiredBytesForReadback(image->desc, dstPixelBytes);
                if (bufSize > 0 &&
                    static_cast<std::size_t>(bufSize) < requiredBytes) {
                    pushError(GL_INVALID_OPERATION);
                    return {true, false};
                }
                auto [packDest, packOk] = impl_->resolvePackPBO(
                    pixels,
                    std::max<std::size_t>(requiredBytes, 1),
                    std::max<std::size_t>(bytesPerComponent(type), 1));
                if (!packOk) {
                    pushError(GL_INVALID_OPERATION);
                    return {true, false};
                }
                dst = packDest;
            }

            if (isPackedPixelType(type)) {
                if (!writeDecodedRGBA8AsPackedType(
                        decodedRGBA8, image->desc, dst)) {
                    return {false, false};
                }
                impl_->drainPendingGpuProducers({
                    {Impl::GpuResourceAccess::Kind::Texture,
                     texture,
                     kProducerAll},
                });
                return {true, true};
            }

            GLTextureImageLevel decoded = *image;
            decoded.desc.sourceFormat = GL_RGBA;
            decoded.desc.sourceType = GL_UNSIGNED_BYTE;
            decoded.rgba8 = std::move(decodedRGBA8);
            decoded.nativeData.clear();
            decoded.nativeBpp = 0;
            decoded.rawUploadData.clear();
            decoded.rawUploadBpp = 0;
            decoded.compressedData.clear();
            decoded.exactReadbackData.clear();
            decoded.exactReadbackBpp = 0;
            decoded.mipShadowEvicted = false;
            decoded.mipShadowEvictedRgba8Bytes = 0;
            decoded.mipShadowEvictedNativeBytes = 0;
            if (!copySimpleTextureLevelShadow(*obj,
                                              decoded,
                                              format,
                                              type,
                                              bufSize,
                                              impl_->state->pixelStore(),
                                              dst,
                                              false)) {
                return {false, false};
            }
            impl_->drainPendingGpuProducers({
                {Impl::GpuResourceAccess::Kind::Texture,
                 texture,
                 kProducerAll},
            });
            return {true, true};
        };
    const auto tryBptcMetalDecodedReadback =
        [&]() -> std::pair<bool, bool> {
            const GLTextureImageLevel* image = levelImageForReadback();
            // A level that still holds the uncompressed image it was specified
            // with (glTexImage*, which also attaches encoded blocks) is read
            // back from that image, as the S3TC decode below does; decoding
            // the blocks is for levels created from blocks.
            if (image == nullptr ||
                !isCompressedInternalFormat(image->desc.internalFormat) ||
                image->compressedData.empty() ||
                !image->rgba8.empty() ||
                obj->target != GL_TEXTURE_2D ||
                format == GL_DEPTH_COMPONENT ||
                format == GL_DEPTH_STENCIL ||
                format == GL_STENCIL_INDEX) {
                return {false, false};
            }

            const std::size_t dstPixelBytes = bytesPerPixel(format, type);
            if (dstPixelBytes == 0) {
                pushError(GL_INVALID_ENUM);
                return {true, false};
            }

            GLTextureImageLevel decoded;
            if (!impl_->decodeBptcTextureLevelForGetTexImage(
                    *obj, level, decoded)) {
                return {false, false};
            }

            void* dst = pixels;
            if (packPBOBound) {
                const std::size_t requiredBytes =
                    packRequiredBytesForReadback(decoded.desc, dstPixelBytes);
                if (bufSize > 0 &&
                    static_cast<std::size_t>(bufSize) < requiredBytes) {
                    pushError(GL_INVALID_OPERATION);
                    return {true, false};
                }
                auto [packDest, packOk] = impl_->resolvePackPBO(
                    pixels,
                    std::max<std::size_t>(requiredBytes, 1),
                    std::max<std::size_t>(bytesPerComponent(type), 1));
                if (!packOk) {
                    pushError(GL_INVALID_OPERATION);
                    return {true, false};
                }
                dst = packDest;
            }

            if (!copySimpleTextureLevelShadow(*obj,
                                              decoded,
                                              format,
                                              type,
                                              bufSize,
                                              impl_->state->pixelStore(),
                                              dst,
                                              false)) {
                return {false, false};
            }
            impl_->drainPendingGpuProducers({
                {Impl::GpuResourceAccess::Kind::Texture,
                 texture,
                 kProducerAll},
            });
            return {true, true};
        };
    const auto legacyCompressedGetTexImageNoErrorFallback =
        [](GLenum internalFormat, GLenum textureTarget) -> bool {
            if (textureTarget != GL_TEXTURE_RECTANGLE) {
                return false;
            }
            switch (appgl::s3tc::linearFormat(internalFormat)) {
                case GL_COMPRESSED_RGB_S3TC_DXT1_EXT:
                case GL_COMPRESSED_RGBA_S3TC_DXT1_EXT:
                case GL_COMPRESSED_RGBA_S3TC_DXT3_EXT:
                case GL_COMPRESSED_RGBA_S3TC_DXT5_EXT:
                    return true;
                default:
                    return false;
            }
        };
    const auto compressedLevelHasReadableBacking =
        [&](const GLTextureImageLevel* image) -> bool {
            if (image == nullptr || !image->defined) {
                return false;
            }
            if (!image->rgba8.empty() ||
                !image->nativeData.empty() ||
                !image->exactReadbackData.empty()) {
                return true;
            }
            return obj->target != GL_TEXTURE_RECTANGLE &&
                !image->compressedData.empty() &&
                isDecompressibleS3TCInternalFormat(image->desc.internalFormat);
        };
    const auto zeroFillCompressedTextureReadback = [&]() -> std::pair<bool, bool> {
        const GLTextureImageLevel* image = levelImageForReadback();
        const GLTextureDesc* readDesc = nullptr;
        if (image != nullptr) {
            readDesc = &image->desc;
        } else if (level == 0) {
            readDesc = &obj->desc;
        }
        if (readDesc == nullptr ||
            !isCompressedInternalFormat(readDesc->internalFormat) ||
            !legacyCompressedGetTexImageNoErrorFallback(
                readDesc->internalFormat, obj->target) ||
            format == GL_DEPTH_COMPONENT ||
            format == GL_DEPTH_STENCIL ||
            format == GL_STENCIL_INDEX) {
            return {false, false};
        }
        if (compressedLevelHasReadableBacking(image)) {
            return {false, false};
        }

        const std::size_t dstPixelBytes = bytesPerPixel(format, type);
        if (dstPixelBytes == 0) {
            pushError(GL_INVALID_ENUM);
            return {true, false};
        }
        const std::size_t width =
            static_cast<std::size_t>(std::max<GLsizei>(readDesc->width, 1));
        const std::size_t height =
            static_cast<std::size_t>(std::max<GLsizei>(readDesc->height, 1));
        const std::size_t depth =
            static_cast<std::size_t>(std::max<GLsizei>(readDesc->depth, 1));
        const std::size_t requiredBytes = packedImageBytes(
            width, height, depth, dstPixelBytes, impl_->state->pixelStore());
        if (bufSize > 0 && static_cast<std::size_t>(bufSize) < requiredBytes) {
            pushError(GL_INVALID_OPERATION);
            return {true, false};
        }
        void* dst = pixels;
        if (packPBOBound) {
            auto [packDest, packOk] = impl_->resolvePackPBO(
                pixels,
                std::max<std::size_t>(requiredBytes, 1),
                std::max<std::size_t>(bytesPerComponent(type), 1));
            if (!packOk) {
                pushError(GL_INVALID_OPERATION);
                return {true, false};
            }
            dst = packDest;
        }
        if (dst != nullptr && requiredBytes > 0) {
            std::memset(dst, 0, requiredBytes);
        }
        return {true, true};
    };

    auto materializeLazyFboCanonicalClearForReadback =
        [&](GLint materializeLevel) -> bool {
            auto lazyIt = obj->levels.find(materializeLevel);
            if (lazyIt == obj->levels.end() ||
                !lazyIt->second.defined ||
                !lazyIt->second.lazyFboCanonicalClearPending) {
                return true;
            }
            return impl_->materializeTextureMipShadowFromMetal(
                *obj,
                materializeLevel,
                Impl::TextureMipShadowMaterializeConsumer::GetTextureImage);
        };

    // OES_texture_compression_astc: a three-dimensional ASTC level is read
    // from its decoded texels (RGBA16Float, or RGBA8Unorm_sRGB holding the
    // stored sRGB values), which the decode wrote on the GPU.
    const auto tryAstcVolumeDecodedReadback = [&]() -> std::pair<bool, bool> {
        const GLTextureImageLevel* image = levelImageForReadback();
        if (image == nullptr ||
            !isASTCVolumeInternalFormat(image->desc.internalFormat) ||
            !astcVolumeFormatsActive() || obj->metalTexture == nullptr ||
            format == GL_DEPTH_COMPONENT || format == GL_DEPTH_STENCIL ||
            format == GL_STENCIL_INDEX) {
            return {false, false};
        }
        const std::size_t dstPixelBytes = bytesPerPixel(format, type);
        if (dstPixelBytes == 0) {
            pushError(GL_INVALID_ENUM);
            return {true, false};
        }
        id<MTLTexture> decodedTexture = (__bridge id<MTLTexture>)obj->metalTexture;
        const NSUInteger mip = static_cast<NSUInteger>(level);
        if (mip >= nonZeroMipLevelCount(decodedTexture.mipmapLevelCount) ||
            static_cast<NSUInteger>(image->desc.width) !=
                mipDimensionAtLevel(decodedTexture.width, mip) ||
            static_cast<NSUInteger>(image->desc.height) !=
                mipDimensionAtLevel(decodedTexture.height, mip) ||
            static_cast<NSUInteger>(image->desc.depth) !=
                mipDimensionAtLevel(decodedTexture.depth, mip)) {
            return {false, false};
        }
        // The level is in the texture only in the pixel format its decode
        // writes: a texture another format made again does not hold it.
        if (decodedTexture.pixelFormat != astcVolumeDecodedPixelFormat(image->desc.internalFormat)) {
            return {false, false};
        }
        // The decode ran on the GPU: everything submitted completes first.
        if (impl_->frameGraph != nullptr) {
            impl_->frameGraph->flushForReadback();
        }
        const bool srgb = decodedTexture.pixelFormat == MTLPixelFormatRGBA8Unorm_sRGB;
        const NSUInteger texelBytes = srgb ? 4u : 8u;
        const NSUInteger w = mipDimensionAtLevel(decodedTexture.width, mip);
        const NSUInteger h = mipDimensionAtLevel(decodedTexture.height, mip);
        const NSUInteger d = mipDimensionAtLevel(decodedTexture.depth, mip);
        const NSUInteger rowBytes = w * texelBytes;
        const NSUInteger imageBytes = rowBytes * h;
        std::vector<std::uint8_t> texels(imageBytes * d);
        for (NSUInteger z = 0; z < d; ++z) {
            [decodedTexture getBytes:texels.data() + z * imageBytes
                         bytesPerRow:rowBytes
                       bytesPerImage:imageBytes
                          fromRegion:MTLRegionMake3D(0, 0, z, w, h, 1)
                         mipmapLevel:mip
                               slice:0];
        }
        GLTextureImageLevel decoded = *image;
        decoded.compressedData.clear();
        decoded.exactReadbackData.clear();
        decoded.exactReadbackBpp = 0;
        decoded.rawUploadData.clear();
        decoded.rawUploadBpp = 0;
        decoded.mipShadowEvicted = false;
        decoded.mipShadowEvictedRgba8Bytes = 0;
        decoded.mipShadowEvictedNativeBytes = 0;
        if (srgb) {
            decoded.rgba8 = texels;
            decoded.nativeData = std::move(texels);
            decoded.nativeBpp = 4u;
        } else {
            decoded.rgba8.clear();
            decoded.nativeData = std::move(texels);
            decoded.nativeBpp = 8u;
        }
        decoded.desc.sourceFormat = GL_RGBA;
        decoded.desc.sourceType = srgb ? GL_UNSIGNED_BYTE : GL_HALF_FLOAT;
        void* dst = pixels;
        if (packPBOBound) {
            const std::size_t requiredBytes =
                packRequiredBytesForReadback(decoded.desc, dstPixelBytes);
            if (bufSize > 0 && static_cast<std::size_t>(bufSize) < requiredBytes) {
                pushError(GL_INVALID_OPERATION);
                return {true, false};
            }
            auto [packDest, packOk] = impl_->resolvePackPBO(
                pixels, std::max<std::size_t>(requiredBytes, 1),
                std::max<std::size_t>(bytesPerComponent(type), 1));
            if (!packOk) {
                pushError(GL_INVALID_OPERATION);
                return {true, false};
            }
            dst = packDest;
        }
        if (!copySimpleTextureLevelShadow(*obj, decoded, format, type, bufSize,
                                          impl_->state->pixelStore(), dst, false)) {
            return {false, false};
        }
        return {true, true};
    };

    {
        auto [compressedHandled, compressedOk] =
            tryAstcVolumeDecodedReadback();
        if (compressedHandled) {
            return compressedOk;
        }
    }

    {
        auto [compressedHandled, compressedOk] =
            tryBptcMetalDecodedReadback();
        if (compressedHandled) {
            return compressedOk;
        }
    }

    {
        auto [compressedHandled, compressedOk] =
            tryCompressedDataDecompressedReadback();
        if (compressedHandled) {
            return compressedOk;
        }
    }

    // GetTexImage returns the texels of the image converted to the
    // requested type (GL 4.6 section 8.11.4), and a sized format the
    // format tables mark as required for textures keeps at least the
    // component resolution they list (section 8.5.1). A cube map face
    // whose native copy (nativeData) holds its texels in a Metal layout
    // narrower than four floats answers an RGBA float request in the
    // branch below from its RGBA8 copy, which rounds every component to
    // 8 bits and clamps it to [0, 1]. When that layout keeps more than
    // 8-bit unsigned normalized components (float, 16-bit normalized,
    // signed normalized, 10-bit and packed float formats), the request
    // reads the Metal texture, which the CPU paths make from the native
    // copy (an upload, a texture clear, a mipmap generation; a released
    // texture is made again below), as it does for a face the GPU wrote.
    // A texture written as a framebuffer attachment keeps the CPU answer
    // (a CPU path writing through an attachment, the immediate painter,
    // writes the RGBA8 copy alone). In a compatibility context the
    // alpha, luminance, luminance-alpha and intensity formats and the
    // other legacy formats keep it too: their components are converted
    // by the CPU branches. The sized RGB and RGBA formats RGB10, RGB12,
    // RGB16, RGBA12, RGBA16 and RGB10_A2 are stored in the Metal layouts
    // of the other sized formats and read Metal in both profiles.
    const auto sizedColorFormatStoredLikeCore = [](GLenum internalFormat) {
        switch (internalFormat) {
            case GL_RGB10:
            case GL_RGB12:
            case GL_RGB16:
            case GL_RGBA12:
            case GL_RGBA16:
            case GL_RGB10_A2:
                return true;
            default:
                return false;
        }
    };
    const GLTextureImageLevel* const cubeFaceNativeImage =
        (obj->target == GL_TEXTURE_CUBE_MAP && !obj->sparseTexture &&
         requestedCubeFaceIndex >= 0)
            ? levelImageForReadback()
            : nullptr;
    const auto cubeFaceNativeKeepsMoreThanBytes = [&]() -> bool {
        if (cubeFaceNativeImage == nullptr ||
            cubeFaceNativeImage->nativeBpp == 0 ||
            cubeFaceNativeImage->nativeBpp >= 4u * sizeof(GLfloat) ||
            cubeFaceNativeImage->nativeData.empty()) {
            return false;
        }
        const GLenum faceInternalFormat =
            cubeFaceNativeImage->desc.internalFormat;
        if (appglCompatProfileEnabled() &&
            isLegacyCompatTextureInternalFormat(faceInternalFormat) &&
            !sizedColorFormatStoredLikeCore(faceInternalFormat)) {
            return false;
        }
        const MTLPixelFormat nativeFormat =
            metalTextureImageFormat(faceInternalFormat);
        const Impl::NativeFormatInfo nativeInfo =
            Impl::nativeFormatInfo(nativeFormat);
        return nativeInfo.compType == Impl::NativeFormatInfo::Float ||
               nativeInfo.compType == Impl::NativeFormatInfo::SNorm ||
               (nativeInfo.compType == Impl::NativeFormatInfo::UNorm &&
                nativeInfo.bytesPerChannel == 2) ||
               nativeFormat == MTLPixelFormatRGB10A2Unorm;
    };
    const bool cubeFaceFloatsFromMetal =
        !packPBOBound && format == GL_RGBA && type == GL_FLOAT &&
        !obj->wasFramebufferRenderedTo && !obj->wasViewportRenderedTo &&
        cubeFaceNativeKeepsMoreThanBytes();
    if (!packPBOBound &&
        obj->target == GL_TEXTURE_CUBE_MAP &&
        !obj->sparseTexture &&
        requestedCubeFaceIndex >= 0 &&
        obj->cubeFaceShadowsAuthoritative &&
        !cubeFaceFloatsFromMetal &&
        ((format == GL_RGBA && type == GL_FLOAT) ||
         (format == GL_RGBA && type == GL_UNSIGNED_BYTE))) {
        const GLTextureImageLevel* faceImage = levelImageForReadback();
        if (faceImage != nullptr &&
            copySimpleTextureLevelShadow(
                *obj,
                *faceImage,
                format,
                type,
                bufSize,
                impl_->state->pixelStore(),
                pixels,
                imageRowsFlipped(requestedImageLayer))) {
            impl_->drainPendingGpuProducers({
                {Impl::GpuResourceAccess::Kind::Texture,
                 texture,
                 kProducerAll},
            });
            return true;
        }
    }

    // A cube map face request the face branch above sends to the Metal
    // texture skips this branch too: it reads the level's mirror in
    // `levels`, which holds one face's record, not necessarily the
    // requested face; and so does a read of the whole cube map, whose six
    // faces that one record cannot hold.
    if (appglCompatProfileEnabled() && !packPBOBound &&
        !cubeFaceFloatsFromMetal &&
        !(obj->target == GL_TEXTURE_CUBE_MAP &&
          requestedCubeFaceIndex < 0)) {
        auto levelIt = obj->levels.find(level);
        if (levelIt != obj->levels.end() && levelIt->second.defined &&
            isLegacyCompatTextureFormatCombo(
                levelIt->second.desc.internalFormat,
                levelIt->second.desc.sourceFormat)) {
            const auto legacyFixedExactReadbackFormat = [](GLenum internalFormat) {
                switch (internalFormat) {
                    case GL_ALPHA:
                    case GL_ALPHA4:
                    case GL_ALPHA8:
                    case GL_ALPHA12:
                    case GL_ALPHA16:
                    case GL_LUMINANCE:
                    case GL_LUMINANCE4:
                    case GL_LUMINANCE8:
                    case GL_LUMINANCE12:
                    case GL_LUMINANCE16:
                    case GL_SLUMINANCE:
                    case GL_SLUMINANCE8:
                    case GL_LUMINANCE_ALPHA:
                    case GL_LUMINANCE4_ALPHA4:
                    case GL_LUMINANCE6_ALPHA2:
                    case GL_LUMINANCE8_ALPHA8:
                    case GL_LUMINANCE12_ALPHA4:
                    case GL_LUMINANCE12_ALPHA12:
                    case GL_LUMINANCE16_ALPHA16:
                    case GL_SLUMINANCE_ALPHA:
                    case GL_SLUMINANCE8_ALPHA8:
                    case GL_INTENSITY:
                    case GL_INTENSITY4:
                    case GL_INTENSITY8:
                    case GL_INTENSITY12:
                    case GL_INTENSITY16:
                        return true;
                    default:
                        return false;
                }
            };
            const auto legacyHighPrecisionIntensityReadbackFormat =
                [](GLenum internalFormat) {
                    switch (internalFormat) {
                        case GL_INTENSITY12:
                        case GL_INTENSITY16:
                        case GL_INTENSITY16F_ARB:
                        case GL_INTENSITY32F_ARB:
                            return true;
                        default:
                            return false;
                    }
                };
            const GLTextureImageLevel& levelImage = levelIt->second;
            const std::size_t requestedPixelBytes = bytesPerPixel(format, type);
            const bool uploadExactLegacyShadow =
                legacyFixedExactReadbackFormat(levelImage.desc.internalFormat) &&
                format == levelImage.desc.sourceFormat &&
                type == levelImage.desc.sourceType &&
                requestedPixelBytes != 0 &&
                levelImage.exactReadbackBpp == requestedPixelBytes &&
                !levelImage.exactReadbackData.empty() &&
                !levelImage.mipShadowEvicted &&
                !obj->wasFramebufferRenderedTo &&
                !obj->wasViewportRenderedTo &&
                !obj->producerPending.hasAny(kProducerAll);
            const bool generatedHighPrecisionIntensityShadow =
                legacyHighPrecisionIntensityReadbackFormat(
                    levelImage.desc.internalFormat) &&
                levelImage.generatedMipLevel &&
                format == GL_RGBA &&
                type == GL_FLOAT &&
                !levelImage.rgba8.empty() &&
                !levelImage.mipShadowEvicted;
            if (!materializeLazyFboCanonicalClearForReadback(level)) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            if ((obj->colorShadowAuthoritative ||
                 uploadExactLegacyShadow ||
                 generatedHighPrecisionIntensityShadow) &&
                copySimpleTextureLevelShadow(*obj,
                                             levelImage,
                                             format,
                                             type,
                                             bufSize,
                                             impl_->state->pixelStore(),
                                             pixels,
                                             imageRowsFlipped(requestedImageLayer))) {
                impl_->drainPendingGpuProducers({
                    {Impl::GpuResourceAccess::Kind::Texture,
                     texture,
                     kProducerAll},
                });
                return true;
            }
        }
    }

    if (!packPBOBound &&
        obj->colorShadowAuthoritative &&
        isSRGBTextureFormat(obj->desc.internalFormat)) {
        auto levelIt = obj->levels.find(level);
        if (levelIt != obj->levels.end() &&
            levelIt->second.defined &&
            !materializeLazyFboCanonicalClearForReadback(level)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        if (levelIt != obj->levels.end() && levelIt->second.defined &&
            copySimpleTextureLevelShadow(*obj,
                                         levelIt->second,
                                         format,
                                         type,
                                         bufSize,
                                         impl_->state->pixelStore(),
                                         pixels,
                                         imageRowsFlipped(requestedImageLayer))) {
            impl_->drainPendingGpuProducers({
                {Impl::GpuResourceAccess::Kind::Texture,
                 texture,
                 kProducerAll},
            });
            return true;
        }
    }

    // A cube map's object-wide record of the level holds the face written
    // last, not the six faces: its reads take the face records (above) or
    // the Metal texture (below).
    if (!packPBOBound &&
        obj->colorShadowAuthoritative &&
        (obj->wasFramebufferRenderedTo || obj->wasViewportRenderedTo) &&
        obj->target != GL_TEXTURE_CUBE_MAP &&
        ((format == GL_RGBA && type == GL_FLOAT) ||
         (format == GL_RGBA && type == GL_UNSIGNED_BYTE))) {
        const auto levelIt = obj->levels.find(level);
        if (levelIt != obj->levels.end() &&
            levelIt->second.defined &&
            !materializeLazyFboCanonicalClearForReadback(level)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        if (levelIt != obj->levels.end() && levelIt->second.defined &&
            !levelIt->second.rgba8.empty() &&
            copySimpleTextureLevelShadow(*obj,
                                         levelIt->second,
                                         format,
                                         type,
                                         bufSize,
                                         impl_->state->pixelStore(),
                                         pixels,
                                         imageRowsFlipped(0))) {
            impl_->drainPendingGpuProducers({
                {Impl::GpuResourceAccess::Kind::Texture,
                 texture,
                 kProducerAll},
            });
            return true;
        }
    }

    if (obj->viewSourceTexture != 0 && !packPBOBound) {
        GLuint sourceName = obj->viewSourceTexture;
        GLTextureObject* sourceObj =
            impl_->objects->textures().get(sourceName);
        std::unordered_set<GLuint> visitedViews;
        while (sourceObj != nullptr && sourceObj->viewSourceTexture != 0) {
            if (!visitedViews.insert(sourceName).second) {
                sourceObj = nullptr;
                break;
            }
            sourceName = sourceObj->viewSourceTexture;
            sourceObj = impl_->objects->textures().get(sourceName);
        }
        const std::uint32_t staleViewRawShadowBits =
            kProducerFboColorWrite |
            kProducerStorageImageWrite;
        const bool viewRawShadowMayBeStale =
            (sourceObj != nullptr &&
             (sourceObj->producerPending.hasAny(staleViewRawShadowBits) ||
              sourceObj->wasFramebufferRenderedTo ||
              sourceObj->wasViewportRenderedTo)) ||
            obj->producerPending.hasAny(staleViewRawShadowBits) ||
            obj->wasFramebufferRenderedTo ||
            obj->wasViewportRenderedTo;
        if (sourceObj != nullptr &&
            !viewRawShadowMayBeStale &&
            copyTextureViewClassRawShadow(*obj,
                                          *sourceObj,
                                          level,
                                          format,
                                          type,
                                          bufSize,
                                          impl_->state->pixelStore(),
                                          pixels)) {
            impl_->drainPendingGpuProducers({
                {Impl::GpuResourceAccess::Kind::Texture,
                 sourceName,
                 kProducerAll},
            });
            return true;
        }
    }

    {
        auto [compressedHandled, compressedOk] = zeroFillCompressedTextureReadback();
        if (compressedHandled) {
            return compressedOk;
        }
    }

    if (obj->viewSourceTexture != 0) {
        (void)impl_->materializeTextureView(*obj);
    }
    // A level whose texels the native copy (nativeData) holds in a Metal
    // layout narrower than four floats answers an RGBA float request from
    // its RGBA8 copy otherwise, which rounds every component to 8 bits and
    // clamps it to [0, 1]. When the Metal texture was released (a copy
    // into the texture releases it), such a request (GL 4.6 section
    // 8.11.4) makes it again from the CPU copies and reads it, as for
    // every request the CPU copies cannot answer; the CPU copy answers
    // only when no Metal texture can be made.
    if ((!obj->instantiated || obj->metalTexture == nullptr) &&
        !packPBOBound && format == GL_RGBA && type == GL_FLOAT &&
        !obj->levels.empty()) {
        const auto nativeIt = obj->levels.find(level);
        if (nativeIt != obj->levels.end() && nativeIt->second.defined &&
            nativeIt->second.nativeBpp > 0 &&
            nativeIt->second.nativeBpp < 4u * sizeof(GLfloat) &&
            !nativeIt->second.nativeData.empty()) {
            (void)impl_->replaceMetalTexture(*obj, texture);
        }
    }
    if (!obj->instantiated || obj->metalTexture == nullptr) {
        // Some CTS clear-tex-image paths define only the queried mip level.
        // In that shape replaceMetalTexture cannot build a full Metal chain
        // from level 0, but the CPU shadow for the requested level is valid.
        if (!packPBOBound) {
            const auto levelIt = obj->levels.find(level);
            if (levelIt != obj->levels.end() && levelIt->second.defined &&
                copySimpleTextureLevelShadow(*obj,
                                             levelIt->second,
                                             format,
                                             type,
                                             bufSize,
                                             impl_->state->pixelStore(),
                                             pixels,
                                             imageRowsFlipped(requestedImageLayer))) {
                impl_->drainPendingGpuProducers({
                    {Impl::GpuResourceAccess::Kind::Texture,
                     texture,
                     kProducerAll},
                });
                return true;
            }
        }
        {
            auto [compressedHandled, compressedOk] =
                zeroFillCompressedTextureReadback();
            if (compressedHandled) {
                return compressedOk;
            }
        }
        // Re-upload shadow data to Metal texture (e.g. after copyImageSubData).
        if (!obj->levels.empty()) {
            impl_->replaceMetalTexture(*obj, texture);
        }
        if (!obj->instantiated || obj->metalTexture == nullptr) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
    }
    if (!impl_->materializeTextureMipShadowFromMetal(
            *obj,
            level,
            Impl::TextureMipShadowMaterializeConsumer::GetTextureImage)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // Level must be in-range relative to the texture's mipmap count.
    // CTS `textures_image_query_errors` passes level = MAX_TEXTURE_SIZE
    // (typically 16384) — without this guard the `getBytes:mipmapLevel:`
    // call below crashes inside AGX with "Specified mipmap level OOB".
    if (pixels != nullptr || packPBOBound) {
        id<MTLTexture> probeTex = (__bridge id<MTLTexture>)obj->metalTexture;
        if (probeTex == nil ||
            static_cast<NSUInteger>(level) >=
                nonZeroMipLevelCount(probeTex.mipmapLevelCount)) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
    }

    const std::size_t dstComponents = componentCountForFormat(format);
    const bool typeIsPacked = isPackedPixelType(type);
    const std::size_t dstBpc = bytesPerComponent(type);
    const std::size_t dstPixelBytes = bytesPerPixel(format, type);
    if (dstComponents == 0 || dstPixelBytes == 0) {
        pushError(GL_INVALID_ENUM);
        return false;
    }

    impl_->drainPendingGpuProducers({
        {Impl::GpuResourceAccess::Kind::Texture,
         texture,
         kProducerAll},
    });

    id<MTLTexture> metalTex = (__bridge id<MTLTexture>)obj->metalTexture;
    NSUInteger mipLevel = static_cast<NSUInteger>(level);
    NSUInteger texWidth  = mipDimensionAtLevel(metalTex.width, mipLevel);
    NSUInteger texHeight = mipDimensionAtLevel(metalTex.height, mipLevel);
    auto cubeFaceSliceForTarget = [](GLenum target) -> NSInteger {
        switch (target) {
            case GL_TEXTURE_CUBE_MAP_POSITIVE_X: return 0;
            case GL_TEXTURE_CUBE_MAP_NEGATIVE_X: return 1;
            case GL_TEXTURE_CUBE_MAP_POSITIVE_Y: return 2;
            case GL_TEXTURE_CUBE_MAP_NEGATIVE_Y: return 3;
            case GL_TEXTURE_CUBE_MAP_POSITIVE_Z: return 4;
            case GL_TEXTURE_CUBE_MAP_NEGATIVE_Z: return 5;
            default: return -1;
        }
    };
    const NSInteger requestedCubeFace =
        cubeFaceSliceForTarget(requestTarget);
    const NSUInteger sourceSliceStart =
        requestedCubeFace >= 0 ? static_cast<NSUInteger>(requestedCubeFace) : 0;
    auto imageSliceCountForTexture = [](id<MTLTexture> tex,
                                        NSUInteger mip) -> NSUInteger {
        switch (tex.textureType) {
            case MTLTextureType3D:
                return mipDimensionAtLevel(tex.depth, mip);
            case MTLTextureType1DArray:
            case MTLTextureType2DArray:
            case MTLTextureType2DMultisampleArray:
                return std::max<NSUInteger>(tex.arrayLength, 1);
            case MTLTextureTypeCube:
                return 6;
            case MTLTextureTypeCubeArray:
                return 6 * std::max<NSUInteger>(tex.arrayLength, 1);
            default:
                return 1;
        }
    };
    const NSUInteger imageSliceCount =
        requestedCubeFace >= 0
            ? 1
            : imageSliceCountForTexture(metalTex, mipLevel);
    const std::size_t imageOutputBytes = packedImageBytes(
        static_cast<std::size_t>(texWidth), static_cast<std::size_t>(texHeight),
        static_cast<std::size_t>(imageSliceCount), dstPixelBytes,
        impl_->state->pixelStore());
    if (bufSize > 0 && static_cast<std::size_t>(bufSize) < imageOutputBytes) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }

    // Sprint 15 Day 26 (CKPT199): resolve GL_PIXEL_PACK_BUFFER offset
    // → real shadow pointer EARLY, before the depth/stencil readback
    // paths below dereference `pixels`. The original PBO resolution at
    // line ~34386 only fires for the color path; depth and stencil
    // readback paths used `static_cast<std::uint8_t*>(pixels)` directly,
    // segfaulting on PBO offset=0. CTS
    // packed_pixels.pbo_rectangle.depth_component_format_depth_component
    // surfaces this as SIGSEGV after the dispatch-level PBO fix landed.
    // Sister to readPixels resolvePackPBO call at line 8932-8942.
    if (packPBOBound) {
        const std::size_t earlyPackBytes =
            std::max<std::size_t>(imageOutputBytes, 1);
        const std::size_t earlyTypeBytes =
            std::max<std::size_t>(bytesPerComponent(type), 1);
        auto [earlyPackDest, earlyPackOk] =
            impl_->resolvePackPBO(pixels, earlyPackBytes, earlyTypeBytes);
        if (!earlyPackOk) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        pixels = earlyPackDest;
    }

    // GL 4.6 §8.11.4 depth-format readback. The color converter below
    // doesn't know about Metal depth pixel formats and would push
    // INVALID_OPERATION at the srcType switch. Handle DEPTH_COMPONENT
    // separately — blit the texture into a Shared staging buffer (depth
    // textures default to Private storage on AGX), unpack to floats,
    // then quantise to the caller's requested type per Table 18.2.
    if (format == GL_DEPTH_COMPONENT) {
        const MTLPixelFormat pf = metalTex.pixelFormat;
        // A depth read of a packed depth-stencil level takes its depth plane
        // alone: Metal copies one plane of a combined depth-stencil format to
        // a buffer, through the blit option that names it, and the depth
        // plane of Depth32Float_Stencil8 holds one 32-bit float a texel
        // (the GL_DEPTH_STENCIL read below takes it the same way).
        const bool depthPlaneOfDepthStencil =
            pf == MTLPixelFormatDepth32Float_Stencil8;
        NSUInteger srcBpp = 0;
        switch (pf) {
            case MTLPixelFormatDepth16Unorm:                srcBpp = 2; break;
            case MTLPixelFormatDepth32Float:                srcBpp = 4; break;
            case MTLPixelFormatDepth24Unorm_Stencil8:       srcBpp = 4; break;
            case MTLPixelFormatDepth32Float_Stencil8:       srcBpp = 4; break;
            default: break;
        }
        if (srcBpp > 0) {
            const NSUInteger bytesPerRow = texWidth * srcBpp;
            const NSUInteger bytesPerImage = bytesPerRow * texHeight;
            const NSUInteger numSlices = imageSliceCount;
            std::vector<std::uint8_t> raw(bytesPerImage * numSlices);
            if (metalTex.storageMode != MTLStorageModePrivate &&
                !depthPlaneOfDepthStencil) {
                MTLRegion region = MTLRegionMake2D(0, 0, texWidth, texHeight);
                const bool sliceAddressedTexture =
                    metalTex.textureType == MTLTextureType1DArray ||
                    metalTex.textureType == MTLTextureType2DArray ||
                    metalTex.textureType == MTLTextureType2DMultisampleArray ||
                    metalTex.textureType == MTLTextureTypeCube ||
                    metalTex.textureType == MTLTextureTypeCubeArray;
                if (numSlices == 1 && !sliceAddressedTexture) {
                    [metalTex getBytes:raw.data()
                           bytesPerRow:bytesPerRow
                            fromRegion:region
                           mipmapLevel:mipLevel];
                } else {
                    for (NSUInteger slice = 0; slice < numSlices; ++slice) {
                        [metalTex getBytes:raw.data() + slice * bytesPerImage
                               bytesPerRow:bytesPerRow
                             bytesPerImage:bytesPerImage
                                fromRegion:region
                               mipmapLevel:mipLevel
                                     slice:sourceSliceStart + slice];
                    }
                }
            } else {
                id<MTLDevice> mtlDevice = impl_->device;
                id<MTLCommandQueue> mtlQueue = impl_->commandQueue;
                if (mtlDevice == nil || mtlQueue == nil) {
                    pushError(GL_INVALID_OPERATION);
                    return false;
                }
                const NSUInteger totalBytes = bytesPerImage * numSlices;
                id<MTLBuffer> staging = [mtlDevice newBufferWithLength:totalBytes
                                                              options:MTLResourceStorageModeShared];
                if (staging == nil) {
                    pushError(GL_OUT_OF_MEMORY);
                    return false;
                }
                auto lease = impl_->makeCommandBuffer(AppGLCommandReason::FlushForReadback);
                id<MTLCommandBuffer> cmd = lease.get();
                id<MTLBlitCommandEncoder> blit = [cmd blitCommandEncoder];
                MTLRegion region = MTLRegionMake2D(0, 0, texWidth, texHeight);
                for (NSUInteger slice = 0; slice < numSlices; ++slice) {
                    [blit copyFromTexture:metalTex
                              sourceSlice:sourceSliceStart + slice
                              sourceLevel:mipLevel
                             sourceOrigin:region.origin
                               sourceSize:region.size
                                 toBuffer:staging
                        destinationOffset:slice * bytesPerImage
                   destinationBytesPerRow:bytesPerRow
                 destinationBytesPerImage:bytesPerImage
                                  options:(depthPlaneOfDepthStencil
                                               ? MTLBlitOptionDepthFromDepthStencil
                                               : MTLBlitOptionNone)];
                }
                [blit endEncoding];
                lease.commitAndWait(AppGLCommandReason::FlushForReadback);
                std::memcpy(raw.data(), [staging contents], totalBytes);
            }
            auto readDepthFloat = [&](NSUInteger slice, NSUInteger sx, NSUInteger sy) -> float {
                const std::uint8_t* p =
                    raw.data() + slice * bytesPerImage + (sy * texWidth + sx) * srcBpp;
                switch (pf) {
                    case MTLPixelFormatDepth16Unorm: {
                        std::uint16_t v; std::memcpy(&v, p, 2);
                        return static_cast<float>(v) / 65535.0f;
                    }
                    case MTLPixelFormatDepth32Float: {
                        float v; std::memcpy(&v, p, 4); return v;
                    }
                    case MTLPixelFormatDepth32Float_Stencil8: {
                        float v; std::memcpy(&v, p, 4); return v;
                    }
                    case MTLPixelFormatDepth24Unorm_Stencil8: {
                        std::uint32_t v; std::memcpy(&v, p, 4);
                        return static_cast<float>(v & 0x00FFFFFF) /
                               static_cast<float>(0x00FFFFFF);
                    }
                    default: return 0.0f;
                }
            };
            const std::size_t pixCount = static_cast<std::size_t>(texWidth) *
                                         static_cast<std::size_t>(texHeight);
            const std::size_t dstPixelBytes =
                std::max<std::size_t>(bytesPerComponent(type), 1);
            const auto& packStore = impl_->state->pixelStore();
            const bool packSwapBytes = (packStore.packSwapBytes == GL_TRUE);
            const std::size_t dstRowStridePixels = packStore.packRowLength > 0
                ? static_cast<std::size_t>(packStore.packRowLength)
                : static_cast<std::size_t>(texWidth);
            const std::size_t dstRowBytes = alignByteCount(
                dstRowStridePixels * dstPixelBytes, packStore.packAlignment);
            const std::size_t dstSliceBytes = dstRowBytes *
                (packStore.packImageHeight > 0
                 ? static_cast<std::size_t>(packStore.packImageHeight)
                 : static_cast<std::size_t>(texHeight));
            auto* outBytes = static_cast<std::uint8_t*>(pixels)
                + static_cast<std::size_t>(packStore.packSkipImages) * dstSliceBytes
                + static_cast<std::size_t>(packStore.packSkipRows) * dstRowBytes
                + static_cast<std::size_t>(packStore.packSkipPixels) * dstPixelBytes;
            auto clamp01 = [](float v) {
                return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
            };
            // Sprint 16 Day 17 (CKPT226) [Y-flip Option B] / Sprint 17
            // Day 1 (CKPT236) [A.2 narrow gate]: render-then-readback
            // depth/stencil textures need source rows reversed when
            // their writes went through the viewport-flipped path.
            // See `GLTextureObject::wasViewportRenderedTo` for rationale.
            // The level records the order its writer stored the rows in
            // (GLTextureImageLevel::framebufferYFlipped); GetTexImage
            // returns texel row 0 first (GL 4.6 core section 8.11.4).
            const bool yFlipReadbackDS = impl_->textureLevelRowsFlipped(
                *obj, level, static_cast<GLint>(sourceSliceStart));
            for (NSUInteger slice = 0; slice < numSlices; ++slice) {
                for (NSUInteger row = 0; row < texHeight; ++row) {
                    const NSUInteger srcRow = yFlipReadbackDS
                        ? (texHeight - 1 - row) : row;
                    for (NSUInteger col = 0; col < texWidth; ++col) {
                        std::uint8_t* dst = outBytes
                            + static_cast<std::size_t>(slice) * dstSliceBytes
                            + static_cast<std::size_t>(row) * dstRowBytes
                            + static_cast<std::size_t>(col) * dstPixelBytes;
                        const float d = clamp01(readDepthFloat(slice, col, srcRow));
                        switch (type) {
                            case GL_UNSIGNED_BYTE: {
                                const std::uint8_t v = static_cast<std::uint8_t>(d * 255.0f + 0.5f);
                                std::memcpy(dst, &v, 1);
                                break;
                            }
                            case GL_BYTE: {
                                const std::int8_t v = static_cast<std::int8_t>(d * 127.0f + 0.5f);
                                std::memcpy(dst, &v, 1);
                                break;
                            }
                            case GL_UNSIGNED_SHORT: {
                                const std::uint16_t v = static_cast<std::uint16_t>(d * 65535.0f + 0.5f);
                                std::memcpy(dst, &v, 2);
                                break;
                            }
                            case GL_SHORT: {
                                const std::int16_t v = static_cast<std::int16_t>(d * 32767.0f + 0.5f);
                                std::memcpy(dst, &v, 2);
                                break;
                            }
                            case GL_UNSIGNED_INT: {
                                const std::uint32_t v = static_cast<std::uint32_t>(
                                    static_cast<double>(d) * 4294967295.0 + 0.5);
                                std::memcpy(dst, &v, 4);
                                break;
                            }
                            case GL_INT: {
                                const std::int32_t v = static_cast<std::int32_t>(
                                    static_cast<double>(d) * 2147483647.0 + 0.5);
                                std::memcpy(dst, &v, 4);
                                break;
                            }
                            case GL_FLOAT: {
                                std::memcpy(dst, &d, 4);
                                break;
                            }
                            case GL_HALF_FLOAT: {
                                std::uint32_t f; std::memcpy(&f, &d, 4);
                                const std::uint32_t sign = (f >> 16) & 0x8000;
                                std::int32_t exp = static_cast<std::int32_t>((f >> 23) & 0xFF) - 127 + 15;
                                std::uint32_t mant = f & 0x7FFFFF;
                                std::uint16_t h;
                                if (exp <= 0) h = static_cast<std::uint16_t>(sign);
                                else if (exp >= 31) h = static_cast<std::uint16_t>(sign | 0x7C00);
                                else h = static_cast<std::uint16_t>(
                                    sign | (static_cast<std::uint32_t>(exp) << 10) | (mant >> 13));
                                std::memcpy(dst, &h, 2);
                                break;
                            }
                            default:
                                // Unknown / packed type — leave the slot
                                // untouched and let the caller's type-
                                // validity check raise the appropriate
                                // error. (DEPTH_COMPONENT + 24_8 packed
                                // types is filtered by isFormatType-
                                // Compatible upstream.)
                                break;
                        }
                        if (packSwapBytes) {
                            Impl::swapPixelStoreBytes(dst, dstPixelBytes);
                        }
                    }
                }
            }
            (void)pixCount;
            return true;
        }
        // Non-depth Metal pixel format with depth GL format — fall
        // through to the generic switch which will raise INVALID_-
        // OPERATION via the unsupported-source-format default arm.
    }

    // Sprint 15 Day 31 (CKPT204): GL 4.6 §8.11.4 — DEPTH_STENCIL
    // readback. Sister to the DEPTH_COMPONENT handler immediately
    // above. Format=GL_DEPTH_STENCIL + type=GL_UNSIGNED_INT_24_8
    // requires extracting both 24-bit depth and 8-bit stencil and
    // packing into a uint32 (high 24 bits = depth, low 8 bits =
    // stencil per Table 8.5/8.6). Metal's depth-stencil textures
    // need TWO blits with `MTLBlitOptionDepthFromDepthStencil` /
    // `MTLBlitOptionStencilFromDepthStencil` to extract each
    // component into separate buffers — getBytes layout for
    // depth-stencil isn't directly addressable. Pre-patch this case
    // hit the source-format-switch UNSUPPORTED-PF default arm and
    // pushed INVALID_OPERATION (CKPT203 trace finding).
    // GL_STENCIL_INDEX read-back of a stencil-only texture, or of the
    // stencil plane of a packed depth-stencil texture. Metal hands the
    // plane over through the stencil blit option; a Stencil8 texture is
    // copied whole. Mirrors the GL_DEPTH_STENCIL branch below.
    if (format == GL_STENCIL_INDEX &&
        (type == GL_UNSIGNED_BYTE || type == GL_BYTE ||
         type == GL_UNSIGNED_SHORT || type == GL_SHORT ||
         type == GL_UNSIGNED_INT || type == GL_INT ||
         type == GL_FLOAT || type == GL_HALF_FLOAT)) {
        const MTLPixelFormat pf = metalTex.pixelFormat;
        const bool packedDepthStencil =
            pf == MTLPixelFormatDepth24Unorm_Stencil8 ||
            pf == MTLPixelFormatDepth32Float_Stencil8;
        if (packedDepthStencil || pf == MTLPixelFormatStencil8) {
            id<MTLDevice> mtlDevice = impl_->device;
            id<MTLCommandQueue> mtlQueue = impl_->commandQueue;
            if (mtlDevice == nil || mtlQueue == nil) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            const NSUInteger stencilBytesPerRow = texWidth * 1;
            const NSUInteger stencilBytesPerImage = stencilBytesPerRow * texHeight;
            const NSUInteger numSlices = imageSliceCount;
            id<MTLBuffer> stencilBuf =
                [mtlDevice newBufferWithLength:stencilBytesPerImage * numSlices
                                       options:MTLResourceStorageModeShared];
            if (stencilBuf == nil) {
                pushError(GL_OUT_OF_MEMORY);
                return false;
            }
            auto lease = impl_->makeCommandBuffer(AppGLCommandReason::FlushForReadback);
            id<MTLCommandBuffer> cmd = lease.get();
            id<MTLBlitCommandEncoder> blit = [cmd blitCommandEncoder];
            MTLRegion region = MTLRegionMake2D(0, 0, texWidth, texHeight);
            for (NSUInteger slice = 0; slice < numSlices; ++slice) {
                [blit copyFromTexture:metalTex
                           sourceSlice:sourceSliceStart + slice
                           sourceLevel:mipLevel
                         sourceOrigin:region.origin sourceSize:region.size
                             toBuffer:stencilBuf destinationOffset:slice * stencilBytesPerImage
                destinationBytesPerRow:stencilBytesPerRow
              destinationBytesPerImage:stencilBytesPerImage
                              options:(packedDepthStencil
                                           ? MTLBlitOptionStencilFromDepthStencil
                                           : MTLBlitOptionNone)];
            }
            [blit endEncoding];
            lease.commitAndWait(AppGLCommandReason::FlushForReadback);
            const std::uint8_t* stencilBytes =
                static_cast<const std::uint8_t*>([stencilBuf contents]);
            const std::size_t pixCount = static_cast<std::size_t>(texWidth) *
                                         static_cast<std::size_t>(texHeight);
            const std::size_t dstPixelBytes =
                (type == GL_UNSIGNED_BYTE || type == GL_BYTE) ? 1 :
                (type == GL_UNSIGNED_SHORT || type == GL_SHORT || type == GL_HALF_FLOAT) ? 2 : 4;
            const auto& packStore = impl_->state->pixelStore();
            const std::size_t dstRowStridePixels = packStore.packRowLength > 0
                ? static_cast<std::size_t>(packStore.packRowLength)
                : static_cast<std::size_t>(texWidth);
            const std::size_t dstRowBytes = alignByteCount(
                dstRowStridePixels * dstPixelBytes, packStore.packAlignment);
            const std::size_t dstSliceBytes = dstRowBytes *
                (packStore.packImageHeight > 0
                 ? static_cast<std::size_t>(packStore.packImageHeight)
                 : static_cast<std::size_t>(texHeight));
            auto* outBytes = static_cast<std::uint8_t*>(pixels)
                + static_cast<std::size_t>(packStore.packSkipImages) * dstSliceBytes
                + static_cast<std::size_t>(packStore.packSkipRows) * dstRowBytes
                + static_cast<std::size_t>(packStore.packSkipPixels) * dstPixelBytes;
            const bool yFlipReadbackStencil = impl_->textureLevelRowsFlipped(
                *obj, level, static_cast<GLint>(sourceSliceStart));
            const bool packSwapBytes = (packStore.packSwapBytes == GL_TRUE);
            for (NSUInteger slice = 0; slice < numSlices; ++slice) {
                for (NSUInteger row = 0; row < texHeight; ++row) {
                    const NSUInteger srcRow = yFlipReadbackStencil
                        ? (texHeight - 1 - row) : row;
                    const std::uint8_t* src = stencilBytes
                        + static_cast<std::size_t>(slice) * pixCount
                        + static_cast<std::size_t>(srcRow) * texWidth;
                    std::uint8_t* dstRow = outBytes
                        + static_cast<std::size_t>(slice) * dstSliceBytes
                        + static_cast<std::size_t>(row) * dstRowBytes;
                    if (dstPixelBytes == 1) {
                        std::memcpy(dstRow, src, static_cast<std::size_t>(texWidth));
                        continue;
                    }
                    for (NSUInteger col = 0; col < texWidth; ++col) {
                        std::uint8_t* dst = dstRow + static_cast<std::size_t>(col) * dstPixelBytes;
                        const std::uint32_t v = src[col];
                        if (type == GL_FLOAT) {
                            const float f = static_cast<float>(v);
                            std::memcpy(dst, &f, 4);
                        } else if (type == GL_HALF_FLOAT) {
                            // Stencil values fit a half exactly (integers below 2048).
                            const std::uint16_t h = static_cast<std::uint16_t>(
                                v == 0 ? 0 : ((15 + 31 - __builtin_clz(v) - 16) << 10 |
                                              ((v << (10 - (31 - __builtin_clz(v)))) & 0x3FF)));
                            std::memcpy(dst, &h, 2);
                        } else if (dstPixelBytes == 2) {
                            const std::uint16_t s16 = static_cast<std::uint16_t>(v);
                            std::memcpy(dst, &s16, 2);
                        } else {
                            std::memcpy(dst, &v, 4);
                        }
                        if (packSwapBytes) {
                            Impl::swapPixelStoreBytes(dst, dstPixelBytes);
                        }
                    }
                }
            }
            return true;
        }
    }
    if (format == GL_DEPTH_STENCIL &&
        (type == GL_UNSIGNED_INT_24_8 ||
         type == GL_FLOAT_32_UNSIGNED_INT_24_8_REV)) {
        const MTLPixelFormat pf = metalTex.pixelFormat;
        if (pf == MTLPixelFormatDepth24Unorm_Stencil8 ||
            pf == MTLPixelFormatDepth32Float_Stencil8) {
            id<MTLDevice> mtlDevice = impl_->device;
            id<MTLCommandQueue> mtlQueue = impl_->commandQueue;
            if (mtlDevice == nil || mtlQueue == nil) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            // Two extraction blits — depth, then stencil. Depth size
            // depends on storage format (4B Depth32Float, 4B
            // Depth24Unorm). Stencil is always 1B.
            const NSUInteger depthSrcBytes =
                (pf == MTLPixelFormatDepth32Float_Stencil8) ? 4 : 4;
            const NSUInteger depthBytesPerRow = texWidth * depthSrcBytes;
            const NSUInteger depthBytesPerImage = depthBytesPerRow * texHeight;
            const NSUInteger stencilBytesPerRow = texWidth * 1;
            const NSUInteger stencilBytesPerImage = stencilBytesPerRow * texHeight;
            const NSUInteger numSlices = imageSliceCount;
            const NSUInteger depthTotalBytes = depthBytesPerImage * numSlices;
            const NSUInteger stencilTotalBytes = stencilBytesPerImage * numSlices;
            id<MTLBuffer> depthBuf = [mtlDevice newBufferWithLength:depthTotalBytes
                                                            options:MTLResourceStorageModeShared];
            id<MTLBuffer> stencilBuf = [mtlDevice newBufferWithLength:stencilTotalBytes
                                                              options:MTLResourceStorageModeShared];
            if (depthBuf == nil || stencilBuf == nil) {
                pushError(GL_OUT_OF_MEMORY);
                return false;
            }
            auto lease = impl_->makeCommandBuffer(AppGLCommandReason::FlushForReadback);
            id<MTLCommandBuffer> cmd = lease.get();
            id<MTLBlitCommandEncoder> blit = [cmd blitCommandEncoder];
            MTLRegion region = MTLRegionMake2D(0, 0, texWidth, texHeight);
            for (NSUInteger slice = 0; slice < numSlices; ++slice) {
                [blit copyFromTexture:metalTex
                           sourceSlice:sourceSliceStart + slice
                           sourceLevel:mipLevel
                         sourceOrigin:region.origin sourceSize:region.size
                             toBuffer:depthBuf destinationOffset:slice * depthBytesPerImage
                destinationBytesPerRow:depthBytesPerRow
              destinationBytesPerImage:depthBytesPerImage
                              options:MTLBlitOptionDepthFromDepthStencil];
                [blit copyFromTexture:metalTex
                           sourceSlice:sourceSliceStart + slice
                           sourceLevel:mipLevel
                         sourceOrigin:region.origin sourceSize:region.size
                             toBuffer:stencilBuf destinationOffset:slice * stencilBytesPerImage
                destinationBytesPerRow:stencilBytesPerRow
              destinationBytesPerImage:stencilBytesPerImage
                              options:MTLBlitOptionStencilFromDepthStencil];
            }
            [blit endEncoding];
            lease.commitAndWait(AppGLCommandReason::FlushForReadback);
            const std::uint8_t* depthBytes =
                static_cast<const std::uint8_t*>([depthBuf contents]);
            const std::uint8_t* stencilBytes =
                static_cast<const std::uint8_t*>([stencilBuf contents]);
            auto readDepthFloat = [&](NSUInteger idx) -> float {
                if (pf == MTLPixelFormatDepth32Float_Stencil8) {
                    float v;
                    std::memcpy(&v, depthBytes + idx * 4, 4);
                    return v;
                } else {
                    // MTLPixelFormatDepth24Unorm_Stencil8 — depth blit
                    // returns 4 bytes per pixel with depth in low 24
                    // bits. Mask + normalise.
                    std::uint32_t v;
                    std::memcpy(&v, depthBytes + idx * 4, 4);
                    return static_cast<float>(v & 0x00FFFFFF) /
                           static_cast<float>(0x00FFFFFF);
                }
            };
            const std::size_t pixCount = static_cast<std::size_t>(texWidth) *
                                         static_cast<std::size_t>(texHeight);
            const std::size_t dstPixelBytes = bytesPerPixel(format, type);
            const auto& packStore = impl_->state->pixelStore();
            const bool packSwapBytes = (packStore.packSwapBytes == GL_TRUE);
            const std::size_t dstRowStridePixels = packStore.packRowLength > 0
                ? static_cast<std::size_t>(packStore.packRowLength)
                : static_cast<std::size_t>(texWidth);
            const std::size_t dstRowBytes = alignByteCount(
                dstRowStridePixels * dstPixelBytes, packStore.packAlignment);
            const std::size_t dstSliceBytes = dstRowBytes *
                (packStore.packImageHeight > 0
                 ? static_cast<std::size_t>(packStore.packImageHeight)
                 : static_cast<std::size_t>(texHeight));
            auto* outBytes = static_cast<std::uint8_t*>(pixels)
                + static_cast<std::size_t>(packStore.packSkipImages) * dstSliceBytes
                + static_cast<std::size_t>(packStore.packSkipRows) * dstRowBytes
                + static_cast<std::size_t>(packStore.packSkipPixels) * dstPixelBytes;
            auto clamp01 = [](float v) {
                return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
            };
            const bool yFlipReadbackDS = impl_->textureLevelRowsFlipped(
                *obj, level, static_cast<GLint>(sourceSliceStart));
            // Sprint 16 Day 1 EMERGENCY (CKPT210): branch on type to
            // emit the correct packed layout. Pre-EMERGENCY we only
            // handled GL_UNSIGNED_INT_24_8 (4 bytes per texel); CTS
            // packed_pixels.depth*_stencil8_format_depth_component
            // tests ALSO read with GL_FLOAT_32_UNSIGNED_INT_24_8_REV
            // (8 bytes per texel: float depth + uint32 with stencil
            // in low byte and 24 bits of padding), and Sprint 15
            // Day 26 PBO offset honored fix EXPOSED this latent gap
            // — pre-Day-26 the call early-returned at the dispatch
            // entry without reaching here; post-Day-26 the call
            // reaches the source-format switch which rejects
            // mtlPixelFormat=260 as UNSUPPORTED-PF → spurious
            // INVALID_OPERATION → "Error during glGetTexImage".
            // SCOUT-acute-regression-fix-with-paired-class-cascade
            // (CONFIRMED post-CKPT174 PROMOTION) 4th-instance.
            if (type == GL_FLOAT_32_UNSIGNED_INT_24_8_REV) {
                // GL 4.6 Table 8.5: 8-byte struct per texel:
                //   float depth (4 bytes), uint32 stencil-in-low-8 (4 bytes).
                // Output layout matches GLSL's struct-of-arrays semantic;
                // we just emit raw 8-byte slot per texel.
                for (NSUInteger slice = 0; slice < numSlices; ++slice) {
                    for (NSUInteger row = 0; row < texHeight; ++row) {
                        const NSUInteger srcRow = yFlipReadbackDS
                            ? (texHeight - 1 - row) : row;
                        for (NSUInteger col = 0; col < texWidth; ++col) {
                            const std::size_t i =
                                static_cast<std::size_t>(slice) * pixCount +
                                static_cast<std::size_t>(srcRow) * texWidth + col;
                            std::uint8_t* dst = outBytes
                                + static_cast<std::size_t>(slice) * dstSliceBytes
                                + static_cast<std::size_t>(row) * dstRowBytes
                                + static_cast<std::size_t>(col) * dstPixelBytes;
                            const float d = readDepthFloat(i);
                            const std::uint32_t stencilSlot =
                                static_cast<std::uint32_t>(stencilBytes[i]);
                            std::memcpy(dst, &d, 4);
                            std::memcpy(dst + 4, &stencilSlot, 4);
                            if (packSwapBytes) {
                                Impl::swapPixelStoreBytes(dst, dstPixelBytes);
                            }
                        }
                    }
                }
            } else {
                // GL_UNSIGNED_INT_24_8 (4 bytes per texel, depth in high
                // 24 bits, stencil in low 8 bits per Table 8.5).
                for (NSUInteger slice = 0; slice < numSlices; ++slice) {
                    for (NSUInteger row = 0; row < texHeight; ++row) {
                        const NSUInteger srcRow = yFlipReadbackDS
                            ? (texHeight - 1 - row) : row;
                        for (NSUInteger col = 0; col < texWidth; ++col) {
                            const std::size_t i =
                                static_cast<std::size_t>(slice) * pixCount +
                                static_cast<std::size_t>(srcRow) * texWidth + col;
                            std::uint8_t* dst = outBytes
                                + static_cast<std::size_t>(slice) * dstSliceBytes
                                + static_cast<std::size_t>(row) * dstRowBytes
                                + static_cast<std::size_t>(col) * dstPixelBytes;
                            const float d = clamp01(readDepthFloat(i));
                            const std::uint32_t depth24 =
                                Impl::packReadbackBits(static_cast<double>(d),
                                                       0x00FFFFFFu, false);
                            const std::uint8_t stencil8 = stencilBytes[i];
                            const std::uint32_t packed = (depth24 << 8) | stencil8;
                            std::memcpy(dst, &packed, 4);
                            if (packSwapBytes) {
                                Impl::swapPixelStoreBytes(dst, dstPixelBytes);
                            }
                        }
                    }
                }
            }
            return true;
        }
        // Non-depth-stencil Metal pixel format with DEPTH_STENCIL GL
        // format — fall through to the generic switch which raises
        // INVALID_OPERATION via the unsupported-source-format default
        // arm.
    }

    // GL 4.6 §8.11.4 PBO offset-resolution previously lived here, but
    // Sprint 15 Day 26 (CKPT199) hoisted it earlier (right after
    // texWidth/texHeight) so the depth/stencil readback paths above
    // also see a real shadow pointer instead of dereferencing the PBO
    // offset directly. The early-resolve covers all readback paths
    // including the color converter below; this site is now redundant.

    // Determine source bytes-per-pixel from the Metal pixel format.
    MTLPixelFormat pf = metalTex.pixelFormat;
    NSUInteger srcBpp = 0;
    NSUInteger srcComponents = 0;
    enum class SrcType { Float32, Float16, UNorm8, SNorm8, UNorm16, SNorm16, UInt8, SInt8, UInt16, SInt16, UInt32, SInt32,
                         // Packed 32-bit Metal pixel formats. Each pixel is one
                         // 32-bit word; component extraction happens inside
                         // readSrcComponent. CTS copy_image relies on these for
                         // every src/dst format pair involving rgb10_a2,
                         // rgb10_a2ui, r11f_g11f_b10f, and rgb9_e5 (13 common
                         // failing format pairs × 12 buckets = 156 tests).
                         PackedRGB10A2_UN, PackedRGB10A2_UI,
                         PackedRG11B10F, PackedRGB9E5F };
    SrcType srcType = SrcType::UNorm8;
    // Sprint 15 Day 15 [packed_pixels-tooling] APPGL_TRACE_CONVERSION
    // env-gated diagnostic: trace the source pixel-format detection
    // entry. Sister to APPGL_TRACE_TF_VS / APPGL_DUMP_TF_VS_MSL pattern
    // (env-gated stderr emission with structured diagnostic). Activates
    // only when env set; inert by default — preserves CKPT182 baseline
    // byte-for-byte. Used to disambiguate h4-A (Metal-side compressed
    // source storage) / h4-B (srcType detection) / h4-C (CTS gradient
    // tolerance) per CKPT184/185 hypothesis space. Cowork .gputrace
    // analysis returns may correlate with these runtime values.
    const bool traceConversion =
        std::getenv("APPGL_TRACE_CONVERSION") != nullptr;
    if (traceConversion) {
        std::fprintf(stderr,
            "[APPGL] trace-conv getTextureImage entry "
            "tex=%u level=%d format=0x%04X type=0x%04X "
            "internalFmt=0x%04X mtlPixelFormat=%lu "
            "texWidth=%lu texHeight=%lu mipLevel=%lu "
            "dstComponents=%zu dstPixelBytes=%zu typeIsPacked=%d\n",
            texture, level, format, type,
            obj->desc.internalFormat,
            (unsigned long)pf,
            (unsigned long)texWidth, (unsigned long)texHeight,
            (unsigned long)mipLevel,
            dstComponents, dstPixelBytes, typeIsPacked ? 1 : 0);
    }

    switch (pf) {
        case MTLPixelFormatR32Float:       srcBpp = 4;  srcComponents = 1; srcType = SrcType::Float32; break;
        case MTLPixelFormatRG32Float:      srcBpp = 8;  srcComponents = 2; srcType = SrcType::Float32; break;
        case MTLPixelFormatRGBA32Float:    srcBpp = 16; srcComponents = 4; srcType = SrcType::Float32; break;
        case MTLPixelFormatR16Float:       srcBpp = 2;  srcComponents = 1; srcType = SrcType::Float16; break;
        case MTLPixelFormatRG16Float:      srcBpp = 4;  srcComponents = 2; srcType = SrcType::Float16; break;
        case MTLPixelFormatRGBA16Float:    srcBpp = 8;  srcComponents = 4; srcType = SrcType::Float16; break;
        case MTLPixelFormatR8Unorm:        srcBpp = 1;  srcComponents = 1; srcType = SrcType::UNorm8; break;
        case MTLPixelFormatR8Unorm_sRGB:   srcBpp = 1;  srcComponents = 1; srcType = SrcType::UNorm8; break;
        case MTLPixelFormatRG8Unorm:       srcBpp = 2;  srcComponents = 2; srcType = SrcType::UNorm8; break;
        case MTLPixelFormatRG8Unorm_sRGB:  srcBpp = 2;  srcComponents = 2; srcType = SrcType::UNorm8; break;
        case MTLPixelFormatRGBA8Unorm:        srcBpp = 4;  srcComponents = 4; srcType = SrcType::UNorm8; break;
        // Sprint 15 Day 29 (CKPT202): sRGB Metal pixel formats decode
        // back to UNorm8 byte representation for getTexImage purposes.
        // The sRGB encoding is on store/load, not in the byte storage
        // itself — getTextureImage's spec semantics are byte-equivalent
        // to the non-sRGB variant. Without these arms, every CTS
        // packed_pixels.pbo_rectangle.{srgb8,srgb8_alpha8,
        // compressed_srgb,compressed_srgb_alpha}.* test failed at
        // INVALID_OPERATION via the default case below. Sister to the
        // Day 26 PBO offset fix in scope (CPU-side path-selection bug;
        // fail before reaching the data path).
        case MTLPixelFormatRGBA8Unorm_sRGB:   srcBpp = 4;  srcComponents = 4; srcType = SrcType::UNorm8; break;
        case MTLPixelFormatBGRA8Unorm:        srcBpp = 4;  srcComponents = 4; srcType = SrcType::UNorm8; break;
        case MTLPixelFormatBGRA8Unorm_sRGB:   srcBpp = 4;  srcComponents = 4; srcType = SrcType::UNorm8; break;
        case MTLPixelFormatR8Snorm:        srcBpp = 1;  srcComponents = 1; srcType = SrcType::SNorm8; break;
        case MTLPixelFormatRG8Snorm:       srcBpp = 2;  srcComponents = 2; srcType = SrcType::SNorm8; break;
        case MTLPixelFormatRGBA8Snorm:     srcBpp = 4;  srcComponents = 4; srcType = SrcType::SNorm8; break;
        case MTLPixelFormatR16Unorm:       srcBpp = 2;  srcComponents = 1; srcType = SrcType::UNorm16; break;
        case MTLPixelFormatRG16Unorm:      srcBpp = 4;  srcComponents = 2; srcType = SrcType::UNorm16; break;
        case MTLPixelFormatRGBA16Unorm:    srcBpp = 8;  srcComponents = 4; srcType = SrcType::UNorm16; break;
        case MTLPixelFormatR16Snorm:       srcBpp = 2;  srcComponents = 1; srcType = SrcType::SNorm16; break;
        case MTLPixelFormatRG16Snorm:      srcBpp = 4;  srcComponents = 2; srcType = SrcType::SNorm16; break;
        case MTLPixelFormatRGBA16Snorm:    srcBpp = 8;  srcComponents = 4; srcType = SrcType::SNorm16; break;
        case MTLPixelFormatR8Uint:         srcBpp = 1;  srcComponents = 1; srcType = SrcType::UInt8; break;
        case MTLPixelFormatRG8Uint:        srcBpp = 2;  srcComponents = 2; srcType = SrcType::UInt8; break;
        case MTLPixelFormatRGBA8Uint:      srcBpp = 4;  srcComponents = 4; srcType = SrcType::UInt8; break;
        case MTLPixelFormatR8Sint:         srcBpp = 1;  srcComponents = 1; srcType = SrcType::SInt8; break;
        case MTLPixelFormatRG8Sint:        srcBpp = 2;  srcComponents = 2; srcType = SrcType::SInt8; break;
        case MTLPixelFormatRGBA8Sint:      srcBpp = 4;  srcComponents = 4; srcType = SrcType::SInt8; break;
        case MTLPixelFormatR16Uint:        srcBpp = 2;  srcComponents = 1; srcType = SrcType::UInt16; break;
        case MTLPixelFormatRG16Uint:       srcBpp = 4;  srcComponents = 2; srcType = SrcType::UInt16; break;
        case MTLPixelFormatRGBA16Uint:     srcBpp = 8;  srcComponents = 4; srcType = SrcType::UInt16; break;
        case MTLPixelFormatR16Sint:        srcBpp = 2;  srcComponents = 1; srcType = SrcType::SInt16; break;
        case MTLPixelFormatRG16Sint:       srcBpp = 4;  srcComponents = 2; srcType = SrcType::SInt16; break;
        case MTLPixelFormatRGBA16Sint:     srcBpp = 8;  srcComponents = 4; srcType = SrcType::SInt16; break;
        case MTLPixelFormatR32Uint:        srcBpp = 4;  srcComponents = 1; srcType = SrcType::UInt32; break;
        case MTLPixelFormatRG32Uint:       srcBpp = 8;  srcComponents = 2; srcType = SrcType::UInt32; break;
        case MTLPixelFormatRGBA32Uint:     srcBpp = 16; srcComponents = 4; srcType = SrcType::UInt32; break;
        case MTLPixelFormatR32Sint:        srcBpp = 4;  srcComponents = 1; srcType = SrcType::SInt32; break;
        case MTLPixelFormatRG32Sint:       srcBpp = 8;  srcComponents = 2; srcType = SrcType::SInt32; break;
        case MTLPixelFormatRGBA32Sint:     srcBpp = 16; srcComponents = 4; srcType = SrcType::SInt32; break;
        // Packed 32-bit Metal pixel formats. The whole 32-bit word is the
        // pixel; readSrcComponent extracts per-component values. CTS
        // copy_image's 13 common-failing format pairs (rgb10_a2/rgb10_a2ui/
        // r11f_g11f_b10f/rgb9_e5 cross-paired) × 12 src/dst target buckets
        // = 156 tests gated on these.
        case MTLPixelFormatRGB10A2Unorm:   srcBpp = 4;  srcComponents = 4; srcType = SrcType::PackedRGB10A2_UN; break;
        case MTLPixelFormatRGB10A2Uint:    srcBpp = 4;  srcComponents = 4; srcType = SrcType::PackedRGB10A2_UI; break;
        case MTLPixelFormatRG11B10Float:   srcBpp = 4;  srcComponents = 3; srcType = SrcType::PackedRG11B10F; break;
        case MTLPixelFormatRGB9E5Float:    srcBpp = 4;  srcComponents = 3; srcType = SrcType::PackedRGB9E5F; break;
        default:
            // Sprint 15 Day 15 [packed_pixels-tooling] env-gated trace:
            // capture which Metal pixel format hit the unsupported-
            // default case. For compressed sources (BC4/BC5/BPTC),
            // this is the expected path UNLESS our impl decompresses
            // to an RGBA8/etc. shadow format pre-readback.
            if (std::getenv("APPGL_TRACE_CONVERSION") != nullptr) {
                std::fprintf(stderr,
                    "[APPGL] trace-conv getTextureImage UNSUPPORTED-PF "
                    "tex=%u mtlPixelFormat=%lu internalFmt=0x%04X "
                    "→ INVALID_OPERATION\n",
                    texture, (unsigned long)pf,
                    obj->desc.internalFormat);
            }
            // Unsupported Metal pixel format for readback.
            pushError(GL_INVALID_OPERATION);
            return false;
    }
    if (traceConversion) {
        // Trace successful srcType selection — distinguishes h4-B
        // (srcType detection wrong) from h4-A/h4-C.
        const char* srcTypeName = "?";
        switch (srcType) {
            case SrcType::Float32: srcTypeName = "Float32"; break;
            case SrcType::Float16: srcTypeName = "Float16"; break;
            case SrcType::UNorm8:  srcTypeName = "UNorm8"; break;
            case SrcType::SNorm8:  srcTypeName = "SNorm8"; break;
            case SrcType::UNorm16: srcTypeName = "UNorm16"; break;
            case SrcType::SNorm16: srcTypeName = "SNorm16"; break;
            case SrcType::UInt8:   srcTypeName = "UInt8"; break;
            case SrcType::SInt8:   srcTypeName = "SInt8"; break;
            case SrcType::UInt16:  srcTypeName = "UInt16"; break;
            case SrcType::SInt16:  srcTypeName = "SInt16"; break;
            case SrcType::UInt32:  srcTypeName = "UInt32"; break;
            case SrcType::SInt32:  srcTypeName = "SInt32"; break;
            case SrcType::PackedRGB10A2_UN: srcTypeName = "PackedRGB10A2_UN"; break;
            case SrcType::PackedRGB10A2_UI: srcTypeName = "PackedRGB10A2_UI"; break;
            case SrcType::PackedRG11B10F:   srcTypeName = "PackedRG11B10F"; break;
            case SrcType::PackedRGB9E5F:    srcTypeName = "PackedRGB9E5F"; break;
        }
        std::fprintf(stderr,
            "[APPGL] trace-conv getTextureImage detected "
            "srcType=%s srcBpp=%lu srcComponents=%lu\n",
            srcTypeName, (unsigned long)srcBpp,
            (unsigned long)srcComponents);
    }

    // Determine how many slices we need to read. Cube textures expose their
    // faces through Metal slice indices; cube arrays are 6 slices per cube.
    MTLTextureType textureType = metalTex.textureType;
    NSUInteger numSlices = imageSliceCount;
    bool is3D = false;
    bool isArray = false;
    if (textureType == MTLTextureType3D) {
        is3D = true;
    } else if (textureType == MTLTextureType1DArray ||
               textureType == MTLTextureType2DArray ||
               textureType == MTLTextureType2DMultisampleArray ||
               textureType == MTLTextureTypeCube ||
               textureType == MTLTextureTypeCubeArray) {
        isArray = true;
    }

    // Check that the destination buffer is large enough.
    const std::size_t dstRowBytes = texWidth * dstPixelBytes;
    const std::size_t dstSliceBytes = dstRowBytes * texHeight;
    const std::size_t dstTotalBytes = dstSliceBytes * numSlices;
    if (bufSize > 0 && static_cast<std::size_t>(bufSize) < dstTotalBytes) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }

    // Read raw bytes from the Metal texture (all slices into a contiguous buffer).
    const NSUInteger bytesPerRow = texWidth * srcBpp;
    const NSUInteger bytesPerImage = bytesPerRow * texHeight;
    const std::size_t totalBytes = static_cast<std::size_t>(bytesPerImage)
                                 * static_cast<std::size_t>(numSlices);
    std::vector<std::uint8_t> raw(totalBytes);
    if (metalTex.storageMode == MTLStorageModePrivate || [metalTex isSparse]) {
        id<MTLDevice> mtlDevice = impl_->device;
        id<MTLCommandQueue> mtlQueue = impl_->commandQueue;
        if (mtlDevice == nil || mtlQueue == nil) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        id<MTLBuffer> staging = [mtlDevice newBufferWithLength:std::max<std::size_t>(totalBytes, 1)
                                                        options:MTLResourceStorageModeShared];
        if (staging == nil) {
            pushError(GL_OUT_OF_MEMORY);
            return false;
        }
        auto lease = impl_->makeCommandBuffer(AppGLCommandReason::FlushForReadback);
        id<MTLCommandBuffer> cmd = lease.get();
        id<MTLBlitCommandEncoder> blit = [cmd blitCommandEncoder];
        if (cmd == nil || blit == nil) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        if (is3D) {
            MTLRegion region = MTLRegionMake3D(0, 0, 0, texWidth, texHeight, numSlices);
            [blit copyFromTexture:metalTex
                       sourceSlice:0
                       sourceLevel:mipLevel
                      sourceOrigin:region.origin
                        sourceSize:region.size
                          toBuffer:staging
                 destinationOffset:0
            destinationBytesPerRow:bytesPerRow
          destinationBytesPerImage:bytesPerImage];
        } else if (isArray) {
            MTLRegion region = MTLRegionMake2D(0, 0, texWidth, texHeight);
            for (NSUInteger s = 0; s < numSlices; ++s) {
                [blit copyFromTexture:metalTex
                           sourceSlice:sourceSliceStart + s
                           sourceLevel:mipLevel
                          sourceOrigin:region.origin
                            sourceSize:region.size
                              toBuffer:staging
                     destinationOffset:s * bytesPerImage
                destinationBytesPerRow:bytesPerRow
              destinationBytesPerImage:bytesPerImage];
            }
        } else {
            MTLRegion region = MTLRegionMake2D(0, 0, texWidth, texHeight);
            [blit copyFromTexture:metalTex
                       sourceSlice:0
                       sourceLevel:mipLevel
                      sourceOrigin:region.origin
                        sourceSize:region.size
                          toBuffer:staging
                 destinationOffset:0
            destinationBytesPerRow:bytesPerRow
          destinationBytesPerImage:bytesPerImage];
        }
        [blit endEncoding];
        if (!lease.commitAndWait(AppGLCommandReason::FlushForReadback)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        std::memcpy(raw.data(), [staging contents], totalBytes);
    } else if (is3D) {
        MTLRegion region = MTLRegionMake3D(0, 0, 0, texWidth, texHeight, numSlices);
        [metalTex getBytes:raw.data()
               bytesPerRow:bytesPerRow
             bytesPerImage:bytesPerImage
                fromRegion:region
               mipmapLevel:mipLevel
                     slice:0];
    } else if (isArray) {
        MTLRegion region = MTLRegionMake2D(0, 0, texWidth, texHeight);
        for (NSUInteger s = 0; s < numSlices; ++s) {
            [metalTex getBytes:raw.data() + s * bytesPerImage
                   bytesPerRow:bytesPerRow
                 bytesPerImage:bytesPerImage
                    fromRegion:region
                   mipmapLevel:mipLevel
                         slice:sourceSliceStart + s];
        }
    } else {
        MTLRegion region = MTLRegionMake2D(0, 0, texWidth, texHeight);
        [metalTex getBytes:raw.data()
               bytesPerRow:bytesPerRow
                fromRegion:region
               mipmapLevel:mipLevel];
    }

    // Bit-perfect passthrough for matched Metal packed-format ↔ GL packed-
    // type pairs. RGB9_E5 in particular has multiple bit representations
    // for the same value (a mantissa-shift can be absorbed into the
    // shared exponent), so a decode-then-reencode roundtrip produces
    // bytes that compare-not-equal to the source even though the value
    // is identical. CTS copy_image's verifier compares raw bytes, so we
    // must preserve the source bit pattern when the user asked for the
    // matching packed type. This also avoids a small per-pixel cost on
    // the hot path. Format pairings are 1:1 — only one GL packed type
    // matches each of these 4 Metal pixel formats.
    {
        const bool packedRGB10A2OrderMatchesMetal =
            format != GL_BGR && format != GL_BGR_INTEGER &&
            format != GL_BGRA && format != GL_BGRA_INTEGER;
        const bool packedPassthrough =
            ((pf == MTLPixelFormatRGB10A2Unorm  ||
              pf == MTLPixelFormatRGB10A2Uint)  &&
              packedRGB10A2OrderMatchesMetal &&
              type == GL_UNSIGNED_INT_2_10_10_10_REV) ||
            (pf == MTLPixelFormatRG11B10Float    &&
              type == GL_UNSIGNED_INT_10F_11F_11F_REV) ||
            (pf == MTLPixelFormatRGB9E5Float     &&
              type == GL_UNSIGNED_INT_5_9_9_9_REV);
        if (packedPassthrough) {
            // dstPixelBytes is 4 for these packed types; srcBpp is also 4.
            // Honour PACK alignment / row-length / skip-* on the destination
            // side, mirroring the loop below.
            const auto& packStorePT = impl_->state->pixelStore();
            const bool packSwapBytesPT = (packStorePT.packSwapBytes == GL_TRUE);
            const std::size_t dstRowStridePixelsPT = packStorePT.packRowLength > 0
                ? static_cast<std::size_t>(packStorePT.packRowLength)
                : static_cast<std::size_t>(texWidth);
            const std::size_t dstRowBytesAlignedPT = alignByteCount(
                dstRowStridePixelsPT * dstPixelBytes, packStorePT.packAlignment);
            const std::size_t dstSliceBytesAlignedPT = dstRowBytesAlignedPT
                * (packStorePT.packImageHeight > 0
                   ? static_cast<std::size_t>(packStorePT.packImageHeight)
                   : texHeight);
            const std::size_t dstSkipBytesPT =
                static_cast<std::size_t>(packStorePT.packSkipImages) * dstSliceBytesAlignedPT +
                static_cast<std::size_t>(packStorePT.packSkipRows)   * dstRowBytesAlignedPT +
                static_cast<std::size_t>(packStorePT.packSkipPixels) * dstPixelBytes;
            auto* destBasePT = static_cast<std::uint8_t*>(pixels) + dstSkipBytesPT;
            const NSUInteger srcRowBytesPT = texWidth * srcBpp;
            const NSUInteger srcSliceBytesPT = srcRowBytesPT * texHeight;
            // ORIENTATION PARITY (lane 1): glReadPixels and glGetTexImage
            // are defined against the SAME image origin -- GL 4.6 core
            // 18.2 returns ReadPixels rows with y increasing upward, and
            // 8.11.4 returns the GetTexImage texel array in the row order
            // TexImage (8.5) accepts, i.e. data row 0 == GL texel row 0.
            // So one FBO-rendered surface must come back identically
            // through both, and the un-flip predicate must be the same
            // one. glReadPixels uses
            //   (wasFramebufferRenderedTo || wasViewportRenderedTo) &&
            //   clipOrigin != GL_UPPER_LEFT
            // and so does glGetTextureSubImage. glGetTexImage used
            // wasViewportRenderedTo alone -- the narrower half -- so an
            // ordinary (non-viewport-routed) LOWER_LEFT FBO draw left the
            // surface un-flipped here and vertically mirrored relative to
            // glReadPixels of the very same attachment. Measured with
            // docs/CTS-RECONCILE-20260825/lane1-repro-readback-orientation.cpp.
            // Each image the request reads (a face of a whole cube map
            // among them) in the order its own record names.
            const auto yFlipReadbackPT = [&](NSUInteger slice) -> bool {
                return imageRowsFlipped(
                    static_cast<GLint>(sourceSliceStart + slice));
            };
            for (NSUInteger slice = 0; slice < numSlices; ++slice) {
                const std::uint8_t* sliceRaw = raw.data() + slice * srcSliceBytesPT;
                std::uint8_t* destSlice = destBasePT + slice * dstSliceBytesAlignedPT;
                for (NSUInteger row = 0; row < texHeight; ++row) {
                    const NSUInteger srcRow = yFlipReadbackPT(slice)
                        ? (texHeight - 1 - row) : row;
                    std::uint8_t* dstRow = destSlice + row * dstRowBytesAlignedPT;
                    const std::uint8_t* srcRowData = sliceRaw + srcRow * srcRowBytesPT;
                    if (!packSwapBytesPT) {
                        std::memcpy(dstRow, srcRowData, texWidth * srcBpp);
                    } else {
                        for (NSUInteger col = 0; col < texWidth; ++col) {
                            std::uint8_t* dstPixel = dstRow + col * dstPixelBytes;
                            const std::uint8_t* srcPixel = srcRowData + col * srcBpp;
                            std::memcpy(dstPixel, srcPixel, dstPixelBytes);
                            Impl::swapPixelStoreBytes(dstPixel, dstPixelBytes);
                        }
                    }
                }
            }
            return true;
        }
    }

    // Helper: read one source component as a double.
    const bool isBGRA = (pf == MTLPixelFormatBGRA8Unorm);
    auto readSrcComponent = [&](const std::uint8_t* srcPixel, NSUInteger comp) -> double {
        switch (srcType) {
            case SrcType::Float32: {
                float v; std::memcpy(&v, srcPixel + comp * 4, 4); return static_cast<double>(v);
            }
            case SrcType::Float16: {
                std::uint16_t h; std::memcpy(&h, srcPixel + comp * 2, 2);
                std::uint32_t sign = (h >> 15) & 1;
                std::uint32_t exp  = (h >> 10) & 0x1F;
                std::uint32_t mant = h & 0x3FF;
                float result;
                if (exp == 0) {
                    result = std::ldexp(static_cast<float>(mant), -24);
                } else if (exp == 31) {
                    result = mant ? NAN : INFINITY;
                } else {
                    result = std::ldexp(static_cast<float>(mant + 1024), static_cast<int>(exp) - 25);
                }
                return sign ? -result : result;
            }
            case SrcType::UNorm8:  return srcPixel[comp] / 255.0;
            case SrcType::SNorm8:  return std::max(static_cast<double>(reinterpret_cast<const std::int8_t*>(srcPixel)[comp]) / 127.0, -1.0);
            case SrcType::UNorm16: { std::uint16_t v; std::memcpy(&v, srcPixel + comp * 2, 2); return v / 65535.0; }
            case SrcType::SNorm16: { std::int16_t v;  std::memcpy(&v, srcPixel + comp * 2, 2); return std::max(static_cast<double>(v) / 32767.0, -1.0); }
            case SrcType::UInt8:   return static_cast<double>(srcPixel[comp]);
            case SrcType::SInt8:   return static_cast<double>(reinterpret_cast<const std::int8_t*>(srcPixel)[comp]);
            case SrcType::UInt16:  { std::uint16_t v; std::memcpy(&v, srcPixel + comp * 2, 2); return static_cast<double>(v); }
            case SrcType::SInt16:  { std::int16_t v;  std::memcpy(&v, srcPixel + comp * 2, 2); return static_cast<double>(v); }
            case SrcType::UInt32:  { std::uint32_t v; std::memcpy(&v, srcPixel + comp * 4, 4); return static_cast<double>(v); }
            case SrcType::SInt32:  { std::int32_t v;  std::memcpy(&v, srcPixel + comp * 4, 4); return static_cast<double>(v); }
            case SrcType::PackedRGB10A2_UN: {
                // 32-bit pixel: R[0..9] G[10..19] B[20..29] A[30..31], all unsigned-norm.
                std::uint32_t v; std::memcpy(&v, srcPixel, 4);
                switch (comp) {
                    case 0: return ((v      ) & 0x3FFu) / 1023.0;
                    case 1: return ((v >> 10) & 0x3FFu) / 1023.0;
                    case 2: return ((v >> 20) & 0x3FFu) / 1023.0;
                    case 3: return ((v >> 30) &   0x3u) /    3.0;
                    default: return 0.0;
                }
            }
            case SrcType::PackedRGB10A2_UI: {
                // 32-bit pixel: R[0..9] G[10..19] B[20..29] A[30..31], unsigned-int (no normalization).
                std::uint32_t v; std::memcpy(&v, srcPixel, 4);
                switch (comp) {
                    case 0: return static_cast<double>((v      ) & 0x3FFu);
                    case 1: return static_cast<double>((v >> 10) & 0x3FFu);
                    case 2: return static_cast<double>((v >> 20) & 0x3FFu);
                    case 3: return static_cast<double>((v >> 30) &   0x3u);
                    default: return 0.0;
                }
            }
            case SrcType::PackedRG11B10F: {
                std::uint32_t v; std::memcpy(&v, srcPixel, 4);
                double r=0.0, g=0.0, b=0.0;
                unpackUF_10F11F11F_REV(v, r, g, b);
                switch (comp) {
                    case 0: return r;
                    case 1: return g;
                    case 2: return b;
                    default: return 0.0;
                }
            }
            case SrcType::PackedRGB9E5F: {
                std::uint32_t v; std::memcpy(&v, srcPixel, 4);
                double r=0.0, g=0.0, b=0.0;
                unpackUF_5_9_9_9_REV(v, r, g, b);
                switch (comp) {
                    case 0: return r;
                    case 1: return g;
                    case 2: return b;
                    default: return 0.0;
                }
            }
            default: return 0.0;
        }
    };

    // Determine whether the source is an integer format (no normalization on write).
    // PackedRGB10A2_UI yields raw integer mantissas; the other Packed*
    // variants yield already-normalized doubles (UNorm or unsigned-float
    // decoded values).
    const bool srcIsInteger = (srcType == SrcType::UInt8  || srcType == SrcType::SInt8  ||
                               srcType == SrcType::UInt16 || srcType == SrcType::SInt16 ||
                               srcType == SrcType::UInt32 || srcType == SrcType::SInt32 ||
                               srcType == SrcType::PackedRGB10A2_UI);
    const bool srcIsNormalized = !srcIsInteger;

    // BGR/BGRA swizzle for destination format. Mirrors readFBOColorNative.
    const bool formatIsBGR = (format == GL_BGR || format == GL_BGR_INTEGER);
    const bool formatIsBGRA = (format == GL_BGRA || format == GL_BGRA_INTEGER);
    const bool formatIsGreen = (format == GL_GREEN || format == GL_GREEN_INTEGER);
    const bool formatIsBlue = (format == GL_BLUE || format == GL_BLUE_INTEGER);
    const bool formatIsAlpha =
        (format == GL_ALPHA || format == GL_ALPHA_INTEGER_EXT);
    const bool formatIsLuminanceAlpha =
        (format == GL_LUMINANCE_ALPHA ||
         format == GL_LUMINANCE_ALPHA_INTEGER_EXT);
    auto pickComponent = [&](const double* vals4, int glCompIdx) -> double {
        if (formatIsBGR) {
            static const int map[3] = {2, 1, 0};
            return glCompIdx < 3 ? vals4[map[glCompIdx]] : 1.0;
        } else if (formatIsBGRA) {
            static const int map[4] = {2, 1, 0, 3};
            return glCompIdx < 4 ? vals4[map[glCompIdx]] : 1.0;
        }
        if (formatIsGreen) return glCompIdx == 0 ? vals4[1] : 0.0;
        if (formatIsBlue) return glCompIdx == 0 ? vals4[2] : 0.0;
        if (formatIsAlpha) return glCompIdx == 0 ? vals4[3] : 0.0;
        if (formatIsLuminanceAlpha) {
            if (glCompIdx == 0) return vals4[0];
            if (glCompIdx == 1) return vals4[3];
            return 0.0;
        }
        return vals4[glCompIdx];
    };

    // Respect GL PACK state for destination row layout (CTS
    // packed_pixels uses PACK_ALIGNMENT=4 with small textures).
    const auto& packStore = impl_->state->pixelStore();
    const bool packSwapBytes = (packStore.packSwapBytes == GL_TRUE);
    const std::size_t dstRowStridePixels = packStore.packRowLength > 0
        ? static_cast<std::size_t>(packStore.packRowLength)
        : static_cast<std::size_t>(texWidth);
    const std::size_t dstRowBytesAligned = alignByteCount(
        dstRowStridePixels * dstPixelBytes, packStore.packAlignment);
    const std::size_t dstSliceBytesAligned = dstRowBytesAligned
        * (packStore.packImageHeight > 0 ? static_cast<std::size_t>(packStore.packImageHeight) : texHeight);
    const std::size_t dstSkipBytes =
        static_cast<std::size_t>(packStore.packSkipImages) * dstSliceBytesAligned +
        static_cast<std::size_t>(packStore.packSkipRows)   * dstRowBytesAligned +
        static_cast<std::size_t>(packStore.packSkipPixels) * dstPixelBytes;

    auto* destBase = static_cast<std::uint8_t*>(pixels) + dstSkipBytes;

    // Sprint 16 Day 17 (CKPT226) [Y-flip Option B + viewport routing
    // dual-fix] / Sprint 17 Day 1 (CKPT236) [A.2 narrow gate]:
    // textures rendered through the viewport-flipped Metal write
    // path were written with rows in (rtH-1-glY) order. Reading them
    // back verbatim hands the caller upside-down rows. The flag
    // flips the source-row index here only for textures whose writes
    // went through `routeViewportIndex == true` draws (the precise
    // condition that engages viewport flip on the GL Y-up
    // convention). Pure upload-then-readback (`copy_image.*`),
    // DSA storage allocation (`textures_storage_multisample_*`),
    // texture_barrier render-to-self, and clearColorAttachment
    // direct path all keep `wasViewportRenderedTo == false` and
    // stay on the no-flip Metal-storage path. Together with the
    // viewport-routing un-gate above (see `routeViewportIndex`),
    // this is the narrowed dual-fix that closes the CKPT225-
    // discovered 2-bug-cancellation while not regressing 58 tests
    // that the over-broad CKPT226 binding-time set was wrongly
    // flipping (CKPT236 bisect).
    // ORIENTATION PARITY (lane 1): same predicate as glReadPixels and
    // glGetTextureSubImage -- see the plain-transfer path above.
    // Each image the request reads (a face of a whole cube map among them)
    // in the order its own record names.
    const auto yFlipReadback = [&](NSUInteger slice) -> bool {
        return imageRowsFlipped(static_cast<GLint>(sourceSliceStart + slice));
    };
    const GLenum readbackInternalFormat = [&]() -> GLenum {
        const auto levelIt = obj->levels.find(level);
        if (levelIt != obj->levels.end() && levelIt->second.defined) {
            return levelIt->second.desc.internalFormat;
        }
        return obj->desc.internalFormat;
    }();
    auto remapLegacyCompatReadback = [&](double vals[4]) {
        const bool readbackInternalIsInteger =
            Impl::isIntegerInternalFormat(readbackInternalFormat);
        switch (readbackInternalFormat) {
            // LATC1: (L, 0, 0, 1). LATC2 and 3DC: (L, 0, 0, A).
            case GL_COMPRESSED_LUMINANCE_LATC1_EXT:
            case GL_COMPRESSED_SIGNED_LUMINANCE_LATC1_EXT:
                vals[1] = 0.0;
                vals[2] = 0.0;
                vals[3] = 1.0;
                break;
            case GL_COMPRESSED_LUMINANCE_ALPHA_LATC2_EXT:
            case GL_COMPRESSED_SIGNED_LUMINANCE_ALPHA_LATC2_EXT:
            case GL_COMPRESSED_LUMINANCE_ALPHA_3DC_ATI:
                vals[1] = 0.0;
                vals[2] = 0.0;
                break;
            case GL_ALPHA:
            case GL_ALPHA4:
            case GL_ALPHA8:
            case GL_ALPHA12:
            case GL_ALPHA16:
            case GL_ALPHA16F_ARB:
            case GL_ALPHA32F_ARB:
            case GL_ALPHA8I_EXT:
            case GL_ALPHA8UI_EXT:
            case GL_ALPHA16I_EXT:
            case GL_ALPHA16UI_EXT:
            case GL_ALPHA32I_EXT:
            case GL_ALPHA32UI_EXT:
            case GL_COMPRESSED_ALPHA:
            // EXT_texture_snorm's signed alpha, luminance, luminance-alpha
            // and intensity formats are stored with four signed components
            // in the lanes of their unsigned namesakes; GL 4.6
            // compatibility table 8.26 (section 8.11.4) gives the
            // components an image of each base internal format returns.
            case GL_ALPHA_SNORM:
            case GL_ALPHA8_SNORM:
            case GL_ALPHA16_SNORM: {
                const double a = readbackInternalIsInteger ? vals[0] : vals[3];
                vals[0] = 0.0;
                vals[1] = 0.0;
                vals[2] = 0.0;
                vals[3] = a;
                break;
            }
            case GL_LUMINANCE:
            case GL_LUMINANCE4:
            case GL_LUMINANCE8:
            case GL_LUMINANCE12:
            case GL_LUMINANCE16:
            case GL_LUMINANCE16F_ARB:
            case GL_LUMINANCE32F_ARB:
            case GL_SLUMINANCE:
            case GL_SLUMINANCE8:
            case GL_LUMINANCE8I_EXT:
            case GL_LUMINANCE8UI_EXT:
            case GL_LUMINANCE16I_EXT:
            case GL_LUMINANCE16UI_EXT:
            case GL_LUMINANCE32I_EXT:
            case GL_LUMINANCE32UI_EXT:
            case GL_COMPRESSED_LUMINANCE:
            case GL_LUMINANCE_SNORM:
            case GL_LUMINANCE8_SNORM:
            case GL_LUMINANCE16_SNORM: {
                const double l = vals[0];
                vals[0] = l;
                vals[1] = 0.0;
                vals[2] = 0.0;
                vals[3] = 1.0;
                break;
            }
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
            case GL_LUMINANCE_ALPHA8I_EXT:
            case GL_LUMINANCE_ALPHA8UI_EXT:
            case GL_LUMINANCE_ALPHA16I_EXT:
            case GL_LUMINANCE_ALPHA16UI_EXT:
            case GL_LUMINANCE_ALPHA32I_EXT:
            case GL_LUMINANCE_ALPHA32UI_EXT:
            case GL_COMPRESSED_LUMINANCE_ALPHA:
            case GL_LUMINANCE_ALPHA_SNORM:
            case GL_LUMINANCE8_ALPHA8_SNORM:
            case GL_LUMINANCE16_ALPHA16_SNORM: {
                const double l = vals[0];
                const double a = readbackInternalIsInteger ? vals[1] : vals[3];
                vals[0] = l;
                vals[1] = 0.0;
                vals[2] = 0.0;
                vals[3] = a;
                break;
            }
            case GL_INTENSITY:
            case GL_INTENSITY4:
            case GL_INTENSITY8:
            case GL_INTENSITY12:
            case GL_INTENSITY16:
            case GL_INTENSITY16F_ARB:
            case GL_INTENSITY32F_ARB:
            case GL_INTENSITY8I_EXT:
            case GL_INTENSITY8UI_EXT:
            case GL_INTENSITY16I_EXT:
            case GL_INTENSITY16UI_EXT:
            case GL_INTENSITY32I_EXT:
            case GL_INTENSITY32UI_EXT:
            case GL_COMPRESSED_INTENSITY: {
                const double i = vals[0];
                vals[0] = i;
                vals[1] = 0.0;
                vals[2] = 0.0;
                vals[3] = readbackInternalIsInteger ? 1.0 : i;
                break;
            }
            // Table 8.26 gives an INTENSITY image no alpha component, so
            // alpha reads as the constant 1. (The unsigned intensity rows
            // above return the intensity in alpha, a difference from the
            // table that predates this arm.)
            case GL_INTENSITY_SNORM:
            case GL_INTENSITY8_SNORM:
            case GL_INTENSITY16_SNORM: {
                const double i = vals[0];
                vals[0] = i;
                vals[1] = 0.0;
                vals[2] = 0.0;
                vals[3] = 1.0;
                break;
            }
            case GL_RGB5_A1:
                vals[0] = std::round(std::clamp(vals[0], 0.0, 1.0) * 31.0) / 31.0;
                vals[1] = std::round(std::clamp(vals[1], 0.0, 1.0) * 31.0) / 31.0;
                vals[2] = std::round(std::clamp(vals[2], 0.0, 1.0) * 31.0) / 31.0;
                vals[3] = std::clamp(vals[3], 0.0, 1.0) >= 0.5 ? 1.0 : 0.0;
                break;
            default:
                // An image whose base internal format is RGB has no alpha
                // component, and the query returns alpha 1 for it (GL 4.6
                // compatibility section 8.11.4, table 8.26). Its storage
                // can be a four-component texture whose fourth component
                // holds whatever a draw into the level wrote there: blends
                // read that component as 1, and so do glReadPixels and the
                // samplers. The copies kept beside the texture answer this
                // query with alpha 1 already; the read of the texture
                // itself did not.
                if (isRGBFamilyWithoutAlpha(readbackInternalFormat)) {
                    vals[3] = 1.0;
                }
                break;
        }
    };
    for (NSUInteger slice = 0; slice < numSlices; ++slice) {
      const std::uint8_t* sliceRaw = raw.data() + slice * bytesPerImage;
      std::uint8_t* dest = destBase + slice * dstSliceBytesAligned;
      for (NSUInteger row = 0; row < texHeight; ++row) {
        const NSUInteger srcRow = yFlipReadback(slice) ? (texHeight - 1 - row) : row;
        for (NSUInteger col = 0; col < texWidth; ++col) {
            const std::size_t srcPixelOffset = (srcRow * texWidth + col) * srcBpp;
            const std::uint8_t* srcPixel = sliceRaw + srcPixelOffset;

            // Read source components as doubles. Pad missing components
            // with 0.0 for RGB, 1.0 for alpha.
            double vals[4] = {0.0, 0.0, 0.0, 1.0};
            for (NSUInteger c = 0; c < srcComponents && c < 4; ++c) {
                NSUInteger readComp = c;
                if (isBGRA) {
                    if (c == 0) readComp = 2;
                    else if (c == 2) readComp = 0;
                }
                vals[c] = readSrcComponent(srcPixel, readComp);
            }
            remapLegacyCompatReadback(vals);

            // Write to destination using PACK-aligned row stride.
            const std::size_t dstByteOffset =
                row * dstRowBytesAligned + col * dstPixelBytes;
            std::uint8_t* dstPixelBase = dest + dstByteOffset;

            if (typeIsPacked) {
                // CTS copy_image & packed_pixels paths need packed-type readback.
                // Pack the RGBA doubles into the requested packed format.
                std::uint8_t* dp = dstPixelBase;
                auto d = [&](int i) { return pickComponent(vals, i); };
                auto packBits = [&](double v, unsigned bits) -> std::uint32_t {
                    const std::uint32_t maxVal = (1u << bits) - 1u;
                    return Impl::packReadbackBits(v, maxVal, srcIsInteger);
                };
                switch (type) {
                    case GL_UNSIGNED_BYTE_3_3_2: {
                        auto r = packBits(d(0), 3);
                        auto g = packBits(d(1), 3);
                        auto b = packBits(d(2), 2);
                        dp[0] = static_cast<std::uint8_t>((r << 5) | (g << 2) | b);
                        break;
                    }
                    case GL_UNSIGNED_BYTE_2_3_3_REV: {
                        auto r = packBits(d(0), 3);
                        auto g = packBits(d(1), 3);
                        auto b = packBits(d(2), 2);
                        dp[0] = static_cast<std::uint8_t>((b << 6) | (g << 3) | r);
                        break;
                    }
                    case GL_UNSIGNED_SHORT_5_6_5: {
                        auto r = packBits(d(0), 5);
                        auto g = packBits(d(1), 6);
                        auto b = packBits(d(2), 5);
                        std::uint16_t v16 = static_cast<std::uint16_t>((r << 11) | (g << 5) | b);
                        std::memcpy(dp, &v16, 2);
                        break;
                    }
                    case GL_UNSIGNED_SHORT_5_6_5_REV: {
                        auto r = packBits(d(0), 5);
                        auto g = packBits(d(1), 6);
                        auto b = packBits(d(2), 5);
                        std::uint16_t v16 = static_cast<std::uint16_t>((b << 11) | (g << 5) | r);
                        std::memcpy(dp, &v16, 2);
                        break;
                    }
                    case GL_UNSIGNED_SHORT_4_4_4_4: {
                        auto r = packBits(d(0), 4);
                        auto g = packBits(d(1), 4);
                        auto b = packBits(d(2), 4);
                        auto a = packBits(d(3), 4);
                        std::uint16_t v16 = static_cast<std::uint16_t>((r << 12) | (g << 8) | (b << 4) | a);
                        std::memcpy(dp, &v16, 2);
                        break;
                    }
                    case GL_UNSIGNED_SHORT_4_4_4_4_REV: {
                        auto r = packBits(d(0), 4);
                        auto g = packBits(d(1), 4);
                        auto b = packBits(d(2), 4);
                        auto a = packBits(d(3), 4);
                        std::uint16_t v16 = static_cast<std::uint16_t>((a << 12) | (b << 8) | (g << 4) | r);
                        std::memcpy(dp, &v16, 2);
                        break;
                    }
                    case GL_UNSIGNED_SHORT_5_5_5_1: {
                        auto r = packBits(d(0), 5);
                        auto g = packBits(d(1), 5);
                        auto b = packBits(d(2), 5);
                        auto a = packBits(d(3), 1);
                        std::uint16_t v16 = static_cast<std::uint16_t>((r << 11) | (g << 6) | (b << 1) | a);
                        std::memcpy(dp, &v16, 2);
                        break;
                    }
                    case GL_UNSIGNED_SHORT_1_5_5_5_REV: {
                        auto r = packBits(d(0), 5);
                        auto g = packBits(d(1), 5);
                        auto b = packBits(d(2), 5);
                        auto a = packBits(d(3), 1);
                        std::uint16_t v16 = static_cast<std::uint16_t>((a << 15) | (b << 10) | (g << 5) | r);
                        std::memcpy(dp, &v16, 2);
                        break;
                    }
                    case GL_UNSIGNED_INT_8_8_8_8: {
                        std::uint32_t r = packBits(d(0), 8);
                        std::uint32_t g = packBits(d(1), 8);
                        std::uint32_t b = packBits(d(2), 8);
                        std::uint32_t a = packBits(d(3), 8);
                        std::uint32_t v32 = (r << 24) | (g << 16) | (b << 8) | a;
                        std::memcpy(dp, &v32, 4);
                        break;
                    }
                    case GL_UNSIGNED_INT_8_8_8_8_REV: {
                        std::uint32_t r = packBits(d(0), 8);
                        std::uint32_t g = packBits(d(1), 8);
                        std::uint32_t b = packBits(d(2), 8);
                        std::uint32_t a = packBits(d(3), 8);
                        std::uint32_t v32 = (a << 24) | (b << 16) | (g << 8) | r;
                        std::memcpy(dp, &v32, 4);
                        break;
                    }
                    case GL_UNSIGNED_INT_10_10_10_2: {
                        std::uint32_t r = packBits(d(0), 10);
                        std::uint32_t g = packBits(d(1), 10);
                        std::uint32_t b = packBits(d(2), 10);
                        std::uint32_t a = packBits(d(3), 2);
                        std::uint32_t v32 = (r << 22) | (g << 12) | (b << 2) | a;
                        std::memcpy(dp, &v32, 4);
                        break;
                    }
                    case GL_UNSIGNED_INT_2_10_10_10_REV: {
                        std::uint32_t r = packBits(d(0), 10);
                        std::uint32_t g = packBits(d(1), 10);
                        std::uint32_t b = packBits(d(2), 10);
                        std::uint32_t a = packBits(d(3), 2);
                        std::uint32_t v32 = (a << 30) | (b << 20) | (g << 10) | r;
                        std::memcpy(dp, &v32, 4);
                        break;
                    }
                    case GL_UNSIGNED_INT_10F_11F_11F_REV: {
                        std::uint32_t v32 = packUF_10F11F11F_REV(d(0), d(1), d(2));
                        std::memcpy(dp, &v32, 4);
                        break;
                    }
                    case GL_UNSIGNED_INT_5_9_9_9_REV: {
                        std::uint32_t v32 = packUF_5_9_9_9_REV(d(0), d(1), d(2));
                        std::memcpy(dp, &v32, 4);
                        break;
                    }
                    default:
                        // Remaining packed types (depth/stencil-specific:
                        // 24_8, 32F_24_8_REV) need a different path.
                        std::memset(dp, 0, dstPixelBytes);
                        break;
                }
                if (packSwapBytes) {
                    Impl::swapPixelStoreBytes(dp, dstPixelBytes);
                }
                continue;
            }

            for (std::size_t dc = 0; dc < dstComponents; ++dc) {
                double v = pickComponent(vals, static_cast<int>(dc));
                std::uint8_t* dstP = dstPixelBase + dc * dstBpc;
                switch (type) {
                    case GL_FLOAT: {
                        float fv = static_cast<float>(v);
                        std::memcpy(dstP, &fv, 4);
                        break;
                    }
                    case GL_HALF_FLOAT: {
                        float fv = static_cast<float>(v);
                        std::uint32_t fbits; std::memcpy(&fbits, &fv, 4);
                        std::uint32_t sign = (fbits >> 16) & 0x8000;
                        std::int32_t exp = ((fbits >> 23) & 0xFF) - 127 + 15;
                        std::uint32_t mant = (fbits >> 13) & 0x3FF;
                        std::uint16_t half;
                        if (exp <= 0) half = static_cast<std::uint16_t>(sign);
                        else if (exp >= 31) half = static_cast<std::uint16_t>(sign | 0x7C00);
                        else half = static_cast<std::uint16_t>(sign | (exp << 10) | mant);
                        std::memcpy(dstP, &half, 2);
                        break;
                    }
                    case GL_UNSIGNED_BYTE: {
                        double scaled = srcIsNormalized ? (v * 255.0 + 0.5) : v;
                        dstP[0] = static_cast<std::uint8_t>(
                            std::max(0.0, std::min(255.0, scaled)));
                        break;
                    }
                    case GL_BYTE: {
                        double scaled = srcIsNormalized ? (v * 127.0) : v;
                        if (scaled >= 0) scaled += 0.5; else scaled -= 0.5;
                        auto sv = static_cast<std::int8_t>(
                            std::max(-128.0, std::min(127.0, scaled)));
                        std::memcpy(dstP, &sv, 1);
                        break;
                    }
                    case GL_UNSIGNED_SHORT: {
                        double scaled = srcIsNormalized ? (v * 65535.0 + 0.5) : v;
                        auto sv = static_cast<std::uint16_t>(
                            std::max(0.0, std::min(65535.0, scaled)));
                        std::memcpy(dstP, &sv, 2);
                        break;
                    }
                    case GL_SHORT: {
                        double scaled = srcIsNormalized ? (v * 32767.0) : v;
                        if (scaled >= 0) scaled += 0.5; else scaled -= 0.5;
                        auto sv = static_cast<std::int16_t>(
                            std::max(-32768.0, std::min(32767.0, scaled)));
                        std::memcpy(dstP, &sv, 2);
                        break;
                    }
                    case GL_UNSIGNED_INT: {
                        double scaled = srcIsNormalized
                            ? (v * 4294967295.0 + 0.5) : v;
                        auto uv = static_cast<std::uint32_t>(
                            std::max(0.0, std::min(4294967295.0, scaled)));
                        std::memcpy(dstP, &uv, 4);
                        break;
                    }
                    case GL_INT: {
                        double scaled = srcIsNormalized ? (v * 2147483647.0) : v;
                        if (scaled >= 0) scaled += 0.5; else scaled -= 0.5;
                        auto iv = static_cast<std::int32_t>(
                            std::max(-2147483648.0, std::min(2147483647.0, scaled)));
                        std::memcpy(dstP, &iv, 4);
                        break;
                    }
                    default:
                        dstP[0] = static_cast<std::uint8_t>(
                            std::max(0.0, std::min(255.0, v)));
                        break;
                }
                if (packSwapBytes) {
                    Impl::swapPixelStoreBytes(dstP, dstBpc);
                }
            }
        }
      }
    }
    return true;
}

// Shared GL 4.6 §8.11.4 validator for glGet{,Compressed}TextureSubImage.
// Returns false after pushing the appropriate GL error; true if the
// request passes all geometry/target/ms checks. `pixelsRequired` is
// the minimum number of bytes the caller's pixels buffer must hold;
// callers pass 0 to skip the bufSize check (e.g. for compressed where
// block-size math is format-specific and handled separately).
static bool validateGetTextureSubImageCommon(GLContext* ctx,
                                             const GLTextureObject& obj,
                                             GLint level,
                                             GLint xoffset, GLint yoffset, GLint zoffset,
                                             GLsizei width, GLsizei height, GLsizei depth) {
    // Multisample sources are not readable via SubImage entries.
    if (obj.target == GL_TEXTURE_2D_MULTISAMPLE ||
        obj.target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY) {
        ctx->pushError(GL_INVALID_OPERATION);
        return false;
    }
    // Level + per-dimension rejections.
    if (level < 0 || width < 0 || height < 0 || depth < 0) {
        ctx->pushError(GL_INVALID_VALUE);
        return false;
    }
    if (xoffset < 0 || yoffset < 0 || zoffset < 0) {
        ctx->pushError(GL_INVALID_VALUE);
        return false;
    }
    // Level-relative texture extents (base-level halving each mip).
    const GLsizei baseW = std::max<GLsizei>(obj.desc.width, 1);
    const GLsizei baseH = std::max<GLsizei>(obj.desc.height, 1);
    const GLsizei baseD = std::max<GLsizei>(obj.desc.depth, 1);
    auto mipExtent = [level](GLsizei base) -> GLsizei {
        return glMipDimensionAtLevel(base, level);
    };
    GLsizei texW = mipExtent(baseW);
    GLsizei texH = mipExtent(baseH);
    GLsizei texD = mipExtent(baseD);
    // Target-shape constraints: 1D has no y/z dimensions, 1D_ARRAY has
    // no z, 2D has no z, CUBE_MAP has 6 faces pseudo-Z etc.
    switch (obj.target) {
        case GL_TEXTURE_1D:
            if (yoffset != 0 || height != 1) {
                ctx->pushError(GL_INVALID_VALUE);
                return false;
            }
            if (zoffset != 0 || depth != 1) {
                ctx->pushError(GL_INVALID_VALUE);
                return false;
            }
            texH = 1; texD = 1;
            break;
        case GL_TEXTURE_1D_ARRAY:
            if (zoffset != 0 || depth != 1) {
                ctx->pushError(GL_INVALID_VALUE);
                return false;
            }
            // For 1D_ARRAY the second dimension is the layer index.
            texH = std::max<GLsizei>(
                std::max<GLsizei>(obj.desc.height, obj.desc.layers), 1);
            texD = 1;
            break;
        case GL_TEXTURE_2D:
        case GL_TEXTURE_RECTANGLE:
            if (zoffset != 0 || depth != 1) {
                ctx->pushError(GL_INVALID_VALUE);
                return false;
            }
            texD = 1;
            break;
        case GL_TEXTURE_2D_ARRAY:
            texD = std::max<GLsizei>(obj.desc.layers, 1);
            break;
        case GL_TEXTURE_CUBE_MAP:
            texD = 6;
            break;
        case GL_TEXTURE_CUBE_MAP_ARRAY:
            texD = std::max<GLsizei>(
                std::max<GLsizei>(obj.desc.depth, 1),
                std::max<GLsizei>(obj.desc.layers, 1));
            break;
        case GL_TEXTURE_3D:
            // texD already from desc.depth.
            break;
        default:
            break;
    }
    // Range check: xoffset+width ≤ texW, etc.
    if (xoffset + width > texW ||
        yoffset + height > texH ||
        zoffset + depth > texD) {
        ctx->pushError(GL_INVALID_VALUE);
        return false;
    }
    return true;
}

// Minimum byte count needed for an (width,height,depth) readback in
// (format,type). Pre-pack semantics — doesn't account for
// PACK_ALIGNMENT / ROW_LENGTH / SKIP_PIXELS, which the test keeps
// at defaults. GL 4.6 Table 8.2 bytes-per-pixel lookup.
static GLsizei getTextureSubImagePixelBytes(GLenum format, GLenum type) {
    // Components per pixel.
    GLsizei components = 4;
    switch (format) {
        case GL_RED: case GL_GREEN: case GL_BLUE: case GL_ALPHA:
        case GL_RED_INTEGER: case GL_GREEN_INTEGER: case GL_BLUE_INTEGER:
        case GL_DEPTH_COMPONENT: case GL_STENCIL_INDEX:
            components = 1; break;
        case GL_RG: case GL_RG_INTEGER:
            components = 2; break;
        case GL_RGB: case GL_BGR: case GL_RGB_INTEGER: case GL_BGR_INTEGER:
            components = 3; break;
        case GL_RGBA: case GL_BGRA: case GL_RGBA_INTEGER: case GL_BGRA_INTEGER:
            components = 4; break;
        case GL_DEPTH_STENCIL:
            components = 2; break;
        // Compatibility-profile formats (GL 4.6 compat Table 8.3) and the EXT integer forms.
        case GL_LUMINANCE: case GL_INTENSITY: case GL_COLOR_INDEX:
        case GL_ALPHA_INTEGER_EXT: case GL_LUMINANCE_INTEGER_EXT:
            components = 1; break;
        case GL_LUMINANCE_ALPHA: case GL_LUMINANCE_ALPHA_INTEGER_EXT:
            components = 2; break;
        // Not a pixel format at all (errors.c passes GL_DEPTH_FUNC as the type and
        // expects INVALID_ENUM; before this every unknown enum read back 4 bytes and
        // reported success). 0 tells the caller to raise INVALID_ENUM.
        default: return 0;
    }
    // Bytes per component.
    GLsizei bpc = 1;
    switch (type) {
        case GL_UNSIGNED_BYTE: case GL_BYTE:
            bpc = 1; break;
        case GL_UNSIGNED_SHORT: case GL_SHORT: case GL_HALF_FLOAT:
            bpc = 2; break;
        case GL_UNSIGNED_INT: case GL_INT: case GL_FLOAT:
            bpc = 4; break;
        case GL_UNSIGNED_BYTE_3_3_2: case GL_UNSIGNED_BYTE_2_3_3_REV:
            return 1;
        case GL_UNSIGNED_SHORT_5_6_5: case GL_UNSIGNED_SHORT_5_6_5_REV:
        case GL_UNSIGNED_SHORT_4_4_4_4: case GL_UNSIGNED_SHORT_4_4_4_4_REV:
        case GL_UNSIGNED_SHORT_5_5_5_1: case GL_UNSIGNED_SHORT_1_5_5_5_REV:
            return 2;
        case GL_UNSIGNED_INT_8_8_8_8: case GL_UNSIGNED_INT_8_8_8_8_REV:
        case GL_UNSIGNED_INT_10_10_10_2: case GL_UNSIGNED_INT_2_10_10_10_REV:
        case GL_UNSIGNED_INT_10F_11F_11F_REV: case GL_UNSIGNED_INT_5_9_9_9_REV:
        case GL_UNSIGNED_INT_24_8: case GL_FLOAT_32_UNSIGNED_INT_24_8_REV:
            return 4;
        case GL_BITMAP:  // compat: COLOR_INDEX / STENCIL_INDEX bitmaps, 1 bit per pixel, rows padded
            bpc = 1; break;
        default:
            return 0;
    }
    return components * bpc;
}

static void canonicalizeTextureReadbackRGBA8ForInternalFormat(GLenum internalFormat,
                                                              std::uint8_t rgba[4]) {
    switch (internalFormat) {
        // LATC1: (L, 0, 0, 1). LATC2 and 3DC: (L, 0, 0, A).
        case GL_COMPRESSED_LUMINANCE_LATC1_EXT:
        case GL_COMPRESSED_SIGNED_LUMINANCE_LATC1_EXT:
            rgba[1] = 0u;
            rgba[2] = 0u;
            rgba[3] = 255u;
            return;
        case GL_COMPRESSED_LUMINANCE_ALPHA_LATC2_EXT:
        case GL_COMPRESSED_SIGNED_LUMINANCE_ALPHA_LATC2_EXT:
        case GL_COMPRESSED_LUMINANCE_ALPHA_3DC_ATI:
            rgba[1] = 0u;
            rgba[2] = 0u;
            return;
        case 1:
        case GL_LUMINANCE:
        case GL_LUMINANCE4:
        case GL_LUMINANCE8:
        case GL_LUMINANCE12:
        case GL_LUMINANCE16:
        case GL_LUMINANCE16F_ARB:
        case GL_LUMINANCE32F_ARB:
        case GL_SLUMINANCE:
        case GL_SLUMINANCE8:
        // EXT_texture_snorm's signed formats take the components of their
        // base internal format (GL 4.6 compatibility table 8.26), as in
        // the whole-image readbacks.
        case GL_LUMINANCE_SNORM:
        case GL_LUMINANCE8_SNORM:
        case GL_LUMINANCE16_SNORM:
            rgba[1] = 0u;
            rgba[2] = 0u;
            rgba[3] = 255u;
            break;
        case 2:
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
        case GL_LUMINANCE_ALPHA_SNORM:
        case GL_LUMINANCE8_ALPHA8_SNORM:
        case GL_LUMINANCE16_ALPHA16_SNORM:
            rgba[1] = 0u;
            rgba[2] = 0u;
            break;
        case 3:
        case GL_RGB:
        case GL_RGB_INTEGER:
        case GL_R3_G3_B2:
        case GL_RGB4:
        case GL_RGB5:
        case GL_RGB8:
        case GL_RGB8_SNORM:
        case GL_SRGB8:
        case GL_RGB10:
        case GL_R11F_G11F_B10F:
        case GL_RGB12:
        case GL_RGB9_E5:
        case GL_RGB16:
        case GL_RGB16F:
        case GL_RGB16_SNORM:
        case GL_RGB32F:
        case GL_RGB8I:
        case GL_RGB8UI:
        case GL_RGB16I:
        case GL_RGB16UI:
        case GL_RGB32I:
        case GL_RGB32UI:
        case GL_RGB565:
        case GL_COMPRESSED_RGB:
        case GL_COMPRESSED_SRGB:
        case GL_COMPRESSED_RGB_S3TC_DXT1_EXT:
        case GL_COMPRESSED_SRGB_S3TC_DXT1_EXT:
        case GL_COMPRESSED_RGB_BPTC_SIGNED_FLOAT:
        case GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT:
            rgba[3] = 255u;
            break;
        // 3DFX_texture_compression_FXT1's RGB format, while it is offered.
        case GL_COMPRESSED_RGB_FXT1_3DFX:
            if (fxt1FormatsActive()) {
                rgba[3] = 255u;
            }
            break;
        case GL_ALPHA:
        case GL_ALPHA4:
        case GL_ALPHA8:
        case GL_ALPHA12:
        case GL_ALPHA16:
        case GL_ALPHA16F_ARB:
        case GL_ALPHA32F_ARB:
        case GL_ALPHA_SNORM:
        case GL_ALPHA8_SNORM:
        case GL_ALPHA16_SNORM:
            rgba[0] = 0u;
            rgba[1] = 0u;
            rgba[2] = 0u;
            break;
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
            rgba[1] = 0u;
            rgba[2] = 0u;
            rgba[3] = 255u;
            break;
        case GL_RED:
        case GL_RED_INTEGER:
        case GL_R8:
        case GL_R8_SNORM:
        case GL_R16:
        case GL_R16_SNORM:
        case GL_R16F:
        case GL_R32F:
        case GL_R8I:
        case GL_R8UI:
        case GL_R16I:
        case GL_R16UI:
        case GL_R32I:
        case GL_R32UI:
        case GL_COMPRESSED_RED_RGTC1:
        case GL_COMPRESSED_SIGNED_RED_RGTC1:
        case GL_SR8_EXT:
            rgba[1] = 0u;
            rgba[2] = 0u;
            rgba[3] = 255u;
            break;
        case GL_RG:
        case GL_RG_INTEGER:
        case GL_RG8:
        case GL_RG8_SNORM:
        case GL_RG16:
        case GL_RG16_SNORM:
        case GL_RG16F:
        case GL_RG32F:
        case GL_RG8I:
        case GL_RG8UI:
        case GL_RG16I:
        case GL_RG16UI:
        case GL_RG32I:
        case GL_RG32UI:
        case GL_COMPRESSED_RG_RGTC2:
        case GL_COMPRESSED_SIGNED_RG_RGTC2:
        case GL_SRG8_EXT:
            rgba[2] = 0u;
            rgba[3] = 255u;
            break;
        default:
            break;
    }
}

// Byte order the shadow's R,G,B,A must be written in for `type`. Returns false
// for a type this path must not answer.
static bool rgba8ShadowNeedsByteReverse(GLenum type, bool packSwapBytes, bool* reverse) {
    // The packed forms are defined on the whole 32-bit word, so
    // GL_PACK_SWAP_BYTES composes with the packing rather than replacing it.
    // Nothing here has been measured against that combination, so refuse it and
    // let the caller fall through to its existing answer.
    if (packSwapBytes && type != GL_UNSIGNED_BYTE) {
        return false;
    }
    switch (type) {
        case GL_UNSIGNED_BYTE:
        case GL_UNSIGNED_INT_8_8_8_8_REV:
            *reverse = false;
            return true;
        case GL_UNSIGNED_INT_8_8_8_8:
            *reverse = true;
            return true;
        default:
            return false;
    }
}

static bool copyRGBA8TextureSubImageShadow(const GLTextureObject& obj,
                                           GLint level,
                                           GLint xoffset,
                                           GLint yoffset,
                                           GLint zoffset,
                                           GLsizei width,
                                           GLsizei height,
                                           GLsizei depth,
                                           const GLPixelStoreState& packStore,
                                           void* pixels,
                                           bool yFlipDepthReadback,
                                           bool reverseBytes) {
    if (pixels == nullptr) {
        return true;
    }
    if (width == 0 || height == 0 || depth == 0) {
        return true;
    }

    const std::size_t dstPixelBytes = 4;
    const std::size_t dstRowStridePixels = packStore.packRowLength > 0
        ? static_cast<std::size_t>(packStore.packRowLength)
        : static_cast<std::size_t>(width);
    const std::size_t dstRowBytes = alignByteCount(
        dstRowStridePixels * dstPixelBytes, packStore.packAlignment);
    const std::size_t dstImageHeight = packStore.packImageHeight > 0
        ? static_cast<std::size_t>(packStore.packImageHeight)
        : static_cast<std::size_t>(height);
    const std::size_t dstSliceBytes = dstRowBytes * dstImageHeight;
    auto* dstBase = static_cast<std::uint8_t*>(pixels) +
        static_cast<std::size_t>(packStore.packSkipImages) * dstSliceBytes +
        static_cast<std::size_t>(packStore.packSkipRows) * dstRowBytes +
        static_cast<std::size_t>(packStore.packSkipPixels) * dstPixelBytes;

    auto copyFromImage = [&](const GLTextureImageLevel& image,
                             GLsizei srcZ,
                             GLsizei dstZ) -> bool {
        const bool useNativeR8Shadow =
            image.rgba8.empty() &&
            isRedR8TextureShadowDropShape(image);
        const bool useNativeDepth32FShadow =
            image.rgba8.empty() &&
            obj.depthStencilShadowAuthoritative &&
            isDepth32FTextureShadowDropShape(image);
        if (!image.defined ||
            (!useNativeR8Shadow &&
             !useNativeDepth32FShadow &&
             image.rgba8.empty())) {
            return false;
        }
        const GLsizei srcW = std::max<GLsizei>(image.desc.width, 1);
        GLsizei srcH = std::max<GLsizei>(image.desc.height, 1);
        GLsizei srcD = std::max<GLsizei>(image.desc.depth, 1);
        if (obj.target == GL_TEXTURE_1D) {
            srcH = 1;
            srcD = 1;
        } else if (obj.target == GL_TEXTURE_1D_ARRAY) {
            srcH = std::max<GLsizei>(
                std::max<GLsizei>(image.desc.height, image.desc.layers), 1);
            srcD = 1;
        } else if (obj.target == GL_TEXTURE_2D ||
                   obj.target == GL_TEXTURE_RECTANGLE ||
                   obj.target == GL_TEXTURE_CUBE_MAP) {
            srcD = 1;
        } else if (obj.target == GL_TEXTURE_2D_ARRAY ||
                   obj.target == GL_TEXTURE_CUBE_MAP_ARRAY) {
            srcD = std::max<GLsizei>(
                std::max<GLsizei>(image.desc.depth, image.desc.layers), 1);
        }
        if (xoffset < 0 || yoffset < 0 || srcZ < 0 ||
            xoffset + width > srcW ||
            yoffset + height > srcH ||
            srcZ >= srcD) {
            return false;
        }
        const std::size_t required =
            static_cast<std::size_t>(srcW) *
            static_cast<std::size_t>(srcH) *
            static_cast<std::size_t>(srcD) * dstPixelBytes;
        if (!useNativeR8Shadow &&
            !useNativeDepth32FShadow &&
            image.rgba8.size() < required) {
            return false;
        }
        if (useNativeR8Shadow &&
            image.nativeData.size() < (required / dstPixelBytes)) {
            return false;
        }
        if (useNativeDepth32FShadow &&
            image.nativeData.size() < required) {
            return false;
        }
        const bool applyDepthYFlip =
            useNativeDepth32FShadow &&
            yFlipDepthReadback &&
            obj.target != GL_TEXTURE_1D_ARRAY;
        for (GLsizei row = 0; row < height; ++row) {
            std::uint8_t* dstRow = dstBase +
                static_cast<std::size_t>(dstZ) * dstSliceBytes +
                static_cast<std::size_t>(row) * dstRowBytes;
            if (useNativeR8Shadow) {
                for (GLsizei col = 0; col < width; ++col) {
                    const std::size_t texelIndex =
                        ((static_cast<std::size_t>(srcZ) *
                          static_cast<std::size_t>(srcH) +
                          static_cast<std::size_t>(yoffset + row)) *
                         static_cast<std::size_t>(srcW) +
                         static_cast<std::size_t>(xoffset + col));
                    const std::uint8_t r = image.nativeData[texelIndex];
                    const std::size_t dstOffset =
                        static_cast<std::size_t>(col) * dstPixelBytes;
                    dstRow[dstOffset + 0u] = r;
                    dstRow[dstOffset + 1u] = 0u;
                    dstRow[dstOffset + 2u] = 0u;
                    dstRow[dstOffset + 3u] = 255u;
                }
            } else if (useNativeDepth32FShadow) {
                const GLint glY = yoffset + row;
                const GLint srcY = applyDepthYFlip
                    ? (srcH - 1 - glY)
                    : glY;
                for (GLsizei col = 0; col < width; ++col) {
                    const std::size_t texelIndex =
                        ((static_cast<std::size_t>(srcZ) *
                          static_cast<std::size_t>(srcH) +
                          static_cast<std::size_t>(srcY)) *
                         static_cast<std::size_t>(srcW) +
                         static_cast<std::size_t>(xoffset + col));
                    float depthValue = 0.0f;
                    const std::size_t nativeOffset =
                        texelIndex * image.nativeBpp;
                    if (nativeOffset + sizeof(depthValue) <=
                        image.nativeData.size()) {
                        std::memcpy(&depthValue,
                                    image.nativeData.data() + nativeOffset,
                                    sizeof(depthValue));
                    }
                    const std::size_t dstOffset =
                        static_cast<std::size_t>(col) * dstPixelBytes;
                    const GLfloat clamped =
                        std::clamp(depthValue, 0.0f, 1.0f);
                    dstRow[dstOffset + 0u] = static_cast<std::uint8_t>(
                        clamped * 255.0f + 0.5f);
                    dstRow[dstOffset + 1u] = 0u;
                    dstRow[dstOffset + 2u] = 0u;
                    dstRow[dstOffset + 3u] = 255u;
                }
            } else {
                for (GLsizei col = 0; col < width; ++col) {
                    const std::size_t srcOffset =
                        ((static_cast<std::size_t>(srcZ) *
                              static_cast<std::size_t>(srcH) +
                          static_cast<std::size_t>(yoffset + row)) *
                             static_cast<std::size_t>(srcW) +
                         static_cast<std::size_t>(xoffset + col)) *
                        dstPixelBytes;
                    const std::size_t dstOffset =
                        static_cast<std::size_t>(col) * dstPixelBytes;
                    std::memcpy(dstRow + dstOffset,
                                image.rgba8.data() + srcOffset,
                                dstPixelBytes);
                    canonicalizeTextureReadbackRGBA8ForInternalFormat(
                        image.desc.internalFormat,
                        dstRow + dstOffset);
                    if (reverseBytes) {
                        // GL_UNSIGNED_INT_8_8_8_8 puts R in the most
                        // significant byte, so on a little-endian target the
                        // word's bytes run A,B,G,R. Done here, per pixel, so
                        // the pack-store stride keeps applying.
                        std::uint8_t* p = dstRow + dstOffset;
                        std::swap(p[0], p[3]);
                        std::swap(p[1], p[2]);
                    }
                }
            }
        }
        return true;
    };

    if (obj.target == GL_TEXTURE_CUBE_MAP) {
        for (GLsizei slice = 0; slice < depth; ++slice) {
            const GLint face = zoffset + slice;
            if (face < 0 || face >= 6) {
                return false;
            }
            const auto& faceLevels = obj.cubeFaceLevels[static_cast<std::size_t>(face)];
            const auto faceIt = faceLevels.find(level);
            if (faceIt == faceLevels.end() ||
                !copyFromImage(faceIt->second, 0, slice)) {
                return false;
            }
        }
        return true;
    }

    const auto levelIt = obj.levels.find(level);
    if (levelIt == obj.levels.end()) {
        return false;
    }
    for (GLsizei slice = 0; slice < depth; ++slice) {
        const GLsizei srcZ = (obj.target == GL_TEXTURE_1D_ARRAY) ? 0 : (zoffset + slice);
        if (!copyFromImage(levelIt->second, srcZ, slice)) {
            return false;
        }
    }
    return true;
}

static bool copyDepth32FTextureSubImageNativeFloat(const GLTextureObject& obj,
                                                   GLint level,
                                                   GLint xoffset,
                                                   GLint yoffset,
                                                   GLint zoffset,
                                                   GLsizei width,
                                                   GLsizei height,
                                                   GLsizei depth,
                                                   const GLPixelStoreState& packStore,
                                                   void* pixels,
                                                   bool yFlipDepthReadback) {
    if (pixels == nullptr) {
        return true;
    }
    if (width == 0 || height == 0 || depth == 0) {
        return true;
    }

    const std::size_t dstPixelBytes = sizeof(GLfloat);
    const std::size_t dstRowStridePixels = packStore.packRowLength > 0
        ? static_cast<std::size_t>(packStore.packRowLength)
        : static_cast<std::size_t>(width);
    const std::size_t dstRowBytes = alignByteCount(
        dstRowStridePixels * dstPixelBytes, packStore.packAlignment);
    const std::size_t dstImageHeight = packStore.packImageHeight > 0
        ? static_cast<std::size_t>(packStore.packImageHeight)
        : static_cast<std::size_t>(height);
    const std::size_t dstSliceBytes = dstRowBytes * dstImageHeight;
    auto* dstBase = static_cast<std::uint8_t*>(pixels) +
        static_cast<std::size_t>(packStore.packSkipImages) * dstSliceBytes +
        static_cast<std::size_t>(packStore.packSkipRows) * dstRowBytes +
        static_cast<std::size_t>(packStore.packSkipPixels) * dstPixelBytes;
    const bool packSwapBytes = (packStore.packSwapBytes == GL_TRUE);

    auto copyFromImage = [&](const GLTextureImageLevel& image,
                             GLsizei srcZ,
                             GLsizei dstZ) -> bool {
        if (!image.defined ||
            !obj.depthStencilShadowAuthoritative ||
            !isDepth32FTextureShadowDropShape(image)) {
            return false;
        }
        const GLsizei srcW = std::max<GLsizei>(image.desc.width, 1);
        GLsizei srcH = std::max<GLsizei>(image.desc.height, 1);
        GLsizei srcD = std::max<GLsizei>(image.desc.depth, 1);
        if (obj.target == GL_TEXTURE_1D) {
            srcH = 1;
            srcD = 1;
        } else if (obj.target == GL_TEXTURE_1D_ARRAY) {
            srcH = 1;
            srcD = std::max<GLsizei>(
                std::max<GLsizei>(image.desc.height, image.desc.layers), 1);
        } else if (obj.target == GL_TEXTURE_2D ||
                   obj.target == GL_TEXTURE_RECTANGLE ||
                   obj.target == GL_TEXTURE_CUBE_MAP) {
            srcD = 1;
        } else if (obj.target == GL_TEXTURE_2D_ARRAY ||
                   obj.target == GL_TEXTURE_CUBE_MAP_ARRAY) {
            srcD = std::max<GLsizei>(
                std::max<GLsizei>(image.desc.depth, image.desc.layers), 1);
        }
        if (xoffset < 0 || yoffset < 0 || srcZ < 0 ||
            xoffset + width > srcW ||
            yoffset + height > srcH ||
            srcZ >= srcD) {
            return false;
        }
        const std::size_t required =
            static_cast<std::size_t>(srcW) *
            static_cast<std::size_t>(srcH) *
            static_cast<std::size_t>(srcD) * sizeof(GLfloat);
        if (image.nativeData.size() < required) {
            return false;
        }
        const bool applyDepthYFlip =
            yFlipDepthReadback &&
            obj.target != GL_TEXTURE_1D_ARRAY;
        for (GLsizei row = 0; row < height; ++row) {
            std::uint8_t* dstRow = dstBase +
                static_cast<std::size_t>(dstZ) * dstSliceBytes +
                static_cast<std::size_t>(row) * dstRowBytes;
            const GLint glY = yoffset + row;
            const GLint srcY = applyDepthYFlip
                ? (srcH - 1 - glY)
                : glY;
            for (GLsizei col = 0; col < width; ++col) {
                const std::size_t texelIndex =
                    ((static_cast<std::size_t>(srcZ) *
                      static_cast<std::size_t>(srcH) +
                      static_cast<std::size_t>(srcY)) *
                     static_cast<std::size_t>(srcW) +
                     static_cast<std::size_t>(xoffset + col));
                const std::size_t nativeOffset =
                    texelIndex * image.nativeBpp;
                if (nativeOffset + sizeof(GLfloat) > image.nativeData.size()) {
                    return false;
                }
                GLfloat depthValue = 0.0f;
                std::memcpy(&depthValue,
                            image.nativeData.data() + nativeOffset,
                            sizeof(depthValue));
                std::uint8_t* dstPixel =
                    dstRow + static_cast<std::size_t>(col) * dstPixelBytes;
                std::memcpy(dstPixel, &depthValue, sizeof(depthValue));
                if (packSwapBytes) {
                    std::reverse(dstPixel, dstPixel + sizeof(depthValue));
                }
            }
        }
        return true;
    };

    if (obj.target == GL_TEXTURE_CUBE_MAP) {
        for (GLsizei slice = 0; slice < depth; ++slice) {
            const GLint face = zoffset + slice;
            if (face < 0 || face >= 6) {
                return false;
            }
            const auto& faceLevels = obj.cubeFaceLevels[static_cast<std::size_t>(face)];
            const auto faceIt = faceLevels.find(level);
            if (faceIt == faceLevels.end() ||
                !copyFromImage(faceIt->second, 0, slice)) {
                return false;
            }
        }
        return true;
    }

    const auto levelIt = obj.levels.find(level);
    if (levelIt == obj.levels.end()) {
        return false;
    }
    for (GLsizei slice = 0; slice < depth; ++slice) {
        const GLsizei srcZ = (obj.target == GL_TEXTURE_1D_ARRAY ||
                              obj.target == GL_TEXTURE_2D_ARRAY ||
                              obj.target == GL_TEXTURE_CUBE_MAP_ARRAY)
            ? (zoffset + slice)
            : 0;
        if (!copyFromImage(levelIt->second, srcZ, slice)) {
            return false;
        }
    }
    return true;
}

// GetTextureSubImage: the region packed bottom to top by
// getTextureSubImageRows, then, while PACK_INVERT_MESA is TRUE
// (GL_MESA_pack_invert), the rows of each of its images in top-to-bottom
// order.
bool GLContext::getTextureSubImage(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset,
                                    GLsizei width, GLsizei height, GLsizei depth,
                                    GLenum format, GLenum type, GLsizei bufSize, void* pixels) {
    if (!getTextureSubImageRows(texture, level, xoffset, yoffset, zoffset, width,
                                height, depth, format, type, bufSize, pixels)) {
        return false;
    }
    const GLPixelStoreState& pack = impl_->state->pixelStore();
    if (pack.packInvertMesa != GL_TRUE || width <= 0 || height < 2 || depth <= 0) {
        return true;
    }
    const bool packPBOBound =
        impl_->state->boundBuffer(GL_PIXEL_PACK_BUFFER) != 0;
    if (pixels == nullptr && !packPBOBound) {
        return true;
    }
    const std::size_t elementBytes =
        static_cast<std::size_t>(std::max<GLsizei>(getTextureSubImagePixelBytes(format, type), 0));
    if (elementBytes == 0) {
        return true;
    }
    void* destination = pixels;
    if (packPBOBound) {
        auto [resolved, resolvedOk] = impl_->resolvePackPBO(
            pixels,
            packedImageBytes(static_cast<std::size_t>(width),
                             static_cast<std::size_t>(height),
                             static_cast<std::size_t>(depth), elementBytes, pack),
            std::max<std::size_t>(bytesPerComponent(type), 1));
        if (!resolvedOk) {
            return true;
        }
        destination = resolved;
    }
    appglInvertPackedRows(static_cast<std::uint8_t*>(destination),
                          static_cast<std::size_t>(width),
                          static_cast<std::size_t>(height),
                          static_cast<std::size_t>(depth), elementBytes, pack, true);
    return true;
}

bool GLContext::getTextureSubImageRows(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset,
                                        GLsizei width, GLsizei height, GLsizei depth,
                                        GLenum format, GLenum type, GLsizei bufSize, void* pixels) {
    auto* obj = impl_->objects->textures().get(texture);
    // GL 4.6 §8.11.4: "texture is not the name of an existing texture object". A name
    // from glGenTextures that was never bound has an entry here with target 0 and no
    // storage; it used to fall through to the extent check and answer INVALID_VALUE.
    if (!obj || obj->target == 0) { pushError(GL_INVALID_OPERATION); return false; }
    // format / type must be enums the readback tables know (INVALID_ENUM), checked
    // before any size arithmetic is done with them.
    const GLsizei bpp = getTextureSubImagePixelBytes(format, type);
    if (bpp == 0) { pushError(GL_INVALID_ENUM); return false; }
    if (!validateGetTextureSubImageCommon(this, *obj, level, xoffset, yoffset, zoffset,
                                           width, height, depth)) {
        return false;
    }
    // "level is larger than the maximum allowable level" (log2 MAX_TEXTURE_SIZE):
    // INVALID_VALUE. The common validator only rejects negatives, and a level far past
    // the chain passed its extent check because every mip dimension clamps to 1.
    {
        GLint64 maxTexSize = 16384;
        if (impl_->capabilities != nullptr) {
            impl_->capabilities->queryInteger64(GL_MAX_TEXTURE_SIZE, &maxTexSize);
        }
        GLint logMax = 0;
        while ((static_cast<GLint64>(1) << logMax) < maxTexSize) ++logMax;
        if (level > logMax) { pushError(GL_INVALID_VALUE); return false; }
    }
    // A cube map must be cube-complete, as getTextureImage already requires.
    if (obj->target == GL_TEXTURE_CUBE_MAP && (obj->cubeFacesDefined & 0x3F) != 0x3F) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // bufSize must hold the PACKED image: GL 4.6 §18.2 pixel-storage addressing, so
    // PACK_SKIP_ROWS/PIXELS/IMAGES, ROW_LENGTH, IMAGE_HEIGHT and ALIGNMENT all count
    // (errors.c: skip 4 rows + 4 pixels at row length 8 needs 256 bytes for a 4x4
    // RGBA8 region, and 255 must be INVALID_OPERATION). A tight w*h*d*bpp was checked.
    {
        const auto& ps = impl_->state->pixelStore();
        const std::size_t rowPixels = static_cast<std::size_t>(ps.packRowLength > 0 ? ps.packRowLength : width);
        const std::size_t imageRows = static_cast<std::size_t>(ps.packImageHeight > 0 ? ps.packImageHeight : height);
        const std::size_t align = static_cast<std::size_t>(std::max<GLint>(ps.packAlignment, 1));
        const std::size_t rowBytes = (rowPixels * static_cast<std::size_t>(bpp) + align - 1) / align * align;
        const std::size_t imageBytes = rowBytes * imageRows;
        std::size_t required = static_cast<std::size_t>(std::max<GLint>(ps.packSkipImages, 0)) * imageBytes +
                               static_cast<std::size_t>(std::max<GLint>(ps.packSkipRows, 0)) * rowBytes +
                               static_cast<std::size_t>(std::max<GLint>(ps.packSkipPixels, 0)) * static_cast<std::size_t>(bpp);
        if (width > 0 && height > 0 && depth > 0) {
            required += static_cast<std::size_t>(depth - 1) * imageBytes +
                        static_cast<std::size_t>(height - 1) * rowBytes +
                        static_cast<std::size_t>(width) * static_cast<std::size_t>(bpp);
        }
        if (static_cast<std::size_t>(std::max<GLsizei>(bufSize, 0)) < required) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
    }
    // The depth paths below read the level's rows in the order its record
    // names (GLTextureImageLevel::framebufferYFlipped).
    const bool yFlipDepthReadback =
        impl_->textureLevelRowsFlipped(*obj, level, zoffset);
    if (!impl_->materializeTextureMipShadowFromMetal(
            *obj,
            level,
            Impl::TextureMipShadowMaterializeConsumer::GetTextureSubImage)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (obj->desc.internalFormat == GL_DEPTH_COMPONENT32F &&
        !obj->depthStencilShadowAuthoritative) {
        (void)impl_->syncDepth32FTextureLevelNativeFromMetal(*obj, level);
    }
    if (format == GL_DEPTH_COMPONENT &&
        type == GL_FLOAT &&
        copyDepth32FTextureSubImageNativeFloat(*obj,
                                               level,
                                               xoffset,
                                               yoffset,
                                               zoffset,
                                               width,
                                               height,
                                               depth,
                                               impl_->state->pixelStore(),
                                               pixels,
                                               yFlipDepthReadback)) {
        return true;
    }
    bool reverseRGBA8Bytes = false;
    if (format == GL_RGBA &&
        rgba8ShadowNeedsByteReverse(type,
                                    impl_->state->pixelStore().packSwapBytes != GL_FALSE,
                                    &reverseRGBA8Bytes) &&
        copyRGBA8TextureSubImageShadow(*obj,
                                       level,
                                       xoffset,
                                       yoffset,
                                       zoffset,
                                       width,
                                       height,
                                       depth,
                                       impl_->state->pixelStore(),
                                       pixels,
                                       yFlipDepthReadback,
                                       reverseRGBA8Bytes)) {
        return true;
    }
    if (format == GL_RGBA &&
        type == GL_UNSIGNED_BYTE &&
        obj->desc.internalFormat == GL_DEPTH_COMPONENT32F &&
        impl_->copyDepth32FTextureSubImageMetalAsRGBA8(
            *obj,
            level,
            xoffset,
            yoffset,
            zoffset,
            width,
            height,
            depth,
            impl_->state->pixelStore(),
            pixels)) {
        return true;
    }
    // F59: every other (format, type) pair used to fall out here with `return true`
    // and nothing written. Read the whole level through the generic converter
    // (getTextureImage) with a tight, neutral pack state, then extract the box into
    // the caller's destination under the caller's pack state. The pack-addressed
    // bufSize check above already ran; the converter pushes its own errors.
    if (width == 0 || height == 0 || depth == 0) {
        return true;
    }
    {
        const GLuint packPBO = impl_->state->boundBuffer(GL_PIXEL_PACK_BUFFER);
        if (pixels == nullptr && packPBO == 0) {
            return true;
        }
        // Level geometry exactly as validateGetTextureSubImageCommon sees it.
        GLsizei levelW = std::max<GLsizei>(glMipDimensionAtLevel(std::max<GLsizei>(obj->desc.width, 1), level), 1);
        GLsizei levelH = std::max<GLsizei>(glMipDimensionAtLevel(std::max<GLsizei>(obj->desc.height, 1), level), 1);
        GLsizei levelD = std::max<GLsizei>(glMipDimensionAtLevel(std::max<GLsizei>(obj->desc.depth, 1), level), 1);
        switch (obj->target) {
            case GL_TEXTURE_1D: levelH = 1; levelD = 1; break;
            case GL_TEXTURE_1D_ARRAY:
                levelH = std::max<GLsizei>(std::max<GLsizei>(obj->desc.height, obj->desc.layers), 1); levelD = 1; break;
            case GL_TEXTURE_2D: case GL_TEXTURE_RECTANGLE: levelD = 1; break;
            case GL_TEXTURE_2D_ARRAY: levelD = std::max<GLsizei>(obj->desc.layers, 1); break;
            case GL_TEXTURE_CUBE_MAP: levelD = 6; break;
            case GL_TEXTURE_CUBE_MAP_ARRAY:
                levelD = std::max<GLsizei>(std::max<GLsizei>(obj->desc.depth, 1), std::max<GLsizei>(obj->desc.layers, 1)); break;
            default: break;
        }
        const std::size_t pixelBytes = static_cast<std::size_t>(bpp);
        const std::size_t levelBytes = static_cast<std::size_t>(levelW) * static_cast<std::size_t>(levelH) *
                                       static_cast<std::size_t>(levelD) * pixelBytes;
        constexpr std::size_t kMaxSubImageScratchBytes = static_cast<std::size_t>(1) << 31;
        if (levelBytes == 0 || levelBytes > kMaxSubImageScratchBytes) {
            pushError(GL_OUT_OF_MEMORY);
            return false;
        }
        // Destination addressed by the caller's pack state (client memory or the pack PBO).
        const GLPixelStoreState packStore = impl_->state->pixelStore();
        const std::size_t dstRowStridePixels = packStore.packRowLength > 0
            ? static_cast<std::size_t>(packStore.packRowLength) : static_cast<std::size_t>(width);
        const std::size_t dstRowBytes = alignByteCount(dstRowStridePixels * pixelBytes, packStore.packAlignment);
        const std::size_t dstImageHeight = packStore.packImageHeight > 0
            ? static_cast<std::size_t>(packStore.packImageHeight) : static_cast<std::size_t>(height);
        const std::size_t dstSliceBytes = dstRowBytes * dstImageHeight;
        const std::size_t dstOffset =
            static_cast<std::size_t>(std::max<GLint>(packStore.packSkipImages, 0)) * dstSliceBytes +
            static_cast<std::size_t>(std::max<GLint>(packStore.packSkipRows, 0)) * dstRowBytes +
            static_cast<std::size_t>(std::max<GLint>(packStore.packSkipPixels, 0)) * pixelBytes;
        const std::size_t dstNeeded = dstOffset + static_cast<std::size_t>(depth - 1) * dstSliceBytes +
                                      static_cast<std::size_t>(height - 1) * dstRowBytes +
                                      static_cast<std::size_t>(width) * pixelBytes;
        auto [dstRaw, dstOk] = impl_->resolvePackPBO(pixels, dstNeeded, std::max<std::size_t>(bytesPerComponent(type), 1));
        if (!dstOk || dstRaw == nullptr) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        std::vector<std::uint8_t> scratch(levelBytes);
        // Neutral pack state and no pack PBO for the inner whole-level read; SWAP_BYTES and
        // LSB_FIRST stay so the converter applies them per pixel and the copy preserves them.
        auto* st = impl_->state.get();
        st->setPixelStore(GL_PACK_ROW_LENGTH, 0); st->setPixelStore(GL_PACK_IMAGE_HEIGHT, 0);
        st->setPixelStore(GL_PACK_SKIP_ROWS, 0); st->setPixelStore(GL_PACK_SKIP_PIXELS, 0);
        st->setPixelStore(GL_PACK_SKIP_IMAGES, 0); st->setPixelStore(GL_PACK_ALIGNMENT, 1);
        if (packPBO != 0) st->bindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        const bool wholeLevelOk = getTextureImageRows(texture, level, format, type, 0, scratch.data(), 0);
        st->setPixelStore(GL_PACK_ROW_LENGTH, packStore.packRowLength); st->setPixelStore(GL_PACK_IMAGE_HEIGHT, packStore.packImageHeight);
        st->setPixelStore(GL_PACK_SKIP_ROWS, packStore.packSkipRows); st->setPixelStore(GL_PACK_SKIP_PIXELS, packStore.packSkipPixels);
        st->setPixelStore(GL_PACK_SKIP_IMAGES, packStore.packSkipImages); st->setPixelStore(GL_PACK_ALIGNMENT, packStore.packAlignment);
        if (packPBO != 0) st->bindBuffer(GL_PIXEL_PACK_BUFFER, packPBO);
        if (!wholeLevelOk) {
            return false;   // the converter pushed the error
        }
        // The whole-level pass applied any y-flip itself, so the offsets index the level as GL sees it.
        auto* dstBase = static_cast<std::uint8_t*>(dstRaw) + dstOffset;
        const std::size_t srcRowBytes = static_cast<std::size_t>(levelW) * pixelBytes;
        const std::size_t srcSliceBytes = srcRowBytes * static_cast<std::size_t>(levelH);
        for (GLsizei k = 0; k < depth; ++k) {
            for (GLsizei row = 0; row < height; ++row) {
                std::memcpy(dstBase + static_cast<std::size_t>(k) * dstSliceBytes + static_cast<std::size_t>(row) * dstRowBytes,
                            scratch.data() + static_cast<std::size_t>(zoffset + k) * srcSliceBytes +
                                static_cast<std::size_t>(yoffset + row) * srcRowBytes + static_cast<std::size_t>(xoffset) * pixelBytes,
                            static_cast<std::size_t>(width) * pixelBytes);
            }
        }
        return true;
    }
}

// Where a compressed readback lands in the caller's memory. GL 4.6 §8.11.4:
// PACK_SKIP_PIXELS and PACK_ROW_LENGTH apply to a compressed image once
// PACK_COMPRESSED_BLOCK_SIZE and PACK_COMPRESSED_BLOCK_WIDTH are both
// non-zero, PACK_SKIP_ROWS and PACK_IMAGE_HEIGHT once
// PACK_COMPRESSED_BLOCK_HEIGHT is non-zero as well, and PACK_SKIP_IMAGES once
// PACK_COMPRESSED_BLOCK_DEPTH is too. With the block parameters at their
// default of zero all five are ignored. The arithmetic is the one §8.7 gives
// for unpacking: a group is one block of PACK_COMPRESSED_BLOCK_SIZE bytes, a
// row holds ceil(row length / block width) groups, and the skips count whole
// blocks, rows of blocks and images. PACK_ALIGNMENT does not apply.
struct CompressedPackLayout {
    std::size_t skipBytes = 0;    // from `pixels` to the first block written
    std::size_t rowStride = 0;    // from one row of blocks to the next
    std::size_t imageStride = 0;  // from one image (layer, face) to the next
    std::size_t extentBytes = 0;  // from `pixels` to the end of the last row
    bool tight = true;            // contiguous from `pixels`: one plain copy
};

// `width` and `height` are the region in texels, `rowBytes` the bytes in one
// row of its blocks, `rows` its rows of blocks and `images` its layers or
// faces. The strides come from the pack parameters, the amount copied per
// row from the texture's own format.
static CompressedPackLayout compressedPackLayout(const GLPixelStoreState& store,
                                                 std::size_t width, std::size_t height,
                                                 std::size_t rowBytes, std::size_t rows,
                                                 std::size_t images) {
    const auto setting = [](GLint value) {
        return static_cast<std::size_t>(std::max<GLint>(value, 0));
    };
    const std::size_t blockBytes = setting(store.packCompressedBlockSize);
    const std::size_t blockW = setting(store.packCompressedBlockWidth);
    const std::size_t blockH = setting(store.packCompressedBlockHeight);
    const std::size_t blockD = setting(store.packCompressedBlockDepth);
    CompressedPackLayout layout;
    layout.rowStride = rowBytes;
    std::size_t rowsPerImage = rows;
    if (blockBytes != 0 && blockW != 0) {
        const std::size_t rowLength = setting(store.packRowLength);
        layout.rowStride =
            ((rowLength != 0 ? rowLength : width) + blockW - 1) / blockW * blockBytes;
        layout.skipBytes = setting(store.packSkipPixels) / blockW * blockBytes;
        if (blockH != 0) {
            const std::size_t imageHeight = setting(store.packImageHeight);
            rowsPerImage =
                ((imageHeight != 0 ? imageHeight : height) + blockH - 1) / blockH;
            layout.skipBytes += setting(store.packSkipRows) / blockH * layout.rowStride;
            if (blockD != 0) {
                layout.skipBytes += setting(store.packSkipImages) / blockD *
                                    layout.rowStride * rowsPerImage;
            }
        }
    }
    layout.imageStride = layout.rowStride * rowsPerImage;
    layout.tight = layout.skipBytes == 0 && layout.rowStride == rowBytes &&
                   layout.imageStride == rowBytes * rows;
    if (rowBytes != 0 && rows != 0 && images != 0) {
        layout.extentBytes = layout.skipBytes + (images - 1) * layout.imageStride +
                             (rows - 1) * layout.rowStride + rowBytes;
    }
    return layout;
}

// Copies `images` x `rows` contiguous rows of `rowBytes` bytes from `source`
// to where the layout places them behind `pixels`.
static void placeCompressedRows(void* pixels, const CompressedPackLayout& layout,
                                const std::uint8_t* source, std::size_t rowBytes,
                                std::size_t rows, std::size_t images) {
    auto* destination = static_cast<std::uint8_t*>(pixels);
    if (layout.tight) {
        std::memcpy(destination, source, rowBytes * rows * images);
        return;
    }
    for (std::size_t image = 0; image < images; ++image) {
        for (std::size_t row = 0; row < rows; ++row) {
            std::memcpy(destination + layout.skipBytes + image * layout.imageStride +
                            row * layout.rowStride,
                        source + (image * rows + row) * rowBytes,
                        rowBytes);
        }
    }
}

bool GLContext::getCompressedTextureImage(GLuint texture, GLint level, GLsizei bufSize, void* pixels,
                                          GLint cubeFace) {
    auto* obj = impl_->objects->textures().get(texture);
    if (!obj) { pushError(GL_INVALID_OPERATION); return false; }
    // GL 4.6 §8.11.4: negative level is INVALID_VALUE.
    if (level < 0) { pushError(GL_INVALID_VALUE); return false; }
    // GL 4.6 §8.11.4: level above the texture's max LOD is INVALID_VALUE.
    if (obj->metalTexture != nullptr) {
        id<MTLTexture> probeTex = (__bridge id<MTLTexture>)obj->metalTexture;
        if (static_cast<NSUInteger>(level) >=
            nonZeroMipLevelCount(probeTex.mipmapLevelCount)) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
    } else {
        // No Metal backing yet — still reject obvious oversize values.
        const GLsizei maxLevels = std::max<GLsizei>(obj->desc.levels, 1);
        if (level >= maxLevels) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
    }
    if (!isCompressedInternalFormat(obj->desc.internalFormat)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // OES_texture_compression_astc: a three-dimensional ASTC level returns
    // the blocks it keeps, placed by the pack state with whole layers of
    // blocks as its images (GL 4.6 core section 8.11.4).
    if (isASTCVolumeInternalFormat(obj->desc.internalFormat) && astcVolumeFormatsActive()) {
        const auto levelIt = obj->levels.find(level);
        if (levelIt == obj->levels.end() || !levelIt->second.defined) {
            return true;
        }
        const GLTextureImageLevel& image = levelIt->second;
        const CompressedBlockInfo volumeBlock =
            compressedBlockInfoForInternalFormat(image.desc.internalFormat);
        if (volumeBlock.bytes == 0) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        const NSUInteger w = static_cast<NSUInteger>(std::max<GLsizei>(image.desc.width, 1));
        const NSUInteger h = static_cast<NSUInteger>(std::max<GLsizei>(image.desc.height, 1));
        const NSUInteger d = static_cast<NSUInteger>(std::max<GLsizei>(image.desc.depth, 1));
        const NSUInteger blocksX = ceilDivBlocks(w, volumeBlock.width);
        const NSUInteger blocksY = ceilDivBlocks(h, volumeBlock.height);
        const NSUInteger blocksZ = ceilDivBlocks(d, volumeBlock.depth);
        const NSUInteger rowBytes = blocksX * volumeBlock.bytes;
        const CompressedPackLayout packLayout = compressedPackLayout(
            impl_->state->pixelStore(), w, h, rowBytes, blocksY, blocksZ);
        if (impl_->state->boundBuffer(GL_PIXEL_PACK_BUFFER) != 0) {
            auto [packDest, packOk] = impl_->resolvePackPBO(pixels, packLayout.extentBytes, 1);
            if (!packOk) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            pixels = packDest;
        }
        if (bufSize >= 0 && static_cast<NSUInteger>(bufSize) < packLayout.extentBytes) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        if (pixels != nullptr && image.compressedData.size() == rowBytes * blocksY * blocksZ) {
            placeCompressedRows(pixels, packLayout, image.compressedData.data(), rowBytes,
                                blocksY, blocksZ);
        }
        return true;
    }
    // 3DFX_texture_compression_FXT1: the blocks the level keeps, every layer
    // or face (the one face a face target names), placed by the pack state.
    if (fxt1FormatAccepted(obj->desc.internalFormat)) {
        // Section 8.11.4: GetCompressedTexImage takes the targets of
        // GetTexImage, among which TEXTURE_CUBE_MAP is not (INVALID_ENUM).
        if (cubeFace == -2) {
            pushError(GL_INVALID_ENUM);
            return false;
        }
        std::vector<std::uint8_t> fxt1Blocks;
        GLsizei regionWidth = 0;
        GLsizei regionHeight = 0;
        std::size_t rowBytes = 0;
        std::size_t rows = 0;
        std::size_t images = 0;
        if (!fxt1CompressedBlocks(*obj, level, cubeFace, 0, 0, 0, -1, -1, -1, fxt1Blocks,
                                  regionWidth, regionHeight, rowBytes, rows, images)) {
            return false;
        }
        const CompressedPackLayout packLayout = compressedPackLayout(
            impl_->state->pixelStore(), static_cast<std::size_t>(regionWidth),
            static_cast<std::size_t>(regionHeight), rowBytes, rows, images);
        if (impl_->state->boundBuffer(GL_PIXEL_PACK_BUFFER) != 0) {
            auto [packDest, packOk] = impl_->resolvePackPBO(pixels, packLayout.extentBytes, 1);
            if (!packOk) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            pixels = packDest;
        }
        if (bufSize >= 0 && static_cast<std::size_t>(bufSize) < packLayout.extentBytes) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        if (pixels != nullptr && !fxt1Blocks.empty()) {
            placeCompressedRows(pixels, packLayout, fxt1Blocks.data(), rowBytes, rows, images);
        }
        return true;
    }
    const CompressedBlockInfo block = compressedBlockInfoForInternalFormat(obj->desc.internalFormat);
    const NSUInteger blockW = block.width != 0 ? block.width : 4u;
    const NSUInteger blockH = block.height != 0 ? block.height : 4u;
    const NSUInteger blockBytes = block.bytes != 0 ? block.bytes : 16u;
    // GL 4.6 §8.11.4: PBO validation mirrors getTextureImage. Note the
    // PBO-bound path runs regardless of whether `pixels` is nullptr —
    // a nullptr with a PBO bound means "offset 0 into the PBO". The
    // "PBO mapped → INVALID_OPERATION" clause must still fire in that
    // case (CTS `image_query_errors` passes pixels=NULL after mapping
    // the PBO).
    {
        const GLuint pboName = impl_->state->boundBuffer(GL_PIXEL_PACK_BUFFER);
        if (pboName != 0) {
            const GLsizei w = glMipDimensionAtLevel(obj->desc.width, level);
            const GLsizei h = glMipDimensionAtLevel(obj->desc.height, level);
            const std::size_t blocksX = ceilDivBlocks(static_cast<NSUInteger>(w), blockW);
            const std::size_t blocksY = ceilDivBlocks(static_cast<NSUInteger>(h), blockH);
            const std::size_t slices = std::max<GLsizei>(obj->desc.depth, 1);
            // The buffer has to hold the image as the pack state places it.
            const std::size_t requiredBytes = compressedPackLayout(
                impl_->state->pixelStore(),
                static_cast<std::size_t>(w), static_cast<std::size_t>(h),
                blocksX * blockBytes, blocksY, slices).extentBytes;
            auto [packDest, packOk] = impl_->resolvePackPBO(pixels, requiredBytes, 1);
            if (!packOk) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            // With a pixel pack buffer bound, pixels is an offset into it
            // (§8.11.4). From here on it is the address that offset names in
            // the buffer's storage, so the copies below land in the buffer.
            pixels = packDest;
        }
    }
    // GL 4.6 §8.11.4: bufSize must be large enough. Reuse the same
    // conservative estimate — real implementations consult per-format
    // block tables. CTS `image_query_errors` only exercises the
    // "buffer would be too small" branch via PBO offset overflow; the
    // plain bufSize case isn't negative-tested here.
    (void)bufSize;
    // Sprint 17 Day 7+ Bank-Group-E: actual BC-format readback. CTS
    // `direct_state_access.textures_get_image` (compressed sub-test)
    // uploads 16 BC7 bytes via glCompressedTexImage2D and expects the
    // same bytes back via glGetCompressedTextureImage. The pre-fix
    // path validated args + returned true with `pixels` untouched, so
    // the test saw 16 zeros instead of the input bytes.
    //
    if (pixels != nullptr) {
        // A cube map keeps the blocks of each face in that face's image
        // (cubeFaceLevels); the level's own image holds the face specified
        // last. A face target reads its own face.
        const bool faceOfCube =
            obj->target == GL_TEXTURE_CUBE_MAP && cubeFace >= 0 && cubeFace < 6;
        const auto& levelImages = faceOfCube
            ? obj->cubeFaceLevels[static_cast<std::size_t>(cubeFace)]
            : obj->levels;
        const auto levelIt = levelImages.find(level);
        if (levelIt != levelImages.end() &&
            !levelIt->second.compressedData.empty()) {
            const GLTextureImageLevel& image = levelIt->second;
            const NSUInteger w = static_cast<NSUInteger>(
                std::max<GLsizei>(image.desc.width, 1));
            const NSUInteger h = static_cast<NSUInteger>(
                std::max<GLsizei>(image.desc.height, 1));
            const NSUInteger d = static_cast<NSUInteger>(
                std::max<GLsizei>(image.desc.depth, 1));
            const NSUInteger blocksX = ceilDivBlocks(w, blockW);
            const NSUInteger blocksY = ceilDivBlocks(h, blockH);
            const NSUInteger required = blocksX * blocksY * d * blockBytes;
            // The image is placed by the pack state, and bufSize has to
            // reach the end of the last row placed that way. In the default
            // pack state that is `required` and one contiguous copy.
            const CompressedPackLayout packLayout = compressedPackLayout(
                impl_->state->pixelStore(), w, h, blocksX * blockBytes, blocksY, d);
            if (bufSize >= 0 &&
                static_cast<NSUInteger>(bufSize) < packLayout.extentBytes) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            if (image.compressedData.size() >= required) {
                placeCompressedRows(pixels, packLayout, image.compressedData.data(),
                                    blocksX * blockBytes, blocksY, d);
                return true;
            }
        }
    }
    if (pixels != nullptr && obj->metalTexture != nullptr) {
        id<MTLTexture> metalTex = (__bridge id<MTLTexture>)obj->metalTexture;
        // R1.0-c item #19 — the byte counts below are block arithmetic
        // derived from the GL internal format. They are only valid if the
        // Metal texture actually carries the matching block-compressed
        // pixel format. A generic/unsupported compressed internal format
        // falls back to an UNCOMPRESSED Metal format (see
        // metalRenderbufferFormat: GL_COMPRESSED_RGB -> RGBA8Unorm), and
        // getBytes then writes width*height*4 bytes into a buffer the
        // caller sized for blocks — AGX reports "bytes_per_row >=
        // used_bytes_per_row" and the process segfaults on DXT3/DXT5.
        // Same guard the write path already applies before replaceRegion in
        // compressedTextureSubImage2D.
        MTLPixelFormat expectedFormat = MTLPixelFormatInvalid;
        if (impl_->capabilities != nullptr) {
            auto fmtCap = impl_->capabilities->format(obj->desc.internalFormat);
            if (fmtCap.has_value()) {
                expectedFormat = static_cast<MTLPixelFormat>(fmtCap->metalPixelFormat);
            }
        }
        if (block.bytes != 0 &&
            expectedFormat != MTLPixelFormatInvalid &&
            metalTex.pixelFormat == expectedFormat) {
            const NSUInteger lvl = static_cast<NSUInteger>(level);
            const NSUInteger w = mipDimensionAtLevel(metalTex.width, lvl);
            const NSUInteger h = mipDimensionAtLevel(metalTex.height, lvl);
            const NSUInteger blocksX = ceilDivBlocks(w, block.width);
            const NSUInteger blocksY = ceilDivBlocks(h, block.height);
            const NSUInteger bytesPerRow = blocksX * block.bytes;
            const NSUInteger bytesPerImage = bytesPerRow * blocksY;
            const NSUInteger slices = metalTex.textureType == MTLTextureType2DArray
                ? metalTex.arrayLength
                : 1u;
            const NSUInteger required = bytesPerImage * slices;
            const CompressedPackLayout packLayout = compressedPackLayout(
                impl_->state->pixelStore(), w, h, bytesPerRow, blocksY, slices);
            if (bufSize >= 0 &&
                static_cast<NSUInteger>(bufSize) < packLayout.extentBytes) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            // The rows are read contiguously. When the pack state spreads
            // them out they are read into a scratch image and placed after.
            std::vector<std::uint8_t> packScratch;
            if (!packLayout.tight) {
                packScratch.resize(required);
            }
            auto* out = packLayout.tight ? static_cast<std::uint8_t*>(pixels)
                                         : packScratch.data();
            MTLRegion region = MTLRegionMake2D(0, 0, w, h);
            if (metalTex.textureType == MTLTextureType2DArray) {
                for (NSUInteger slice = 0; slice < slices; ++slice) {
                    [metalTex getBytes:out + slice * bytesPerImage
                           bytesPerRow:bytesPerRow
                         bytesPerImage:bytesPerImage
                            fromRegion:region
                           mipmapLevel:lvl
                                 slice:slice];
                }
            } else {
                [metalTex getBytes:out
                       bytesPerRow:bytesPerRow
                        fromRegion:region
                       mipmapLevel:lvl];
            }
            if (!packLayout.tight) {
                placeCompressedRows(pixels, packLayout, packScratch.data(),
                                    bytesPerRow, blocksY, slices);
            }
        }
    }
    return true;
}

bool GLContext::getCompressedTextureSubImage(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset,
                                              GLsizei width, GLsizei height, GLsizei depth,
                                              GLsizei bufSize, void* pixels) {
    auto* obj = impl_->objects->textures().get(texture);
    if (!obj) { pushError(GL_INVALID_OPERATION); return false; }
    if (!isCompressedInternalFormat(obj->desc.internalFormat)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (!validateGetTextureSubImageCommon(this, *obj, level, xoffset, yoffset, zoffset,
                                           width, height, depth)) {
        return false;
    }
    // OES_texture_compression_astc: a region of the blocks a three-dimensional
    // ASTC level keeps, whole blocks in all three dimensions (section 8.11.4).
    if (isASTCVolumeInternalFormat(obj->desc.internalFormat) && astcVolumeFormatsActive()) {
        const auto levelIt = obj->levels.find(level);
        if (levelIt == obj->levels.end() || !levelIt->second.defined) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        const GLTextureImageLevel& image = levelIt->second;
        const CompressedBlockInfo volumeBlock =
            compressedBlockInfoForInternalFormat(image.desc.internalFormat);
        const GLsizei bw = static_cast<GLsizei>(volumeBlock.width);
        const GLsizei bh = static_cast<GLsizei>(volumeBlock.height);
        const GLsizei bd = static_cast<GLsizei>(volumeBlock.depth);
        if (volumeBlock.bytes == 0) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        if ((xoffset % bw) != 0 || (yoffset % bh) != 0 || (zoffset % bd) != 0 ||
            ((width % bw) != 0 && !(xoffset == 0 && width == image.desc.width)) ||
            ((height % bh) != 0 && !(yoffset == 0 && height == image.desc.height)) ||
            ((depth % bd) != 0 && !(zoffset == 0 && depth == image.desc.depth))) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
        const NSUInteger levelBlocksX = ceilDivBlocks(
            static_cast<NSUInteger>(std::max<GLsizei>(image.desc.width, 1)), volumeBlock.width);
        const NSUInteger levelBlocksY = ceilDivBlocks(
            static_cast<NSUInteger>(std::max<GLsizei>(image.desc.height, 1)), volumeBlock.height);
        const NSUInteger levelBlocksZ = ceilDivBlocks(
            static_cast<NSUInteger>(std::max<GLsizei>(image.desc.depth, 1)), volumeBlock.depth);
        const NSUInteger outBlocksX = ceilDivBlocks(static_cast<NSUInteger>(width), volumeBlock.width);
        const NSUInteger outBlocksY = ceilDivBlocks(static_cast<NSUInteger>(height), volumeBlock.height);
        const NSUInteger outBlocksZ = ceilDivBlocks(static_cast<NSUInteger>(depth), volumeBlock.depth);
        const NSUInteger outRowBytes = outBlocksX * volumeBlock.bytes;
        const CompressedPackLayout volumeLayout = compressedPackLayout(
            impl_->state->pixelStore(), static_cast<std::size_t>(width),
            static_cast<std::size_t>(height), outRowBytes, outBlocksY, outBlocksZ);
        if (bufSize < 0 || static_cast<NSUInteger>(bufSize) < volumeLayout.extentBytes) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        if (impl_->state->boundBuffer(GL_PIXEL_PACK_BUFFER) != 0) {
            auto [packDest, packOk] =
                impl_->resolvePackPBO(pixels, volumeLayout.extentBytes, 1);
            if (!packOk) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            pixels = packDest;
        }
        if (pixels == nullptr || volumeLayout.extentBytes == 0 ||
            image.compressedData.size() != levelBlocksX * levelBlocksY * levelBlocksZ * 16u) {
            return true;
        }
        std::vector<std::uint8_t> gathered(outRowBytes * outBlocksY * outBlocksZ);
        const NSUInteger x0 = static_cast<NSUInteger>(xoffset / bw);
        const NSUInteger y0 = static_cast<NSUInteger>(yoffset / bh);
        const NSUInteger z0 = static_cast<NSUInteger>(zoffset / bd);
        for (NSUInteger z = 0; z < outBlocksZ; ++z) {
            for (NSUInteger y = 0; y < outBlocksY; ++y) {
                std::memcpy(gathered.data() + (z * outBlocksY + y) * outRowBytes,
                            image.compressedData.data() +
                                (((z0 + z) * levelBlocksY + (y0 + y)) * levelBlocksX + x0) * 16u,
                            outRowBytes);
            }
        }
        placeCompressedRows(pixels, volumeLayout, gathered.data(), outRowBytes, outBlocksY,
                            outBlocksZ);
        return true;
    }
    // 3DFX_texture_compression_FXT1: a region of whole blocks of the level's
    // layers or cube faces (section 8.11.4).
    if (fxt1FormatAccepted(obj->desc.internalFormat)) {
        std::vector<std::uint8_t> fxt1Blocks;
        GLsizei regionWidth = 0;
        GLsizei regionHeight = 0;
        std::size_t rowBytes = 0;
        std::size_t rows = 0;
        std::size_t images = 0;
        if (!fxt1CompressedBlocks(*obj, level, -1, xoffset, yoffset, zoffset, width, height,
                                  depth, fxt1Blocks, regionWidth, regionHeight, rowBytes, rows,
                                  images)) {
            return false;
        }
        const CompressedPackLayout packLayout = compressedPackLayout(
            impl_->state->pixelStore(), static_cast<std::size_t>(regionWidth),
            static_cast<std::size_t>(regionHeight), rowBytes, rows, images);
        if (bufSize < 0 || static_cast<std::size_t>(bufSize) < packLayout.extentBytes) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        if (impl_->state->boundBuffer(GL_PIXEL_PACK_BUFFER) != 0) {
            auto [packDest, packOk] = impl_->resolvePackPBO(pixels, packLayout.extentBytes, 1);
            if (!packOk) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            pixels = packDest;
        }
        if (pixels != nullptr && !fxt1Blocks.empty()) {
            placeCompressedRows(pixels, packLayout, fxt1Blocks.data(), rowBytes, rows, images);
        }
        return true;
    }
    const CompressedBlockInfo block = compressedBlockInfoForInternalFormat(obj->desc.internalFormat);
    if (block.bytes == 0 || block.width == 0 || block.height == 0) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const NSUInteger blockW = block.width;
    const NSUInteger blockH = block.height;
    const NSUInteger blockBytes = block.bytes;
    const NSUInteger blockX0 = static_cast<NSUInteger>(xoffset) / blockW;
    const NSUInteger blockY0 = static_cast<NSUInteger>(yoffset) / blockH;
    const NSUInteger blockX1 = ceilDivBlocks(
        static_cast<NSUInteger>(xoffset + width), blockW);
    const NSUInteger blockY1 = ceilDivBlocks(
        static_cast<NSUInteger>(yoffset + height), blockH);
    const NSUInteger outBlocksX = blockX1 > blockX0 ? blockX1 - blockX0 : 0u;
    const NSUInteger outBlocksY = blockY1 > blockY0 ? blockY1 - blockY0 : 0u;
    const NSUInteger outSlices = static_cast<NSUInteger>(std::max<GLsizei>(depth, 1));
    const NSUInteger outRowBytes = outBlocksX * blockBytes;
    const NSUInteger outImageBytes = outRowBytes * outBlocksY;
    const NSUInteger tightBytes = outImageBytes * outSlices;
    // GL 4.6 §8.11.4: "The texel at (xoffset, yoffset, zoffset) will be
    // stored at the location indicated by pixels and the current pixel
    // packing parameters." Cube map faces and array layers follow one
    // another at the image stride, and bufSize has to reach the end of the
    // last row placed that way. In the default pack state that is tightBytes.
    const CompressedPackLayout packLayout = compressedPackLayout(
        impl_->state->pixelStore(),
        static_cast<std::size_t>(width), static_cast<std::size_t>(height),
        outRowBytes, outBlocksY, outSlices);
    const NSUInteger requiredBytes = packLayout.extentBytes;
    if (bufSize < 0 || static_cast<NSUInteger>(bufSize) < requiredBytes) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // With a pixel pack buffer bound, pixels is an offset into that buffer
    // (§8.11.4) and the bytes go into its storage. A buffer too small to hold
    // them from that offset is INVALID_OPERATION, the error §8.11.4 names for
    // GetCompressedTexImage, and so is one that is mapped without
    // MAP_PERSISTENT_BIT (§6.3.2).
    if (impl_->state->boundBuffer(GL_PIXEL_PACK_BUFFER) != 0) {
        auto [packDest, packOk] = impl_->resolvePackPBO(pixels, requiredBytes, 1);
        if (!packOk) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        pixels = packDest;
    }
    if (pixels == nullptr || requiredBytes == 0) {
        return true;
    }
    // The rows are gathered contiguously. When the pack state spreads them
    // out they are gathered in a scratch image first and placed afterwards.
    std::vector<std::uint8_t> packScratch;
    if (!packLayout.tight) {
        packScratch.resize(tightBytes);
    }
    auto* out = packLayout.tight ? static_cast<std::uint8_t*>(pixels)
                                 : packScratch.data();
    auto copyCompressedShadow =
        [&](const GLTextureImageLevel& image, NSUInteger srcSlice,
            NSUInteger dstSlice) -> bool {
            if (image.compressedData.empty()) {
                return false;
            }
            const NSUInteger texW = static_cast<NSUInteger>(
                std::max<GLsizei>(image.desc.width, 1));
            const NSUInteger texH = static_cast<NSUInteger>(
                std::max<GLsizei>(image.desc.height, 1));
            const NSUInteger srcBlocksX = ceilDivBlocks(texW, blockW);
            const NSUInteger srcBlocksY = ceilDivBlocks(texH, blockH);
            const NSUInteger srcRowBytes = srcBlocksX * blockBytes;
            const NSUInteger srcImageBytes = srcRowBytes * srcBlocksY;
            const NSUInteger needed =
                (srcSlice + 1u) * srcImageBytes;
            if (image.compressedData.size() < needed) {
                return false;
            }
            for (NSUInteger row = 0; row < outBlocksY; ++row) {
                const NSUInteger srcOffset =
                    srcSlice * srcImageBytes +
                    (blockY0 + row) * srcRowBytes +
                    blockX0 * blockBytes;
                const NSUInteger dstOffset =
                    dstSlice * outImageBytes +
                    row * outRowBytes;
                if (srcOffset + outRowBytes > image.compressedData.size()) {
                    return false;
                }
                std::memcpy(out + dstOffset,
                            image.compressedData.data() + srcOffset,
                            outRowBytes);
            }
            return true;
        };
    bool copiedFromShadow = false;
    if (obj->target == GL_TEXTURE_CUBE_MAP) {
        copiedFromShadow = true;
        for (NSUInteger dz = 0; dz < outSlices; ++dz) {
            const NSUInteger face = static_cast<NSUInteger>(zoffset) + dz;
            if (face >= obj->cubeFaceLevels.size()) {
                copiedFromShadow = false;
                break;
            }
            const auto faceIt = obj->cubeFaceLevels[face].find(level);
            if (faceIt == obj->cubeFaceLevels[face].end() ||
                !copyCompressedShadow(faceIt->second, 0u, dz)) {
                copiedFromShadow = false;
                break;
            }
        }
    } else {
        const auto levelIt = obj->levels.find(level);
        if (levelIt != obj->levels.end()) {
            copiedFromShadow = true;
            for (NSUInteger dz = 0; dz < outSlices; ++dz) {
                const NSUInteger srcSlice =
                    static_cast<NSUInteger>(zoffset) + dz;
                if (!copyCompressedShadow(levelIt->second, srcSlice, dz)) {
                    copiedFromShadow = false;
                    break;
                }
            }
        }
    }
    if (copiedFromShadow) {
        if (!packLayout.tight) {
            placeCompressedRows(pixels, packLayout, packScratch.data(),
                                outRowBytes, outBlocksY, outSlices);
        }
        return true;
    }
    if (obj->metalTexture != nullptr) {
        id<MTLTexture> metalTex = (__bridge id<MTLTexture>)obj->metalTexture;
        const NSUInteger mipLevel = static_cast<NSUInteger>(level);
        const NSUInteger texW = mipDimensionAtLevel(metalTex.width, mipLevel);
        const NSUInteger texH = mipDimensionAtLevel(metalTex.height, mipLevel);
        const NSUInteger regionX = blockX0 * blockW;
        const NSUInteger regionY = blockY0 * blockH;
        const NSUInteger regionW = std::min<NSUInteger>(outBlocksX * blockW,
            texW > regionX ? texW - regionX : 0u);
        const NSUInteger regionH = std::min<NSUInteger>(outBlocksY * blockH,
            texH > regionY ? texH - regionY : 0u);
        MTLRegion region = MTLRegionMake2D(regionX, regionY, regionW, regionH);
        if (regionW == 0 || regionH == 0) {
            return true;
        }
        const bool sliced =
            metalTex.textureType == MTLTextureType2DArray ||
            metalTex.textureType == MTLTextureTypeCube ||
            metalTex.textureType == MTLTextureTypeCubeArray;
        for (NSUInteger dz = 0; dz < outSlices; ++dz) {
            const NSUInteger slice = static_cast<NSUInteger>(zoffset) + dz;
            std::uint8_t* dst = out + dz * outImageBytes;
            if (sliced) {
                [metalTex getBytes:dst
                       bytesPerRow:outRowBytes
                     bytesPerImage:outImageBytes
                        fromRegion:region
                       mipmapLevel:mipLevel
                             slice:slice];
            } else {
                [metalTex getBytes:dst
                       bytesPerRow:outRowBytes
                        fromRegion:region
                       mipmapLevel:mipLevel];
            }
        }
        if (!packLayout.tight) {
            placeCompressedRows(pixels, packLayout, packScratch.data(),
                                outRowBytes, outBlocksY, outSlices);
        }
    }
    return true;
}

bool GLContext::generateTextureMipmap(GLuint texture) {
    DSA_TEX_WRAP(texture, {
        bool ok = generateMipmap(_target);
        return ok;
    })
}

bool GLContext::bindTextureUnit(GLuint unit, GLuint texture) {
    const GLint64 maxUnits = queryLimit(impl_->capabilities.get(), GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, 80);
    if (static_cast<GLint64>(unit) >= maxUnits) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    GLTextureObject* obj = nullptr;
    if (texture != 0) {
        obj = impl_->objects->textures().get(texture);
        // GL 4.5 §8.1: "texture is not zero or the name of an existing texture
        // object" is INVALID_OPERATION. A glGenTextures name that was never
        // bound has an entry here with target 0 and is not an object yet
        // (bind-texture-unit.c: "Texture name exists, but texture object does not").
        if (!obj || obj->target == 0) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
    }
    const GLuint savedActiveUnit = impl_->state->activeTextureUnit();
    impl_->state->setActiveTextureUnit(unit);
    if (texture == 0) {
        unbindAllTextureTargetsOnActiveUnit(*impl_->state);
        impl_->state->setActiveTextureUnit(savedActiveUnit);
        impl_->touchR5Residency(MetalR5ResidencyTouchKind::TextureBind);
        return true;
    }
    GLenum target = obj->target ? obj->target : GL_TEXTURE_2D;
    impl_->state->bindTexture(target, texture);
    impl_->state->setActiveTextureUnit(savedActiveUnit);
    impl_->touchR5Residency(MetalR5ResidencyTouchKind::TextureBind);
    return true;
}

#else
#error "GLContextTexture.inc.mm included without a texture section selector"
#endif
