// This file is textually included by GLContextTexture.inc.mm. Do not compile it directly.
// It contains the GLContext texture copy/view/invalidate method definitions split out for navigation only.

bool GLContext::copyImageSubData(GLuint srcName, GLenum srcTarget, GLint srcLevel, GLint srcX, GLint srcY, GLint srcZ,
                                 GLuint dstName, GLenum dstTarget, GLint dstLevel, GLint dstX, GLint dstY, GLint dstZ,
                                 GLsizei srcWidth, GLsizei srcHeight, GLsizei srcDepth,
                                 bool requireIdenticalFormats) {
    if (srcWidth < 0 || srcHeight < 0 || srcDepth < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // GL 4.6 §18.2.3: srcTarget and dstTarget must each be one of
    // the allowed texture / renderbuffer targets. TEXTURE_BUFFER is
    // explicitly not allowed (buffer textures have no image storage
    // in the copyImageSubData sense). CTS `copy_image.invalid_target`
    // plants TEXTURE_BUFFER on both sides and expects INVALID_ENUM.
    auto isValidCopyImageTarget = [](GLenum t) {
        switch (t) {
            case GL_RENDERBUFFER:
            case GL_TEXTURE_1D:
            case GL_TEXTURE_1D_ARRAY:
            case GL_TEXTURE_2D:
            case GL_TEXTURE_2D_ARRAY:
            case GL_TEXTURE_2D_MULTISAMPLE:
            case GL_TEXTURE_2D_MULTISAMPLE_ARRAY:
            case GL_TEXTURE_3D:
            case GL_TEXTURE_CUBE_MAP:
            case GL_TEXTURE_CUBE_MAP_ARRAY:
            case GL_TEXTURE_RECTANGLE:
                return true;
            default:
                return false;  // TEXTURE_BUFFER, stray enums, etc.
        }
    };
    if (!isValidCopyImageTarget(srcTarget) ||
        !isValidCopyImageTarget(dstTarget)) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    // Validate source and destination exist.
    bool srcIsTex = (srcTarget != GL_RENDERBUFFER);
    bool dstIsTex = (dstTarget != GL_RENDERBUFFER);
    if (srcIsTex && !impl_->objects->textures().contains(srcName)) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (!srcIsTex && !impl_->objects->renderbuffers().contains(srcName)) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (dstIsTex && !impl_->objects->textures().contains(dstName)) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (!dstIsTex && !impl_->objects->renderbuffers().contains(dstName)) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // GL 4.6 §18.3.2 / §18.2.3: the target argument must match the
    // texture object's actual bound target. CTS copy_image.target_miss_match
    // creates a TEXTURE_1D and calls copyImageSubData with target=
    // TEXTURE_1D_ARRAY, expecting INVALID_ENUM.
    if (srcIsTex) {
        const GLTextureObject* tex = impl_->objects->textures().get(srcName);
        if (tex != nullptr && tex->target != 0 && tex->target != srcTarget) {
            pushError(GL_INVALID_ENUM);
            return false;
        }
    }
    if (dstIsTex) {
        const GLTextureObject* tex = impl_->objects->textures().get(dstName);
        if (tex != nullptr && tex->target != 0 && tex->target != dstTarget) {
            pushError(GL_INVALID_ENUM);
            return false;
        }
    }
    const bool zeroSizedCopy =
        srcWidth == 0 || srcHeight == 0 || srcDepth == 0;
    // GL 4.6 §18.3.2: INVALID_OPERATION if source or destination texture
    // is not "complete" — i.e. has any required level missing or
    // dimensions inconsistent. CTS copy_image.incomplete_tex creates a
    // TEXTURE_1D with no level data and expects INVALID_OPERATION on
    // the copy. For the minimal completeness signal we check whether
    // any level is defined: an empty `levels` map (or only undefined
    // entries) on a non-immutable texture is incomplete.
    auto isTextureComplete = [&](GLuint name) -> bool {
        const GLTextureObject* tex = impl_->objects->textures().get(name);
        if (tex == nullptr) return false;
        if (tex->desc.immutable) return true; // texStorage initialises all levels
        // GL 4.6 §8.17 — multisample textures (TEXTURE_2D_MULTISAMPLE
        // and TEXTURE_2D_MULTISAMPLE_ARRAY) have NO mipmap chain by
        // spec: completeness only requires the single base level to be
        // defined. The general mipmap-completeness loop below would
        // otherwise reject MS textures that legitimately have only
        // level 0 (the natural-max derived from base-level dimensions
        // requests log2(max-dim) levels which never exist for MS).
        // CKPT174 EMERGENCY (Sprint 15 Day 3): regression repair after
        // CKPT159 (`309cbbe`) cleared desc.immutable on MS textures
        // created via legacy glTexImage*Multisample — that fix is
        // correct for ARB_texture_view's origtexture mutability check,
        // but exposed this latent assumption that non-immutable always
        // implies a mipmap chain. Restores copy_image.samples_mismatch
        // (regressed from 324/324 in Sprint 13 close to 323/324 in
        // Sprint 14 close).
        const GLenum tgt = tex->desc.target != 0 ? tex->desc.target : tex->target;
        const bool isMSTarget =
            (tgt == GL_TEXTURE_2D_MULTISAMPLE ||
             tgt == GL_TEXTURE_2D_MULTISAMPLE_ARRAY);
        if (isMSTarget) {
            auto it = tex->levels.find(0);
            return it != tex->levels.end() && it->second.defined;
        }
        if (tex->levels.empty()) return false;
        // GL 4.6 §8.17 mipmap completeness: a non-immutable texture is
        // complete only if every level in [base, effectiveMax] is defined.
        // CTS copy_image.incomplete_tex creates multi-level targets with
        // only level 0 defined and DOES NOT call makeTextureComplete (which
        // sets baseLevel/maxLevel both to 0). Without that, default
        // maxLevel = 1000 means lots of levels required → incomplete.
        const GLint baseLevel = tex->params.baseLevel;
        // Effective max is clamped by both the explicit maxLevel and
        // the natural log2(max-dim) bound at the base level. We use the
        // base-level dimensions to compute the natural cap.
        auto baseIt = tex->levels.find(baseLevel);
        if (baseIt == tex->levels.end() || !baseIt->second.defined) return false;
        // GL 4.6 §8.17: mipmap completeness is required only when the
        // minification filter actually samples the mip chain. With GL_NEAREST
        // or GL_LINEAR a single defined base level is already complete.
        // piglit copy_image `targets` sets MIN_FILTER=GL_NEAREST (targets.c:101)
        // on its single-level textures, so demanding the full chain here
        // rejected the entire 7x7 target matrix with INVALID_OPERATION.
        // CTS copy_image.incomplete_tex is unaffected twice over: it defines no
        // levels at all and is already rejected by the `levels.empty()` check
        // above, and the GL default filter (GL_NEAREST_MIPMAP_LINEAR) still
        // demands the full chain for any texture that never sets one.
        if (!textureMinFilterUsesMipChain(tex->params.minFilter)) return true;
        const GLsizei baseW = baseIt->second.desc.width;
        const GLsizei baseH = baseIt->second.desc.height;
        const GLsizei baseD = baseIt->second.desc.depth;
        const GLint naturalMax =
            baseLevel + mipTailOffsetForDimensions(baseW, baseH, baseD);
        GLint effectiveMax = std::min(tex->params.maxLevel, naturalMax);
        // GL 4.6 §8.17: for an immutable-format texture the chain ends at
        // TEXTURE_IMMUTABLE_LEVELS-1 whatever TEXTURE_MAX_LEVEL says, and
        // glTexStorage* creates exactly that many levels. Without this cap
        // a texStorage2D(levels=1) texture carrying the default
        // GL_NEAREST_MIPMAP_LINEAR filter demands the whole log2 tail and
        // reads back as incomplete.
        if (tex->desc.immutable && tex->desc.levels > 0) {
            effectiveMax = std::min<GLint>(effectiveMax,
                                           baseLevel + tex->desc.levels - 1);
        }
        for (GLint lvl = baseLevel; lvl <= effectiveMax; ++lvl) {
            auto it = tex->levels.find(lvl);
            if (it == tex->levels.end() || !it->second.defined) return false;
        }
        return true;
    };
    if (srcIsTex && !isTextureComplete(srcName)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (dstIsTex && !isTextureComplete(dstName)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // GL 4.6 §18.3.2 requires the images to EXIST, and that is not a
    // property of the copy extent. A renderbuffer named by
    // glGenRenderbuffers but never given glRenderbufferStorage has no
    // image, so it is not a legal operand.
    //
    // The storage checks further down (the `!rb->storageDefined` guards in
    // the source and destination resolution blocks) never see this case:
    // a zero-extent copy returns success before them, at the
    // `srcWidth == 0 || srcHeight == 0 || srcDepth == 0` early-out. A
    // TEXTURE operand is caught above, ahead of that early-out; a
    // renderbuffer operand was not caught anywhere, so
    // copyImageSubData(unallocated_rb, ..., 0, 0, 0) silently succeeded.
    // Those later guards also raise GL_INVALID_VALUE, where a missing
    // image calls for GL_INVALID_OPERATION; they are left in place as a
    // second line of defence rather than moved.
    auto isRenderbufferComplete = [&](GLuint name) -> bool {
        const GLRenderbufferObject* rb = impl_->objects->renderbuffers().get(name);
        return rb != nullptr && rb->storageDefined;
    };
    if (!srcIsTex && !isRenderbufferComplete(srcName)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (!dstIsTex && !isRenderbufferComplete(dstName)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }

    // GL 4.6 §18.2.3: srcLevel and dstLevel must be valid levels of
    // their objects. Renderbuffers only have level 0; textures have
    // levels [0, desc.levels). Reject out-of-range levels up-front so
    // CTS `copy_image.non_existent_mipmap` sees the INVALID_VALUE it
    // expects (was silently creating the level on the fly below).
    auto isValidLevelForTex = [&](GLuint name, GLint level) -> bool {
        if (level < 0) return false;
        GLTextureObject* tex = impl_->objects->textures().get(name);
        if (tex == nullptr) return false;
        const GLsizei maxLev = std::max<GLsizei>(tex->desc.levels, 1);
        if (level >= maxLev) return false;
        // Non-immutable texture: also require the level to have been
        // defined via texImage (or match desc.levels for texStorage).
        // An undefined level on a non-immutable texture is per-spec
        // INVALID_VALUE. Check via levels map or texStorage's desc.
        if (!tex->desc.immutable) {
            auto it = tex->levels.find(level);
            if (it == tex->levels.end() || !it->second.defined) return false;
        }
        return true;
    };
    if (srcIsTex && !isValidLevelForTex(srcName, srcLevel)) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (dstIsTex && !isValidLevelForTex(dstName, dstLevel)) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // Renderbuffers only have "level 0" — any non-zero level for a
    // renderbuffer source or destination is INVALID_VALUE.
    if (!srcIsTex && srcLevel != 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (!dstIsTex && dstLevel != 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }

    // GL 4.6 §18.2.3: INVALID_OPERATION if source and destination have
    // different sample counts. Renderbuffers default to samples=0;
    // MULTISAMPLE / MULTISAMPLE_ARRAY textures typically have >0.
    // CTS `copy_image.invalid_target` plants a RENDERBUFFER source
    // into a 2D_MULTISAMPLE destination and expects INVALID_OPERATION.
    auto getSamples = [&](GLuint name, bool isTex) -> GLsizei {
        if (isTex) {
            // A texture view holds no image of its own: it shares the data
            // store of the texture it views (GL 4.6 core section 8.18),
            // whose images carry the sample count.
            const GLTextureObject* tex = impl_->objects->textures().get(name);
            for (int hops = 0;
                 tex != nullptr && tex->viewSourceTexture != 0 && hops < 32;
                 ++hops) {
                tex = impl_->objects->textures().get(tex->viewSourceTexture);
            }
            return tex != nullptr ? tex->desc.samples : 0;
        }
        GLRenderbufferObject* rb = impl_->objects->renderbuffers().get(name);
        return rb != nullptr ? rb->samples : 0;
    };
    const GLsizei srcSamples = getSamples(srcName, srcIsTex);
    const GLsizei dstSamples = getSamples(dstName, dstIsTex);
    // A MULTISAMPLE target on a texture with samples=0 still counts
    // as multisample-shaped for the compatibility check (the target
    // alone signals the intent). Normalise the sample count by
    // inspecting the target enum.
    auto targetRequiresMS = [](GLenum t) {
        return t == GL_TEXTURE_2D_MULTISAMPLE ||
               t == GL_TEXTURE_2D_MULTISAMPLE_ARRAY;
    };
    const bool srcIsMSTarget = targetRequiresMS(srcTarget);
    const bool dstIsMSTarget = targetRequiresMS(dstTarget);
    if (srcIsMSTarget != dstIsMSTarget || srcSamples != dstSamples) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }

    // GL 4.6 §18.2.3 / Table 18.4: src and dst internal formats must
    // be "copy-compatible" — practically this means matching bits-per-
    // texel for non-compressed formats, and matching block-size for
    // compressed formats. Without this check,
    // `glCopyImageSubData(RGBA16UI, RGBA8UI, …)` ran silently; CTS
    // `copy_image.incompatible_formats` expects INVALID_OPERATION.
    auto getInternalFormat = [&](GLuint name, bool isTex, GLint level) -> GLenum {
        if (isTex) {
            const GLTextureObject* t = impl_->objects->textures().get(name);
            if (t == nullptr) return 0;
            auto it = t->levels.find(level);
            if (it != t->levels.end() && it->second.desc.internalFormat != 0) {
                return it->second.desc.internalFormat;
            }
            return t->desc.internalFormat;
        }
        const GLRenderbufferObject* rb = impl_->objects->renderbuffers().get(name);
        return rb != nullptr ? rb->internalFormat : 0;
    };
    // Bits-per-texel for the set of formats covered by GL 4.6 Table
    // 8.12 / 18.4. A compressed format reports the bits of one block;
    // an unrecognised format reports 0 (the caller lets the copy
    // proceed rather than reject an unknown format).
    auto bitsPerTexel = [](GLenum fmt) -> int {
        switch (fmt) {
            // 8-bit per channel formats.
            case GL_R8: case GL_R8I: case GL_R8UI:
            case GL_R8_SNORM: case GL_SR8_EXT:
                return 8;
            case GL_RG8: case GL_RG8I: case GL_RG8UI:
            case GL_RG8_SNORM: case GL_SRG8_EXT:
                return 16;
            case GL_RGB8: case GL_RGB8I: case GL_RGB8UI:
            case GL_RGB8_SNORM: case GL_SRGB8:
                return 24;
            case GL_RGBA8: case GL_RGBA8I: case GL_RGBA8UI:
            case GL_RGBA8_SNORM: case GL_SRGB8_ALPHA8:
                return 32;
            // 16-bit per channel formats.
            case GL_R16: case GL_R16I: case GL_R16UI:
            case GL_R16_SNORM: case GL_R16F:
                return 16;
            case GL_RG16: case GL_RG16I: case GL_RG16UI:
            case GL_RG16_SNORM: case GL_RG16F:
                return 32;
            case GL_RGB16: case GL_RGB16I: case GL_RGB16UI:
            case GL_RGB16_SNORM: case GL_RGB16F:
                return 48;
            case GL_RGBA16: case GL_RGBA16I: case GL_RGBA16UI:
            case GL_RGBA16_SNORM: case GL_RGBA16F:
                return 64;
            // 32-bit per channel formats.
            case GL_R32I: case GL_R32UI: case GL_R32F:
                return 32;
            case GL_RG32I: case GL_RG32UI: case GL_RG32F:
                return 64;
            case GL_RGB32I: case GL_RGB32UI: case GL_RGB32F:
                return 96;
            case GL_RGBA32I: case GL_RGBA32UI: case GL_RGBA32F:
                return 128;
            // Packed formats.
            case GL_RGB565:           return 16;
            case GL_RGB5_A1:          return 16;
            case GL_RGBA4:            return 16;
            case GL_R3_G3_B2:         return 8;
            case GL_RGB10:            return 32;  // 32 with padding
            case GL_RGB10_A2:
            case GL_RGB10_A2UI:
            case GL_R11F_G11F_B10F:
            case GL_RGB9_E5:
                return 32;
            // Depth / stencil formats — for completeness, though CTS
            // copy_image doesn't mix depth with color.
            case GL_DEPTH_COMPONENT16:  return 16;
            case GL_DEPTH_COMPONENT24:  return 32;  // padded
            case GL_DEPTH_COMPONENT32:  return 32;
            case GL_DEPTH_COMPONENT32F: return 32;
            case GL_DEPTH24_STENCIL8:   return 32;
            case GL_DEPTH32F_STENCIL8:  return 64;
            case GL_STENCIL_INDEX8:     return 8;
            default:
                // A compressed format reports the bits of one block:
                // GL 4.6 section 18.3.2 lets a block be copied to or
                // from an uncompressed texel of the same size (table
                // 18.4). The block sizes come from the table that the
                // compressed uploads and readbacks use. Any other
                // format is unrecognised here (0) and is not refused.
                return static_cast<int>(
                    compressedBlockInfoForInternalFormat(fmt).bytes * 8u);
        }
    };
    const GLenum srcInternal = getInternalFormat(srcName, srcIsTex, srcLevel);
    const GLenum dstInternal = getInternalFormat(dstName, dstIsTex, dstLevel);
    // OES_texture_compression_astc: a three-dimensional ASTC image is kept
    // decoded beside its blocks. No row of table 18.4 and no entry of table
    // 8.22 names its formats, so a copy to or from another format is refused
    // (section 18.3.2). A copy between two images of the same such format,
    // which that section allows, is refused as well: it is not implemented.
    if (astcVolumeFormatAccepted(srcInternal) || astcVolumeFormatAccepted(dstInternal)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // 3DFX_texture_compression_FXT1: an FXT1 image keeps its blocks beside
    // their decode; no row of table 18.4 names the formats, and a copy to or
    // from one, of either form, is not implemented (INVALID_OPERATION).
    if (fxt1FormatAccepted(srcInternal) || fxt1FormatAccepted(dstInternal)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const int srcBits = bitsPerTexel(srcInternal);
    const int dstBits = bitsPerTexel(dstInternal);

    // GL 4.6 section 18.3.2: INVALID_VALUE "if the image format is
    // compressed and the dimensions of the subregion fail to meet the
    // alignment constraints of the format". The region of a compressed
    // image starts on a block: its offsets are multiples of the block
    // width and height. A compressed source region covers whole blocks
    // (a region that ends inside a block at the edge of the level is
    // refused here, although the specification lets such a partial block
    // be copied). An uncompressed source copied into a compressed image
    // gives one whole block per texel, so the extent of that region is
    // not checked. Each format's block comes from the table that the
    // compressed uploads and readbacks use.
    const CompressedBlockInfo srcBlock =
        compressedBlockInfoForInternalFormat(srcInternal);
    const CompressedBlockInfo dstBlock =
        compressedBlockInfoForInternalFormat(dstInternal);
    const bool srcIsCompressed = srcBlock.bytes != 0;
    const bool dstIsCompressed = dstBlock.bytes != 0;
    if (srcIsCompressed) {
        const GLint blockW = static_cast<GLint>(srcBlock.width);
        const GLint blockH = static_cast<GLint>(srcBlock.height);
        if ((srcX % blockW) != 0 || (srcY % blockH) != 0 ||
            (srcWidth % blockW) != 0 || (srcHeight % blockH) != 0) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
    }
    if (dstIsCompressed) {
        const GLint blockW = static_cast<GLint>(dstBlock.width);
        const GLint blockH = static_cast<GLint>(dstBlock.height);
        if ((dstX % blockW) != 0 || (dstY % blockH) != 0) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
    }

    if (srcBits > 0 && dstBits > 0 && srcBits != dstBits) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }

    // NV_copy_image: the source and destination internal formats must be
    // identical (the sample counts were compared above); INVALID_OPERATION
    // otherwise. The core command stops at the texel / block size above.
    if (requireIdenticalFormats && srcInternal != dstInternal) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }

    // No-op for zero-sized copies.
    if (zeroSizedCopy) return true;

    // A copy between two multisample textures moves every sample of the
    // region (GL 4.6 core section 18.3.2: the copy moves the texel data of
    // the images, in a manner similar to a memory copy). A multisample
    // texture keeps its samples in its Metal texture alone: its CPU copy
    // holds one value per texel, and the route below writes that copy and
    // releases the destination's Metal texture, which is then not made
    // again, so every sample the destination held would be lost. The copy
    // is made on the GPU instead, after every command recorded before it:
    // in one blit per layer when the two levels keep their rows in the same
    // order (the level's framebuffer row order), row by row when not. Two
    // formats of the same texel size that are not the same Metal format
    // are copied through a texture of the source's format, viewed in the
    // destination's format. A texture view is copied from or into the
    // texture whose data store it shares, at the layers it views (section
    // 8.18). Sparse textures, depth and stencil formats, renderbuffers and
    // a pair of a multisample texture and a multisample array texture keep
    // the route below.
    if (srcIsTex && dstIsTex && srcTarget == dstTarget && srcIsMSTarget &&
        isColorFormat(srcInternal) && isColorFormat(dstInternal)) {
        // The texture holding an operand's storage, its name, the first of
        // its layers the operand names (a view's first layer) and how many
        // (0: every layer of the storage).
        struct MultisampleCopyOperand {
            GLTextureObject* storage = nullptr;
            GLuint storageName = 0;
            GLint layerBase = 0;
            GLsizei viewLayers = 0;
        };
        auto multisampleCopyOperand = [&](GLuint name) {
            MultisampleCopyOperand op;
            GLTextureObject* tex = impl_->objects->textures().get(name);
            op.storageName = name;
            if (tex != nullptr && tex->viewSourceTexture != 0) {
                op.layerBase = std::max<GLint>(tex->viewMinLayer, 0);
                op.viewLayers = std::max<GLsizei>(
                    tex->viewNumLayers > 0 ? tex->viewNumLayers
                                           : tex->desc.layers,
                    1);
                for (int hops = 0;
                     tex != nullptr && tex->viewSourceTexture != 0 &&
                     hops < 32;
                     ++hops) {
                    op.storageName = tex->viewSourceTexture;
                    tex = impl_->objects->textures().get(op.storageName);
                }
                if (tex != nullptr && tex->viewSourceTexture != 0) {
                    tex = nullptr;
                }
            }
            op.storage = tex;
            return op;
        };
        const MultisampleCopyOperand srcOp = multisampleCopyOperand(srcName);
        const MultisampleCopyOperand dstOp = multisampleCopyOperand(dstName);
        GLTextureObject* msSrc = srcOp.storage;
        GLTextureObject* msDst = dstOp.storage;
        const bool plainStorage =
            msSrc != nullptr && msDst != nullptr &&
            !msSrc->sparseTexture && !msDst->sparseTexture;
        if (plainStorage && msSrc->metalTexture == nullptr) {
            (void)impl_->replaceMetalTexture(*msSrc, srcOp.storageName);
        }
        if (plainStorage && msDst->metalTexture == nullptr) {
            (void)impl_->replaceMetalTexture(*msDst, dstOp.storageName);
        }
        id<MTLTexture> srcMs = plainStorage
            ? (__bridge id<MTLTexture>)msSrc->metalTexture : nil;
        id<MTLTexture> dstMs = plainStorage
            ? (__bridge id<MTLTexture>)msDst->metalTexture : nil;
        auto texelBytes = [](MTLPixelFormat format) -> NSUInteger {
            switch (format) {
                case MTLPixelFormatA8Unorm:
                case MTLPixelFormatR8Unorm: case MTLPixelFormatR8Snorm:
                case MTLPixelFormatR8Uint: case MTLPixelFormatR8Sint:
                    return 1;
                case MTLPixelFormatRG8Unorm: case MTLPixelFormatRG8Snorm:
                case MTLPixelFormatRG8Uint: case MTLPixelFormatRG8Sint:
                case MTLPixelFormatR16Unorm: case MTLPixelFormatR16Snorm:
                case MTLPixelFormatR16Uint: case MTLPixelFormatR16Sint:
                case MTLPixelFormatR16Float:
                    return 2;
                case MTLPixelFormatRGBA8Unorm: case MTLPixelFormatRGBA8Unorm_sRGB:
                case MTLPixelFormatRGBA8Snorm: case MTLPixelFormatRGBA8Uint:
                case MTLPixelFormatRGBA8Sint: case MTLPixelFormatBGRA8Unorm:
                case MTLPixelFormatBGRA8Unorm_sRGB:
                case MTLPixelFormatRG16Unorm: case MTLPixelFormatRG16Snorm:
                case MTLPixelFormatRG16Uint: case MTLPixelFormatRG16Sint:
                case MTLPixelFormatRG16Float:
                case MTLPixelFormatR32Uint: case MTLPixelFormatR32Sint:
                case MTLPixelFormatR32Float:
                case MTLPixelFormatRGB10A2Unorm: case MTLPixelFormatRGB10A2Uint:
                case MTLPixelFormatRG11B10Float:
                    return 4;
                case MTLPixelFormatRGBA16Unorm: case MTLPixelFormatRGBA16Snorm:
                case MTLPixelFormatRGBA16Uint: case MTLPixelFormatRGBA16Sint:
                case MTLPixelFormatRGBA16Float:
                case MTLPixelFormatRG32Uint: case MTLPixelFormatRG32Sint:
                case MTLPixelFormatRG32Float:
                    return 8;
                case MTLPixelFormatRGBA32Uint: case MTLPixelFormatRGBA32Sint:
                case MTLPixelFormatRGBA32Float:
                    return 16;
                default:
                    return 0;
            }
        };
        // An emulated image keeps each layer as K slices of the device's
        // count; a copy between two of one layout moves every slice of each
        // layer it copies.
        sample_emulation::ImageLayout srcEmulated;
        sample_emulation::ImageLayout dstEmulated;
        const bool srcIsEmulated = sample_emulation::imageLayout(
            (__bridge void*)srcMs, &srcEmulated);
        const bool dstIsEmulated = sample_emulation::imageLayout(
            (__bridge void*)dstMs, &dstEmulated);
        const NSUInteger slicesPerLayer =
            srcIsEmulated ? srcEmulated.layers : 1u;
        const bool gpuCopy =
            srcMs != nil && dstMs != nil && impl_->device != nil &&
            srcMs.sampleCount > 1 && srcMs.sampleCount == dstMs.sampleCount &&
            srcMs.textureType == dstMs.textureType &&
            !srcMs.framebufferOnly && !dstMs.framebufferOnly &&
            texelBytes(srcMs.pixelFormat) != 0 &&
            texelBytes(srcMs.pixelFormat) == texelBytes(dstMs.pixelFormat) &&
            srcIsEmulated == dstIsEmulated &&
            (!srcIsEmulated || srcEmulated.layers == dstEmulated.layers);
        if (gpuCopy) {
            auto levelShape = [](const GLTextureObject& texture, GLsizei& width,
                                 GLsizei& height, GLsizei& layers,
                                 bool& rowsFlipped) {
                width = texture.desc.width;
                height = texture.desc.height;
                layers = texture.target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY
                    ? std::max<GLsizei>(texture.desc.depth, 1)
                    : 1;
                rowsFlipped = false;
                const auto level = texture.levels.find(0);
                if (level != texture.levels.end() && level->second.defined) {
                    width = level->second.desc.width;
                    height = level->second.desc.height;
                    rowsFlipped = level->second.framebufferYFlipped;
                }
            };
            GLsizei srcW = 0, srcH = 0, srcLayers = 1;
            GLsizei dstW = 0, dstH = 0, dstLayers = 1;
            bool srcRowsFlipped = false, dstRowsFlipped = false;
            levelShape(*msSrc, srcW, srcH, srcLayers, srcRowsFlipped);
            levelShape(*msDst, dstW, dstH, dstLayers, dstRowsFlipped);
            // A view names the layers it views, its layer 0 its storage's
            // layer layerBase.
            if (srcOp.viewLayers > 0) {
                srcLayers = srcOp.viewLayers;
            }
            if (dstOp.viewLayers > 0) {
                dstLayers = dstOp.viewLayers;
            }
            auto outside = [](GLint offset, GLsizei extent, GLsizei size) {
                return offset < 0 ||
                    static_cast<std::int64_t>(offset) + extent > size;
            };
            // GL 4.6 core section 18.3.2: a region outside either image is
            // INVALID_VALUE (the route below makes the same checks).
            if (outside(srcX, srcWidth, srcW) || outside(srcY, srcHeight, srcH) ||
                outside(srcZ, srcDepth, srcLayers) ||
                outside(dstX, srcWidth, dstW) || outside(dstY, srcHeight, dstH) ||
                outside(dstZ, srcDepth, dstLayers)) {
                pushError(GL_INVALID_VALUE);
                return false;
            }
            // From here the layers are the storage's: a view's layer z is
            // its storage's layer layerBase + z.
            srcZ += srcOp.layerBase;
            dstZ += dstOp.layerBase;
            impl_->prepareLazyFboCanonicalClearForTextureGpuWrite(
                dstOp.storageName, "copy-image-sub-data");
            // Every command recorded before the copy is submitted first, so
            // the copy reads what earlier draws wrote and earlier reads of
            // the destination see it unchanged.
            if (impl_->frameGraph != nullptr) {
                (void)impl_->frameGraph->commitRecordedWork();
            }
            auto lease =
                impl_->makeCommandBuffer(AppGLCommandReason::CopyImageBlit);
            id<MTLCommandBuffer> copyCommands = lease.get();
            if (copyCommands == nil) {
                pushError(GL_OUT_OF_MEMORY);
                return false;
            }
            // The row of the Metal texture that holds GL row `row` of a
            // level of `height` rows.
            auto metalRow = [](bool rowsFlipped, GLsizei height, GLint row) {
                return static_cast<NSUInteger>(rowsFlipped ? height - 1 - row : row);
            };
            // GL rows [fromY, fromY + srcHeight) of a layer of `from` into GL
            // rows [toY, toY + srcHeight) of a layer of `to`.
            auto copyRows = [&](id<MTLBlitCommandEncoder> blit,
                                id<MTLTexture> from, bool fromFlipped,
                                GLsizei fromHeight, GLint fromX, GLint fromY,
                                NSUInteger fromSlice, id<MTLTexture> to,
                                bool toFlipped, GLsizei toHeight, GLint toX,
                                GLint toY, NSUInteger toSlice) {
                if (fromFlipped == toFlipped) {
                    const GLint fromFirst =
                        fromFlipped ? fromHeight - fromY - srcHeight : fromY;
                    const GLint toFirst =
                        toFlipped ? toHeight - toY - srcHeight : toY;
                    [blit copyFromTexture:from
                              sourceSlice:fromSlice
                              sourceLevel:0
                             sourceOrigin:MTLOriginMake(
                                 static_cast<NSUInteger>(fromX),
                                 static_cast<NSUInteger>(fromFirst), 0)
                               sourceSize:MTLSizeMake(
                                 static_cast<NSUInteger>(srcWidth),
                                 static_cast<NSUInteger>(srcHeight), 1)
                                toTexture:to
                         destinationSlice:toSlice
                         destinationLevel:0
                        destinationOrigin:MTLOriginMake(
                                 static_cast<NSUInteger>(toX),
                                 static_cast<NSUInteger>(toFirst), 0)];
                    return;
                }
                for (GLsizei row = 0; row < srcHeight; ++row) {
                    [blit copyFromTexture:from
                              sourceSlice:fromSlice
                              sourceLevel:0
                             sourceOrigin:MTLOriginMake(
                                 static_cast<NSUInteger>(fromX),
                                 metalRow(fromFlipped, fromHeight, fromY + row), 0)
                               sourceSize:MTLSizeMake(
                                 static_cast<NSUInteger>(srcWidth), 1, 1)
                                toTexture:to
                         destinationSlice:toSlice
                         destinationLevel:0
                        destinationOrigin:MTLOriginMake(
                                 static_cast<NSUInteger>(toX),
                                 metalRow(toFlipped, toHeight, toY + row), 0)];
                }
            };
            id<MTLTexture> staging = nil;
            id<MTLTexture> stagingView = nil;
            if (srcMs.pixelFormat != dstMs.pixelFormat) {
                MTLTextureDescriptor* stagingDesc = [[MTLTextureDescriptor alloc] init];
                ScopedOwnedMetalObject stagingDescRelease(stagingDesc);
                stagingDesc.textureType = srcDepth > 1 || slicesPerLayer > 1
                    ? MTLTextureType2DMultisampleArray
                    : MTLTextureType2DMultisample;
                stagingDesc.pixelFormat = srcMs.pixelFormat;
                stagingDesc.width = static_cast<NSUInteger>(srcWidth);
                stagingDesc.height = static_cast<NSUInteger>(srcHeight);
                stagingDesc.depth = 1;
                stagingDesc.arrayLength =
                    static_cast<NSUInteger>(std::max<GLsizei>(srcDepth, 1)) *
                    slicesPerLayer;
                stagingDesc.mipmapLevelCount = 1;
                stagingDesc.sampleCount = srcMs.sampleCount;
                stagingDesc.storageMode = MTLStorageModePrivate;
                stagingDesc.usage = MTLTextureUsageRenderTarget |
                                    MTLTextureUsageShaderRead |
                                    MTLTextureUsagePixelFormatView;
                staging = [impl_->device newTextureWithDescriptor:stagingDesc];
                if (staging != nil) {
                    stagingView =
                        [staging newTextureViewWithPixelFormat:dstMs.pixelFormat];
                }
            }
            ScopedOwnedMetalObject stagingRelease(staging);
            ScopedOwnedMetalObject stagingViewRelease(stagingView);
            if (srcMs.pixelFormat != dstMs.pixelFormat && stagingView == nil) {
                pushError(GL_OUT_OF_MEMORY);
                return false;
            }
            // Slice k of layer z of the region, a layer of K slices for an
            // emulated image (one otherwise).
            auto regionSlice = [&](GLint layer, NSUInteger k) {
                return static_cast<NSUInteger>(layer) * slicesPerLayer + k;
            };
            if (stagingView == nil) {
                id<MTLBlitCommandEncoder> blit = [copyCommands blitCommandEncoder];
                for (GLsizei z = 0; z < srcDepth; ++z) {
                    for (NSUInteger k = 0; k < slicesPerLayer; ++k) {
                        copyRows(blit, srcMs, srcRowsFlipped, srcH, srcX, srcY,
                                 regionSlice(srcZ + z, k), dstMs,
                                 dstRowsFlipped, dstH, dstX, dstY,
                                 regionSlice(dstZ + z, k));
                    }
                }
                [blit endEncoding];
            } else {
                // The staging texture keeps the region's rows in GL order.
                id<MTLBlitCommandEncoder> into = [copyCommands blitCommandEncoder];
                for (GLsizei z = 0; z < srcDepth; ++z) {
                    for (NSUInteger k = 0; k < slicesPerLayer; ++k) {
                        copyRows(into, srcMs, srcRowsFlipped, srcH, srcX, srcY,
                                 regionSlice(srcZ + z, k), staging,
                                 false, srcHeight, 0, 0,
                                 regionSlice(z, k));
                    }
                }
                [into endEncoding];
                id<MTLBlitCommandEncoder> out = [copyCommands blitCommandEncoder];
                for (GLsizei z = 0; z < srcDepth; ++z) {
                    for (NSUInteger k = 0; k < slicesPerLayer; ++k) {
                        copyRows(out, stagingView, false, srcHeight, 0, 0,
                                 regionSlice(z, k), dstMs, dstRowsFlipped,
                                 dstH, dstX, dstY,
                                 regionSlice(dstZ + z, k));
                    }
                }
                [out endEncoding];
            }
            if (dstIsEmulated) {
                sample_emulation::noteImageWritten((__bridge void*)dstMs);
                sample_emulation::traceRoute(
                    "copy-image", (__bridge void*)dstMs,
                    static_cast<std::uint32_t>(regionSlice(dstZ, 0)),
                    static_cast<std::uint32_t>(srcDepth) *
                        static_cast<std::uint32_t>(slicesPerLayer));
            }
            lease.commitAndWait(AppGLCommandReason::CopyImageBlit);
            impl_->finishLazyFboCanonicalClearTextureGpuWrite(
                dstOp.storageName, "copy-image-sub-data");
            msDst->colorShadowBehindMetal = true;
            msDst->colorShadowAuthoritative = false;
            impl_->markGpuResourceWrites({
                {Impl::GpuResourceAccess::Kind::Texture,
                 dstOp.storageName,
                 kProducerCopyWrite}
            });
            return true;
        }
    }

    // A copy with a compressed side moves blocks (GL 4.6 section 18.3.2:
    // "This copy does not perform on-the-fly compression or
    // decompression"): a block of a compressed image is one texel of an
    // uncompressed image, or one block of another compressed image. The
    // blocks of a level are its compressed data, rows of blocks layer
    // after layer, which the compressed uploads write and the compressed
    // readbacks return. Copies take this route when every compressed
    // side is a two-dimensional, two-dimensional array or cube-map array
    // texture, viewed or not, and neither side is a depth or stencil
    // format; any other copy keeps the route below unchanged.
    auto copiesBlocksOf = [](GLenum target) {
        return target == GL_TEXTURE_2D || target == GL_TEXTURE_2D_ARRAY ||
               target == GL_TEXTURE_CUBE_MAP_ARRAY;
    };
    auto storageTargetOf = [&](GLuint name) -> GLenum {
        const GLTextureObject* tex = impl_->objects->textures().get(name);
        for (int hops = 0;
             tex != nullptr && tex->viewSourceTexture != 0 && hops < 32;
             ++hops) {
            tex = impl_->objects->textures().get(tex->viewSourceTexture);
        }
        if (tex == nullptr) {
            return 0;
        }
        return tex->target != 0 ? tex->target : tex->desc.target;
    };
    const bool copyBlocks =
        (srcIsCompressed || dstIsCompressed) &&
        (!srcIsCompressed ||
         (srcIsTex && copiesBlocksOf(srcTarget) &&
          copiesBlocksOf(storageTargetOf(srcName)))) &&
        (!dstIsCompressed ||
         (dstIsTex && copiesBlocksOf(dstTarget) &&
          copiesBlocksOf(storageTargetOf(dstName)))) &&
        isColorFormat(srcInternal) && isColorFormat(dstInternal);
    auto levelBlockBytes = [](const GLTextureImageLevel& image,
                              const CompressedBlockInfo& block) -> std::size_t {
        const std::size_t width =
            static_cast<std::size_t>(std::max<GLsizei>(image.desc.width, 1));
        const std::size_t height =
            static_cast<std::size_t>(std::max<GLsizei>(image.desc.height, 1));
        const std::size_t layers =
            static_cast<std::size_t>(std::max<GLsizei>(image.desc.depth, 1));
        return (width + block.width - 1) / block.width *
               ((height + block.height - 1) / block.height) *
               block.bytes * layers;
    };
    std::vector<std::uint8_t> srcBlockScratch;

    impl_->drainPendingGpuProducers({
        {srcIsTex ? Impl::GpuResourceAccess::Kind::Texture
                  : Impl::GpuResourceAccess::Kind::Renderbuffer,
         srcName,
         kProducerAll}
    });

    // GL 4.6 section 18.3.2 copies the texel data the images hold, and
    // section 2.1 completes every earlier command first. The copy below
    // reads the source's CPU copies and writes the destination's, and the
    // destination's Metal texture is then made again from its CPU copies;
    // a level that a draw, an image store, a resolve or a clear wrote on
    // the GPU holds its texels in the Metal texture alone. So the levels
    // of both textures are read back from Metal first: the source's, so
    // that the copy reads what the GPU wrote; the destination's, so that
    // its texels outside the copied region keep what the GPU wrote.
    auto refreshCopyOperandFromMetal = [&](GLuint name) {
        GLTextureObject* storage = impl_->objects->textures().get(name);
        for (int hops = 0;
             storage != nullptr && storage->viewSourceTexture != 0 &&
             hops < 32;
             ++hops) {
            storage =
                impl_->objects->textures().get(storage->viewSourceTexture);
        }
        if (storage != nullptr) {
            (void)impl_->refreshTextureColorShadowsFromMetal(*storage);
        }
    };
    if (srcIsTex) {
        refreshCopyOperandFromMetal(srcName);
    }
    if (dstIsTex) {
        refreshCopyOperandFromMetal(dstName);
    }

    // -----------------------------------------------------------------------
    // Resolve source image shadow buffer, dimensions, and bytes-per-pixel.
    // -----------------------------------------------------------------------
    const std::uint8_t* srcPixels = nullptr;
    GLsizei srcImgW = 0, srcImgH = 0, srcImgD = 1;
    std::size_t srcBpp = 4; // RGBA8 default
    const bool srcCubeMap = srcIsTex && srcTarget == GL_TEXTURE_CUBE_MAP;
    const bool dstCubeMap = dstIsTex && dstTarget == GL_TEXTURE_CUBE_MAP;
    struct CopyImageTextureOperand {
        GLTextureObject* apiTexture = nullptr;
        GLTextureObject* storageTexture = nullptr;
        GLuint storageName = 0;
        GLint storageLevel = 0;
        GLint storageLayerBase = 0;
        GLsizei viewLayerCount = 0;
        bool throughView = false;
        bool valid = false;
    };
    auto resolveCopyImageTextureOperand =
        [&](GLuint name, GLint apiLevel) -> CopyImageTextureOperand {
            CopyImageTextureOperand operand;
            GLTextureObject* apiTexture = impl_->objects->textures().get(name);
            if (apiTexture == nullptr || apiLevel < 0) {
                return operand;
            }
            operand.apiTexture = apiTexture;
            operand.storageTexture = apiTexture;
            operand.storageName = name;
            operand.storageLevel = apiLevel;
            operand.storageLayerBase = 0;
            operand.viewLayerCount = std::max<GLsizei>(
                apiTexture->desc.layers > 0 ? apiTexture->desc.layers : 1,
                1);
            operand.valid = true;

            if (apiTexture->viewSourceTexture == 0) {
                return operand;
            }

            const GLsizei viewLevelCount = std::max<GLsizei>(
                apiTexture->viewNumLevels > 0 ? apiTexture->viewNumLevels
                                              : apiTexture->desc.levels,
                1);
            if (apiLevel >= viewLevelCount) {
                operand.valid = false;
                return operand;
            }

            GLuint rootName = apiTexture->viewSourceTexture;
            GLTextureObject* rootTexture = impl_->objects->textures().get(rootName);
            for (int hops = 0;
                 rootTexture != nullptr && rootTexture->viewSourceTexture != 0 &&
                 hops < 32;
                 ++hops) {
                rootName = rootTexture->viewSourceTexture;
                rootTexture = impl_->objects->textures().get(rootName);
            }
            if (rootTexture == nullptr || rootTexture->viewSourceTexture != 0) {
                operand.valid = false;
                return operand;
            }

            operand.storageTexture = rootTexture;
            operand.storageName = rootName;
            operand.storageLevel =
                std::max<GLint>(apiTexture->viewMinLevel, 0) + apiLevel;
            operand.storageLayerBase =
                std::max<GLint>(apiTexture->viewMinLayer, 0);
            operand.viewLayerCount = std::max<GLsizei>(
                apiTexture->viewNumLayers > 0 ? apiTexture->viewNumLayers
                                              : apiTexture->desc.layers,
                1);
            operand.throughView = true;
            return operand;
        };
    auto copyImageTargetHasLayerAxis = [](GLenum target) {
        switch (target) {
            case GL_TEXTURE_1D_ARRAY:
            case GL_TEXTURE_2D_ARRAY:
            case GL_TEXTURE_2D_MULTISAMPLE_ARRAY:
            case GL_TEXTURE_3D:
            case GL_TEXTURE_CUBE_MAP:
            case GL_TEXTURE_CUBE_MAP_ARRAY:
                return true;
            default:
                return false;
        }
    };
    auto textureLevelForCopyLayer = [](GLTextureObject* tex,
                                       GLenum target,
                                       GLint level,
                                       GLint z) -> GLTextureImageLevel* {
        if (tex == nullptr) {
            return nullptr;
        }
        if (target == GL_TEXTURE_CUBE_MAP) {
            if (z < 0 || z >= 6) {
                return nullptr;
            }
            auto& faceLevels = tex->cubeFaceLevels[static_cast<std::size_t>(z)];
            auto faceIt = faceLevels.find(level);
            if (faceIt != faceLevels.end() && faceIt->second.defined) {
                return &faceIt->second;
            }
        }
        auto it = tex->levels.find(level);
        if (it != tex->levels.end() && it->second.defined) {
            return &it->second;
        }
        return nullptr;
    };
    auto copyImageSourceNeedsCanonicalRGBA8 = [](const GLTextureImageLevel& image) {
        switch (image.desc.sourceFormat) {
            case GL_BGR:
            case GL_BGRA:
            case GL_BGR_INTEGER:
            case GL_BGRA_INTEGER:
                return !image.rgba8.empty();
            default:
                return false;
        }
    };
    auto selectTextureReadPixels = [&](const GLTextureImageLevel& image,
                                       const std::uint8_t*& pixels,
                                       std::size_t& bpp) -> bool {
        if (copyImageSourceNeedsCanonicalRGBA8(image)) {
            pixels = image.rgba8.data();
            bpp = 4;
            return true;
        }
        if (image.nativeBpp > 0 && !image.nativeData.empty()) {
            pixels = image.nativeData.data();
            bpp = image.nativeBpp;
            return true;
        }
        if (!image.rgba8.empty()) {
            pixels = image.rgba8.data();
            bpp = 4;
            return true;
        }
        return false;
    };
    auto selectTextureWritePixels = [](GLTextureImageLevel& image,
                                       std::uint8_t*& pixels,
                                       std::size_t& bpp) -> bool {
        if (image.nativeBpp > 0 && !image.nativeData.empty()) {
            pixels = image.nativeData.data();
            bpp = image.nativeBpp;
            return true;
        }
        const std::size_t totalPixels =
            static_cast<std::size_t>(std::max<GLsizei>(image.desc.width, 1)) *
            static_cast<std::size_t>(std::max<GLsizei>(image.desc.height, 1)) *
            static_cast<std::size_t>(std::max<GLsizei>(image.desc.depth, 1));
        if (image.rgba8.size() < totalPixels * 4u) {
            image.rgba8.resize(totalPixels * 4u, 0);
        }
        pixels = image.rgba8.data();
        bpp = 4;
        return true;
    };

    GLTextureObject* srcTex = nullptr;
    CopyImageTextureOperand srcOperand;
    bool srcFramebufferYFlipped = false;
    if (srcIsTex) {
        srcOperand = resolveCopyImageTextureOperand(srcName, srcLevel);
        srcTex = srcOperand.storageTexture;
        if (!srcOperand.valid || srcTex == nullptr) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
        const GLint srcStorageLevel = srcOperand.storageLevel;
        const GLint srcStorageZBase = srcOperand.throughView
            ? srcOperand.storageLayerBase : 0;
        auto it = srcTex->levels.find(srcStorageLevel);
        if (it == srcTex->levels.end() || !it->second.defined) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
        GLTextureImageLevel* srcImgPtr = &it->second;
        if (srcCubeMap && srcZ >= 0 && srcZ < 6) {
            const GLint srcStorageZ = srcStorageZBase + srcZ;
            if (GLTextureImageLevel* faceImg =
                    textureLevelForCopyLayer(
                        srcTex, srcTarget, srcStorageLevel, srcStorageZ)) {
                srcImgPtr = faceImg;
            }
        }
        if (srcTex->desc.internalFormat == GL_DEPTH_COMPONENT32F &&
            !srcTex->depthStencilShadowAuthoritative) {
            (void)impl_->syncDepth32FTextureLevelNativeFromMetal(
                *srcTex, srcStorageLevel);
        }
        if (!impl_->materializeTextureMipShadowFromMetal(
                *srcTex,
                srcStorageLevel,
                Impl::TextureMipShadowMaterializeConsumer::CopyImageSubData)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        const GLTextureImageLevel& srcImg = *srcImgPtr;
        srcFramebufferYFlipped = srcImg.framebufferYFlipped;
        srcImgW = srcImg.desc.width;
        srcImgH = srcImg.desc.height;
        srcImgD = srcCubeMap ? 6 : srcImg.desc.depth;
        if (srcOperand.throughView) {
            srcImgD = copyImageTargetHasLayerAxis(srcTarget)
                ? std::max<GLsizei>(srcOperand.viewLayerCount, 1)
                : 1;
        }
        // Per GL 4.6 §18.2.3 Table 18.1 — copyImageSubData per-target axis
        // mapping. For TEXTURE_1D_ARRAY, the second axis (srcY/dstY) is the
        // layer index (0..layers-1) while the height dimension proper is
        // always 1. CTS copy_image.exceeding_boundaries plants Y=14 on a
        // 16-wide × 6-layer 1D-array and expects INVALID_VALUE because
        // 14+1 > 6. Re-route the Y-axis bound to the layer count for
        // 1D_ARRAY so the bounds check fires on layer overflow.
        //
        // The layer count is read as a 4-way max, NOT from `desc.depth`:
        // no allocator ever stores a 1D_ARRAY's layer count in `depth`.
        // texStorage (GLContextTextureCore.inc.mm:2442) and texImage
        // (:575) both restrict `depth` to {3D, 2D_ARRAY, CUBE_MAP_ARRAY},
        // and SparseTextureAlloc.mm:426 omits 1D_ARRAY from its switch and
        // falls through to 1. The count lands in `layers` (:2452, :585) or
        // in `height` depending on entry point, so the union over both
        // fields on both objects is the only expression correct for all
        // three allocators. Reading `depth` collapsed the bound to its
        // default of 1 and rejected every multi-layer 1D_ARRAY copy.
        //
        // This bound is NOT validation-only: srcImgH/dstImgH also drive
        // the rgba8 allocation (:631) and the byte strides (:757, :806),
        // so a bound of 1 under-allocates by the layer factor. The value
        // must be correct here, at the override, not patched at the checks.
        if (srcTarget == GL_TEXTURE_1D_ARRAY) {
            const GLsizei srcLayerCount = srcOperand.throughView
                ? std::max<GLsizei>(srcOperand.viewLayerCount, 1)
                : std::max<GLsizei>(
                      std::max<GLsizei>(srcTex->desc.height, srcTex->desc.layers),
                      std::max<GLsizei>(srcImg.desc.height, srcImg.desc.layers));
            // ⛔ srcImgH IS DELIBERATELY LEFT AT THE COLLAPSED VALUE. It is not
            // only the Y bound — it is the SLICE STRIDE HEIGHT (:794 srcSliceBytes
            // = srcRowBytes * srcImgH, and :843 on the bpp-mismatch path). A
            // 1D_ARRAY's true texel height is 1, so the stride must stay 1;
            // setting it to the layer count multiplies every slice offset by N
            // and walks off the end of the buffer. The layer count belongs on
            // the Z axis alone.
            srcImgH = std::max<GLsizei>(srcTex->desc.depth, srcImg.desc.depth);
            // The Z axis is the PRIMARY layer axis for array targets — see the
            // bounds-check comment below, which states that *_ARRAY targets
            // place layers on Z and treats the layer-on-Y case as additional.
            // `srcImgD` was left reading raw `desc.depth`, which is 1 for every
            // 1D_ARRAY by the allocator argument above, so every copy touching
            // a layer beyond 0 was rejected on `srcZ + srcDepth > srcImgD`.
            srcImgD = srcLayerCount;
        }
        // Prefer native data if available, else fall back to rgba8. BGR/BGRA
        // external upload formats are the exception: native/raw shadows can
        // still carry upload byte order, while CopyImageSubData copies texture
        // image values. Use the canonical RGBA8 shadow for those sources so
        // format-swizzle copies preserve logical component order.
        if (copyImageSourceNeedsCanonicalRGBA8(srcImg)) {
            srcPixels = srcImg.rgba8.data();
            srcBpp = 4;
        } else if (srcImg.nativeBpp > 0 && !srcImg.nativeData.empty()) {
            srcPixels = srcImg.nativeData.data();
            srcBpp = srcImg.nativeBpp;
        } else if (!srcImg.rgba8.empty()) {
            srcPixels = srcImg.rgba8.data();
            srcBpp = 4;
        }
        // A compressed source is read as its blocks. A level that never
        // received any is read as zero blocks.
        if (copyBlocks && srcIsCompressed) {
            const std::size_t blockBytes = levelBlockBytes(srcImg, srcBlock);
            if (srcImg.compressedData.size() >= blockBytes) {
                srcPixels = srcImg.compressedData.data();
            } else {
                srcBlockScratch.assign(blockBytes, 0);
                if (!srcImg.compressedData.empty()) {
                    std::memcpy(srcBlockScratch.data(),
                                srcImg.compressedData.data(),
                                srcImg.compressedData.size());
                }
                srcPixels = srcBlockScratch.data();
            }
            srcBpp = srcBlock.bytes;
        }
    } else {
        GLRenderbufferObject* srcRB = impl_->objects->renderbuffers().get(srcName);
        if (!srcRB || !srcRB->storageDefined) { pushError(GL_INVALID_VALUE); return false; }
        impl_->materializeRenderbufferRGBA8Clear(*srcRB);
        srcImgW = srcRB->width;
        srcImgH = srcRB->height;
        srcImgD = 1;
        // CKPT117 (Sprint 11 Phase 1 1a): prefer RB.nativeData over rgba8
        // when the RB has a native-precision shadow allocated (non-RGBA8
        // internal formats per replaceRenderbufferStorage). This unblocks
        // the rgb10/rgb32f RB-source residual classes from CKPT109 + the
        // copy_image.smoke_test RGBA32UI 16-bpp case (smoke_test from 1c
        // residual).
        if (srcRB->nativeBpp > 0 && !srcRB->nativeData.empty()) {
            srcPixels = srcRB->nativeData.data();
            srcBpp = srcRB->nativeBpp;
        } else if (!srcRB->rgba8.empty()) {
            srcPixels = srcRB->rgba8.data();
            srcBpp = 4;
        }
    }

    if (srcPixels == nullptr) {
        // Source has no CPU-side shadow data — nothing to copy.
        return true;
    }

    // Bounds check source region. CKPT116 (Sprint 11 Phase 1 1c): include
    // the depth/layer axis (srcZ + srcDepth > srcImgD) — 3D textures and
    // *_ARRAY targets place layers on the Z axis. CTS copy_image.
    // exceeding_boundaries also exercises the 1D_ARRAY layer-on-Y case
    // (handled via srcImgH re-route above).
    if (srcX < 0 || srcY < 0 || srcZ < 0 ||
        srcX + srcWidth > srcImgW || srcY + srcHeight > srcImgH ||
        srcZ + srcDepth > srcImgD) {
        pushError(GL_INVALID_VALUE);
        return false;
    }

    // -----------------------------------------------------------------------
    // Resolve destination image shadow buffer.
    // -----------------------------------------------------------------------
    std::uint8_t* dstPixels = nullptr;
    GLsizei dstImgW = 0, dstImgH = 0, dstImgD = 1;
    std::size_t dstBpp = 4;

    // We need a writable pointer and the ability to invalidate the Metal texture.
    GLTextureObject* dstTex = nullptr;
    GLRenderbufferObject* dstRB = nullptr;
    bool dstRbShadowWasFullyValid = false;
    GLTextureImageLevel* dstImg = nullptr;
    CopyImageTextureOperand dstOperand;
    // The destination level whose native copy (nativeData) the copy below
    // writes, and that copy's Metal layout. The level's RGBA8 copy takes
    // the same texels as they are copied: reading the level as a colour
    // attachment and blitting from it take the RGBA8 copy while the
    // level's Metal texture is released (GL 4.6 section 18.3.2: the
    // destination region receives the source's texels).
    GLTextureImageLevel* dstNativeCopy = nullptr;
    MTLPixelFormat dstNativeFormat = MTLPixelFormatInvalid;

    if (dstIsTex) {
        dstOperand = resolveCopyImageTextureOperand(dstName, dstLevel);
        dstTex = dstOperand.storageTexture;
        if (!dstOperand.valid || dstTex == nullptr) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
        const GLint dstStorageLevel = dstOperand.storageLevel;
        const GLint dstStorageZBase = dstOperand.throughView
            ? dstOperand.storageLayerBase : 0;
        auto it = dstTex->levels.find(dstStorageLevel);
        if (it == dstTex->levels.end()) {
            // Level not defined — create it on the fly with same dims as source.
            GLTextureImageLevel newLevel;
            newLevel.desc.width = srcImgW;
            newLevel.desc.height = srcImgH;
            newLevel.desc.depth = 1;
            newLevel.defined = true;
            auto ins = dstTex->levels.emplace(dstStorageLevel, std::move(newLevel));
            it = ins.first;
        }
        dstImg = &it->second;
        if (!dstImg->defined) {
            // Allocate matching storage if level was created by texStorage but not yet texImage'd.
            dstImg->defined = true;
        }
        if (dstCubeMap && dstZ >= 0 && dstZ < 6) {
            const GLint dstStorageZ = dstStorageZBase + dstZ;
            if (dstStorageZ < 0 || dstStorageZ >= 6) {
                pushError(GL_INVALID_VALUE);
                return false;
            }
            auto& faceLevels =
                dstTex->cubeFaceLevels[static_cast<std::size_t>(dstStorageZ)];
            auto [faceIt, _inserted] =
                faceLevels.try_emplace(dstStorageLevel, *dstImg);
            if (!faceIt->second.defined) {
                faceIt->second.defined = true;
            }
            dstImg = &faceIt->second;
        }
        if (!impl_->materializeTextureMipShadowFromMetal(
                *dstTex,
                dstStorageLevel,
                Impl::TextureMipShadowMaterializeConsumer::CopyImageSubData)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        dstImg->generatedMipLevel = false;
        dstImgW = dstImg->desc.width;
        dstImgH = dstImg->desc.height;
        dstImgD = dstCubeMap ? 6 : dstImg->desc.depth;
        if (dstOperand.throughView) {
            dstImgD = copyImageTargetHasLayerAxis(dstTarget)
                ? std::max<GLsizei>(dstOperand.viewLayerCount, 1)
                : 1;
        }
        // CKPT116: 1D_ARRAY layer-count-on-Y axis (mirror src logic).
        // 4-way max over {height, layers} on both objects — see the src-side
        // comment above for why `desc.depth` is never the 1D_ARRAY layer
        // count, and why this value must be right here rather than at the
        // bounds checks: it feeds the totalPixels allocation immediately
        // below (:631) as well as the byte strides.
        if (dstTarget == GL_TEXTURE_1D_ARRAY) {
            const GLsizei dstLayerCount = dstOperand.throughView
                ? std::max<GLsizei>(dstOperand.viewLayerCount, 1)
                : std::max<GLsizei>(
                      std::max<GLsizei>(dstTex->desc.height, dstTex->desc.layers),
                      std::max<GLsizei>(dstImg->desc.height, dstImg->desc.layers));
            // ⛔ See the src-side note: dstImgH is the SLICE STRIDE HEIGHT and
            // must stay 1 for a 1D_ARRAY.
            dstImgH = std::max<GLsizei>(dstTex->desc.depth, dstImg->desc.depth);
            // Mirror of the src-side Z-axis correction — see there. Note this
            // runs BEFORE the totalPixels allocation immediately below, so the
            // destination buffer is sized from the corrected layer count rather
            // than from the collapsed default of 1.
            dstImgD = dstLayerCount;
        }

        // Ensure the destination rgba8 buffer is large enough.
        //
        // For a 1D_ARRAY the layer count is on the Z axis and `dstImgH` is the
        // PER-LAYER row count (1), so `dstImgW * dstImgH` sizes a single layer.
        // A level that already existed was allocated W x N by texStorage/texImage
        // and the resize below only grows, so that case is unaffected. But a level
        // created on the fly above starts at W x 1 x 1, and with the Z bound now
        // admitting layers up to N the slice loop would write (dstZ + z) * rowBytes
        // past the end of it. Size by the layer extent so the buffer covers every
        // slice the bounds check now permits.
        const std::size_t dstLayerExtent =
            (dstTarget == GL_TEXTURE_1D_ARRAY)
                ? static_cast<std::size_t>(dstImgD)
                : static_cast<std::size_t>(dstImgH);
        const std::size_t totalPixels =
            static_cast<std::size_t>(dstImgW) * dstLayerExtent;
        if (copyBlocks && dstIsCompressed) {
            // The copied blocks land in the level's compressed data.
            const std::size_t blockBytes = levelBlockBytes(*dstImg, dstBlock);
            if (dstImg->compressedData.size() < blockBytes) {
                dstImg->compressedData.resize(blockBytes, 0);
            }
            dstPixels = dstImg->compressedData.data();
            dstBpp = dstBlock.bytes;
        } else if (dstImg->nativeBpp > 0 && !dstImg->nativeData.empty()) {
            dstPixels = dstImg->nativeData.data();
            dstBpp = dstImg->nativeBpp;
            dstNativeCopy = dstImg;
            dstNativeFormat = metalTextureImageFormat(
                dstImg->desc.internalFormat != 0
                    ? dstImg->desc.internalFormat
                    : dstTex->desc.internalFormat);
        } else {
            if (dstImg->rgba8.size() < totalPixels * 4) {
                dstImg->rgba8.resize(totalPixels * 4, 0);
            }
            dstPixels = dstImg->rgba8.data();
            dstBpp = 4;
        }
    } else {
        dstRB = impl_->objects->renderbuffers().get(dstName);
        if (!dstRB || !dstRB->storageDefined) { pushError(GL_INVALID_VALUE); return false; }
        // P6: remember whether the whole shadow was valid BEFORE the copy —
        // the epilogue may grant shadow authority only in that case.
        dstRbShadowWasFullyValid = dstRB->colorShadowAuthoritative ||
                                   dstRB->rgba8ShadowClearPending;
        impl_->materializeRenderbufferRGBA8Clear(*dstRB);
        dstImgW = dstRB->width;
        dstImgH = dstRB->height;
        const std::size_t totalPixels = static_cast<std::size_t>(dstImgW) * dstImgH;
        // CKPT117: prefer RB.nativeData when allocated (non-RGBA8 internal
        // formats); fall back to rgba8 for RGBA8-mapped formats.
        if (dstRB->nativeBpp > 0 && !dstRB->nativeData.empty()) {
            dstPixels = dstRB->nativeData.data();
            dstBpp = dstRB->nativeBpp;
        } else {
            if (dstRB->rgba8.size() < totalPixels * 4) {
                dstRB->rgba8.resize(totalPixels * 4, 0);
            }
            dstPixels = dstRB->rgba8.data();
            dstBpp = 4;
        }
    }

    // Bounds check destination region. CKPT116: include the depth/layer
    // axis for 3D / *_ARRAY targets, matching the source-side bound at
    // line 30361+ above.
    // A copy that moves blocks has as many elements in the destination as
    // in the source: GL 4.6 section 18.3.2, "if only one of the source and
    // destination textures is compressed then the number of texels touched
    // in the compressed image will be a factor of the block size larger
    // than in the uncompressed image". An uncompressed destination takes
    // one texel per source block; a compressed one takes one block per
    // source texel or block, and its last blocks may extend past the
    // level's edge.
    GLsizei dstRegionW = srcWidth;
    GLsizei dstRegionH = srcHeight;
    GLsizei dstLimitW = dstImgW;
    GLsizei dstLimitH = dstImgH;
    if (copyBlocks) {
        const GLsizei srcBw = srcIsCompressed ? static_cast<GLsizei>(srcBlock.width) : 1;
        const GLsizei srcBh = srcIsCompressed ? static_cast<GLsizei>(srcBlock.height) : 1;
        const GLsizei dstBw = dstIsCompressed ? static_cast<GLsizei>(dstBlock.width) : 1;
        const GLsizei dstBh = dstIsCompressed ? static_cast<GLsizei>(dstBlock.height) : 1;
        dstRegionW = (srcWidth + srcBw - 1) / srcBw * dstBw;
        dstRegionH = (srcHeight + srcBh - 1) / srcBh * dstBh;
        dstLimitW = (dstImgW + dstBw - 1) / dstBw * dstBw;
        dstLimitH = (dstImgH + dstBh - 1) / dstBh * dstBh;
    }
    if (dstX < 0 || dstY < 0 || dstZ < 0 ||
        dstX + dstRegionW > dstLimitW || dstY + dstRegionH > dstLimitH ||
        dstZ + srcDepth > dstImgD) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // From here on a copy that moves blocks counts elements: blocks of a
    // compressed image, texels of an uncompressed one. The offsets, the
    // extent and the image sizes below are in those units.
    if (copyBlocks) {
        if (srcIsCompressed) {
            const GLsizei blockW = static_cast<GLsizei>(srcBlock.width);
            const GLsizei blockH = static_cast<GLsizei>(srcBlock.height);
            srcX /= blockW;
            srcY /= blockH;
            srcWidth = (srcWidth + blockW - 1) / blockW;
            srcHeight = (srcHeight + blockH - 1) / blockH;
            srcImgW = (srcImgW + blockW - 1) / blockW;
            srcImgH = (srcImgH + blockH - 1) / blockH;
        }
        if (dstIsCompressed) {
            const GLsizei blockW = static_cast<GLsizei>(dstBlock.width);
            const GLsizei blockH = static_cast<GLsizei>(dstBlock.height);
            dstX /= blockW;
            dstY /= blockH;
            dstImgW = (dstImgW + blockW - 1) / blockW;
            dstImgH = (dstImgH + blockH - 1) / blockH;
        }
        if (srcBpp != dstBpp) {
            // The uncompressed image's copy in memory does not hold texels
            // of the block's size, so there is nothing to copy from or into
            // it element by element.
            warnBypassOnce("copyImageSubData", dstName);
            return true;
        }
    }
    const GLint srcCopyZBase =
        (srcIsTex && srcOperand.throughView) ? srcOperand.storageLayerBase : 0;
    const GLint dstCopyZBase =
        (dstIsTex && dstOperand.throughView) ? dstOperand.storageLayerBase : 0;
    const GLint srcCopyLevel =
        (srcIsTex && srcOperand.valid) ? srcOperand.storageLevel : srcLevel;
    const GLint dstCopyLevel =
        (dstIsTex && dstOperand.valid) ? dstOperand.storageLevel : dstLevel;

    // -----------------------------------------------------------------------
    // Perform the pixel copy — row-by-row within each depth slice.
    // -----------------------------------------------------------------------
    // When bpp matches between source and destination, do a direct memcpy per row.
    // When bpp differs (e.g. native R8 → RGBA8), we need to convert; for now,
    // use the rgba8 path as the common denominator.
    // Effective row orientation of each operand's CPU shadow. Texture
    // levels carry it per level (framebufferYFlipped, set when an FBO render
    // produced the level); renderbuffers carry framebufferReadbackYFlip.
    // §18.3.2 makes CopyImageSubData a raw-memory copy, but our shadows
    // store FBO-produced levels bottom-up while readback un-flips them, so
    // the copy must index each operand in its own declared order or a copied
    // region lands vertically mirrored. Both lambdas are identity when the
    // operand is an ordinary uploaded texture.
    if (!srcIsTex) {
        if (GLRenderbufferObject* srcFlagRB =
                impl_->objects->renderbuffers().get(srcName)) {
            srcFramebufferYFlipped = srcFlagRB->framebufferReadbackYFlip;
        }
    }
    bool dstFramebufferYFlipped = false;
    bool dstRbTookNativeArm = false;
    if (dstRB != nullptr) {
        dstRbTookNativeArm =
            dstRB->nativeBpp > 0 && !dstRB->nativeData.empty();
    }
    if (dstImg != nullptr) {
        dstFramebufferYFlipped = dstImg->framebufferYFlipped;
    } else if (dstRB != nullptr) {
        dstFramebufferYFlipped = dstRB->framebufferReadbackYFlip;
    }
    auto srcRowIndex = [&](GLsizei imgH, GLsizei row) -> std::size_t {
        const GLint r = srcY + row;
        return static_cast<std::size_t>(
            srcFramebufferYFlipped ? (imgH - 1 - r) : r);
    };
    auto dstRowIndex = [&](GLsizei imgH, GLsizei row) -> std::size_t {
        const GLint r = dstY + row;
        return static_cast<std::size_t>(
            dstFramebufferYFlipped ? (imgH - 1 - r) : r);
    };
    if ((srcCubeMap || dstCubeMap) && srcBpp == dstBpp) {
        for (GLsizei z = 0; z < srcDepth; ++z) {
            const std::uint8_t* sliceSrcPixels = srcPixels;
            std::uint8_t* sliceDstPixels = dstPixels;
            std::size_t sliceSrcBpp = srcBpp;
            std::size_t sliceDstBpp = dstBpp;
            GLsizei sliceSrcW = srcImgW;
            GLsizei sliceSrcH = srcImgH;
            GLsizei sliceDstW = dstImgW;
            GLsizei sliceDstH = dstImgH;
            GLint srcSlice = srcCopyZBase + srcZ + z;
            GLint dstSlice = dstCopyZBase + dstZ + z;
            GLTextureImageLevel* sliceNativeCopy = dstNativeCopy;
            MTLPixelFormat sliceNativeFormat = dstNativeFormat;

            if (srcCubeMap) {
                const GLTextureImageLevel* faceImg =
                    textureLevelForCopyLayer(
                        srcTex, srcTarget, srcCopyLevel, srcSlice);
                if (faceImg == nullptr ||
                    !selectTextureReadPixels(*faceImg, sliceSrcPixels, sliceSrcBpp)) {
                    pushError(GL_INVALID_OPERATION);
                    return false;
                }
                sliceSrcW = faceImg->desc.width;
                sliceSrcH = faceImg->desc.height;
                srcSlice = 0;
            }
            if (dstCubeMap) {
                if (dstSlice < 0 || dstSlice >= 6) {
                    pushError(GL_INVALID_VALUE);
                    return false;
                }
                auto& faceLevels =
                    dstTex->cubeFaceLevels[static_cast<std::size_t>(dstSlice)];
                auto faceIt = faceLevels.find(dstCopyLevel);
                if (faceIt == faceLevels.end()) {
                    auto baseIt = dstTex->levels.find(dstCopyLevel);
                    if (baseIt == dstTex->levels.end() || !baseIt->second.defined) {
                        pushError(GL_INVALID_OPERATION);
                        return false;
                    }
                    faceIt = faceLevels.emplace(dstCopyLevel, baseIt->second).first;
                }
                GLTextureImageLevel* faceImg = &faceIt->second;
                if (faceImg == nullptr ||
                    !selectTextureWritePixels(*faceImg, sliceDstPixels, sliceDstBpp)) {
                    pushError(GL_INVALID_OPERATION);
                    return false;
                }
                sliceDstW = faceImg->desc.width;
                sliceDstH = faceImg->desc.height;
                sliceNativeCopy =
                    (faceImg->nativeBpp > 0 &&
                     sliceDstPixels == faceImg->nativeData.data())
                        ? faceImg
                        : nullptr;
                sliceNativeFormat = metalTextureImageFormat(
                    faceImg->desc.internalFormat != 0
                        ? faceImg->desc.internalFormat
                        : dstTex->desc.internalFormat);
                dstTex->cubeFacesDefined |= static_cast<std::uint8_t>(1u << dstSlice);
                dstSlice = 0;
            }
            if (sliceSrcBpp != sliceDstBpp) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }

            const std::size_t srcRowBytes = static_cast<std::size_t>(sliceSrcW) * sliceSrcBpp;
            const std::size_t dstRowBytes = static_cast<std::size_t>(sliceDstW) * sliceDstBpp;
            const std::size_t srcSliceBytes = srcRowBytes * static_cast<std::size_t>(sliceSrcH);
            const std::size_t dstSliceBytes = dstRowBytes * static_cast<std::size_t>(sliceDstH);
            const std::size_t copyRowBytes = static_cast<std::size_t>(srcWidth) * sliceSrcBpp;
            const std::size_t srcSliceOff = static_cast<std::size_t>(srcSlice) * srcSliceBytes;
            const std::size_t dstSliceOff = static_cast<std::size_t>(dstSlice) * dstSliceBytes;
            for (GLsizei row = 0; row < srcHeight; ++row) {
                const std::size_t srcOff = srcSliceOff
                                         + srcRowIndex(sliceSrcH, row) * srcRowBytes
                                         + static_cast<std::size_t>(srcX) * sliceSrcBpp;
                const std::size_t dstOff = dstSliceOff
                                         + dstRowIndex(sliceDstH, row) * dstRowBytes
                                         + static_cast<std::size_t>(dstX) * sliceDstBpp;
                std::memcpy(sliceDstPixels + dstOff, sliceSrcPixels + srcOff, copyRowBytes);
                if (sliceNativeCopy != nullptr && sliceDstBpp > 0) {
                    (void)impl_->decodeNativeTexelsIntoRgba8Copy(
                        *sliceNativeCopy, sliceNativeFormat,
                        dstOff / sliceDstBpp,
                        static_cast<std::size_t>(srcWidth));
                }
            }
        }
    } else if (srcBpp == dstBpp) {
        const std::size_t srcRowBytes = static_cast<std::size_t>(srcImgW) * srcBpp;
        const std::size_t dstRowBytes = static_cast<std::size_t>(dstImgW) * dstBpp;
        const std::size_t srcSliceBytes = srcRowBytes * static_cast<std::size_t>(srcImgH);
        const std::size_t dstSliceBytes = dstRowBytes * static_cast<std::size_t>(dstImgH);
        const std::size_t copyRowBytes = static_cast<std::size_t>(srcWidth) * srcBpp;

        for (GLsizei z = 0; z < srcDepth; ++z) {
            const std::size_t srcSliceOff =
                static_cast<std::size_t>(srcCopyZBase + srcZ + z) * srcSliceBytes;
            const std::size_t dstSliceOff =
                static_cast<std::size_t>(dstCopyZBase + dstZ + z) * dstSliceBytes;
            for (GLsizei row = 0; row < srcHeight; ++row) {
                const std::size_t srcOff = srcSliceOff
                                         + srcRowIndex(srcImgH, row) * srcRowBytes
                                         + static_cast<std::size_t>(srcX) * srcBpp;
                const std::size_t dstOff = dstSliceOff
                                         + dstRowIndex(dstImgH, row) * dstRowBytes
                                         + static_cast<std::size_t>(dstX) * dstBpp;
                std::memcpy(dstPixels + dstOff, srcPixels + srcOff, copyRowBytes);
                if (dstNativeCopy != nullptr && dstBpp > 0) {
                    (void)impl_->decodeNativeTexelsIntoRgba8Copy(
                        *dstNativeCopy, dstNativeFormat, dstOff / dstBpp,
                        static_cast<std::size_t>(srcWidth));
                }
            }
        }
    } else {
        // Mismatched bpp — fall back to rgba8 shadow for both src and dst.
        // Re-resolve using rgba8 for both sides.
        const std::uint8_t* srcRGBA = nullptr;
        std::uint8_t* dstRGBA = nullptr;

        if (srcIsTex) {
            GLTextureObject* resolvedSrcTex = srcOperand.storageTexture;
            auto it = resolvedSrcTex->levels.find(srcCopyLevel);
            if (it != resolvedSrcTex->levels.end() && it->second.rgba8.empty()) {
                (void)materializeRedR8TextureShadowFromNativeData(it->second);
            }
            if (it != resolvedSrcTex->levels.end() && !it->second.rgba8.empty()) {
                srcRGBA = it->second.rgba8.data();
            }
        } else {
            GLRenderbufferObject* srcRB = impl_->objects->renderbuffers().get(srcName);
            if (srcRB && !srcRB->rgba8.empty()) srcRGBA = srcRB->rgba8.data();
        }

        if (dstImg && dstImg->rgba8.empty()) {
            (void)materializeRedR8TextureShadowFromNativeData(*dstImg);
        }
        if (dstImg && !dstImg->rgba8.empty()) {
            dstRGBA = dstImg->rgba8.data();
        } else if (dstRB && !dstRB->rgba8.empty()) {
            dstRGBA = dstRB->rgba8.data();
        }

        if (srcRGBA && dstRGBA) {
            const std::size_t srcRow4 = static_cast<std::size_t>(srcImgW) * 4;
            const std::size_t dstRow4 = static_cast<std::size_t>(dstImgW) * 4;
            const std::size_t srcSlice4 = srcRow4 * static_cast<std::size_t>(srcImgH);
            const std::size_t dstSlice4 = dstRow4 * static_cast<std::size_t>(dstImgH);
            const std::size_t copyRow4 = static_cast<std::size_t>(srcWidth) * 4;
            for (GLsizei z = 0; z < srcDepth; ++z) {
                const std::size_t sSliceOff =
                    static_cast<std::size_t>(srcCopyZBase + srcZ + z) * srcSlice4;
                const std::size_t dSliceOff =
                    static_cast<std::size_t>(dstCopyZBase + dstZ + z) * dstSlice4;
                for (GLsizei row = 0; row < srcHeight; ++row) {
                    const std::size_t sOff = sSliceOff + srcRowIndex(srcImgH, row) * srcRow4 + static_cast<std::size_t>(srcX) * 4;
                    const std::size_t dOff = dSliceOff + dstRowIndex(dstImgH, row) * dstRow4 + static_cast<std::size_t>(dstX) * 4;
                    std::memcpy(dstRGBA + dOff, srcRGBA + sOff, copyRow4);
                }
            }
            // Sync rgba8 → dst.nativeData for the copied region. Required
            // when destination has both shadows (e.g. R8 / RGB12 / RGB32F /
            // RGBA12 textures with native Metal pixel format), so that
            // subsequent glGetTexImage / re-upload via replaceMetalTexture
            // reads native shadow with the updated values. Without this,
            // CTS copy_image RB-source-unique tests (r8, rgb10, rgb12,
            // rgba12, rgb32f × 3 RB-source buckets = 15 tests) read stale
            // zero-filled native shadow on the destination after copy.
            // GL 4.6 §18.2.3: the copy is byte-level; we only need to
            // re-encode the destination's native representation from the
            // rgba8 values that the byte-level copy logically produced.
            if (dstImg && dstImg->nativeBpp > 0 && !dstImg->nativeData.empty()) {
                MTLPixelFormat dstNativeFmt = metalRenderbufferFormat(
                    dstImg->desc.internalFormat != 0
                        ? dstImg->desc.internalFormat
                        : dstTex->desc.internalFormat);
                auto info = Impl::nativeFormatInfo(dstNativeFmt);
                if (info.channels > 0 && info.bytesPerPixel > 0) {
                    const std::size_t natRowBytes = static_cast<std::size_t>(dstImgW) * info.bytesPerPixel;
                    const std::size_t natSliceBytes = natRowBytes * static_cast<std::size_t>(dstImgH);
                    for (GLsizei z = 0; z < srcDepth; ++z) {
                        for (GLsizei row = 0; row < srcHeight; ++row) {
                            for (GLsizei col = 0; col < srcWidth; ++col) {
                                const std::size_t rgbaOff =
                                    (static_cast<std::size_t>(dstCopyZBase + dstZ + z) * dstSlice4)
                                    + (dstRowIndex(dstImgH, row) * dstRow4)
                                    + (static_cast<std::size_t>(dstX + col) * 4);
                                const std::size_t natOff =
                                    (static_cast<std::size_t>(dstCopyZBase + dstZ + z) * natSliceBytes)
                                    + (dstRowIndex(dstImgH, row) * natRowBytes)
                                    + (static_cast<std::size_t>(dstX + col) * info.bytesPerPixel);
                                const std::uint8_t* rgbaPx = dstRGBA + rgbaOff;
                                std::uint8_t* natPx = dstImg->nativeData.data() + natOff;
                                // For each native channel, compute the value
                                // from the rgba8 value at that channel index
                                // (R=0, G=1, B=2, A=3; missing channels read 0).
                                for (int c = 0; c < info.channels; ++c) {
                                    const std::uint8_t rgbaByte = rgbaPx[c];
                                    double v;
                                    switch (info.compType) {
                                        case Impl::NativeFormatInfo::UNorm:
                                            // rgba8 stores u8 unorm; scale to native bit width
                                            v = rgbaByte / 255.0;
                                            break;
                                        case Impl::NativeFormatInfo::SNorm:
                                            // rgba8 has no signed range — treat the byte as
                                            // unsigned and re-center [0,255] → [-1,1]. Edge
                                            // case rare in copy_image (no SNorm in failing pairs).
                                            v = (rgbaByte / 255.0) * 2.0 - 1.0;
                                            break;
                                        case Impl::NativeFormatInfo::UInt:
                                            v = static_cast<double>(rgbaByte);
                                            break;
                                        case Impl::NativeFormatInfo::SInt:
                                            v = static_cast<double>(static_cast<std::int8_t>(rgbaByte));
                                            break;
                                        case Impl::NativeFormatInfo::Float:
                                            v = rgbaByte / 255.0;
                                            break;
                                    }
                                    Impl::writeNativeComponent(
                                        natPx + c * info.bytesPerChannel,
                                        info.compType,
                                        info.bytesPerChannel,
                                        v);
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // -----------------------------------------------------------------------
    // Invalidate the destination Metal texture so it will be re-uploaded.
    // We null out metalTexture rather than just flipping `instantiated`
    // because bindTexture re-sets instantiated=true before any subsequent
    // read, which would otherwise mask the pending re-upload.
    // -----------------------------------------------------------------------
    const GLuint writtenTextureName =
        (dstIsTex && dstOperand.valid) ? dstOperand.storageName : dstName;
    // The copy writes one CPU record per destination image: the native copy
    // when there is one, otherwise the RGBA8 copy. The raw-upload and
    // exact-readback records still hold the texels from before the copy;
    // drop them, so that no reader serves those in place of the copied
    // texels (GL 4.6 section 18.3.2).
    if (dstTex != nullptr) {
        auto dropRecordsTheCopyDidNotWrite = [](GLTextureImageLevel& image) {
            image.rawUploadData.clear();
            image.rawUploadBpp = 0;
            image.exactReadbackData.clear();
            image.exactReadbackBpp = 0;
        };
        if (dstImg != nullptr) {
            dropRecordsTheCopyDidNotWrite(*dstImg);
        }
        if (dstCubeMap) {
            for (GLsizei z = 0; z < srcDepth; ++z) {
                const GLint face = dstCopyZBase + dstZ + z;
                if (face < 0 || face >= 6) {
                    continue;
                }
                auto& faceLevels =
                    dstTex->cubeFaceLevels[static_cast<std::size_t>(face)];
                auto faceIt = faceLevels.find(dstCopyLevel);
                if (faceIt != faceLevels.end()) {
                    dropRecordsTheCopyDidNotWrite(faceIt->second);
                }
            }
        }
    }
    auto invalidateMaterializedTextureView = [&](GLTextureObject& texture) {
        impl_->releaseDepthCompareTextureView(texture);
        texture.r5DepthCompareViewEvicted = false;
        releaseRetainedMetalObject(texture.metalTexture);
        texture.metalTexture = nullptr;
        releaseRetainedMetalObject(texture.metalSwizzledView);
        texture.metalSwizzledView = nullptr;
        texture.swizzleDirty = true;
        releaseRetainedMetalObject(texture.metalLinearRenderView);
        texture.metalLinearRenderView = nullptr;
        releaseRetainedMetalObject(texture.metalSamplingProxy);
        texture.metalSamplingProxy = nullptr;
    };
    auto viewReferencesWrittenStorage = [&](const GLTextureObject& texture) {
        GLuint cursorName = texture.viewSourceTexture;
        for (int hops = 0; cursorName != 0 && hops < 32; ++hops) {
            if (cursorName == writtenTextureName) {
                return true;
            }
            const GLTextureObject* cursor =
                impl_->objects->textures().get(cursorName);
            if (cursor == nullptr || cursor->viewSourceTexture == 0) {
                return false;
            }
            cursorName = cursor->viewSourceTexture;
        }
        return false;
    };
    // Writes the blocks a copy put in a compressed destination level into
    // the level's Metal texture when that texture has the compressed pixel
    // format itself (the storage a compressed upload makes): one tight
    // region of block rows per layer, ordered behind encoded work that
    // reads the texture. Returns false when the texture is not of that
    // format, and the caller then releases it as for any other copy.
    auto uploadCopiedBlocks = [&]() -> bool {
        if (dstTex == nullptr || dstImg == nullptr ||
            impl_->capabilities == nullptr) {
            return false;
        }
        id<MTLTexture> metalTex = (__bridge id<MTLTexture>)dstTex->metalTexture;
        if (metalTex == nil) {
            return false;
        }
        const GLenum storageFormat = dstImg->desc.internalFormat != 0
            ? dstImg->desc.internalFormat
            : dstTex->desc.internalFormat;
        const auto fmtCap = impl_->capabilities->format(storageFormat);
        if (!fmtCap.has_value() ||
            static_cast<MTLPixelFormat>(fmtCap->metalPixelFormat) !=
                metalTex.pixelFormat ||
            dstCopyLevel < 0 ||
            static_cast<NSUInteger>(dstCopyLevel) >=
                nonZeroMipLevelCount(metalTex.mipmapLevelCount) ||
            srcWidth <= 0 || srcHeight <= 0) {
            return false;
        }
        const NSUInteger mip = static_cast<NSUInteger>(dstCopyLevel);
        const NSUInteger mipW = mipDimensionAtLevel(metalTex.width, mip);
        const NSUInteger mipH = mipDimensionAtLevel(metalTex.height, mip);
        const NSUInteger x = static_cast<NSUInteger>(dstX) * dstBlock.width;
        const NSUInteger y = static_cast<NSUInteger>(dstY) * dstBlock.height;
        if (x >= mipW || y >= mipH) {
            return false;
        }
        const NSUInteger w = std::min<NSUInteger>(
            static_cast<NSUInteger>(srcWidth) * dstBlock.width, mipW - x);
        const NSUInteger h = std::min<NSUInteger>(
            static_cast<NSUInteger>(srcHeight) * dstBlock.height, mipH - y);
        const bool layered = metalTex.textureType == MTLTextureType2DArray ||
                             metalTex.textureType == MTLTextureTypeCubeArray;
        const NSUInteger layers = metalTex.textureType == MTLTextureTypeCubeArray
            ? metalTex.arrayLength * 6u
            : (layered ? metalTex.arrayLength : 1u);
        const std::size_t levelRowBytes =
            static_cast<std::size_t>(dstImgW) * dstBlock.bytes;
        const std::size_t layerBytes =
            levelRowBytes * static_cast<std::size_t>(dstImgH);
        const std::size_t rowBytes =
            static_cast<std::size_t>(srcWidth) * dstBlock.bytes;
        std::vector<std::uint8_t> region(
            rowBytes * static_cast<std::size_t>(srcHeight));
        for (GLsizei z = 0; z < srcDepth; ++z) {
            const GLint layer = dstCopyZBase + dstZ + z;
            if (layer < 0 || static_cast<NSUInteger>(layer) >= layers) {
                return false;
            }
            for (GLsizei row = 0; row < srcHeight; ++row) {
                const std::size_t from =
                    static_cast<std::size_t>(layer) * layerBytes +
                    static_cast<std::size_t>(dstY + row) * levelRowBytes +
                    static_cast<std::size_t>(dstX) * dstBlock.bytes;
                if (from + rowBytes > dstImg->compressedData.size()) {
                    return false;
                }
                std::memcpy(region.data() + static_cast<std::size_t>(row) * rowBytes,
                            dstImg->compressedData.data() + from, rowBytes);
            }
            const bool ordered =
                metalTex.storageMode == MTLStorageModePrivate ||
                (impl_->frameGraph != nullptr &&
                 impl_->frameGraph->currentCommandBufferMayReadTexture(
                     dstTex->metalTexture));
            if (ordered) {
                if (impl_->frameGraph == nullptr ||
                    !impl_->frameGraph->encodeOrderedTextureUpload(
                        dstTex->metalTexture, region.data(), rowBytes,
                        region.size(),
                        static_cast<std::uint32_t>(x),
                        static_cast<std::uint32_t>(y),
                        static_cast<std::uint32_t>(w),
                        static_cast<std::uint32_t>(h),
                        static_cast<std::uint32_t>(mip),
                        static_cast<std::uint32_t>(layer))) {
                    return false;
                }
            } else if (layered) {
                [metalTex replaceRegion:MTLRegionMake2D(x, y, w, h)
                            mipmapLevel:mip
                                  slice:static_cast<NSUInteger>(layer)
                              withBytes:region.data()
                            bytesPerRow:rowBytes
                          bytesPerImage:region.size()];
            } else {
                [metalTex replaceRegion:MTLRegionMake2D(x, y, w, h)
                            mipmapLevel:mip
                              withBytes:region.data()
                            bytesPerRow:rowBytes];
            }
        }
        if (dstTex->metalSwizzledView != nullptr) {
            dstTex->swizzleDirty = true;
        }
        return true;
    };
    if (dstTex) {
        // Copied blocks are the image of a compressed level that held none:
        // a texture whose images hold blocks or nothing samples them from a
        // Metal texture of the format's block pixel format, which takes them
        // in place below.
        if (copyBlocks && dstIsCompressed) {
            (void)impl_->adoptCompressedBlockStorage(*dstTex, writtenTextureName);
        }
        // Rows above were written in the destination's own declared
        // orientation; inheriting the source's flag would re-mirror them.
        setTextureLevelFramebufferYFlipped(
            *dstTex, dstCopyLevel, dstFramebufferYFlipped);
        impl_->finishLazyFboCanonicalClearTextureCpuShadowWrite(
            writtenTextureName, "copy-image-sub-data");
        impl_->releaseDepthCompareTextureView(*dstTex);
        dstTex->r5DepthCompareViewEvicted = false;
        // A Metal texture of the compressed format itself keeps its blocks
        // only there: one made again from the level's other records would
        // not hold them, so it takes the copied blocks in place.
        if (!(copyBlocks && dstIsCompressed && uploadCopiedBlocks())) {
            releaseRetainedMetalObject(dstTex->metalTexture);
            dstTex->metalTexture = nullptr;
        }
        // Every view of the written storage holds a Metal view made before
        // the copy, whichever name the copy was given; release them too, so
        // that each is made again from the storage on its next use. Only
        // immutable-format textures have views.
        if ((dstOperand.throughView || dstTex->desc.immutable) &&
            impl_->objects != nullptr) {
            impl_->objects->textures().forEach(
                [&](GLuint, GLTextureObject& texture) {
                    if (texture.viewSourceTexture != 0 &&
                        viewReferencesWrittenStorage(texture)) {
                        invalidateMaterializedTextureView(texture);
                    }
                });
        }
    }
    if (dstRB) {
        // P6: finish the destination renderbuffer's CPU shadow instead of
        // de-instantiating the RB (that flag's readers are validation-side
        // and clearing it broke glIsRenderbuffer-family queries on copy
        // destinations). Rows were written in the dst's own storage
        // orientation, so the coverage rect converts through the same flip.
        const GLint copyMinX = dstX;
        const GLint copyMaxX = dstX + srcWidth;
        const GLint storageMinY = dstFramebufferYFlipped
            ? dstImgH - (dstY + srcHeight)
            : dstY;
        const GLint storageMaxY = storageMinY + srcHeight;
        if (dstRbShadowWasFullyValid) {
            dstRB->colorShadowAuthoritative = true;
            impl_->clearRenderbufferColorShadowCoverage(*dstRB);
        } else {
            impl_->markRenderbufferColorShadowCoverage(
                *dstRB, copyMinX, copyMaxX, storageMinY, storageMaxY);
        }
        // Keep the two shadow arms coherent over the copied rect so the
        // RGBA8 readback path cannot serve rows the copy wrote only into
        // the native arm (and vice versa).
        if (dstRbTookNativeArm && !dstRB->rgba8.empty() &&
            dstRB->nativeBpp == 4) {
            for (GLint y = storageMinY; y < storageMaxY; ++y) {
                if (y < 0 || y >= dstRB->height) continue;
                const std::size_t off =
                    (static_cast<std::size_t>(y) * dstRB->width +
                     static_cast<std::size_t>(std::max<GLint>(copyMinX, 0))) *
                    4u;
                const std::size_t bytes = static_cast<std::size_t>(
                    std::min<GLint>(copyMaxX, dstRB->width) -
                    std::max<GLint>(copyMinX, 0)) * 4u;
                if (off + bytes <= dstRB->rgba8.size() &&
                    off + bytes <= dstRB->nativeData.size()) {
                    std::memcpy(dstRB->rgba8.data() + off,
                                dstRB->nativeData.data() + off, bytes);
                }
            }
        } else if (!dstRbTookNativeArm && !dstRB->nativeData.empty() &&
                   dstRB->nativeBpp == 4) {
            for (GLint y = storageMinY; y < storageMaxY; ++y) {
                if (y < 0 || y >= dstRB->height) continue;
                const std::size_t off =
                    (static_cast<std::size_t>(y) * dstRB->width +
                     static_cast<std::size_t>(std::max<GLint>(copyMinX, 0))) *
                    4u;
                const std::size_t bytes = static_cast<std::size_t>(
                    std::min<GLint>(copyMaxX, dstRB->width) -
                    std::max<GLint>(copyMinX, 0)) * 4u;
                if (off + bytes <= dstRB->rgba8.size() &&
                    off + bytes <= dstRB->nativeData.size()) {
                    std::memcpy(dstRB->nativeData.data() + off,
                                dstRB->rgba8.data() + off, bytes);
                }
            }
        }
        // Push the copied rect to an existing GPU texture so readFBOColorNative
        // and GPU consumers observe the copy.
        if (dstRB->metalTexture != nullptr && !dstRB->rgba8.empty()) {
            id<MTLTexture> metalTex =
                (__bridge id<MTLTexture>)dstRB->metalTexture;
            if (metalTex.textureType == MTLTextureType2D &&
                metalTex.sampleCount == 1 &&
                (metalTex.pixelFormat == MTLPixelFormatRGBA8Unorm ||
                 metalTex.pixelFormat == MTLPixelFormatRGBA8Unorm_sRGB)) {
                const GLint upMinX = std::max<GLint>(copyMinX, 0);
                const GLint upMaxX = std::min<GLint>(copyMaxX, dstRB->width);
                const GLint upMinY = std::max<GLint>(storageMinY, 0);
                const GLint upMaxY =
                    std::min<GLint>(storageMaxY, dstRB->height);
                const std::size_t needed =
                    static_cast<std::size_t>(dstRB->width) *
                    static_cast<std::size_t>(dstRB->height) * 4u;
                if (upMinX < upMaxX && upMinY < upMaxY &&
                    dstRB->rgba8.size() >= needed) {
                    for (GLint y = upMinY; y < upMaxY; ++y) {
                        const MTLRegion rowRegion = MTLRegionMake2D(
                            static_cast<NSUInteger>(upMinX),
                            static_cast<NSUInteger>(y),
                            static_cast<NSUInteger>(upMaxX - upMinX), 1);
                        [metalTex replaceRegion:rowRegion
                                    mipmapLevel:0
                                      withBytes:dstRB->rgba8.data() +
                                          (static_cast<std::size_t>(y) *
                                               dstRB->width +
                                           static_cast<std::size_t>(upMinX)) *
                                              4u
                                    bytesPerRow:static_cast<NSUInteger>(
                                        dstRB->width) * 4u];
                    }
                }
            }
        }
    }
    impl_->markGpuResourceWrites({
        {dstIsTex ? Impl::GpuResourceAccess::Kind::Texture
                  : Impl::GpuResourceAccess::Kind::Renderbuffer,
         writtenTextureName,
         kProducerCopyWrite}
    });
    return true;
}

bool GLContext::textureView(GLuint texture, GLenum target, GLuint origtexture, GLenum internalformat,
                            GLuint minlevel, GLuint numlevels, GLuint minlayer, GLuint numlayers) {
    // GL 4.3 §8.18 (ARB_texture_view) — error cases as asserted by
    // CTS `texture_view.errors`:
    //  - texture == 0           → INVALID_VALUE (texture name 0 is
    //                             reserved for "no binding")
    //  - origtexture == 0       → INVALID_VALUE (same reasoning)
    //  - texture is 0xFFFFFFFF
    //    or otherwise not from glGenTextures → INVALID_OPERATION
    //  - origtexture has no data store allocated → INVALID_OPERATION
    //  - numlevels / numlayers == 0 → INVALID_VALUE
    if (texture == 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    GLTextureObject* viewObj = impl_->objects->textures().get(texture);
    if (viewObj == nullptr) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // The view texture must be "fresh" — glTextureView cannot re-
    // target an already-bound texture. `target != 0` means a prior
    // glBindTexture / glCreateTextures set the target.
    if (viewObj->target != 0) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // origtexture: both 0 and an unrecognized name produce
    // INVALID_VALUE per the CTS errors test (differs from the
    // `texture` argument's rule where an unrecognized name gives
    // INVALID_OPERATION). The test exercises both codepaths.
    if (origtexture == 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    GLTextureObject* origObj = impl_->objects->textures().get(origtexture);
    if (origObj == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (!origObj->desc.immutable) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (numlevels == 0 || numlayers == 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (!isTextureTarget(target) ||
        target == GL_TEXTURE_BUFFER ||
        target == GL_TEXTURE_CUBE_MAP_POSITIVE_X ||
        target == GL_TEXTURE_CUBE_MAP_NEGATIVE_X ||
        target == GL_TEXTURE_CUBE_MAP_POSITIVE_Y ||
        target == GL_TEXTURE_CUBE_MAP_NEGATIVE_Y ||
        target == GL_TEXTURE_CUBE_MAP_POSITIVE_Z ||
        target == GL_TEXTURE_CUBE_MAP_NEGATIVE_Z) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    auto isKnownTextureViewFormatEnum = [](GLenum format) {
        if (textureViewClassForInternalFormat(format) !=
            TextureViewClass::Undefined) {
            return true;
        }
        constexpr GLenum kCompressedAlpha = 0x84E9;
        constexpr GLenum kCompressedLuminance = 0x84EA;
        constexpr GLenum kCompressedLuminanceAlpha = 0x84EB;
        constexpr GLenum kCompressedIntensity = 0x84EC;
        constexpr GLenum kCompressedSLuminance = 0x8C4A;
        constexpr GLenum kCompressedSLuminanceAlpha = 0x8C4B;
        switch (format) {
            case GL_ALPHA:
            case GL_LUMINANCE:
            case GL_LUMINANCE_ALPHA:
            case GL_INTENSITY:
            case GL_RED:
            case GL_RG:
            case GL_RGB:
            case GL_RGBA:
            case GL_DEPTH_COMPONENT:
            case GL_DEPTH_STENCIL:
            case GL_STENCIL_INDEX:
            case kCompressedAlpha:
            case kCompressedLuminanceAlpha:
            case kCompressedLuminance:
            case kCompressedIntensity:
            case GL_COMPRESSED_RED:
            case GL_COMPRESSED_RG:
            case GL_COMPRESSED_RGB:
            case GL_COMPRESSED_RGBA:
            case GL_COMPRESSED_SRGB:
            case GL_COMPRESSED_SRGB_ALPHA:
            case kCompressedSLuminance:
            case kCompressedSLuminanceAlpha:
                return true;
            default:
                return false;
        }
    };
    if (!isSupportedInternalTextureFormat(*impl_->capabilities, internalformat)) {
        pushError(isKnownTextureViewFormatEnum(internalformat)
                      ? GL_INVALID_OPERATION
                      : GL_INVALID_ENUM);
        return false;
    }
    if (!textureViewInternalFormatsCompatible(origObj->desc.internalFormat, internalformat)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // GL 4.6 section 8.18. This has to run before the Metal view is created at
    // the bottom of this function: Metal does not reject an incompatible
    // source/view target pair, it asserts and takes the process down.
    //
    // Placed after the format-compatibility check and before the minlevel /
    // minlayer bounds below, so a call that violates both reports
    // INVALID_OPERATION rather than INVALID_VALUE. That ordering is a choice,
    // not an accident — see the note at the top of this function about the
    // origtexture error-code deviation.
    // desc.target is not always populated — :103 in this file uses the same
    // fallback. Reading it blind would send a valid source through the
    // table's default arm and reject a legal view.
    const GLenum origViewTarget =
        origObj->desc.target != 0 ? origObj->desc.target : origObj->target;
    if (!textureViewTargetCompatible(origViewTarget, target)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const GLsizei parentViewLevels = textureViewEffectiveLevelCount(*origObj);
    const GLsizei parentViewLayers = textureViewAvailableLayerCount(*origObj);
    if (minlevel >= static_cast<GLuint>(std::max<GLsizei>(parentViewLevels, 1))) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    const GLuint sourceLayers =
        static_cast<GLuint>(std::max<GLsizei>(parentViewLayers, 1));
    if (minlayer >= sourceLayers) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (!textureViewTargetLayerCountValid(target, numlayers)) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if ((target == GL_TEXTURE_CUBE_MAP || target == GL_TEXTURE_CUBE_MAP_ARRAY) &&
        !textureViewCubeTargetRequiresSquareLevels(*origObj, minlevel, numlevels)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // Record the view relationship. Actual Metal texture view
    // (newTextureViewWithPixelFormat:) will be created when the Metal texture
    // is first needed for rendering.
    const GLsizei effectiveNumLevels = std::min<GLsizei>(
        static_cast<GLsizei>(numlevels),
        std::max<GLsizei>(parentViewLevels - static_cast<GLsizei>(minlevel), 1));
    const GLsizei effectiveNumLayers = std::min<GLsizei>(
        static_cast<GLsizei>(numlayers),
        std::max<GLsizei>(parentViewLayers - static_cast<GLsizei>(minlayer), 1));
    viewObj->target = target;
    viewObj->desc.target = target;
    viewObj->desc.internalFormat = internalformat;
    viewObj->desc.levels = effectiveNumLevels;
    viewObj->desc.layers = effectiveNumLayers;
    viewObj->desc.immutable = true;
    viewObj->viewSourceTexture = origtexture;
    viewObj->viewMinLevel = origObj->viewMinLevel + static_cast<GLint>(minlevel);
    viewObj->viewNumLevels = static_cast<GLint>(effectiveNumLevels);
    viewObj->viewMinLayer = origObj->viewMinLayer + static_cast<GLint>(minlayer);
    viewObj->viewNumLayers = static_cast<GLint>(effectiveNumLayers);
    // Split the parent's texture state by whose coordinate space it lives in.
    //
    // INHERITED -- state that does not depend on the level range: MAG_FILTER,
    // wrap modes, compare mode/func, border colour, swizzle, depth/stencil
    // mode. Default-constructing these silently changed sampling: the default
    // MAG_FILTER is LINEAR, so a view of a parent configured for NEAREST began
    // blending neighbouring texels and returned interpolated values where the
    // exact texel was expected. The data was never wrong, only the sampler.
    //
    // NOT INHERITED -- state that indexes the level range, which the view
    // renumbers from 0: BASE_LEVEL, MAX_LEVEL, the LOD clamps, and MIN_FILTER,
    // whose mip mode selects across that range. Carrying the parent's
    // MIN_FILTER across suppresses mip selection inside the view and breaks
    // minified sampling through it.
    {
        GLTextureParameters viewDefaults{};
        appglApplyInitialTextureParametersForTarget(viewDefaults, target);
        GLTextureParameters inherited = origObj->params;
        inherited.minFilter = viewDefaults.minFilter;
        inherited.baseLevel = viewDefaults.baseLevel;
        inherited.maxLevel = viewDefaults.maxLevel;
        inherited.minLod = viewDefaults.minLod;
        inherited.maxLod = viewDefaults.maxLod;
        viewObj->params = inherited;
    }
    viewObj->samplerDirty = true;

    impl_->releaseDepthCompareTextureView(*viewObj);
    viewObj->r5DepthCompareViewEvicted = false;
    releaseRetainedMetalObject(viewObj->metalTexture);
    viewObj->metalTexture = nullptr;
    viewObj->instantiated = false;
    releaseRetainedMetalObject(viewObj->metalSwizzledView);
    viewObj->metalSwizzledView = nullptr;
    viewObj->swizzleDirty = true;
    releaseRetainedMetalObject(viewObj->metalSamplingProxy);
    viewObj->metalSamplingProxy = nullptr;

    if ((origObj->metalTexture == nullptr || !origObj->instantiated) &&
        !origObj->levels.empty()) {
        (void)impl_->replaceMetalTexture(*origObj, origtexture);
    }
    if (origObj->metalTexture != nullptr) {
        id<MTLTexture> baseTex =
            (__bridge id<MTLTexture>)origObj->metalTexture;
        const MTLPixelFormat viewPixelFormat = textureViewPixelFormat(
            baseTex.pixelFormat, origObj->desc.internalFormat,
            internalformat, impl_->blockPixelFormatForInternalFormat(internalformat),
            (baseTex.usage & MTLTextureUsagePixelFormatView) != 0);
        if (viewPixelFormat == MTLPixelFormatInvalid) {
            return true;
        }
        // A view of an image the sample-count-emulation option keeps as K
        // slices for each layer keeps the slices of the layers it views,
        // as a multisample array of its own layout.
        sample_emulation::ImageLayout emulatedRoot;
        const bool viewsEmulatedImage =
            sample_emulation::imageLayout((__bridge void*)baseTex,
                                          &emulatedRoot) &&
            emulatedRoot.layers > 0;
        const NSUInteger slicesPerLayer =
            viewsEmulatedImage ? emulatedRoot.layers : 1u;
        const MTLTextureType viewTextureType = viewsEmulatedImage
            ? MTLTextureType2DMultisampleArray
            : metalTextureTypeForTarget(target);
        const NSRange levelRange =
            NSMakeRange(static_cast<NSUInteger>(minlevel),
                        static_cast<NSUInteger>(effectiveNumLevels));
        const NSRange sliceRange =
            NSMakeRange(static_cast<NSUInteger>(minlayer) * slicesPerLayer,
                        static_cast<NSUInteger>(effectiveNumLayers) *
                            slicesPerLayer);
        const NSUInteger sourceLevels = nonZeroMipLevelCount(baseTex.mipmapLevelCount);
        const bool levelRangeFits =
            levelRange.location < sourceLevels &&
            levelRange.length <= sourceLevels - levelRange.location;
        if (levelRangeFits) {
            id<MTLTexture> viewTex =
                [baseTex newTextureViewWithPixelFormat:viewPixelFormat
                                           textureType:viewTextureType
                                                levels:levelRange
                                                slices:sliceRange];
            if (viewTex != nil) {
                viewObj->metalTexture = transferRetainedMetalObject(viewTex);
                viewObj->instantiated = true;
                if (viewsEmulatedImage) {
                    sample_emulation::ImageLayout viewLayout = emulatedRoot;
                    viewLayout.glLayers =
                        static_cast<std::uint32_t>(effectiveNumLayers);
                    sample_emulation::recordImageLayout(viewObj->metalTexture,
                                                        viewLayout);
                }
            }
        }
    }
    return true;
}

bool GLContext::invalidateTexImage(GLuint texture, GLint level) {
    if (!impl_->objects->textures().contains(texture)) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // Hint: texture contents at this level can be discarded.
    return true;
}

bool GLContext::invalidateTexSubImage(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset,
                                      GLsizei width, GLsizei height, GLsizei depth) {
    if (width < 0 || height < 0 || depth < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (!impl_->objects->textures().contains(texture)) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    return true;
}
