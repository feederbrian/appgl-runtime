#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../../include/AppGL/glcorearb.h"
#include "../shader/ShaderTranslator.h"

#ifndef GL_LUMINANCE
#define GL_LUMINANCE 0x1909
#endif
// EXT_texture_sRGB_decode: the texture and sampler parameter and its two
// values.
#ifndef GL_TEXTURE_SRGB_DECODE_EXT
#define GL_TEXTURE_SRGB_DECODE_EXT 0x8A48
#endif
#ifndef GL_DECODE_EXT
#define GL_DECODE_EXT 0x8A49
#endif
#ifndef GL_SKIP_DECODE_EXT
#define GL_SKIP_DECODE_EXT 0x8A4A
#endif

namespace appgl::interp {
// Forward-declared; full definition in ../shader/ShaderInterpreter.h.
// Used by GLProgramObject's tess-emul SpirvModule cache (phase 3f-11).
// Carrying the field as `unique_ptr<SpirvModule>` instead of an
// `optional<SpirvModule>` or raw instance lets us keep ShaderInterpreter.h
// out of GLObjectStore.h's wide dependency fan-in — the destructor must
// be instantiated in a TU that does see the full type, which
// GLObjectStore.cpp handles via an explicit dtor.
struct SpirvModule;
}  // namespace appgl::interp

namespace appgl {

class GLProducerPendingAccess;

enum GLProducerPendingBits : std::uint32_t {
    kProducerFboColorWrite        = 1u << 0,
    kProducerFboDepthStencilWrite = 1u << 1,
    kProducerStorageImageWrite    = 1u << 2,
    kProducerShaderStorageWrite   = 1u << 3,
    kProducerAtomicCounterWrite   = 1u << 4,
    kProducerTransformFeedback    = 1u << 5,
    kProducerCopyWrite            = 1u << 6,
    kProducerClearWrite           = 1u << 7,
    kProducerComputeWrite         = 1u << 8,
    kProducerUploadWrite          = 1u << 9,
    kProducerSparseResidency      = 1u << 10,
    kProducerMipmapWrite          = 1u << 11,
    kProducerAll                  = 0xFFFFFFFFu,
};

enum class GLProducerTokenResourceKind : std::uint8_t {
    Texture,
    Renderbuffer,
    Buffer,
};

struct GLProducerToken {
    std::uint64_t epoch = 0;
    std::uint32_t producerBits = 0;
    GLProducerTokenResourceKind resourceKind =
        GLProducerTokenResourceKind::Texture;
    GLuint resourceName = 0;
    std::uint64_t commandBufferSequence = 0;
    bool sameQueueOrdered = false;
    bool completed = false;
};

class GLProducerPendingState {
public:
    bool hasAny(std::uint32_t mask = kProducerAll) const {
        return (bits_ & mask) != 0;
    }

    std::uint32_t bits() const {
        return bits_;
    }

    const GLProducerToken& token() const {
        return latestToken_;
    }

private:
    friend class GLProducerPendingAccess;

    void mark(std::uint32_t bits) {
        bits_ |= bits;
        latestToken_ = {};
    }

    bool mark(const GLProducerToken& token) {
        bits_ |= token.producerBits;
        if (token.epoch != 0 &&
            latestToken_.epoch != 0 &&
            latestToken_.resourceKind == token.resourceKind &&
            latestToken_.resourceName == token.resourceName &&
            latestToken_.sameQueueOrdered &&
            token.sameQueueOrdered) {
            latestToken_.producerBits |= token.producerBits;
            latestToken_.epoch = token.epoch;
            latestToken_.commandBufferSequence = token.commandBufferSequence;
            latestToken_.completed = latestToken_.completed && token.completed;
            return true;
        }
        latestToken_ = token;
        return false;
    }

    void clear(std::uint32_t bits) {
        bits_ &= ~bits;
        latestToken_.producerBits &= bits_;
        if (latestToken_.producerBits == 0) {
            latestToken_ = {};
        }
    }

    void clearAll() {
        bits_ = 0;
        latestToken_ = {};
    }

    std::uint32_t bits_ = 0;
    GLProducerToken latestToken_{};
};

template <typename T>
class ObjectTable {
public:
    GLuint create();
    GLuint reserveName();
    // Insert at a specific ID — used by the GL 4.6 §7.1 shared
    // shader/program name pool (GLObjectStore::reserveSharedShaderProgramName).
    // Returns the inserted (or already-existing) object pointer.
    T* insertAt(GLuint id);
    // Insert at an ID the name allocator never hands out (an object the
    // implementation keeps for itself); nextId_ is left as it is.
    T* insertReserved(GLuint id);
    bool erase(GLuint id);
    bool contains(GLuint id) const;
    T* get(GLuint id);
    const T* get(GLuint id) const;
    std::size_t size() const { return objects_.size(); }

    // Skip IDs up through (and including) `id` so the next
    // reserveName call returns at least `id + 1`. Used by the
    // shared shader/program allocator to keep each per-table
    // nextId_ ahead of the shared pool's high-water mark.
    void bumpNextIdBeyond(GLuint id) {
        if (nextId_ <= id) nextId_ = id + 1;
    }

    template <typename Visitor>
    void forEach(Visitor&& visitor);

private:
    GLuint nextId_ = 1;
    std::unordered_map<GLuint, T> objects_;
};

// GL_AMD_pinned_memory: the buffer binding target whose BufferData makes the
// client's memory the data store.
#ifndef GL_EXTERNAL_VIRTUAL_MEMORY_BUFFER_AMD
#define GL_EXTERNAL_VIRTUAL_MEMORY_BUFFER_AMD 0x9160
#endif

struct GLBufferObject {
    void* metalBuffer = nullptr;
    GLsizeiptr size = 0;
    GLenum usage = GL_STATIC_DRAW;
    bool mapped = false;
    bool instantiated = false;
    bool immutable = false;           // GL 4.4 glBufferStorage
    GLbitfield storageFlags = 0;      // GL 4.4 glBufferStorage flags
    bool sparseStorage = false;       // GL_ARB_sparse_buffer
    GLsizeiptr sparsePageSize = 0;
    std::vector<std::uint8_t> sparseCommittedPages;
    GLenum mapAccess = GL_READ_WRITE;
    GLbitfield mapAccessFlags = 0;
    GLintptr mapOffset = 0;
    GLsizeiptr mapLength = 0;
    void* mapPointer = nullptr;
    std::vector<std::uint8_t> shadowBytes;

    struct Fp64TransportSidecar {
        std::size_t layoutHash = 0;
        std::uint32_t sourceGeneration = 0;
        GLintptr sourceOffset = 0;
        GLsizeiptr sourceSize = 0;
        void* metalBuffer = nullptr;
        std::vector<std::uint8_t> bytes;
    };
    std::vector<Fp64TransportSidecar> fp64TransportSidecars;

    // ADV-10: cached uint8→uint16 index expansion.  Populated on the first
    // drawElements call with GL_UNSIGNED_BYTE; invalidated when buffer data
    // changes (glBufferData / glBufferSubData).  Avoids per-draw heap
    // allocation and byte-widening loop for 8-bit index buffers.
    std::vector<std::uint8_t> cachedExpandedIndices;
    uint32_t indexExpansionGeneration = 0;   // bumped on data change
    uint32_t cachedExpansionGeneration = 0;  // generation when cache was built
    std::uint64_t r5ExpandedIndexLastUseSerial = 0;
    std::uint64_t r5ExpandedIndexLastUseBoundarySerial = 0;
    bool r5ExpandedIndexEvicted = false;
    GLProducerPendingState producerPending;
    bool gpuAuthoredSinceCpuWrite = false;
    // A pixel pack into the buffer (ReadPixels, GetTexImage and their kind
    // with the buffer bound to PIXEL_PACK_BUFFER) writes its Metal storage,
    // not the CPU shadow: the shadow lacks those bytes until a reader of it
    // brings it up to date from the storage.
    bool packWroteMetalStorage = false;

    // S24 rename-on-write hazard tracking. A buffer bound into a draw as
    // a LIVE MTLBuffer pointer (>4KB UBO, vertex/index) is hazardous
    // until the command buffer that encoded the reference COMPLETES; a
    // CPU write before then must rename instead of mutating [contents]
    // in place (the kc.inplace-ubo-race repro). Submit indices compare
    // against the queue's completed watermark (serial queue → in-order
    // completion). gpuWriteBindSubmitIndex tracks GPU-write-class
    // bindings (SSBO/image/XFB) — renaming those would drop GPU writes,
    // so they fall back to in-place.
    std::uint64_t liveBindSubmitIndex = 0;
    std::uint64_t gpuWriteBindSubmitIndex = 0;
    bool textureBufferSource = false;  // renaming would orphan the view
    // GL_APPLE_object_purgeable: PURGEABLE_APPLE, initially FALSE. The
    // storage is kept while it is TRUE.
    bool purgeable = false;
    // GL_AMD_pinned_memory: the application's memory that is the data store
    // (BufferData with EXTERNAL_VIRTUAL_MEMORY_BUFFER_AMD); the Metal buffer
    // wraps it without a copy. Null for a store the GL allocated.
    void* clientStore = nullptr;
};

struct GLTextureDesc {
    GLenum target = 0;
    GLenum internalFormat = 0;
    // The internalformat the application actually passed to TexImage*/
    // TexStorage*, before appglGenericCompressedFallbackInternalFormat
    // rewrote a generic GL_COMPRESSED_* request into an uncompressed
    // format. GL 4.6 §8.20 forbids ClearTexImage/ClearTexSubImage on a
    // texture whose internal format is compressed, and the application
    // asks that question about the format it requested. 0 until set.
    GLenum requestedInternalFormat = 0;
    GLenum sourceFormat = GL_RGBA;
    GLenum sourceType = GL_UNSIGNED_BYTE;
    GLsizei width = 0;
    GLsizei height = 1;
    GLsizei depth = 1;
    GLsizei levels = 1;
    GLsizei layers = 1;
    GLsizei samples = 0;
    bool immutable = false;
    // Buffer-texture (glTexBufferRange) state.
    GLuint sourceBuffer = 0;
    GLintptr bufferOffset = 0;
    GLsizeiptr bufferSize = 0;
    bool bufferWholeStorage = false;
    // TEXTURE_FIXED_SAMPLE_LOCATIONS of the image (GL 4.6 core section 8.8):
    // the fixedsamplelocations argument of the command that specified a
    // multisample image, and TRUE, its initial value, for every other image.
    GLboolean fixedSampleLocations = GL_TRUE;
};

struct GLTextureImageLevel {
    GLTextureDesc desc;
    std::vector<std::uint8_t> rgba8;
    // Native-format pixel data for non-RGBA8 Metal textures (e.g. R16F,
    // RGBA32F, R8_SNORM …). Built alongside rgba8 by buildNativeUpload()
    // and used by replaceMetalTexture() when the Metal pixel format
    // differs from RGBA8Unorm. Empty when the internal format maps to
    // RGBA8Unorm or is unsupported — replaceMetalTexture falls back to
    // the rgba8 shadow in that case.
    std::vector<std::uint8_t> nativeData;
    std::size_t nativeBpp = 0; // bytes-per-pixel for nativeData (0 = not available)
    // Raw source-layout bytes for texture-view class reinterpretation.
    // Unlike nativeData, these preserve the upload byte pattern before
    // format conversion, but only when the source pixel width matches the
    // GL texture-view class byte width.
    std::vector<std::uint8_t> rawUploadData;
    std::size_t rawUploadBpp = 0;
    // Tight block-compressed payload for GL compressed texture uploads.
    // Kept as CPU-side source-of-truth for readback paths whose Metal
    // backing is intentionally partial (notably cube faces).
    std::vector<std::uint8_t> compressedData;
    // Exact source-layout bytes retained only for compat-profile legacy
    // upload/download tests. Unlike nativeData, this is never used as the
    // Metal upload source.
    std::vector<std::uint8_t> exactReadbackData;
    std::size_t exactReadbackBpp = 0;
    bool defined = false;
    // True when this mip's rows currently use the lower-left FBO write
    // orientation and therefore need a Y flip when sampled as a texture.
    // This is deliberately level-local: uploaded and rendered mips can
    // coexist in the same texture object.
    bool framebufferYFlipped = false;
    // True while the level holds no texel whose row order matters: from an
    // allocation without data (TexImage with no pixels, TexStorage) until
    // a writer stores texels in it, and after a clear that set every texel
    // of it to one value. Its texels read the same in either row order, so
    // a lookup of a range of levels that takes one order for them all
    // needs no order of such a level, and a writer may store the level in
    // its own order and record it there (framebufferYFlipped above names
    // the order; its setter clears this). Kept for depth and stencil
    // levels.
    bool rowsOrderFree = false;
    // True after the GPU wrote colour texels of this level in the texture's
    // Metal texture (a draw, an image store, a resolve, a blit, a copy or a
    // clear on the GPU) until the level's CPU copies take them, read back
    // from the Metal texture: until then the copies hold the texels from
    // before the write. A GPU write that does not name its levels marks
    // every level of the texture (invalidateTextureColorShadow).
    bool metalColorNewer = false;
    bool generatedMipLevel = false;
    bool immutableStorageLevel = false;
    bool mipShadowEvicted = false;
    std::uint64_t mipShadowEvictedRgba8Bytes = 0;
    std::uint64_t mipShadowEvictedNativeBytes = 0;
    bool lazyFboCanonicalClearPending = false;
    std::array<std::uint8_t, 4> lazyFboCanonicalClearRGBA8 = {0, 0, 0, 0};
};

struct GLTextureParameters {
    GLint minFilter = GL_NEAREST_MIPMAP_LINEAR;
    GLint magFilter = GL_LINEAR;
    GLint wrapS = GL_REPEAT;
    GLint wrapT = GL_REPEAT;
    GLint wrapR = GL_REPEAT;
    GLfloat minLod = -1000.0f;
    GLfloat maxLod = 1000.0f;
    GLint baseLevel = 0;
    GLint maxLevel = 1000;
    GLint compareMode = GL_NONE;
    GLint compareFunc = GL_LEQUAL;
    std::array<GLfloat, 4> borderColor = {0.0f, 0.0f, 0.0f, 0.0f};
    // The border colour as TexParameterIiv / Iuiv or SamplerParameterIiv /
    // Iuiv stored it. A float holds 24 bits, so the integer entry points
    // also keep their four 32-bit words here and the Iiv / Iuiv queries
    // return them bit for bit (GL 4.6 §8.11). borderColorIsInteger says
    // that the last write came from one of those entry points.
    std::array<GLint, 4> borderColorInteger = {0, 0, 0, 0};
    bool borderColorIsInteger = false;
    std::array<GLint, 4> swizzle = {GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA};
    GLint depthStencilTextureMode = GL_DEPTH_COMPONENT;
    GLint depthTextureMode = GL_LUMINANCE;
    GLint generateMipmap = GL_FALSE;
    // GL 4.6 §8.10 / GL_ARB_texture_filter_anisotropic defaults. Stored
    // on the object so glGetSamplerParameter / glGetTextureParameter can
    // round-trip the value — the Metal sampler builder currently ignores
    // both knobs but CTS samplers_defaults / textures_defaults still
    // query them for a full default round-trip.
    GLfloat lodBias = 0.0f;
    GLfloat priority = 1.0f;
    GLfloat maxAnisotropy = 1.0f;
    GLint reductionMode = GL_WEIGHTED_AVERAGE_ARB;
    // EXT_texture_sRGB_decode: with DECODE_EXT a lookup of a texture whose
    // internal format is an sRGB format decodes the red, green and blue
    // components to linear ones; with SKIP_DECODE_EXT it returns them as
    // stored. The value is state of the texture object and of the sampler
    // object; a lookup through a unit with a bound sampler object takes the
    // sampler's value. Ignored for every other internal format.
    GLint srgbDecode = GL_DECODE_EXT;
    // AMD_seamless_cubemap_per_texture: TRUE makes the lookups of a cube map
    // seamless (section 8.13.1) whatever the global TEXTURE_CUBE_MAP_SEAMLESS
    // enable says. State of cube map texture objects and of sampler objects;
    // a lookup through a unit with a bound sampler object takes the
    // sampler's value, and the value of a sampler object bound with a
    // texture of another target is ignored.
    GLint cubeMapSeamless = GL_FALSE;
};

// The sampler state a texture object starts with depends on the target it
// is created for. A multisample texture is only ever fetched, never
// filtered or wrapped (ARB_texture_multisample: "Multisample textures
// support only NEAREST filtering"), and TexParameter cannot change its
// sampler state afterwards (GL 4.6 §8.10), so the values are only ever
// read back. GL 4.6 §8.22 lists no multisample exception to the generic
// initial values; this implementation reports the state a fetch actually
// uses, NEAREST filters and CLAMP_TO_EDGE wraps, rather than a
// NEAREST_MIPMAP_LINEAR / REPEAT state such a texture can never have.
inline void appglApplyInitialTextureParametersForTarget(GLTextureParameters& params, GLenum target) {
    if (target == GL_TEXTURE_2D_MULTISAMPLE || target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY) {
        params.minFilter = GL_NEAREST;
        params.magFilter = GL_NEAREST;
        params.wrapS = GL_CLAMP_TO_EDGE;
        params.wrapT = GL_CLAMP_TO_EDGE;
        params.wrapR = GL_CLAMP_TO_EDGE;
    }
}

struct GLTextureObject;

// GL cube-face queries name ONE face; the level record lives in that face's map.
// Both glGetTexLevelParameteriv implementations used to read the object-wide
// `levels` map with no face indexing, so every face answered with whichever face
// was written last. One funnel for both, so a third query path cannot pick the
// same defect up independently.
inline int appglCubeFaceIndexForTarget(GLenum target) {
    switch (target) {
        case GL_TEXTURE_CUBE_MAP_POSITIVE_X: return 0;
        case GL_TEXTURE_CUBE_MAP_NEGATIVE_X: return 1;
        case GL_TEXTURE_CUBE_MAP_POSITIVE_Y: return 2;
        case GL_TEXTURE_CUBE_MAP_NEGATIVE_Y: return 3;
        case GL_TEXTURE_CUBE_MAP_POSITIVE_Z: return 4;
        case GL_TEXTURE_CUBE_MAP_NEGATIVE_Z: return 5;
        default: return -1;
    }
}

struct GLTextureObject {
    void* metalTexture = nullptr;
    GLenum target = 0;
    GLTextureDesc desc;
    GLTextureParameters params;
    std::unordered_map<GLint, GLTextureImageLevel> levels;
    std::array<std::unordered_map<GLint, GLTextureImageLevel>, 6> cubeFaceLevels;
    bool instantiated = false;

    // The level record a (requestTarget, level) query should read, or nullptr.
    // A cube-face target reads that face; anything else -- including DSA, which
    // carries no target and passes 0 -- reads the object-wide map.
    //
    // The fallback is load-bearing, not caution: glTexStorage2D on a cube fills
    // all six face maps, but a level recorded through a non-face path exists
    // only in `levels`, and refusing it here would answer 0 for a texture that
    // answers correctly today.
    const GLTextureImageLevel* levelForQuery(GLenum requestTarget, GLint level) const {
        const int face = appglCubeFaceIndexForTarget(requestTarget);
        if (target == GL_TEXTURE_CUBE_MAP && face >= 0) {
            const auto& faceLevels = cubeFaceLevels[static_cast<std::size_t>(face)];
            const auto faceIt = faceLevels.find(level);
            if (faceIt != faceLevels.end() && faceIt->second.defined) {
                return &faceIt->second;
            }
        }
        const auto it = levels.find(level);
        if (it != levels.end() && it->second.defined) {
            return &it->second;
        }
        return nullptr;
    }

    // ARB_texture_view source metadata. A view object owns a Metal
    // texture view in metalTexture when materialized, but the source
    // name/range remains useful for queries and lazy rebuilds.
    GLuint viewSourceTexture = 0;
    GLint viewMinLevel = 0;
    GLint viewNumLevels = 0;
    GLint viewMinLayer = 0;
    GLint viewNumLayers = 0;
    std::uint64_t r5TextureViewLastUseSerial = 0;
    std::uint64_t r5TextureViewLastUseBoundarySerial = 0;
    bool r5TextureViewEvicted = false;
    std::uint64_t r5PrimaryTextureLastUseSerial = 0;
    std::uint64_t r5PrimaryTextureLastUseBoundarySerial = 0;
    bool r5PrimaryTextureEvicted = false;

    // Phase 8X Group 4d follow-up⁷ — lazy MTLSamplerState cached on the
    // texture object itself, rebuilt from `params` on demand. GL's
    // glTexParameter path sets filter/wrap/lod/compare state *on the
    // texture object* (this is the legacy "texture has sampler state"
    // API); GL 3.3+ glSamplerParameter lets applications instead attach
    // a separate GLSamplerObject that overrides the texture-owned state
    // at draw time, and GLSamplerObject already carries its own
    // `metalSampler` + dirty flag. Prior to this round we only built
    // MTLSamplerState for the stand-alone GLSamplerObject path, which
    // meant textures without an attached sampler object — the common
    // case for BAR's glyph atlases, the splash texture, and everything
    // uploaded through the legacy glTexImage / glTexParameter path —
    // had no Metal-side sampler to bind, and the fragment shader's
    // `texture.sample(sampler, uv)` call would read from an unbound
    // sampler slot (Apple Silicon returns undefined filtering). This
    // is the structural gap behind the "smeared / double-exposed"
    // glyphs BAR captured in followup⁶ verification §Visual.
    //
    // Lifecycle:
    //  - `samplerDirty` is flipped to true whenever any of the filter /
    //    wrap / lod / compare / border / swizzle fields on `params`
    //    change (texParameterInteger / texParameterFloat).
    //  - `rebuildTextureSamplerState` in GLContext.mm consumes
    //    the dirty flag and builds an MTLSamplerState from the
    //    current params, matching the shape of `rebuildSamplerState`
    //    for GLSamplerObject. Lazy: rebuilt on-demand from the draw
    //    path the first time the texture is sampled after a
    //    parameter change.
    //  - `releaseTextureStorage` releases the retained Metal handle
    //    alongside `metalTexture`. Deleting the GL texture object
    //    therefore releases both the storage and the cached sampler.
    void* metalSampler = nullptr;
    // The sampler state above with a transparent black and with an opaque
    // white border, made with it when a wrap mode is CLAMP_TO_BORDER: a
    // translated lookup whose border colour a Metal sampler cannot hold
    // samples through both (GL 4.6 core section 8.14.2).
    void* metalSamplerBorderBlack = nullptr;
    void* metalSamplerBorderWhite = nullptr;
    bool samplerDirty = true;

    // GL_TEXTURE_SWIZZLE — lazy MTLTexture view with swizzle channels.
    // Created on demand when non-default swizzle is detected at draw time
    // via `newTextureViewWithPixelFormat:textureType:levels:slices:swizzle:`.
    // The view shares the same storage as `metalTexture` (no data copy),
    // except for depth and stencil textures, where the cached object can
    // be a copy of the texture's contents (the single-channel colour copy
    // a lookup without depth comparison reads, or the reflected copy of a
    // combined depth-stencil texture). `swizzleDirty` is set whenever any
    // GL_TEXTURE_SWIZZLE_* parameter changes, and a write that changes the
    // contents such a copy was made from must set it too, so the view or
    // the copy is made again on the next draw or dispatch.
    void* metalSwizzledView = nullptr;
    bool swizzleDirty = true;
    // ARB_framebuffer_sRGB §17.3.9 — a Metal render target whose pixel
    // format is an *_sRGB variant applies the linear->sRGB encode in the
    // ROP unconditionally, but GL only wants that encode while
    // GL_FRAMEBUFFER_SRGB is enabled. This caches a linear-format
    // MTLTexture view over the same storage, bound as the colour
    // attachment while GL_FRAMEBUFFER_SRGB is disabled. It is validated
    // by `parentTexture` identity at every use, so a stale view left
    // behind by a storage respecification is detected and rebuilt.
    void* metalLinearRenderView = nullptr;
    // EXT_texture_sRGB_decode: a lookup whose decode state is
    // SKIP_DECODE_EXT reads an sRGB texture through a view of the same
    // storage in the pixel format without the decode. The view is made
    // from the texture a lookup with the decode reads, kept here with that
    // texture (retained, so a texture made again is a new pointer), and
    // made again when a lookup with the decode reads another texture.
    void* metalSkipDecodeView = nullptr;
    void* skipDecodeViewSource = nullptr;
    std::uint64_t r5SwizzledViewLastUseSerial = 0;
    std::uint64_t r5SwizzledViewLastUseBoundarySerial = 0;
    bool r5SwizzledViewEvicted = false;

    // Sampling-only depth view used by shadow samplers. Unlike the ordinary
    // swizzled view, this keeps a depth pixel format and applies only the
    // GL-visible base/max mip range, so sample_compare and textureQueryLevels
    // observe the same Metal texture. The source/range fields are a cache key;
    // metalDepthCompareView owns the retained view object.
    void* metalDepthCompareView = nullptr;
    void* depthCompareViewSourceTexture = nullptr;
    std::uint32_t depthCompareViewFirstLevel = 0;
    std::uint32_t depthCompareViewLevelCount = 0;
    std::uint32_t depthCompareViewFirstSlice = 0;
    std::uint32_t depthCompareViewSliceCount = 0;
    std::uint32_t depthCompareViewTextureType = 0;
    std::uint32_t depthCompareViewPixelFormat = 0;
    std::uint64_t r5DepthCompareViewLastUseSerial = 0;
    std::uint64_t r5DepthCompareViewLastUseBoundarySerial = 0;
    bool r5DepthCompareViewEvicted = false;

    // Apple Metal depth2d.sample_compare explicit-LOD control is incorrect
    // when a promoted GL_TEXTURE_1D depth texture has physical height 1.
    // M5 caches one two-row atlas band per GL-visible logical mip. Mip
    // selection is an ordinary Y coordinate on one fixed resource, avoiding
    // both the height-one tail of a padded mip pyramid and Apple's broken
    // non-uniform resource and array-slice selection.
    void* metalDepthCompare1DMipAtlas = nullptr;
    // Scalar mirror of the depth atlas. M5 reads this color-format texture
    // after Metal proved unable to dynamically address depth resources even
    // when mip selection was reduced to an atlas coordinate.
    void* metalDepthCompare1DScalarAtlas = nullptr;
    void* depthCompare1DMipSourceTexture = nullptr;
    std::uint32_t depthCompare1DMipLevelCount = 0;
    std::uint32_t depthCompare1DMipPixelFormat = 0;

    // Sampling-only proxy used when a GL texture view has cube-family
    // semantics that Metal does not reproduce through a direct texture
    // view over the source storage. The render/FBO path still uses
    // metalTexture so writes alias the source; sampler binding may use
    // this copied texture instead.
    void* metalSamplingProxy = nullptr;

    // GL_TEXTURE_BUFFER RGB32* uses 12-byte GL texels, while Metal only
    // exposes these through 16-byte RGBA32 texture views. This scratch
    // buffer owns the expanded RGBA32 backing for metalTexture when needed.
    void* textureBufferExpandedMetalBuffer = nullptr;
    GLuint textureBufferExpandedSourceBuffer = 0;
    std::uint32_t textureBufferExpandedSourceGeneration = 0;
    GLintptr textureBufferExpandedOffset = 0;
    GLsizeiptr textureBufferExpandedSize = 0;
    GLenum textureBufferExpandedInternalFormat = 0;

    // Non-RGB32 GL_TEXTURE_BUFFER storage is a direct Metal texture view over
    // the source MTLBuffer. Track the source storage so glBufferData after
    // glTexBuffer can rebuild the view before the next sample.
    void* textureBufferViewSourceMetalBuffer = nullptr;
    GLuint textureBufferViewSourceBuffer = 0;
    GLintptr textureBufferViewOffset = 0;
    GLsizeiptr textureBufferViewSize = 0;
    GLenum textureBufferViewInternalFormat = 0;

    // SPIRV-Cross lowers imageAtomic* on Metal without native texture
    // atomics to a companion `device atomic_*` buffer. For ordinary
    // textures this sidecar holds one 32-bit word per texel and is copied
    // back into the Metal texture at CPU-visible barriers/readbacks.
    void* imageAtomicBuffer = nullptr;
    std::size_t imageAtomicBufferSize = 0;
    bool imageAtomicBufferDirtyToTexture = false;

    // Cube-map completeness tracking. For GL_TEXTURE_CUBE_MAP targets,
    // each bit 0..5 corresponds to a face in the enum order
    //   POSITIVE_X, NEGATIVE_X, POSITIVE_Y, NEGATIVE_Y, POSITIVE_Z, NEGATIVE_Z
    // (GL 4.6 §8.18). A cube map is "cube complete" only when all six
    // faces have been defined at level 0 with matching size and format.
    // Used by glGenerateMipmap / glGenerateTextureMipmap to emit
    // GL_INVALID_OPERATION on incomplete cube maps, as required by the
    // spec and verified by the
    // KHR-GL46.direct_state_access.textures_generate_mipmap_errors test.
    // Non-cube targets ignore this field.
    std::uint8_t cubeFacesDefined = 0;
    // False after a GPU write until every defined plain-cube face shadow has
    // been refreshed from the Metal cube texture.
    bool cubeFaceShadowsAuthoritative = true;
    // True after the GPU wrote a colour level of this texture (a draw, an
    // image store, a resolve or blit on the GPU, a clear on the GPU) until
    // the CPU copies of its levels are read back from the Metal texture:
    // until then those copies hold the texels from before the write. Set
    // where the CPU copies stop being the authority
    // (invalidateTextureColorShadow); cleared by
    // refreshTextureColorShadowsFromMetal once every level was read back.
    bool colorShadowBehindMetal = false;
    // Sprint 16 Day 17 (CKPT226) [Y-flip Option B + viewport routing
    // dual-fix] / Sprint 17 Day 1 (CKPT236) [A.2 narrow gate]: this
    // texture has been the sink of a draw whose Metal write path
    // applied the viewport Y-flip (`originY = rtH - glY - glH`).
    // Metal stores row 0 at the top; OpenGL `glGetTexImage` returns
    // row 0 at the bottom; the render's viewport flip writes
    // Metal-storage-row (rtH-1-glY) for what GL calls row 0. Reading
    // that back without the inverse flip hands the caller upside-down
    // data — observable on `viewport_array.dynamic_viewport_index`,
    // `geometry_shader.layered_rendering.layered_rendering`, and
    // their siblings.
    //
    // Pure upload-then-readback round-trips (CTS `copy_image.*`,
    // `direct_state_access.textures_storage_multisample_*`,
    // `texture_barrier.*`) keep the Metal convention end-to-end
    // because their writes don't go through the GL Y-up viewport
    // flip path — DSA storage allocation, clearColorAttachment direct
    // path, copy_image, and texture_barrier render-to-self all
    // potentially bind the texture as a colour attachment but do NOT
    // engage the viewport-flipped multi-viewport routing path on
    // their writes. Unconditionally Y-flipping the readback regresses
    // those clusters (CKPT221 Day 12 + Sprint 17 Day 1 CKPT236
    // empirical refutations).
    //
    // Set in the draw-encoding path (`encodeEmulatedGsDraw` and
    // sister encoders) ONLY when `routeViewportIndex == true` for
    // the in-flight draw and the bound draw-FBO has colour
    // attachments — the flag is per-texture and remains true for
    // the texture's lifetime. Renderbuffers don't carry this flag
    // because they aren't readable via `glGetTexImage`.
    //
    // Sprint 17 Day 1 narrowing (CKPT236): the binding-time set
    // (originally in `framebufferTexture`) was over-broad and
    // produced 58 false-positive Y-flips (DSA multisample storage
    // + texture_barrier). Moved to draw-time set gated on
    // routeViewportIndex active.
    bool wasViewportRenderedTo = false;
    // Sister to wasViewportRenderedTo, but scoped to framebuffer readback.
    // Set when this texture is rendered or cleared as a framebuffer color
    // attachment under LOWER_LEFT clip origin. Consumed by
    // readColorAttachmentPixels/readFBOColorNative so glReadPixels and
    // blit-source reads undo the FBO producer's Y orientation. NOT consumed
    // by glGetTexImage: DSA storage_multisample, texture_barrier, and
    // copy_image keep texture-image readback on the narrower
    // wasViewportRenderedTo contract above.
    bool wasFramebufferRenderedTo = false;
    // True when the CPU-side color shadow is the authoritative source for
    // framebuffer readback/blit. This is needed for scissored MSAA clears:
    // Metal load-action clears cannot be clipped by scissor, and MSAA
    // textures cannot be updated with replaceRegion.
    bool colorShadowAuthoritative = false;
    // Texture-backed depth/stencil analogue of colorShadowAuthoritative.
    // Used for scissored depth/stencil clears and CPU blit writes, especially
    // on multisample textures where the Metal storage cannot be CPU-uploaded.
    bool depthStencilShadowAuthoritative = false;
    // A multisample texture was written as an FBO color attachment and
    // still needs a producer drain before a sampler2DMS shader resolve
    // samples it. This keeps the DCR3-C wait on the dependent resolve path
    // instead of reinstating a draw-tail wait on every FBO draw.
    bool msaaFramebufferWriteNeedsSamplerFlush = false;
    GLProducerPendingState producerPending;
    bool sparseTexture = false;
    // GL_APPLE_object_purgeable: PURGEABLE_APPLE, initially FALSE. The
    // storage is kept while it is TRUE.
    bool purgeable = false;
};

struct GLSamplerObject {
    void* metalSampler = nullptr;
    // The normalized-coordinate state above with a transparent black and
    // with an opaque white border (see GLTextureObject).
    void* metalSamplerBorderBlack = nullptr;
    void* metalSamplerBorderWhite = nullptr;
    // A sampler object can be used by normalized and rectangle textures on
    // different units in the same draw. Keep their Metal states independent.
    void* metalRectangleSampler = nullptr;
    GLTextureParameters params;
    bool instantiated = false;
    bool dirty = true;
};

struct GLRenderbufferObject {
    void* metalTexture = nullptr;
    GLenum internalFormat = 0;
    GLsizei width = 0;
    GLsizei height = 0;
    GLsizei samples = 0;
    std::vector<std::uint8_t> rgba8;
    bool rgba8ShadowClearPending = false;
    std::array<std::uint8_t, 4> rgba8ShadowClearValue = {0, 0, 0, 0};
    bool colorShadowAuthoritative = false;
    std::vector<std::uint8_t> colorShadowCoverage;
    std::size_t colorShadowCoveredPixels = 0;
    // CKPT117 (Sprint 11 Phase 1 1a — RB.nativeData refactor): mirror of
    // GLTextureImageLevel::{nativeData,nativeBpp}. Allows RBs to carry a
    // native-precision shadow for non-RGBA8 internal formats (RGB10_A2,
    // RGBA32UI, RGB32F, etc.) so copyImageSubData / glReadPixels round-
    // trips don't truncate to the 8-bit RGBA8 fallback. nativeBpp = 0
    // means "no native shadow" (default for RGBA8-mapped formats).
    std::vector<std::uint8_t> nativeData;
    std::size_t nativeBpp = 0;
    std::vector<GLfloat> depth32;
    bool depth32ShadowClearPending = false;
    GLfloat depth32ShadowClearValue = 1.0f;
    std::vector<std::uint8_t> stencil8;
    bool stencil8ShadowClearPending = false;
    std::uint8_t stencil8ShadowClearValue = 0;
    bool instantiated = false;
    bool storageDefined = false;
    // Sprint 17 Day 9+ Bank-Group-A-1 narrow-gate (regression-debt #1+#2):
    // True when a Metal render pass with this RB as depth attachment
    // wrote the texture; false when only CPU-shadow paths
    // (glClearBufferfv, glRenderbufferStorage init) were the source of
    // depth data. `readDepthAttachmentPixels` gates Metal-texture
    // readback (Bank-Group-A-1 commit `6ba6aad`) on this flag so RBs
    // that were ONLY cleared (no render pass) fall through to the CPU
    // shadow — matches CTS `direct_state_access.framebuffers_blit` +
    // `renderbuffers_storage` pre-fix behavior while preserving
    // `clip_control.depth_mode_one_to_one` post-fix behavior.
    bool wasMetalDepthRendered = false;
    // Stencil companion to wasMetalDepthRendered. Renderbuffer stencil
    // writes happen inside Metal render passes, so CPU shadow reads are
    // stale after stencilOp updates unless this routes readback through
    // the Metal stencil plane.
    bool wasMetalStencilRendered = false;
    // Source-orientation marker for Metal-rendered FBO attachments. Color
    // and depth readback use it to decide whether GL row 0 must sample the
    // bottom Metal row.
    bool framebufferReadbackYFlip = true;
    // Renderbuffer twin of GLTextureObject::metalLinearRenderView — the
    // linear-format MTLTexture view bound as the colour attachment while
    // GL_FRAMEBUFFER_SRGB is disabled and the storage is an *_sRGB
    // Metal format. See that field for the full rationale.
    void* metalLinearRenderView = nullptr;
    GLProducerPendingState producerPending;
    // GL_APPLE_object_purgeable: PURGEABLE_APPLE, initially FALSE. The
    // storage is kept while it is TRUE.
    bool purgeable = false;
};

struct GLFramebufferAttachment {
    enum class Kind {
        None,
        Texture,
        Renderbuffer,
    };

    Kind kind = Kind::None;
    GLuint object = 0;
    GLint level = 0;
    GLint layer = 0;
    GLenum textureTarget = 0;
    bool layered = false;
    bool multiview = false;
    GLint baseViewIndex = 0;
    GLsizei numViews = 1;
};

// GL_ARB_sample_locations: the programmable sample locations of one
// framebuffer (the extension's additions to section 14.3.1). Every
// framebuffer object holds its own and the default framebuffer one more.
// The table holds kTableCapacity (x, y) pairs in GL pixel space, x from the
// pixel's left edge and y from its bottom edge, initially all (0.5, 0.5);
// PROGRAMMABLE_SAMPLE_LOCATION_TABLE_SIZE_ARB entries of it are used.
struct GLSampleLocationState {
    static constexpr std::size_t kTableCapacity = 32;
    // FRAMEBUFFER_PROGRAMMABLE_SAMPLE_LOCATIONS_ARB, initially FALSE.
    bool programmable = false;
    // FRAMEBUFFER_SAMPLE_LOCATION_PIXEL_GRID_ARB, initially FALSE.
    bool pixelGrid = false;
    std::array<GLfloat, 2 * kTableCapacity> locations{};
    GLSampleLocationState() { locations.fill(0.5f); }
};

struct GLFramebufferObject {
    std::unordered_map<GLenum, GLFramebufferAttachment> attachments;
    std::array<GLenum, 8> drawBuffers = {GL_COLOR_ATTACHMENT0, GL_NONE, GL_NONE, GL_NONE, GL_NONE, GL_NONE, GL_NONE, GL_NONE};
    GLenum readBuffer = GL_COLOR_ATTACHMENT0;
    bool instantiated = false;
    // GL 4.3 §9.2.1 — attachment-less (no-attachment) framebuffer
    // defaults. These are set via glFramebufferParameteri and form
    // the effective viewport/layer/sample state when the FBO has no
    // attachments. CTS geometry_shader.layered_rendering_fbo_no_
    // attachment exercises the round-trip.
    GLint defaultWidth = 0;
    GLint defaultHeight = 0;
    GLint defaultLayers = 0;
    GLint defaultSamples = 0;
    GLboolean defaultFixedSampleLocations = GL_FALSE;
    // GL_ARB_sample_locations: this object's programmable sample locations.
    GLSampleLocationState sampleLocations;
};

struct GLVertexAttributeState {
    bool enabled = false;
    GLint size = 4;
    GLenum type = GL_FLOAT;
    GLboolean normalized = GL_FALSE;
    GLsizei stride = 0;
    std::uintptr_t pointer = 0;
    GLuint buffer = 0;
    GLuint divisor = 0;
    bool integer = false;
    bool longData = false;
    enum class ImmediateKind : std::uint8_t { Float, Int, UInt };
    ImmediateKind immediateKind = ImmediateKind::Float;
    // CPU-side shadow for glVertexAttribL{1,2,3,4}d[v] immediate values.
    // Used by glGetVertexAttribLdv for lossless f64 readback.
    GLdouble immediateDouble[4] = {0.0, 0.0, 0.0, 1.0};
    GLint immediateInt[4] = {0, 0, 0, 1};
    GLuint immediateUInt[4] = {0, 0, 0, 1};
    // GL 4.3 separated vertex format state.
    GLuint bindingIndex = 0;         // which binding point this attribute uses (default = attrib index)
    GLuint relativeOffset = 0;       // offset within the vertex for this attribute
    bool useSeparatedFormat = false;  // true when set via glVertexAttrib*Format
};

// GL 4.3 separated vertex format: per-binding-point state.
// Each binding point holds the buffer, offset, stride and divisor independently
// of the attribute format.  Maps directly to Metal's MTLVertexBufferLayoutDescriptor.
struct GLVertexBindingPoint {
    GLuint buffer = 0;
    GLintptr offset = 0;
    GLsizei stride = 0;
    GLuint divisor = 0;
};

struct GLCompatClientArrayState {
    bool enabled = false;
    GLint size = 0;
    GLenum type = 0;
    GLsizei stride = 0;
    std::uintptr_t pointer = 0;
    GLuint bufferName = 0;
    // GL_EXT_vertex_array's count of the array's static elements.
    GLsizei staticCount = 0;
};

struct GLVertexArrayBufferBinding {
    GLuint glBuffer = 0;
    std::uint32_t metalSlot = 0;
    std::uint32_t stride = 0;
};

struct GLVertexArrayCachedAttributeLayout {
    GLuint location = 0;
    GLuint bufferName = 0;
    std::size_t stride = 0;
    std::size_t offset = 0;
    GLuint divisor = 0;
    GLenum glType = GL_FLOAT;
    GLint glComponentCount = 4;
    GLboolean glNormalized = GL_FALSE;
    bool glIsInteger = false;
};

struct GLVertexArrayCachedLayoutGroup {
    GLuint bufferName = 0;
    std::size_t stride = 0;
    GLuint divisor = 0;
    std::vector<GLVertexArrayCachedAttributeLayout> attributes;
};

struct GLVertexArrayCachedLayout {
    bool valid = false;
    std::uint32_t generation = 0;
    bool phase2LayoutFingerprintValid = false;
    std::uint64_t phase2LayoutFingerprint = 0;
    std::uint64_t phase2LayoutFingerprintCacheIndex = 0;
    bool hasEnabledAttributes = false;
    std::size_t primaryAttributeIndex = 0;
    GLuint primaryBufferName = 0;
    std::size_t primaryStride = 0;
    std::size_t primaryBaseOffset = 0;
    std::vector<GLVertexArrayCachedAttributeLayout> primaryAttributes;
    std::vector<GLVertexArrayCachedLayoutGroup> extraGroups;
};

// A new vertex array object's texture coordinate arrays start with size 4
// and type FLOAT (GL 4.6 compatibility profile, section 10.3.1 and table
// 23.5), like the other client arrays below.
inline std::array<GLCompatClientArrayState, 32> initialCompatTexCoordArrays() {
    std::array<GLCompatClientArrayState, 32> arrays{};
    arrays.fill(GLCompatClientArrayState{false, 4, GL_FLOAT});
    return arrays;
}

struct GLVertexArrayObject {
    std::vector<GLVertexAttributeState> attributes;
    std::vector<GLVertexBindingPoint> bindingPoints;  // GL 4.3 separated format binding points
    // The client arrays start with the values of tables 23.4 and 23.5.
    GLCompatClientArrayState compatVertexArray{false, 4, GL_FLOAT};
    GLCompatClientArrayState compatColorArray{false, 4, GL_FLOAT};
    GLCompatClientArrayState compatSecondaryColorArray{false, 3, GL_FLOAT};
    GLCompatClientArrayState compatEdgeFlagArray;
    GLCompatClientArrayState compatIndexArray{false, 1, GL_FLOAT};
    GLCompatClientArrayState compatNormalArray{false, 3, GL_FLOAT};
    GLCompatClientArrayState compatFogCoordArray{false, 1, GL_FLOAT};
    GLCompatClientArrayState compatTexCoordArray{false, 4, GL_FLOAT};
    std::array<GLCompatClientArrayState, 32> compatTexCoordArrays =
        initialCompatTexCoordArrays();
    void* metalVertexDescriptor = nullptr;
    std::string vertexDescriptorHash;
    std::string vertexDescriptorError;
    std::vector<GLVertexArrayBufferBinding> vertexBufferBindings;
    GLuint elementArrayBuffer = 0;
    bool instantiated = false;
    // True when the object's first bind was glBindVertexArrayAPPLE: the first
    // bind decides whether an object has APPLE or ARB semantics. A popped
    // APPLE object deleted while pushed is re-created by glPopClientAttrib.
    bool appleSemantics = false;
    bool vertexDescriptorDirty = true;
    std::uint32_t attribGeneration = 1;
    std::array<GLVertexArrayCachedLayout, 4> cachedLayouts;
};

struct GLShaderDeclaration {
    std::string name;
    GLenum type = 0;
    GLint arraySize = 1;
    // True if the GLSL source declared this with array syntax —
    // `in float a[1]` (isArray=true, arraySize=1) vs `in float a`
    // (isArray=false, arraySize=1). Needed because GL 4.6 §7.3.1
    // says array variables report their resource name with a "[0]"
    // suffix even when they have a single element. `arraySize`
    // alone can't distinguish the two cases because the
    // GL_ARRAY_SIZE query returns 1 for both.
    bool isArray = false;
    // Sized array dimensions in declaration order. Simple arrays keep
    // one dimension; arrays-of-arrays carry the outer-to-inner shape
    // without changing arraySize's top-level GL query meaning.
    std::vector<GLint> arrayDimensions;
    GLint explicitLocation = -1;
    // `layout(index=N)` on a fragment output — dual-source-blend
    // color index per GL 4.6 §15.2. -1 = unspecified.
    GLint explicitIndex = -1;
    // `layout(component = N)` on a stage input or output: the first
    // component of the location the variable occupies. -1 = unspecified,
    // which GL_LOCATION_COMPONENT reports as 0 (GL 4.6 §7.3.1.1).
    GLint explicitComponent = -1;
    // RC-D08: explicit `layout(binding=N)` qualifier from the GLSL source.
    // -1 means no explicit binding was specified.  The GLSL scanner
    // (`extractLayoutQualifiers`) populates this when it finds a
    // `binding = N` token inside a `layout(...)` block.  Propagated through
    // `appendDeclarationsAsUniforms` into `GLProgramUniformInfo` and from
    // there into the GL 4.3 program-resource introspection table.
    GLint explicitBinding = -1;
    // Byte offset from `layout(offset = N)` on an `atomic_uint`
    // uniform. Required for GL_ATOMIC_COUNTER_BUFFER introspection
    // (BUFFER_DATA_SIZE covers the full offset range of active
    // counters in a binding). -1 = unspecified (GLSL treats that
    // as "append", we default to 0 when first counter of a binding).
    GLint explicitOffset = -1;
    // Image format qualifier from `layout(rgba32f)`, `layout(rg32f)`,
    // `layout(rgba8)`, etc. on an image load/store uniform. Stored
    // as the internal-format GLenum (GL_RGBA32F, GL_RG32F, GL_RGBA8,
    // ...). 0 = unspecified. Cross-stage link validation compares
    // this alongside the uniform type so a program that declares
    // the same image with different format qualifiers in different
    // stages fails link correctly (GL 4.6 §7.4.1 + §4.4.8.2).
    GLenum imageFormat = 0;
    // True when the declaration came from an ES-profile shader source
    // (`#version NNN es`). ES image uniforms reject glUniform*/DSA
    // unit updates, while desktop core image uniforms keep the GL 4.x
    // unit-setting behavior exercised by the core CTS image tests.
    bool declaredInEsProfile = false;
    // GL_ARB_bindless_texture section 4.4.6: on a sampler or image uniform,
    // 1 when it is declared bindless_sampler or bindless_image (by its own
    // layout or the unit's default), 2 when bound_sampler or bound_image,
    // 0 when neither applies (the uniform is bound).
    std::uint8_t bindlessLayout = 0;
    // Qualifiers the link compares between a producer output and the
    // consumer input of the same name: `invariant` (also set by a later
    // `invariant name;` re-declaration) and the auxiliary storage
    // qualifiers `centroid` and `sample`. A geometry output also carries
    // its `layout(stream = N)` number; 0 is the default stream.
    bool invariant = false;
    bool centroid = false;
    bool sample = false;
    GLint stream = 0;
    // On an entry the declaration scan lists for a member of an input or
    // output block, the block's name (empty on every other entry); and
    // whether the input or output is a per-patch (`patch`) one.
    std::string interfaceBlockName;
    bool perPatch = false;
    // The GLSL version the source declared (110 when it declared none),
    // taken from the original text before any promotion and raised to
    // 420 when GL_ARB_shading_language_420pack is enabled; the invariant
    // rule above applies only below 4.20.
    GLint glslVersion = 0;
    // Phase 8X Group 4d follow-up¹⁵ — GLSL 4.20 / ARB_shading_language_420pack
    // lets uniform declarations carry a default-value initializer, e.g.
    //   uniform vec4 ucolor   = vec4(1.0);
    //   uniform vec4 alphaCtrl = vec4(0.0, 0.0, 0.0, 1.0);
    // Spring's BAR fragment shader template `RenderBuffers.inl` relies on
    // these defaults — the engine never calls glUniform for ucolor/alphaCtrl,
    // so a zero-seeded shadow makes `outColor *= ucolor` evaluate to (0,0,0,0)
    // and the AlphaDiscard branch discards every pixel (black screen).
    // The scanner populates whichever of these three vectors matches the base
    // scalar type of `type`; all three are empty when no initializer is present,
    // in which case linkProgram falls back to zero-seeding. A double-precision
    // uniform keeps its literals as doubles so the seed is exact.
    std::vector<GLfloat> defaultFloats;
    std::vector<GLint>   defaultInts;
    std::vector<GLuint>  defaultUints;
    std::vector<GLdouble> defaultDoubles;
    std::vector<GLint64>  defaultInt64s;
    std::vector<GLuint64> defaultUint64s;
};

struct GLShaderObject {
    GLenum stage = 0;
    // The source text the compile and every link-time pass read. GL 4.6
    // section 7.1: "Changing the source code of a shader object with
    // ShaderSource does not change its compile status or the compiled shader
    // code." Once a compile has succeeded, a ShaderSource keeps its text in
    // pendingSource instead, and this text, the compile status, the info log
    // and the compile's results stay until the next CompileShader compiles
    // the pending text.
    std::string source;
    // Text a ShaderSource loaded after a successful compile, which the next
    // CompileShader compiles (hasPendingSource tells an empty text from
    // none). GetShaderSource and SHADER_SOURCE_LENGTH report it while it is
    // pending: they answer with the strings passed to ShaderSource (section
    // 7.14).
    std::string pendingSource;
    bool hasPendingSource = false;
    // ARB_shading_language_include: the search points of the last
    // CompileShaderIncludeARB (empty after CompileShader); the link-time
    // re-parse of this source resolves #include with them.
    std::vector<std::string> includeSearchPaths;
    std::vector<std::uint32_t> spirv;
    std::string compileLog;
    // The text the last compile produced after rewriting subroutines into
    // plain functions and selector uniforms; empty when the source declares
    // none. The link of a mesh shader with its fragment shader reads it.
    std::string subroutineRewrittenSource;
    bool compiled = false;
    // GL spec: glDeleteShader on a shader still attached to one or more
    // programs flags the object for deletion but does NOT remove it from the
    // object store — the actual erase is deferred until the last detach (or
    // until glDeleteProgram on the final attached program). `attachmentCount`
    // tracks the number of live program attachments, and the entry points in
    // GLContext.mm (attachShader / detachShader / deleteShader / deleteProgram)
    // perform the maybe-erase pass when both deleteRequested is true and the
    // attachment count drops to zero.
    //
    // BAR's standard shader path (rts/Rendering/Shaders/Shader.cpp) follows
    // the `attach → glDeleteShader (RAII deleter at scope exit) → glLinkProgram`
    // ordering — under the eager-erase Phase A behaviour the link-time lookup
    // saw nullptr and bailed with "attached shader is not compiled", masking
    // every real compile result. The deferred-erase semantics restore the
    // spec-mandated behaviour and let the real compileLog reach the diagnostic
    // ring.
    bool deleteRequested = false;
    int attachmentCount = 0;
    // GL_ARB_gl_spirv / GL 4.6 §7.2 — true after a successful
    // `glShaderBinary(GL_SHADER_BINARY_FORMAT_SPIR_V, …)` on this
    // shader, cleared by any subsequent `glShaderSource`. Queryable
    // via `glGetShaderiv(GL_SPIR_V_BINARY_ARB)`. Distinguishes
    // shader objects whose `spirv` field came from a pre-compiled
    // binary (user of `glSpecializeShader`) vs objects whose spirv
    // came from our in-tree glslang path.
    bool isSpirvBinary = false;
    std::string spirvEntryPoint;
    std::unordered_map<std::uint32_t, std::uint32_t> spirvSpecializationConstants;
    std::vector<GLShaderDeclaration> declaredUniforms;
    std::vector<GLShaderDeclaration> declaredInputs;
    std::vector<GLShaderDeclaration> declaredOutputs;
    // Defaults of the leaves of struct-typed uniforms with initializers,
    // named the way reflection names them; consumed at link.
    std::vector<GLShaderDeclaration> declaredStructLeafDefaults;
    // The sampler and image leaves of structure-typed uniforms, with the
    // type the source declares and their bindless layout; consumed at link.
    std::vector<GLShaderDeclaration> declaredStructOpaqueLeaves;
    // Inputs and outputs of a structure type and the members of input and
    // output blocks that carry a location, one entry per program-interface
    // resource; consumed at link.
    std::vector<GLShaderDeclaration> declaredAggregateInputs;
    std::vector<GLShaderDeclaration> declaredAggregateOutputs;
    std::uint32_t advancedBlendSupportMask = 0;
    bool advancedBlendSupportAll = false;
};

struct GLProgramUniformInfo {
    std::string name;
    GLenum type = 0;
    GLint arraySize = 1;
    // A uniform the implementation declared in the program's source: the
    // compatibility rewrite's fixed-function state, the draw parameters,
    // the subroutine selectors. It stays in the executable's uniform
    // storage, where the draw path writes it, and is not part of the
    // GL-visible uniform interface: no query lists it under this name, no
    // lookup finds it and its location is not one of the program's. Built-in
    // uniform state the program reads is listed under its GL name instead.
    // Set at link from where the declaration came from, not from the name
    // alone: a name the application's own source spells is the program's.
    bool implementationInternal = false;
    // True iff the GLSL source used array syntax (see
    // GLShaderDeclaration::isArray). Propagated so
    // resource-interface queries can append the "[0]" suffix even
    // for 1-element arrays.
    bool isArray = false;
    // Full GLSL declaration shape for arrays-of-arrays. `arraySize`
    // is the flattened uniform-location slot count used by glUniform
    // addressing, while this preserves the authored dimensions for
    // glGetUniformLocation("u[i][j]") linearization.
    std::vector<GLint> arrayDimensions;
    GLint location = -1;
    // RC-D06: explicit location from GLSL `layout(location=N)`.  -1 means
    // the author did not specify one and linkProgram assigns a dense
    // sequential location.  When >= 0 the link-time location assignment
    // honours this value so `glGetUniformLocation` returns the
    // author-specified number, matching CTS expectations.
    GLint explicitLocation = -1;
    // RC-D08: explicit binding from GLSL `layout(binding=N)`.  -1 means
    // unspecified.  Propagated into the GL 4.3 resource introspection table.
    GLint explicitBinding = -1;
    // Byte offset from `layout(offset=N)` on an `atomic_uint`
    // uniform (parallel to GLShaderDeclaration::explicitOffset).
    GLint explicitOffset = -1;
    // Propagated from GLShaderDeclaration::declaredInEsProfile.
    bool declaredInEsProfile = false;
    // GL_ARB_bindless_texture section 2.14.4: a sampler or image uniform
    // declared bindless_sampler or bindless_image takes a handle through
    // UniformHandleui64{v}ARB; every other one is bound and refuses it.
    bool bindlessHandleAllowed = false;
    // Phase 8X Group 4d follow-up¹⁵ — parallel to GLShaderDeclaration.
    // linkProgram (appendDeclarationsAsUniforms) forwards these from the
    // shader-stage declarations into the program-level uniform table so
    // the uniformValues seeding switch can read them without walking the
    // per-stage declaration lists a second time.
    std::vector<GLfloat> defaultFloats;
    std::vector<GLint>   defaultInts;
    std::vector<GLuint>  defaultUints;
    std::vector<GLdouble> defaultDoubles;
    std::vector<GLint64>  defaultInt64s;
    std::vector<GLuint64> defaultUint64s;
};

struct GLProgramAttributeInfo {
    std::string name;
    GLenum type = 0;
    GLint location = -1;
    // Conventional compatibility inputs have an internal backend location,
    // but GL exposes their reserved gl_* name as active with no queryable
    // generic attribute location.
    bool conventionalBuiltin = false;
    // True when location came from GLSL layout(location=N) or
    // glBindAttribLocation rather than link-time auto assignment.
    bool locationExplicit = false;
    // First component of the location, from `layout(component = N)`;
    // 0 when the declaration names none.
    GLint component = 0;
    // Array dimension from the GLSL declaration. `in float c[2]`
    // sets arraySize=2, plain `in float c` sets arraySize=1.
    // Carried through so `glGetProgramResourceName(GL_PROGRAM_INPUT,
    // …)` can append the "[0]" suffix that GL 4.6 §7.3.1 mandates
    // for array inputs (CTS `program_interface_query.input-types`).
    GLint arraySize = 1;
    // True iff the GLSL source used array syntax (`in float c[1]`).
    // GL 4.6 §7.3.1 says every array variable reports its name
    // with "[0]" suffix, even when arraySize==1, so we can't
    // derive this from arraySize alone.
    bool isArray = false;
    // Declaration dimensions for arrays-of-arrays. `arraySize`
    // remains the top-level GL_ARRAY_SIZE value, while this carries
    // enough shape to reserve attribute locations and publish outer
    // element resource names.
    std::vector<GLint> arrayDimensions;
};

struct GLProgramUniformValue {
    GLenum type = 0;
    GLint arraySize = 1;
    std::vector<GLfloat> floats;
    std::vector<GLint> ints;
    std::vector<GLuint> uints;
    std::vector<GLdouble> doubles;  // CPU-side shadow for f64→f32 narrowing (lossless glGetUniformdv readback)
    std::vector<std::uint32_t> df64TransportWords;  // per double: the binary64 pattern's low and high words, the shader's uint2
    std::vector<std::int64_t> int64s;    // GL_ARB_gpu_shader_int64: the value as set, 8-byte components
    std::vector<std::uint64_t> uint64s;
};

// GL 4.3 program resource introspection — per-resource entry used by
// glGetProgramInterfaceiv / glGetProgramResourceiv / etc.
struct GLProgramResourceEntry {
    std::string name;
    GLenum type = 0;          // GL_FLOAT, GL_FLOAT_VEC4, etc.
    GLint location = -1;      // uniform location (glGetUniformLocation)
    GLint binding = -1;       // RC-D08: explicit layout(binding=N), -1 = unspecified
    GLint arraySize = 1;
    // For GL subroutine implementation resources this is the public
    // subroutine index returned by glGetSubroutineIndex. It differs
    // from the resource-table position when layout(index=N) is used.
    GLint subroutineIndex = -1;
    // Array dimensions in declaration order for resources that need
    // multidimensional array-element location flattening. arraySize is
    // still the product/count reported through GL_ARRAY_SIZE.
    std::vector<GLint> arrayDimensions;
    // GL 4.6 §7.3.1 distinguishes "scalar/vector uniform with
    // arraySize=1" (reports GL_ARRAY_SIZE=1) from "unbounded array
    // uniform with arraySize=0" (reports GL_ARRAY_SIZE=0). Both end
    // up with arraySize=0 in SPIRV-Cross's raw reflection, so we
    // need an explicit flag. Also drives the "compute array stride
    // only for array members" branch in glGetActiveUniformsiv.
    bool isArray = false;
    GLint offset = -1;        // byte offset within block (-1 = N/A)
    GLint blockIndex = -1;    // parent block index (-1 = not in a block)
    GLbitfield referencedBy = 0; // bitmask: 1=vertex, 2=fragment, 4=compute, etc.
    bool isRowMajor = false;  // GL_UNIFORM_IS_ROW_MAJOR for matrix block members
    GLint arrayStride = -1;   // byte stride between array elements, -1 for non-block
    GLint matrixStride = -1;  // byte stride between matrix columns/rows, -1 for non-block
    // Dual-source blending index (0 or 1) for fragment outputs.
    // Set by glBindFragDataLocationIndexed per GL 4.6 §15.2.
    // Non-output resources keep the default 0.
    GLint locationIndex = 0;
    // GL 4.6 §7.3.1.1 `GL_LOCATION_COMPONENT`: the first component of the
    // location an input or output occupies, from `layout(component = N)`;
    // 0 when the declaration names none.
    GLint locationComponent = 0;
    // Only populated for block entries (UNIFORM_BLOCK,
    // SHADER_STORAGE_BLOCK, ATOMIC_COUNTER_BUFFER,
    // TRANSFORM_FEEDBACK_BUFFER). Indices of the block's
    // members into the corresponding member-level resource
    // table (resourceUniforms for UBOs, resourceBufferVariables
    // for SSBOs). Drives GL_NUM_ACTIVE_VARIABLES /
    // GL_ACTIVE_VARIABLES queries.
    std::vector<GLint> activeVariables;
    // GL 4.6 §7.3.1 `GL_ATOMIC_COUNTER_BUFFER_INDEX`: for a uniform
    // whose type is `atomic_uint`, index of the owning
    // ATOMIC_COUNTER_BUFFER in the program's
    // resourceAtomicCounterBuffers table; -1 for any non-atomic
    // uniform. Populated at link time after the ATOMIC_COUNTER_BUFFER
    // entries are built.
    GLint atomicCounterBufferIndex = -1;
    // GL 4.6 §7.6.3 the byte offset of an atomic_uint counter inside
    // its ATOMIC_COUNTER_BUFFER binding (from
    // `layout(offset=N)`). -1 for non-atomic uniforms.
    GLint atomicCounterOffset = -1;
    // GL 4.6 §7.3.1 `GL_TOP_LEVEL_ARRAY_SIZE` for a buffer variable
    // (SSBO member): the number of active array elements of the
    // top-level block member that contains this variable. 1 for
    // scalar top-level members, N for `TopType a[N]`, 0 for
    // unbounded. Only meaningful on GL_BUFFER_VARIABLE entries.
    GLint topLevelArraySize = 1;
    // GL 4.6 §7.3.1 `GL_TOP_LEVEL_ARRAY_STRIDE` byte stride between
    // consecutive top-level array elements. 0 for non-array
    // top-level members.
    GLint topLevelArrayStride = 0;
    // GL 4.6 §7.3.1 `GL_IS_PER_PATCH`: true when a TCS output or
    // TES input was declared with the `patch` storage qualifier.
    bool isPerPatch = false;
    // Runtime-only transform feedback packing metadata. These fields are
    // populated on GL_TRANSFORM_FEEDBACK_VARYING entries when the public
    // varying name is a struct leaf such as `Blk.v[0].a`.
    std::string tfSourceName;
    GLint tfComponentOffset = 0;
    GLint tfComponentCount = 0;
    // GL 4.6 §7.3.1 GL_TRANSFORM_FEEDBACK_BUFFER_INDEX (on a
    // TRANSFORM_FEEDBACK_VARYING: index of its buffer in the
    // TRANSFORM_FEEDBACK_BUFFER table, -1 when unknown) and
    // GL_TRANSFORM_FEEDBACK_BUFFER_STRIDE (bytes per vertex of that
    // buffer; on both interfaces). Filled for shader-declared layouts.
    GLint tfBufferIndex = -1;
    GLint tfBufferStride = 0;
};

// F58-b / F39-B: one transform-feedback capture declared by the xfb
// stage's xfb_buffer / xfb_offset / xfb_stride qualifiers (SPIR-V
// XfbBuffer / Offset / XfbStride decorations). Built at link time; the
// i-th entry describes resourceTransformFeedbackVaryings[i]. The record
// fields address the leaf inside the emulated vertex record
// (appgl::EmulatedDraw): the entry whose varyingLocations value is
// `location`, then `scalarOffset` scalars into it.
struct GLTransformFeedbackShaderCapture {
    std::string name;
    GLenum type = 0;
    GLint arraySize = 1;
    bool isArray = false;
    std::uint32_t buffer = 0;        // xfb_buffer binding index
    std::uint32_t offset = 0;        // byte offset inside the per-vertex record
    std::uint32_t stride = 0;        // per-vertex stride of `buffer` (bytes)
    std::uint32_t location = 0;
    std::uint32_t varId = 0;         // record-entry identity (OpVariable id, member | ~0u)
    std::uint32_t memberIndex = ~0u;
    std::uint32_t scalarOffset = 0;
    std::uint32_t scalarCount = 0;
    std::uint8_t scalarBytes = 4;
    std::uint8_t baseType = 0;       // 0=float, 1=int, 2=uint
};

// Cached uniform locations for the synthesized `appgl_*` fixed-function
// matrix uniforms produced by the compat-shader rewriter (see
// src/shader/CompatShaderRewrite.h). Filled in at link time by scanning
// programObject->uniforms by name; the draw-time matrix push reads each
// non-negative slot and writes the corresponding Matrix4 from the
// per-context MatrixStateMirror into programObject->uniformValues. A
// slot stays at -1 when the original (compat) shader source did not
// reference the corresponding gl_* identifier — there's nothing to push
// for that program in that case.
struct GLSynthesizedMatrixSlots {
    GLint modelView = -1;
    GLint projection = -1;
    GLint modelViewProjection = -1;
    GLint modelViewInverse = -1;
    GLint projectionInverse = -1;
    GLint modelViewProjectionInverse = -1;
    GLint normal = -1;
    // Texture matrix is stored in the rewriter as `mat4 appgl_TextureMatrix[8]`.
    // GL's uniform reflection assigns one location to the array's first
    // element and contiguous locations to subsequent elements; this slot
    // holds the location of `[0]`, and the draw-time push iterates
    // texture units via `texture + i`.
    GLint texture = -1;
    // Additional fixed-function state synthesized by the compat rewriter.
    GLint textureEnvColor = -1;
    GLint lightModelAmbient = -1;
    GLint fogColor = -1;
    GLint fogDensity = -1;
    GLint fogStart = -1;
    GLint fogEnd = -1;
    GLint fogScale = -1;
    GLint legacyClipPlanes = -1;
    // The enabled subset of the legacy clip planes (GL_CLIP_PLANEi off ->
    // vec4(0)): what the synthesized gl_ClipDistance[] dots against.
    GLint legacyClipPlanesEnabled = -1;
    GLint vertexProgramTwoSide = -1;
    // GL_CLAMP_VERTEX_COLOR as the id of the stage that clamps (0 = none).
    GLint clampVertexColor = -1;
    // gl_DepthRange.{near,far,diff} flattened by the compat rewriter into
    // three scalar `appgl_DepthRange*` uniforms.
    GLint depthRangeNear = -1;
    GLint depthRangeFar = -1;
    GLint depthRangeDiff = -1;
    // gl_NormalScale — derived from the normal matrix, not a separate
    // piece of tracked state.
    GLint normalScale = -1;
    // Fixed-function uniform aggregates bridged by
    // appendFixedFunctionAggregateBridges (P4): texture-matrix variants,
    // materials, light-model/light products, point parameters, texgen
    // planes and the per-field gl_LightSource arrays.
    GLint textureMatrixTranspose = -1;
    GLint textureMatrixInverse = -1;
    GLint textureMatrixInverseTranspose = -1;
    // ambient, diffuse, specular, emission, shininess
    std::array<GLint, 5> frontMaterial{{-1, -1, -1, -1, -1}};
    std::array<GLint, 5> backMaterial{{-1, -1, -1, -1, -1}};
    GLint frontLightModelProductSceneColor = -1;
    GLint backLightModelProductSceneColor = -1;
    // ambient, diffuse, specular — each a vec4[8] array uniform base.
    std::array<GLint, 3> frontLightProduct{{-1, -1, -1}};
    std::array<GLint, 3> backLightProduct{{-1, -1, -1}};
    // size, sizeMin, sizeMax, fadeThresholdSize, distanceConstantAttenuation,
    // distanceLinearAttenuation, distanceQuadraticAttenuation
    std::array<GLint, 7> pointParameters{{-1, -1, -1, -1, -1, -1, -1}};
    // S, T, R, Q
    std::array<GLint, 4> eyePlanes{{-1, -1, -1, -1}};
    std::array<GLint, 4> objectPlanes{{-1, -1, -1, -1}};
    // ambient, diffuse, specular, position, halfVector, spotDirection,
    // spotExponent, spotCutoff, spotCosCutoff, constantAttenuation,
    // linearAttenuation, quadraticAttenuation — each an [8] array uniform.
    std::array<GLint, 12> lightSourceFields{
        {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1}};

    bool hasAnyFixedFunctionAggregate() const {
        if (textureMatrixTranspose >= 0 || textureMatrixInverse >= 0 ||
            textureMatrixInverseTranspose >= 0 ||
            frontLightModelProductSceneColor >= 0 ||
            backLightModelProductSceneColor >= 0) {
            return true;
        }
        for (GLint s : frontMaterial) if (s >= 0) return true;
        for (GLint s : backMaterial) if (s >= 0) return true;
        for (GLint s : frontLightProduct) if (s >= 0) return true;
        for (GLint s : backLightProduct) if (s >= 0) return true;
        for (GLint s : pointParameters) if (s >= 0) return true;
        for (GLint s : eyePlanes) if (s >= 0) return true;
        for (GLint s : objectPlanes) if (s >= 0) return true;
        for (GLint s : lightSourceFields) if (s >= 0) return true;
        return false;
    }

    bool hasAny() const {
        return modelView >= 0 || projection >= 0 || modelViewProjection >= 0 ||
               modelViewInverse >= 0 || projectionInverse >= 0 ||
               modelViewProjectionInverse >= 0 || normal >= 0 || texture >= 0 ||
               textureEnvColor >= 0 || lightModelAmbient >= 0 ||
               fogColor >= 0 || fogDensity >= 0 || fogStart >= 0 ||
               fogEnd >= 0 || fogScale >= 0 || legacyClipPlanes >= 0 ||
               legacyClipPlanesEnabled >= 0 ||
               vertexProgramTwoSide >= 0 || clampVertexColor >= 0 ||
               depthRangeNear >= 0 ||
               depthRangeFar >= 0 || depthRangeDiff >= 0 ||
               normalScale >= 0 || hasAnyFixedFunctionAggregate();
    }
};

struct GLSamplerBindingRecipeEntry {
    std::string name;
    GLint uniformLocation = -1;
    GLint samplerArraySize = 1;
    GLenum samplerGLType = 0;
    GLenum preferredTarget = 0;
    std::uint32_t metalBinding = 0;
    bool collapsedDirectSamplerArray = false;
    // A hoisted opaque leaf array ("s[4].tex") has one GL uniform per element:
    // the value of element i lives at uniformValues[elementLocations[i]]
    // .ints[elementIndices[i]]. Empty for every other binding.
    std::vector<GLint> elementLocations;
    std::vector<GLint> elementIndices;
};

struct GLSamplerBindingStageRecipe {
    bool valid = false;
    std::uint64_t generation = 0;
    const ShaderReflection* reflection = nullptr;
    const void* reflectionSampledData = nullptr;
    std::size_t reflectionSampledCount = 0;
    const std::string* stageMSL = nullptr;
    const char* stageMSLData = nullptr;
    std::size_t stageMSLSize = 0;
    const void* uniformData = nullptr;
    std::size_t uniformCount = 0;
    bool usesSparseSampledSidecars = false;
    bool usesMSSampledSidecars = false;
    bool stageUsesArgumentBufferSet0 = false;
    std::size_t bindingReserve = 0;
    std::vector<GLSamplerBindingRecipeEntry> entries;
};

struct GLSamplerBindingRecipeCache {
    GLSamplerBindingStageRecipe fragment;
    GLSamplerBindingStageRecipe vertex;
};

// S25 state_resolve memo: a process-global monotonic serial, stamped on every
// GLProgramObject construction (the SOLE assignment — move carries it via the
// defaulted move ctor; copy is deleted → no serial conflation). The MSL-FNV memo
// folds it into the identity so a freed program's MSL {addr,size,data} reused by
// a NEW program (different serial) cannot alias a stale entry — the ABSOLUTE
// use-after-free guard. Never reused (64-bit monotonic). 0 reserved = unset →
// the memo fail-safe (skip + recompute).
inline std::uint64_t nextGLProgramObjectSerial() {
    static std::atomic<std::uint64_t> counter{1};
    return counter.fetch_add(1, std::memory_order_relaxed);
}

struct ArbGeometryShader4Requests {
    GLenum inputType = GL_TRIANGLES;
    GLenum outputType = GL_TRIANGLE_STRIP;
    GLint verticesOut = 0;
};

// GL 4.6 section 7.5: one shader as the link that made a program's
// executable read it, kept for the program's binary: its stage and either
// its compiled source text with the include search points it was compiled
// with, or its SPIR-V module with the entry point and the specialization
// constants SpecializeShader gave it.
struct GLProgramBinaryUnit {
    GLenum stage = 0;
    bool spirvModule = false;
    std::string source;
    std::vector<std::string> includeSearchPaths;
    std::vector<std::uint32_t> spirv;
    std::string spirvEntryPoint;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> spirvSpecializationConstants;
};

// The inputs of the link that made a program's executable: what the
// runtime's program binary holds (GLContextShaderProgramBinary.inc.mm). The
// binding requests are sorted by name.
struct GLProgramBinaryLinkInputs {
    std::vector<GLProgramBinaryUnit> units;
    std::vector<std::pair<std::string, GLuint>> attribLocations;
    std::vector<std::pair<std::string, GLuint>> fragDataLocations;
    std::vector<std::pair<std::string, GLuint>> fragDataLocationIndices;
    std::vector<std::string> transformFeedbackVaryings;
    GLenum transformFeedbackBufferMode = GL_INTERLEAVED_ATTRIBS;
    bool separable = false;
    GLenum geometryInputType = GL_TRIANGLES;
    GLenum geometryOutputType = GL_TRIANGLE_STRIP;
    GLint geometryVerticesOut = 0;
    // The named strings of ARB_shading_language_include in effect at the
    // link, kept when a shader could include one.
    bool namedStringsKept = false;
    std::vector<std::pair<std::string, std::string>> namedStrings;
};

// GL 4.6 section 7.3: what the draw of a program pipeline writes into the
// object of the pipeline's vertex program when it composes the pipeline's
// stages on it (the fragment stage and the interface between the two),
// kept from the first such draw after the program's link, so that the
// program draws with the stages its own link made once it is the current
// program again. importedValues: each location the composition gave a
// value of the fragment program, with the value the location held before
// (hadValue false: none) and the value given.
struct GLProgramSpliceOwnStages {
    std::string vertexMSL;
    std::string fragmentMSL;
    bool fragmentMslHasFlatInputs = false;
    bool fragmentMslUsesArgumentBuffer = false;
    bool fragmentMslUsesFragCoordParams = false;
    ShaderReflection fragmentReflection;
    std::vector<GLProgramResourceEntry> pipelineFragmentOutputs;
    bool pipelineFragmentOutputsValid = false;
    std::vector<GLProgramUniformInfo> uniforms;
    std::vector<GLProgramResourceEntry> resourceAtomicCounterBuffers;
    struct ImportedValue {
        bool hadValue = false;
        GLProgramUniformValue before;
        GLProgramUniformValue imported;
    };
    std::unordered_map<GLint, ImportedValue> importedValues;
};

struct GLProgramObject {
    // Phase 3f-11: explicit special members declared here + defined
    // in GLObjectStore.cpp, where appgl::interp::SpirvModule is a
    // complete type. Necessary so `std::unique_ptr<SpirvModule>`
    // cache fields (below) can be destroyed cleanly without
    // dragging ShaderInterpreter.h into this widely-included header.
    GLProgramObject();
    ~GLProgramObject();
    GLProgramObject(const GLProgramObject&) = delete;
    GLProgramObject& operator=(const GLProgramObject&) = delete;
    GLProgramObject(GLProgramObject&&) noexcept;
    GLProgramObject& operator=(GLProgramObject&&) noexcept;

    std::vector<GLuint> attachedShaders;
    std::string linkLog;
    std::string validateLog;
    // True when this object owns a usable executable. An active
    // ARB_geometry_shader4 failed relink leaves the previous executable
    // installed; ordinary core links retain the pre-c2 behavior. The status
    // below mirrors `linked` except for that ARB compatibility case.
    bool linked = false;
    bool lastLinkSucceeded = false;
    // GL 4.6 core section 7.3: when a re-link of a program fails, the link
    // status reads FALSE and the program cannot be made current, but the
    // executable it had stays part of the current rendering state until
    // UseProgram, UseProgramStages or BindProgramPipeline removes it. True
    // while that executable, restored by the failed link, is the program's;
    // `linked` stays false for the queries that ask for a successful link.
    bool executableKeptAfterFailedLink = false;
    // Whether a draw with this program current uses its executable.
    bool hasExecutable() const {
        return linked || executableKeptAfterFailedLink;
    }
    bool validated = false;
    // GL 4.1 (ARB_separate_shader_objects) — GL_PROGRAM_SEPARABLE
    // flag set via `glProgramParameteri`. When true, glLinkProgram
    // accepts incomplete stage combinations (e.g. a GS-only or a
    // GS+FS program) because the pipeline object supplies the
    // missing stages at draw time. After a successful link,
    // `glGetProgramiv(GL_PROGRAM_SEPARABLE)` reads this mutable
    // request back; never-linked programs report the linked snapshot.
    bool separable = false;
    // Link-time snapshot updated only on successful linkProgram.
    // glProgramParameteri mutates `separable` above for the next link;
    // pipeline legality checks use this linked snapshot.
    bool separableLinked = false;
    // GL_ARB_geometry_shader4 program parameters are requests for the next
    // link, distinct from the current executable's gs* metadata below.
    // They remain queryable before link and after a failed relink.
    ArbGeometryShader4Requests arbGeometryShader4;
    // GL 4.6 section 7.5: PROGRAM_BINARY_RETRIEVABLE_HINT as
    // ProgramParameteri last set it, and the value in effect, which a
    // successful LinkProgram or ProgramBinary takes from it.
    bool binaryRetrievableHintRequested = false;
    bool binaryRetrievableHint = false;
    // The inputs of the link that made the current executable, kept for
    // GetProgramBinary; null while the program has no successfully linked
    // executable.
    std::shared_ptr<const GLProgramBinaryLinkInputs> binaryLinkInputs;
    // The program binary of binaryLinkInputs, made on first request.
    mutable std::vector<std::uint8_t> binaryBytes;
    // Stage bits present in the most recently linked executable.
    // Unlike attachedShaders, this survives glCreateShaderProgramv's
    // attach-link-detach flow for separable program pipeline stages.
    GLbitfield linkedStageBits = 0;
    // The stages of linkedStageBits whose code the link synthesized for
    // fixed-function processing (a compatibility program without a
    // shader of that stage): the code is not the application's.
    GLbitfield synthesizedStageBits = 0;
    // The stages of the executable the application's shaders supply: a
    // program holds executable code for those stages
    // (GL_EXT_separate_shader_objects binds a program to a stage).
    GLbitfield applicationStageBits() const {
        return linkedStageBits & ~synthesizedStageBits;
    }
    // Monotonic structural identity for the linked shader/reflection payload.
    // Phase-2 draw-key memoization uses this to trust cached reflection shape
    // only across draws from the same context-local program executable.
    std::uint64_t executableGeneration = 1;
    // S25 state_resolve memo: process-global monotonic object serial (never
    // reused). Stamped here at construction (default-member-init → runs for the
    // defaulted default ctor); carried on move; copy deleted. The memo identity
    // uses it as the absolute realloc/use-after-free guard across program
    // create/delete churn (the class that defeats pointer-identity).
    std::uint64_t objectSerial = nextGLProgramObjectSerial();
    // S25 ABA fix (c): true when this program is used as a pipeline-splice
    // CONTAINER (resolveDrawProgram / resolvePipelineEmulationProgram /
    // ensurePipelineTessSynthesizedProgram) whose vertex/fragment MSL is
    // re-derived per draw IN PLACE (same buffer, no relink → flat serial+gen).
    // Such MSL is inherently volatile, so the MSL-FNV memo MUST skip it
    // (recompute fresh) — folding any cheap {ptr,size,serial,gen} key can't
    // catch a same-buffer same-length content rewrite. One-way latch.
    bool mslVolatile = false;
    mutable bool phase2ProgramStructuralFingerprintValid = false;
    mutable GLuint phase2ProgramStructuralFingerprintProgram = 0;
    mutable std::uint64_t phase2ProgramStructuralFingerprintGeneration = 0;
    mutable std::uint64_t phase2ProgramStructuralFingerprint = 0;
    bool deleteRequested = false;
    std::vector<GLProgramUniformInfo> uniforms;
    std::vector<GLProgramAttributeInfo> attributes;
    std::unordered_map<GLint, GLProgramUniformValue> uniformValues;
    // Emulation-only view for separable program pipelines whose stages
    // are temporarily copied onto one GLProgramObject. Stage-local
    // uniforms can have identical names and locations across source
    // programs (notably subroutine dispatch uniforms), so CPU/GPU
    // emulation paths consult these per-stage snapshots when valid.
    std::array<std::vector<GLProgramUniformInfo>, 6> pipelineEmulationStageUniforms;
    std::array<std::unordered_map<GLint, GLProgramUniformValue>, 6> pipelineEmulationStageUniformValues;
    std::array<bool, 6> pipelineEmulationStageUniformsValid{};
    // The snapshot of a stage was taken from this program's own values
    // (the vertex program a program pipeline's stages are composed on).
    std::array<bool, 6> pipelineEmulationStageFromSelf{};
    // The fragment program whose stage a program pipeline's draw composed
    // on this program (the fragment stage's snapshot), 0 when none or when
    // the stage is this program's own.
    GLuint composedFragmentSourceProgram = 0;
    // Set while a program pipeline's draw has composed its stages on this
    // program's object (GLProgramSpliceOwnStages).
    std::unique_ptr<GLProgramSpliceOwnStages> spliceOwnStages;
    GLuint pipelineEmulationFragmentProgram = 0;
    GLint pipelineEmulationFragmentVertexProgramTwoSideSlot = -1;
    std::unordered_map<std::string, GLuint> requestedAttribLocations;
    // Pre-link mapping set by `glBindFragDataLocation(program, color,
    // name)`. GL 4.6 §15.2 — these bindings take effect on the next
    // link. The linker consults this map to assign
    // GL_PROGRAM_OUTPUT locations, overriding any GLSL
    // `layout(location=N)` qualifier. Array outputs consume
    // `arraySize` consecutive locations starting at the bound color.
    std::unordered_map<std::string, GLuint> requestedFragDataLocations;
    // Parallel map for the dual-source-blend index (0 or 1) set
    // by `glBindFragDataLocationIndexed`. Default 0 for any
    // output bound via plain `glBindFragDataLocation` or
    // `layout(location=N)`; only named outputs bound with
    // `glBindFragDataLocationIndexed(program, color, 1, name)`
    // get the index-1 slot for dual-source blending.
    std::unordered_map<std::string, GLuint> requestedFragDataLocationIndices;
    GLSynthesizedMatrixSlots synthesizedMatrixSlots;
    // Hidden uniforms synthesized for shader draw parameters on Metal paths.
    GLint shaderDrawIDUniformLocation = -1;
    GLint shaderBaseVertexUniformLocation = -1;
    GLint shaderBaseInstanceUniformLocation = -1;

    // Tessellation program properties (extracted from SPIR-V at link time).
    GLint tessControlOutputVertices = 0;
    GLenum tessGenMode = GL_TRIANGLES;     // GL_TRIANGLES, GL_QUADS, GL_ISOLINES
    GLenum tessGenSpacing = GL_EQUAL;      // GL_EQUAL, GL_FRACTIONAL_EVEN, GL_FRACTIONAL_ODD
    GLenum tessGenVertexOrder = GL_CCW;    // GL_CCW, GL_CW
    GLboolean tessGenPointMode = GL_FALSE;
    bool hasTessellation = false;

    // Translated shader pipeline (populated at link time when the shader
    // compiler is available).  The MSL sources are consumed by MetalFrameGraph
    // to create MTLRenderPipelineState on first draw.
    std::string vertexMSL;
    std::string fragmentMSL;
    bool vertexMslUsesArgumentBuffer = false;
    bool fragmentMslUsesArgumentBuffer = false;
    bool vertexMslWritesRenderTargetArrayIndex = false;
    bool vertexMslWritesViewportArrayIndex = false;
    bool vertexMslHasClipControlYSignParameter = false;
    bool fragmentMslUsesFragCoordParams = false;
    // The fragment stage declares flat inputs ([[flat]] / [[user(locnN), flat]]);
    // Metal feeds them from the FIRST vertex of a primitive, GL from the
    // provoking vertex, so the draw rotates primitives when they differ.
    bool fragmentMslHasFlatInputs = false;
    bool gsPassThroughFragmentMslHasFlatInputs = false;
    // A pipeline container's fragment outputs: those of the pipeline's
    // fragment program, not the vertex program's declared outputs.
    std::vector<GLProgramResourceEntry> pipelineFragmentOutputs;
    bool pipelineFragmentOutputsValid = false;
    // GL 4.6 compat §13.4: with a vertex shader active, glShadeModel(GL_FLAT)
    // flat-shades the built-in colour varyings that carry no interpolation
    // qualifier of their own. Metal fixes interpolation on the fragment input
    // member, so the link keeps a second fragment MSL whose qualifier-less
    // colour transports are [[flat]]; a draw under GL_FLAT selects it.
    bool fragmentColorInputsShadeModelControlled = false;
    bool fragmentSecondaryColorInputsShadeModelControlled = false;
    std::string fragmentMSLFlatColors;
    // Metal-native tessellation pipeline MSL (Phase 1 of the metal-tess
    // project). Populated at link time for tess programs with SPIRV-Cross's
    // tess options forced on, so TCS is emittable as a compute kernel and
    // TES as a `vertex` function post-tessellator. Consumed by
    // MetalFrameGraph to build the tess compute + render pipeline states.
    // Empty for non-tess programs.
    std::string tessControlMSL;
    std::string tessEvalMSL;
    // Sprint 5 Phase 1 — Phase 3 gate widening signal: this program had
    // no real TCS at link time; the tessControlMSL above came from a
    // synthesized passthrough TCS (GL spec §11.2.4 — TES-only programs
    // use VS outputs directly + glPatchParameterfv defaults for tess
    // levels). Encoder uses this signal to host-populate factorBufFull
    // from `state->tessellationState().defaultOuter/InnerLevel` after
    // TCS-compute runs (synth TCS writes 1.0 defaults to factorBufFull
    // via Path L extension's TCS dual-write; host overwrite injects the
    // user-set glPatchParameterfv values).
    bool tessControlSynthesized = false;
    // Phase 3 of metal-tess: VS emitted as a Metal compute kernel with
    // `capture_output_to_buffer=true`. When a tess program has VS
    // outputs the TCS reads, this kernel runs per-vertex and writes
    // them into a buffer that the TCS compute dispatch consumes via
    // its stage-input descriptor. Empty when no VS outputs exist or
    // for non-tess programs. `vertexMSL` above keeps the traditional
    // `vertex` shader form for non-tess paths (still used by
    // encodeTranslatedDraw when this program is bound to a non-tess
    // draw, which shouldn't happen — but the MSL is cheap to keep).
    std::string tessVertexAsComputeMSL;
    // Phase 3B [metal-tess-TF] groundwork: TES emitted as a Metal
    // compute kernel for the TF-capture draw path. Empty under
    // Phase 3 groundwork (the SPIRV-Cross fork patch that actually
    // changes emission lands in Phase 3B.2); the field + its
    // retained pipeline state are in place so the link path + probe
    // + draw gate can be extended without touching GLProgramObject
    // again.
    std::string tessEvalAsComputeMSL;
    // Phase 3B.5 [metal-tess-TF]: reflected TES output struct layout
    // (per-member name + byte offset + byte size). Used by the
    // TF-capture encoder to locate each GL-declared TF varying by
    // name in the emitted `main0_out` struct and copy the per-vertex
    // bytes into the bound TF buffer at GL's interleaved/separate
    // layout. Empty for non-tess / non-Phase-3B programs.
    appgl::StageOutputLayout tessEvalOutputLayout;
    // Reflections for the tess compute stages. Used to build the
    // per-dispatch default-uniform bytes so TCS / VS-compute / TES-
    // compute can read glUniform* values (CTS tess_invariance + the
    // getAmountOfVerticesGeneratedByTessellator counter program use
    // uniform-fed tess factors and were stuck in the CPU fallback
    // until these were plumbed).
    ShaderReflection tessControlReflection;
    ShaderReflection tessVertexAsComputeReflection;
    ShaderReflection tessEvalAsComputeReflection;
    ShaderReflection vertexReflection;
    ShaderReflection fragmentReflection;
    // Reflection for the geometry stage, harvested from SPIRV-Cross
    // even though the GS is CPU-emulated and the MSL output isn't
    // used for a Metal pipeline. The reflection is usage-based —
    // it lists only the UBOs, SSBOs, and default-uniform-block
    // members the GS actually accesses (via OpAccessChain). Used
    // by `GL_REFERENCED_BY_GEOMETRY_SHADER` queries on
    // glGetProgramResourceiv so CTS
    // `program_resource.program_resource` gets correct per-resource
    // answers.
    ShaderReflection geometryReflection;
    bool hasTranslatedPipeline = false;
    std::uint32_t advancedBlendSupportMask = 0;
    bool advancedBlendSupportAll = false;

    // CPU GS emulation. Set at link time by
    // `detectGeometryEmulatable` when the program has a GS stage
    // whose SPIR-V the interpreter can handle. `geometrySpirv` is
    // copied from the GS shader object so it survives even if the
    // shader is detached + deleted before draw time. drawArrays
    // branches on `geometryEmulated` before the normal translated-
    // pipeline path. See docs/geometry-shader-emulation.md.
    bool geometryEmulated = false;
    // True only for an executable whose geometry stage was produced from an
    // active GL_ARB_geometry_shader4 directive through the link-local view.
    bool usesArbGeometryShader4LinkView = false;
    // The vertex stage's gl_ClipDistance[] is the compat rewriter's synthesis
    // from gl_ClipVertex / the enabled planes, not a user write: an emulated
    // GS may ignore it (the GS owns clipping) instead of refusing emulation.
    bool vertexClipDistanceSynthesized = false;
    // Narrow override for GS programs where the VS writes clip/cull
    // distances. Those remain unsafe for the synthetic raster path, but
    // TF-configured programs still need CPU GS execution under rasterizer
    // discard so captures observe GS outputs instead of the VS fallback.
    bool geometryEmulatedTransformFeedbackOnly = false;
    std::string geometryEmulationDiagnostic;
    std::vector<std::uint32_t> geometrySpirv;
    // Tessellation-emulation flag. Set by
    // `appgl::detectTessellationEmulatable` at link time when the
    // program has a TES stage whose SPIR-V the CPU tessellation
    // emulator can handle (§11.2.2 / §11.2.3). Scaffolding only
    // through iter 162 — flag stays false and drawArrays falls
    // through to the existing path. Full tess CPU emulation lands
    // in iters 163+. See src/shader/TessellationEmulator.{h,cpp}.
    bool tessellationEmulated = false;
    // Phase-3f-2: set when the TES body can be run through the GSE
    // Interpreter (runTesForVertex) per generated vertex rather than
    // reduced to an affine mapping. Orthogonal to `tessellationEmulated`
    // — a program gets the interpreter path when the passthrough
    // matcher REJECTS but the classifier says the body is safe to
    // walk. Gated by the same `APPGL_ENABLE_TESS_EMUL=1` opt-in.
    bool tessellationInterpreted = false;
    // Phase-3f-4: set when the TCS body is interpretable (reads only
    // gl_PrimitiveID / gl_InvocationID / gl_PatchVerticesIn, writes
    // gl_TessLevel* + SSBOs). Orthogonal to `tessellationInterpreted`
    // in principle (a program can have an interpretable TCS + a
    // passthrough-matched TES) but both draw through the same
    // interpreter + domain generator. Gated by APPGL_ENABLE_TESS_EMUL=1.
    bool tessControlInterpreted = false;
    // Phase-3c/3d: when tessellationEmulated is set via the
    // passthrough matcher, these record how to derive each of the 4
    // gl_Position components from a (u,v,w) domain coord at draw time.
    //   tessPositionMapping[i] >= 0 →
    //     gl_Position.i = tessCoord[mapping] * scale[i] + offset[i]
    //   tessPositionMapping[i] == -1 → gl_Position.i = constant[i]
    // Initialized to the phase-2a identity mapping (x,y,z,1.0) so the
    // non-emulated path keeps a safe default.
    std::int8_t tessPositionMapping[4] = {0, 1, 2, -1};
    float tessPositionScale[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float tessPositionOffset[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float tessPositionConstant[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    // Phase-3e-2: per-user-varying mappings captured from the TES body.
    // Each entry is { name, location, numComponents, mapping[4],
    // scale[4], offset[4], constant[4] } using the same encoding as
    // the position mapping above. The draw path iterates this vector
    // to fill the EmulatedDraw's varying slots per generated vertex.
    // Flat layout: the same type that TessellationEmulator.h defines
    // as `TessVaryingMapping`, but declared here as a lightweight POD
    // so the objects header doesn't need to pull in the tess-emul
    // header. Kept as a plain vector-of-structs because the per-
    // varying count is small (CTS rarely exceeds 4).
    struct TessVaryingSlot {
        std::string name;
        // The output this slot carries: its OpVariable and, for one member
        // of a structure or block with several members, the member index
        // (~0u for a whole variable). A capture layout declared in the
        // shader finds its record entry by this pair.
        std::uint32_t varId = 0;
        std::uint32_t memberIndex = ~0u;
        GLuint location = 0;
        GLuint numComponents = 1;
        std::uint8_t baseType = 0;   // 0=float, 1=int, 2=uint
        std::uint8_t scalarByteSize = 4;
        std::uint8_t interp = 0;     // 0=smooth, 1=flat, 2=noperspective, 3=centroid
        std::vector<std::uint32_t> stageSlotWidths;
        // Base type and scalar size of each slot, parallel to
        // stageSlotWidths (a structure's members keep their own).
        std::vector<std::uint8_t> stageSlotBaseTypes;
        std::vector<std::uint8_t> stageSlotScalarByteSizes;
        // `layout(component = C)` of the output, 0 when absent.
        std::uint32_t component = 0;
        std::int8_t mapping[4] = {-1, -1, -1, -1};
        float scale[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        float offset[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        float constant[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    };
    std::vector<TessVaryingSlot> tessVaryings;
    // TES SPIR-V copy mirrors geometrySpirv's pattern so draw time
    // can emulate without re-reaching the shader object (which may
    // have been detached + deleted).
    std::vector<std::uint32_t> tessEvalSpirv;
    // TCS SPIR-V — optional (§11.2.3). Empty when the program has a
    // TES but no TCS; the emulator then sources tess levels from
    // `glPatchParameterfv(GL_PATCH_DEFAULT_{INNER,OUTER}_LEVEL)`.
    std::vector<std::uint32_t> tessControlSpirv;
    // Phase 3f-11: cached parsed SpirvModule instances so the tess
    // emulator's per-invocation runners don't re-parse the module on
    // every (patch, invocation) pair. Filled lazily by runTes/Tcs
    // ForVertex; reset when tess*Spirv is re-assigned (re-link). The
    // mutable qualifier keeps the cache fill writable from functions
    // that take `const GLProgramObject&`.
    mutable std::unique_ptr<appgl::interp::SpirvModule> tessEvalParsedModule;
    mutable std::unique_ptr<appgl::interp::SpirvModule> tessControlParsedModule;
    // Link-time activity decision for public default-block uniforms,
    // keyed by the uniform's declared (un-suffixed) name.
    //
    // GL 4.6 §7.6: a uniform is active only if the linker determines it
    // may be accessed, and §7.3.1.1 makes the UNIFORM-interface resource
    // index and the active uniform index one and the same space. Both
    // hold at once only if inactivity is decided ONCE, at link, and every
    // query reads that one decision -- so `linkProgram` resolves it from
    // the stage SPIR-V (which member slots of `_DefaultUniforms` an
    // OpAccessChain actually reaches) and records it here.
    //
    // Value = number of active array elements; 0 means inactive. A name
    // that is absent was not resolvable from the linked SPIR-V (no
    // usable module, a sampler/image/atomic that lives outside the
    // default block, a flattened aggregate leaf) and is fully active --
    // absence is the conservative answer, never "inactive".
    std::unordered_map<std::string, GLint> defaultBlockActiveExtent;
    // The VS SPIR-V is stashed alongside `geometrySpirv` so the CPU
    // GS emulator can run a VS pre-pass on each drawArrays call —
    // producing real gl_in[] data (VS outputs) to feed into the GS
    // interpreter. Copied from the vertex shader object at link time
    // so detach/delete of the shader doesn't pull the blob out from
    // under a subsequent draw.
    std::vector<std::uint32_t> vertexSpirv;
    std::string vertexSpirvEntryPoint;
    std::unordered_map<std::uint32_t, std::uint32_t>
        vertexSpirvSpecializationConstants;
    // A vertex-only compatibility program executes the original SPIR-V for
    // transform-feedback capture.  Its synthesized raster fragment consumer
    // is linked against a padded producer interface, however, so CPU raster
    // replay needs this separate interface view without replacing the user
    // executable above (which may carry TF-only outputs).
    std::vector<std::uint32_t> compatVertexOnlyRasterReplaySpirv;
    // GS input / output topology from the SPIR-V execution modes —
    // OutputPoints / OutputLineStrip / OutputTriangleStrip, and
    // InputPoints / InputLines / InputTrianglesAdjacency etc.
    // GS metadata, populated at link time (independent of whether
    // the CPU emulator can handle the shader). Used by
    // glGetProgramiv(GL_GEOMETRY_*) queries and other GS-aware APIs.
    // `gsPresent` is set iff the linked program contains a GS stage;
    // queries against non-GS programs return GL_INVALID_OPERATION.
    bool gsPresent = false;
    GLenum gsInputTopology = 0;
    GLenum gsOutputTopology = 0;
    std::uint32_t gsMaxVertices = 0;
    std::uint32_t gsInvocations = 1;

    // Sprint 17 Day 7+ Bank-Group-H Phase 6-2-r Path B Component A1.
    // Set true at link time when:
    //   • VS writes gl_CullDistance (per `scanClipCullWrites` SPIR-V walk)
    //   • !gsPresent (no geometry stage in the pipeline)
    //   • !hasTessellation (no TCS/TES stage)
    // Drives:
    //   1) Translator: `disableCullDistanceClipRouting` option suppresses
    //      the gl_CullDistance → [[clip_distance]] HW routing in
    //      ShaderTranslator.cpp:1562-1700 (Phase 2 confirmed Option β
    //      refutation — residual per-fragment clip over-clips 0th vertex
    //      pixel on non-tested cull channels per CTS test design).
    //   2) Draw path: dispatches `emulateVsCullPrepass` to evaluate
    //      GL §14.6.3 per-primitive cull on CPU before issuing the
    //      Metal draw with a filtered index buffer.
    bool needsCullDistancePrepass = false;

    // The work one vertex invocation of a program of a vertex and a
    // fragment stage does for certain, estimated from its vertex SPIR-V when
    // it links (estimateVertexStageCost), and whether that estimate reaches
    // vertexStageCpuThreshold(): such a program's draws run its vertex stage
    // on the CPU.
    std::uint64_t vertexStageCostEstimate = 0;
    bool vertexStageOnCpu = false;

    // Cached synthesised pass-through VS for the GS-emulation draw
    // path. Built lazily on the first emulated draw (the layout is
    // fixed at link time by the GS output SPIR-V, which doesn't
    // change between draws). Cleared at program re-link via the
    // same reset path as the rest of the translated-pipeline cache.
    // `gsPassThroughVertexMSLLayered` is set to true when the cached
    // MSL was built with gl_Layer routing to
    // `[[render_target_array_index]]`. When the next emulated draw
    // uses an FBO of different layered-ness, the cache is
    // invalidated and re-synthesised — the MSL declarations differ
    // (layered vs. non-layered) and Metal won't accept swapping.
    std::string gsPassThroughVertexMSL;
    bool gsPassThroughVertexMslUsesArgumentBuffer = false;
    bool gsPassThroughVertexMSLLayered = false;
    // Sprint 15 Day 10 [metal-viewport-array]: sister to
    // gsPassThroughVertexMSLLayered. True when the cached MSL emits
    // `[[viewport_array_index]]` (env-gated via
    // APPGL_ENABLE_METAL_VIEWPORT_INDEX). Cache invalidates when env
    // toggles or viewport-array binding diverges.
    bool gsPassThroughVertexMSLViewportArray = false;
    // The clip-control Y sign the cached MSL was synthesised for
    // (synthesisePassThroughVertexMSL's clipControlYSign): false when a
    // replay drawn in place of the program's own vertex function took that
    // function's lack of it. A replay that asks for the other value
    // synthesises the MSL again.
    bool gsPassThroughVertexMSLClipControlYSign = true;
    ShaderReflection gsPassThroughReflection;
    // Rewritten FS MSL for GS-emulated draws that require routing a
    // GS-supplied gl_PrimitiveID override through a flat user varying
    // instead of Metal's rasteriser-provided `[[primitive_id]]`.
    // Populated by `rewriteFragmentMSLForPrimitiveID` on the first
    // such draw; points back to the original `fragmentMSL` via the
    // `gsPassThroughFragmentMSLActive` flag when no rewrite is
    // needed. `gsPassThroughFragmentMSLPrimIdLoc` is kept so a
    // draw that flips to a different primitive-id location (e.g.
    // when varyingLocations change between pipelines — shouldn't
    // happen for a linked program but guard anyway) can rebuild.
    std::string gsPassThroughFragmentMSL;
    bool gsPassThroughFragmentMslUsesArgumentBuffer = false;
    bool gsPassThroughFragmentMSLActive = false;
    std::uint32_t gsPassThroughFragmentMSLPrimIdLoc = 0;
    // Parallel pipeline-state cache so the emulated draw doesn't
    // pollute the regular hasTranslatedPipeline cache. Same owner-
    // ship semantics as metalPipelineState* below.
    void* gsPassThroughPipelineState = nullptr;
    std::uint32_t gsPassThroughPipelineColorFormat = 0;
    std::unordered_map<std::uint64_t, void*> gsPassThroughPipelineStateCache;
    std::unordered_map<std::uint64_t, std::uint64_t>
        gsPassThroughPipelineStateCacheLastUse;
    std::uint64_t gsPassThroughPipelineStateCacheHighWater = 0;
    std::uint64_t gsPassThroughPipelineStateCacheHits = 0;
    std::uint64_t gsPassThroughPipelineStateCacheMisses = 0;
    std::uint64_t gsPassThroughPipelineStateCacheEvictions = 0;
    std::uint64_t gsPassThroughPipelineStateCacheGlobalEvictions = 0;
    // Retained MTLFunction pair for the GS-emulation pass-through render path.
    // Argument-buffer binding needs these functions on pipeline-cache hits to
    // create per-stage MTLArgumentEncoders, just like the regular translated
    // draw path's metalVertexFunction / metalFragmentFunction pair.
    void* gsPassThroughVertexFunction = nullptr;
    void* gsPassThroughFragmentFunction = nullptr;

    // Compute shader pipeline state. The MSL and reflection are populated
    // at link time for ProgramKind::Compute; the MTLComputePipelineState
    // is built immediately and cached here because compute pipelines
    // have no per-dispatch state variation (unlike render pipelines,
    // which depend on color format / blend mode).
    std::string computeMSL;
    ShaderReflection computeReflection;
    std::uint32_t computeLocalSizeX = 1;
    std::uint32_t computeLocalSizeY = 1;
    std::uint32_t computeLocalSizeZ = 1;
    // GL_ARB_compute_variable_group_size: a compute shader of the program
    // declares local_size_variable; the dispatch gives the workgroup size.
    bool computeLocalSizeVariable = false;
    // GL_NV_compute_shader_derivatives: the program's derivative group
    // (ComputeExecutionModes::derivativeGroup), checked against a workgroup
    // size DispatchComputeGroupSizeARB gives.
    std::uint32_t computeDerivativeGroup = 0;
    // Retained id<MTLComputePipelineState> (CFBridgingRetain'd; released
    // at linkProgram reset and at program delete via releaseProgram).
    void* metalComputePipelineState = nullptr;
    // Metal tess Phase 1: retained id<MTLComputePipelineState> for the
    // TCS-as-compute stage of a tessellation program. Built at link time
    // by MetalFrameGraph::probeTessellationPipeline alongside the render
    // pipeline probe. Phase 2 will consume this at draw time for the
    // compute-encode TCS step; Phase 1 only validates the build.
    // Released at linkProgram reset and at program delete.
    void* metalTessControlPipelineState = nullptr;
    // Metal tess Phase 3: retained id<MTLComputePipelineState> for
    // the VS-as-compute stage. Non-null only when the tess program has
    // a non-trivial VS whose outputs the TCS consumes (SPIRV-Cross
    // `vertex_for_tessellation + capture_output_to_buffer`). Built at
    // link time via the same probe path as the TCS compute PSO.
    void* metalTessVertexPipelineState = nullptr;
    // T4I [metal-tess-TF]: when true, the VS-as-compute MSL declares
    // `[[stage_in]]` and the PSO must be built at draw time with a
    // MTLStageInputOutputDescriptor derived from the bound VAO. The
    // program is otherwise Phase-3-eligible (TCS, TES, FS all built);
    // only the VS-compute PSO is deferred. The encoder consults this
    // and the per-program PSO cache (keyed on VAO descriptor hash)
    // before dispatch.
    bool metalTessVertexNeedsDescriptor = false;
    // T4I [metal-tess-TF]: cache of per-VAO-descriptor VS-compute
    // PSOs keyed on the descriptor hash. Lookup-or-build at draw
    // time so VAO swaps don't pay the PSO build cost twice. Released
    // alongside the rest of the metal tess state at program delete /
    // relink. Each entry is a CFBridgingRetain'd
    // id<MTLComputePipelineState>.
    std::unordered_map<std::string, void*> metalTessVertexPSOCache;
    // Phase 3B [metal-tess-TF] groundwork: retained
    // id<MTLComputePipelineState> for the TES-as-compute stage.
    // Populated only once the SPIRV-Cross fork patch (Phase 3B.2)
    // emits a kernel form of the TES; until then
    // `tessEvalAsComputeMSL` is either empty or the same MSL as the
    // existing render path, and the probe skips this PSO.
    void* metalTessEvalComputePipelineState = nullptr;

    // Sprint 15 Q3-Option-B Phase 1 groundwork [metal-tf-vs]: VS-as-
    // compute path for VS+FS+TF programs (no GS, no tess). Sister of
    // the metal-tess-TF VS-compute path: SPIRV-Cross emits the VS
    // with `vertex_for_tessellation + capture_output_to_buffer` so
    // per-vertex outputs land in a Metal buffer that the TF-capture
    // encoder consumes. Replaces the CPU-side `emulateVsOnlyDrawForTf`
    // SPIR-V interpreter on the draw-time path once Phase 3 wires
    // the encoder routing in.
    //
    // Phase 1 (this checkpoint) lays the link-time groundwork only:
    //   • re-translate VS with `forceVertexForTessellation=true` to
    //     produce the kernel form
    //   • build the MTLComputePipelineState directly when the VS has
    //     no `[[stage_in]]` (gl_VertexID-only), or set
    //     `metalVsTfNeedsDescriptor=true` and defer to draw time when
    //     a MTLStageInputOutputDescriptor (built from the bound VAO)
    //     is required
    //   • stash MSL + reflection + PSO + tier on the program object
    //
    // No draw-time behaviour change at Phase 1 — encodeTranslatedDraw
    // still routes TF-active VS+FS programs through the CPU helper.
    // Phase 2 (next checkpoint) adds TF buffer binding plumbing;
    // Phase 3 swaps the draw-time routing.
    //
    // Master gate: APPGL_ENABLE_METAL_TF_VS=1 (off by default; mirrors
    // the conservative posture of APPGL_ENABLE_METAL_TESS_TF). The
    // gate is read once at link time so a relink under different env
    // settings re-evaluates cleanly.
    std::string vsTfAsComputeMSL;
    ShaderReflection vsTfAsComputeReflection;
    void* metalVsTfComputePipelineState = nullptr;
    bool metalVsTfNeedsDescriptor = false;
    // VAO-descriptor-hash-keyed PSO cache for the deferred-build path
    // (mirrors `metalTessVertexPSOCache`). Phase 1 leaves the map empty
    // — Phase 3's draw-time path lookup-or-builds entries here when
    // `metalVsTfNeedsDescriptor==true`. Each entry is a
    // CFBridgingRetain'd id<MTLComputePipelineState>; released
    // alongside the rest of the metal-tf-vs state at relink/delete.
    std::unordered_map<std::string, void*> metalVsTfComputePSOCache;
    // Routing tier for the VS+FS+TF compute chain. None=fall through
    // to CPU `emulateVsOnlyDrawForTf` (current behaviour), VsAsCompute
    // =Phase 3 routing eligible.  Set by the link-time gate when the
    // master env is on AND the program has TF varyings AND VS-compute
    // build (or deferred-descriptor flag) succeeded.
    enum class MetalVsTfTier : std::uint8_t {
        None = 0,
        VsAsCompute = 1,
    };
    MetalVsTfTier metalVsTfTier = MetalVsTfTier::None;

    // Sprint 15 Q3-Option-B Phase 2 [metal-tf-vs]: VS-as-compute output
    // struct layout (member name + byte offset + GL-packed byte size).
    // Sister of `tessEvalOutputLayout` — reflected at link time under
    // `forceVertexForTessellation=true` so the bytes match the kernel-
    // emitted output buffer's per-vertex stride. Phase 3's draw-time
    // path uses this layout to copy per-vertex bytes into the bound
    // GL_TRANSFORM_FEEDBACK_BUFFER at GL's interleaved/separate stride.
    // Empty for non-VS-TF programs / when the link-time gate skipped.
    appgl::StageOutputLayout vsTfOutputLayout;
    // Sprint 15 Q3-Option-B Phase 2 [metal-tf-vs]: pre-resolved per-TF-
    // varying source (struct-offset + byte-size) inside the VS-compute
    // output struct, computed once at link time so the draw-time TF
    // writer doesn't repeat the name lookup. One entry per declared TF
    // varying (matches `transformFeedbackVaryingNames` order). Source
    // with `bytes==0` indicates an unresolved varying name (Phase 3
    // will emit GL_INVALID_OPERATION at draw time per GL 4.6 §13.2.1
    // when this happens). `gl_Position` is special-cased to match the
    // builtin's BuiltInPosition decoration.
    struct VsTfTfSource {
        std::size_t offset = 0;  // byte offset inside the MSL struct
        std::size_t bytes = 0;   // GL-packed byte size for this varying
    };
    std::vector<VsTfTfSource> vsTfResolvedSources;

    // Which Metal tess draw path the link probe has cleared this
    // program for. Set at link time after the Phase-2-handleability
    // substring scan + Phase-3 VS-compute PSO availability check.
    // Drives the draw-path gate:
    //   None        — fall through to CPU tessellation interpreter
    //   Phase2      — encode via `encodeMetalTessellationDraw`
    //                 (TCS compute → drawPatches, factor + indirect
    //                  buffers only).
    //   Phase3      — encode via `encodeMetalTessellationDrawPhase3`
    //                 (VS-compute → TCS-compute → drawPatches;
    //                  per-CP, per-patch, VS-output buffers plumbed).
    enum class MetalTessTier : std::uint8_t {
        None = 0,
        Phase2 = 1,
        Phase3 = 2,
    };
    MetalTessTier metalTessTier = MetalTessTier::None;
    // Set at link: the evaluation function and the fragment function of the
    // Metal tessellation route give an output declared without a location
    // and the fragment input of its name different numbers. Metal pairs the
    // two functions by number; GL 4.6 section 7.4.1 pairs such variables by
    // name.
    bool tessEvalFragmentNumbersDisagree = false;
    // Set where tessControlMSL, tessEvalMSL and tessEvalAsComputeMSL are
    // translated together (at link, and when a program pipeline's
    // tessellation program is composed): a record the evaluation stage reads
    // from the control kernel's buffers is laid out differently from the
    // record the control kernel writes there.
    bool tessControlEvalRecordsDisagree = false;
    // Set with it: the evaluation stage's per-vertex record and the control
    // kernel's have different sizes (tessControlEvalVertexStridesDisagree),
    // or its per-patch records do (tessControlEvalPatchStridesDisagree). Each
    // side addresses the buffer at its own record size, so a draw reads
    // right only while it holds a single record of that kind.
    bool tessControlEvalVertexStridesDisagree = false;
    bool tessControlEvalPatchStridesDisagree = false;
    // Set where tessVertexAsComputeMSL and tessControlMSL are translated
    // together (at link, and when a program pipeline's tessellation program
    // is composed), from MetalFrameGraph::tessVertexRecordFit: the control
    // kernel reads a member of the vertex kernel's records where the vertex
    // kernel did not write it (Misplaced)...
    bool tessVertexControlRecordsDisagree = false;
    // ...or reads every member in place but the two records' strides differ,
    // so a draw reads right only while it holds a single vertex record
    // (FirstRecordOnly).
    bool tessVertexControlStridesDisagree = false;

    // Sprint 3 [metal-mesh-GS]: which GS execution path the link
    // probe has cleared this program for. Set at link time after
    // (a) GS shader presence check, (b) device mesh-shader cap
    // (`GLCapabilities::meshShaderSupported()`), and (c) GS shape
    // compatibility with the SPIRV-Cross GS-as-mesh patch's MVP
    // coverage (excludes adjacency, streams, max_vertices > 3).
    //   None             — non-GS programs (no-op, falls through).
    //   CPUInterpreter   — existing CPU GS interpreter path
    //                      (`encodeEmulatedGsDraw`).
    //   MeshShader       — Metal mesh shader path (this sprint's
    //                      target). Encoded via the new
    //                      `encodeMetalGSDraw` once it lands.
    enum class MetalGSTier : std::uint8_t {
        None = 0,
        CPUInterpreter = 1,
        MeshShader = 2,
    };
    MetalGSTier metalGSTier = MetalGSTier::None;
    // Sprint 3 [metal-mesh-GS]: cached MSL emitted with
    // `geometry_shader_as_mesh = true`. Populated when
    // metalGSTier == MeshShader. Used for render-PSO build at link
    // time + rebuild on FBO format changes.
    std::string geometryShaderAsMeshMSL;
    // Sprint 3 [metal-mesh-GS]: retained id<MTLRenderPipelineState>
    // for the mesh render pipeline — built from
    // MTLMeshRenderPipelineDescriptor at link time when
    // `metalGSTier == MeshShader`. Color-format-keyed cache landed
    // at draw time when Metal's render-PSO requirements demand
    // per-FBO rebuild.
    void* metalGSMeshPipelineState = nullptr;
    // Sprint 3 Phase 2 [metal-mesh-GS]: VS-as-compute pre-pass for the
    // mesh-GS path. SPIRV-Cross-emitted MSL with
    // `vertex_for_tessellation + capture_output_to_buffer` writes per-
    // vertex VS outputs into a buffer the mesh function reads at
    // `[[buffer(22)]]` (matches Path A's `spvVsOutputs`). The PSO is
    // built once at link time (no MTLStageInputOutputDescriptor — the
    // 6 MVP conversion targets are all simple gl_VertexID-only VSes;
    // descriptor-needing programs fall back to CPUInterpreter via the
    // PSO-build-failure gate). Released on relink / program-delete.
    std::string metalGSVsComputeMSL;
    void* metalGSVsComputePipelineState = nullptr;
    bool metalGSVsComputeNeedsDescriptor = false;
    std::unordered_map<std::string, void*> metalGSVsComputePSOCache;
    // Sprint 3 Phase 2: cached id<MTLFunction> for the mesh function.
    // Built from `geometryShaderAsMeshMSL` at link time so the per-
    // FBO-format render-PSO build at draw time only pays the
    // newRenderPipelineStateWithMeshDescriptor cost, not the
    // newLibraryWithSource compile cost.
    void* metalGSMeshFunction = nullptr;
    // Sprint 3 Phase 2: cached id<MTLFunction> for the fragment shader
    // when tier=MeshShader. Compiled from `fragmentMSL` at link time
    // alongside the mesh function. Distinct from `metalFragmentFunction`
    // (argbuf path) so the two caches don't collide.
    void* metalGSFragmentFunction = nullptr;
    // Step 7-3 compute follow-up: retained id<MTLFunction> for the
    // compute entry point, populated alongside the PSO when
    // APPGL_ENABLE_ARGUMENT_BUFFERS is set. `encodeComputeDispatch`
    // reads this to call `newArgumentEncoderWithBufferIndex:` without
    // rebuilding the MTLFunction on every dispatch. Released at the
    // same lifetime as metalComputePipelineState.
    void* metalComputeFunction = nullptr;
    // Step 7-4: retained id<MTLFunction> for vertex + fragment
    // entry points, populated on the first graphics pipeline build
    // when APPGL_ENABLE_ARGUMENT_BUFFERS is set. Without this cache
    // `encodeTranslatedDraw` was forced to miss the pipeline cache
    // on every argbuf draw (the MTLFunction had to stay in scope
    // after `newFunctionWithName:` so we could call
    // `newArgumentEncoderWithBufferIndex:` on it). With the cache,
    // pipeline cache hits restore their O(0) cost and the encoder
    // creation reads from this program-scoped retain. Released on
    // relink / program-delete alongside the PSO.
    void* metalVertexFunction = nullptr;
    void* metalFragmentFunction = nullptr;
    // The compiled fragment function of fragmentMSLFlatColors (the
    // glShadeModel(GL_FLAT) variant); its own slot so the two variants never
    // hand each other's function to the pipeline.
    void* metalFragmentFunctionFlatColors = nullptr;

    // Phase 8X Group 4d follow-up⁴ — per-stage source hashes captured at
    // link time. Used by the pipeline-build failure path in the translated
    // draw entry points to stamp the failing program's source hashes onto
    // the diagnostic-ring `pipeline-build` record, so BAR-side tooling can
    // correlate the Metal NSError back to the original GLSL source via the
    // same hash that the link-stage records carry. Empty for stages that
    // don't exist (compute-only programs leave both empty).
    std::string vertexSourceHash;
    std::string fragmentSourceHash;
    // GL_OVR_multiview: link-time snapshot of the vertex shader's
    // `layout(num_views = N)` declaration. 0 means the linked executable is
    // ordinary single-view rendering for draw-time framebuffer mismatch checks.
    GLsizei ovrMultiviewNumViews = 0;

    // Opaque pipeline state handle, owned by MetalFrameGraph.  Stored here so
    // repeated draws skip pipeline creation.  Type-erased to avoid ObjC in this
    // header — cast to id<MTLRenderPipelineState> in .mm files.
    void* metalPipelineState = nullptr;
    // Track which pixel format the cached pipeline was created for, so we
    // can invalidate if the render target format changes.
    std::uint32_t metalPipelineColorFormat = 0;

    // Phase 8X Group 4d follow-up¹⁴ — map-based pipeline cache. The old
    // single-slot {metalPipelineState + metalPipelineColorFormat} cache
    // could only hold one pipeline per program at a time, which
    // thrashed when spring toggled `GL_BLEND` 15× per frame
    // (followup¹³-verification §Candidate-1). The new cache keys on a
    // 64-bit hash of (shader MSL, colorFormat, blend tuple,
    // per-attribute format tuple) so a program that draws both an
    // opaque first pass and an alpha-blended second pass keeps both
    // pipelines hot; separable pipelines with swapped fragment stages
    // also keep distinct PSOs in the shared VS container cache.
    //
    // Values are `id<MTLRenderPipelineState>` type-erased to `void*`
    // and retained via CFBridgingRetain at insert time. The map is
    // cleared (and entries CFRelease'd) at link time by the existing
    // pipeline-state reset in `linkProgram`. Entries are leaked on
    // program delete, matching the prior single-slot cache's behavior
    // — program deletion is rare, and the static table for this
    // process lifetime is tens of entries at most.
    std::unordered_map<std::uint64_t, void*> metalPipelineStateCache;
    std::unordered_map<std::uint64_t, std::uint64_t> metalPipelineStateCacheLastUse;
    std::uint64_t metalPipelineStateCacheHighWater = 0;
    std::uint64_t metalPipelineStateCacheHits = 0;
    std::uint64_t metalPipelineStateCacheMisses = 0;
    std::uint64_t metalPipelineStateCacheEvictions = 0;
    std::uint64_t metalPipelineStateCacheGlobalEvictions = 0;

    // Phase 8X Group 4d follow-up³ — diagnostic instrumentation for the
    // translated-draw fall-through path. Each bit corresponds to a
    // TranslatedFallbackGate enumerator (defined in GLContext.mm). The
    // reportTranslatedFallbackOnce helper checks the matching bit, sets it
    // if clear, and emits a single NSLog line per (program, gate) pair so
    // BAR-side log analysis can name the gate that's silently routing draws
    // through encodeSolidColorDraw instead of encodeTranslatedDraw without
    // drowning in per-draw spam.
    std::uint32_t translatedFallbackGatesReported = 0;

    // Transform feedback varyings (set by glTransformFeedbackVaryings, used at link time).
    std::vector<std::string> transformFeedbackVaryingNames;
    GLenum transformFeedbackBufferMode = GL_INTERLEAVED_ATTRIBS;
    // F58-b / F39-B: true when the last link took the capture set and
    // layout from the shader's xfb_* qualifiers (GL 4.6 §11.1.2.1: the
    // glTransformFeedbackVaryings list is then ignored and the mode is
    // INTERLEAVED_ATTRIBS). transformFeedbackVaryingNames then holds the
    // captured leaves in resource order, tfShaderCaptures their layout,
    // and tfApiVaryingNames / tfApiBufferMode the API list set aside so
    // a relink without qualifiers uses it again.
    bool tfLayoutFromShader = false;
    std::vector<GLTransformFeedbackShaderCapture> tfShaderCaptures;
    // F58-c: true when the program was linked from SPIR-V binaries. ARB_gl_spirv
    // matches stage interfaces by Location / Component only, and the modules
    // carry those decorations explicitly, so the name-keyed MSL interface
    // rewrites (which reconcile glslang's implicit locations between GLSL
    // stages) must stand down: the MSL member names are SPIRV-Cross's
    // synthesized `m_<id>` or block-qualified names with no cross-stage meaning.
    bool spirvInterfaceByLocation = false;
    // The locations the vertex stage's source places its outputs at and the
    // fragment stage's source places its inputs at, read from the stage objects'
    // own modules at link (spirvPlacedInterfaceLocations). An output and an input
    // both placed at one location match by location (GL 4.6 section 7.4.1); the
    // name-keyed MSL rewrite leaves such a pair alone.
    std::vector<std::uint32_t> placedVertexOutputLocations;
    std::vector<std::uint32_t> placedFragmentInputLocations;
    // F58-e: linked from SPIR-V binaries none of which names a resource
    // (no OpName / OpMemberName on anything but entry points and
    // functions). Every name query on such a program answers with the
    // ARB_gl_spirv nameless contract: empty names, GL_INVALID_INDEX / -1
    // for lookups by name. Decided once at link; detaching a shader
    // afterwards does not change a linked program's interface.
    bool spirvResourcesNameless = false;
    std::vector<std::string> tfApiVaryingNames;
    GLenum tfApiBufferMode = GL_INTERLEAVED_ATTRIBS;

    // GL 4.3 program resource introspection tables (populated at link time).
    std::vector<GLProgramResourceEntry> resourceUniforms;
    std::vector<GLProgramResourceEntry> resourceUniformBlocks;
    std::vector<GLProgramResourceEntry> resourceInputs;
    std::vector<GLProgramResourceEntry> resourceOutputs;
    std::vector<GLProgramResourceEntry> resourceStorageBlocks;
    std::vector<GLProgramResourceEntry> resourceAtomicCounterBuffers;
    std::vector<GLProgramResourceEntry> resourceBufferVariables;
    std::vector<GLProgramResourceEntry> resourceTransformFeedbackVaryings;
    std::vector<GLProgramResourceEntry> resourceTransformFeedbackBuffers;
    // GL 4.0 subroutine interfaces — per-stage lists of subroutine
    // implementations and subroutine-uniform bindings. Indexed by
    // stage (VS=0, TCS=1, TES=2, GS=3, FS=4, CS=5, and the
    // GL_EXT_mesh_shader task stage 6 and mesh stage 7). Populated by
    // the link-time subroutine scanner (see GLContext.mm). Each
    // subroutine uniform's `activeVariables` holds the indices of
    // its compatible subroutines (into resourceSubroutines[stage]),
    // driving GL_NUM_COMPATIBLE_SUBROUTINES / GL_COMPATIBLE_SUBROUTINES.
    static constexpr int kSubroutineStageCount = 8;
    std::vector<GLProgramResourceEntry> resourceSubroutines[kSubroutineStageCount];
    std::vector<GLProgramResourceEntry> resourceSubroutineUniforms[kSubroutineStageCount];
    // Sprint 17 Day 3 (CKPT238) [Track 3A — shape-agnostic
    // foundational]: GL 4.0 subroutine selection state.
    //
    // Per GL 4.6 §7.9, glUniformSubroutinesuiv operates on the
    // currently-bound program (no `program` argument); each call
    // sets ALL subroutine-uniform selections for one shader stage at
    // once — `indices[location]` maps the subroutine-uniform AT
    // LOCATION to the subroutine AT INDEX value. State lives on the
    // program object (relink blows it).
    //
    // Indexed by stage (VS=0..CS=5); inner array indexed by uniform
    // location, mirroring the GL setter API contract (NOT by uniform
    // index in `resourceSubroutineUniforms[stage]`). The location is
    // the value returned by glGetSubroutineUniformLocation.
    //
    // Default-init at link time per spec ("any compatible
    // implementation"); we choose compatible-subroutine index 0 for
    // each uniform location.
    //
    // `subroutineSelectionsDirty` is set on glUniformSubroutinesuiv
    // and consumed by the draw-encode path (Sub-task 3A.4 per
    // SPIRV-TW shape decision: table-lookup uniform-buffer pack OR
    // spec-constant pipeline rebuild). Cleared post-consumption.
    std::vector<GLuint> currentSubroutineSelections[kSubroutineStageCount];
    bool subroutineSelectionsDirty = false;

    // Sprint 17 Day 7+ (Bank-Group-C re-engagement): synthetic
    // dispatch-uniform location side-channel. The compat rewriter
    // `rewriteSubroutinesForSpirv` emits one `uniform uint
    // __appgl_sub_<UNI>;` per v1-eligible subroutine uniform (void
    // return, no params) plus a `void __appgl_dispatch_<UNI>()`
    // helper that branches on the synthetic uniform's value to the
    // selected impl. This map is populated at link time by walking
    // every stage's `_DefaultUniforms` reflection for `__appgl_sub_*`
    // members and noting their auto-assigned default-block locations.
    // Keyed by subroutine-uniform NAME (the original user identifier,
    // e.g. "routine"), value is the GL location of the corresponding
    // synthetic dispatch uniform. `glUniformSubroutinesuiv` consumes
    // this map to push the selected subroutine index into the dispatch
    // uniform's storage so the helper's if-else chain selects the
    // requested impl at runtime. (CTS `viewport_index_subroutine`.)
    std::unordered_map<std::string, GLint> subroutineDispatchUniformLocations;

    // GL 4.3 SSBO binding remapping (block index → user-specified binding).
    std::unordered_map<GLuint, GLuint> ssboBindingRemap;

    // GL 4.2 `layout(binding = N)` sampler default unit (§7.6). Maps
    // sampler uniform name → explicit binding. Populated at link time
    // via a GLSL source regex scan across every attached shader; used
    // by the draw-time sampler resolver to substitute N as the texture
    // unit when the application never called `glUniform1i(loc, ...)`.
    // Restricts fallback to user-declared bindings — glslang's auto-
    // assigned DecorationBinding values would otherwise shadow the
    // spec-intended "0 when unset" behaviour (the bd73acc / 9c496f4
    // regression that broke pixelstoragemodes). A GLSL source parse
    // is the unambiguous source of truth since it runs before glslang.
    std::unordered_map<std::string, GLuint> samplerExplicitBindings;

    // GL 4.2 `layout(binding = N)` image default unit (§7.6). Kept
    // separate from samplerExplicitBindings because image uniforms use
    // GL image units (`glBindImageTexture`) rather than texture units.
    std::unordered_map<std::string, GLuint> imageExplicitBindings;

    // ── Precomputed uniform layout (OPT-7) ──
    // Maps push-constant struct members to GL uniform locations, eliminating
    // O(N*M) string comparisons from the per-draw uniform packing path.
    // Computed lazily on first draw and reused for all subsequent draws.
    struct UniformLayoutEntry {
        std::size_t memberOffset = 0;   // byte offset in push-constant struct
        std::size_t copyBytes = 0;      // total bytes to memcpy (0 = skip)
        GLint location = -1;            // GL uniform location for value lookup
        GLenum memberType = 0;
        bool containsFp64 = false;
        // Matrix column-padding fields. When `matPaddedCols` > 0 the
        // member is a matrix type whose GL column width (matPaddedRows
        // floats) is less than the 4-float (16-byte) MSL/std140 column
        // stride — the packer loops column-by-column. Covers mat2/mat3
        // and the non-square shapes mat2x3 / mat3x2 / mat4x3 / mat4x2
        // (for which column stride is vec4 = 16 bytes regardless of
        // the column's actual component count). mat4, mat2x4, mat3x4
        // have column width = 16 bytes so no padding is needed and
        // `matPaddedCols` stays 0.
        int matPaddedCols = 0;
        int matPaddedRows = 0;
        std::size_t matPaddedStrideBytes = 16;
        std::size_t matPaddedScalarBytes = sizeof(float);
        // Array-member unpadding fields. Non-zero arrayCount means the
        // member is an array with `arrayCount` elements where each GPU-
        // side element occupies `arrayStride` bytes (std140 rounds up to
        // at least 16), while each GL-side element is `glElementBytes`
        // tight-packed. Caller loops elementwise instead of a single
        // memcpy.
        std::uint32_t arrayCount = 0;
        std::size_t arrayStride = 0;
        std::size_t glElementBytes = 0;
        // First GL-packed element to copy when a reflected member names an
        // outer slice of a multidimensional uniform array, e.g. u0[1].
        std::size_t sourceElementOffset = 0;
        // GL_ARB_bindless_texture: a sampler or image uniform of a unit that
        // enables the extension is a uvec2 member holding its 64-bit value
        // (a handle, or a texture image unit or image unit), the low word in
        // x; each element is written as 8 bytes.
        bool handleValue = false;
    };
    std::vector<UniformLayoutEntry> vertexUniformLayout;
    std::vector<UniformLayoutEntry> fragmentUniformLayout;
    std::vector<UniformLayoutEntry> computeUniformLayout;
    std::vector<UniformLayoutEntry> tessControlUniformLayout;
    std::vector<UniformLayoutEntry> tessVertexAsComputeUniformLayout;
    std::vector<UniformLayoutEntry> tessEvalAsComputeUniformLayout;
    // Sprint 15 Day 27 (CKPT200): Phase 3b Component A — uniform-block
    // layout cache for VS-as-compute (TF-VS path). Sister to
    // `tessVertexAsComputeUniformLayout`; computed lazily on first
    // dispatch via `computeStageUniformLayout(layout, reflection,
    // uniforms)` and reused across draws (link-time stable).
    // `buildStageUniformBuffer(scratch, reflection, uniformValues,
    // layout)` packs current uniform values into the byte buffer fed
    // to the VS-as-compute encoder at slot 16.
    std::vector<UniformLayoutEntry> vsTfAsComputeUniformLayout;
    bool uniformLayoutComputed = false;

    // GL_EXT_mesh_shader: the executable of a program linked from a mesh
    // shader, an optional task shader and an optional fragment shader, or of
    // a separable program linked from a task shader alone. Its
    // fragment stage is the program's fragmentMSL / fragmentReflection, as in
    // every other program; the object (task) and mesh stages live here. Filled
    // by linkProgram and read by the mesh-tasks draw path; kind None for every
    // other program. releaseMeshPipelineMetalObjects (GLContext.mm) releases
    // its Metal objects at relink and when the program is deleted.
    struct MeshPipelineExecutable {
        enum class Kind : std::uint8_t {
            None = 0,
            Mesh,      // a mesh shader, with or without a fragment shader
            TaskMesh,  // task and mesh shaders, with or without a fragment shader
            Task,      // a task shader alone, in a separable program: its
                       // object function draws through a program pipeline
                       // with the mesh stage of another program
        };
        Kind kind = Kind::None;
        bool hasFragmentStage = false;
        // The object (task) and mesh functions in the Metal shading language,
        // entry point main0 in each; empty for an absent stage.
        std::string taskMSL;
        std::string meshMSL;
        // Each stage's reflection, with the Metal buffer, texture and sampler
        // slot of every resource it uses (makeMeshStageBindingMap).
        ShaderReflection taskReflection;
        ShaderReflection meshReflection;
        // Local work group size of each stage in threads; zero for an absent
        // task stage.
        std::array<std::uint32_t, 3> taskLocalSize{0, 0, 0};
        std::array<std::uint32_t, 3> meshLocalSize{0, 0, 0};
        // The mesh stage's max_vertices, max_primitives and output primitive
        // type (GL_POINTS, GL_LINES or GL_TRIANGLES).
        std::uint32_t maxVertices = 0;
        std::uint32_t maxPrimitives = 0;
        GLenum outputType = GL_POINTS;
        // Bytes, by the Metal layout, of the task payload each stage declares
        // (zero when it declares none) and of each stage's shared variables.
        std::uint32_t taskPayloadBytes = 0;
        std::uint32_t meshPayloadBytes = 0;
        std::uint32_t taskSharedBytes = 0;
        std::uint32_t meshSharedBytes = 0;
        // The mesh function takes the work group count as a parameter.
        bool meshReadsWorkGroupCount = false;
        // False when a payload or shared variable of the stage has a type the
        // link cannot size: its byte counts above are then lower bounds.
        bool taskSizesKnown = true;
        bool meshSizesKnown = true;
        // Retained id<MTLFunction> (+1) of each stage, compiled at link from
        // taskMSL, meshMSL and the program's fragmentMSL; nullptr for an
        // absent stage.
        void* taskFunction = nullptr;
        void* meshFunction = nullptr;
        void* fragmentFunction = nullptr;
        // Draw-time state of the mesh-tasks draw path: the default uniform
        // block layouts of the two stages, their packed bytes and the uniform
        // generation they were packed at, and the retained (+1) render
        // pipeline states it made, under keys of its own.
        std::vector<UniformLayoutEntry> taskUniformLayout;
        std::vector<UniformLayoutEntry> meshUniformLayout;
        bool uniformLayoutsComputed = false;
        std::vector<std::uint8_t> cachedTaskUniformBuffer;
        std::vector<std::uint8_t> cachedMeshUniformBuffer;
        std::uint64_t packedUniformGeneration = 0;
        std::unordered_map<std::uint64_t, void*> pipelineStateCache;
        // The bytes of the key each of those pipeline states was made from,
        // under the same hash: a lookup compares them, so two keys that
        // share a hash never share a pipeline state.
        std::unordered_map<std::uint64_t, std::string> pipelineStateKeys;
        // A draw without a task stage whose grid is above the device's mesh
        // grid limit is drawn as several Metal draws by this function (+1),
        // made at the first such draw: from meshMSL (its text in
        // gridSplitMeshMSL) when the mesh function reads a work group
        // built-in, else the linked meshFunction itself (gridSplitMeshMSL
        // empty). gridSplitRefusal holds the reason no such function can be
        // made; such draws are then refused by name.
        void* gridSplitMeshFunction = nullptr;
        std::string gridSplitMeshMSL;
        std::string gridSplitRefusal;
        // Mesh functions (+1) made at a draw from the text it draws (meshMSL,
        // or a split-grid or counting text made from it) with the epilogue of
        // the vertices the draw's state asks for, under that variant's text;
        // released with the other functions.
        std::unordered_map<std::string, void*> variantMeshFunctions;
        // The task stage's object function keeps each mesh grid it launches
        // within the device's limit and counts the launches it cut in this
        // buffer (retained, +1; made at the first draw that binds it), which
        // the draw path reads when a command buffer completes. When the link
        // could not add that (taskGridClampRefusal: the reason), the draws
        // name it once (taskGridClampRefusalNamed) and launches are not
        // checked.
        void* taskGridReport = nullptr;
        std::string taskGridClampRefusal;
        bool taskGridClampRefusalNamed = false;
        // The same for a draw that counts for the queries of mesh-tasks draws:
        // made from the counting mesh function's text, so that a split grid
        // counts too, and kept apart from the one made from meshMSL.
        void* gridSplitCountingMeshFunction = nullptr;
        std::string gridSplitCountingMeshMSL;
        std::string gridSplitCountingRefusal;
        // The mesh function rewritten to count for the mesh-draw queries
        // (retained, +1), its text, and, when it could not be made, the
        // reason: made at the first draw that counts, kept until the next
        // link, released with the other functions.
        void* countingMeshFunction = nullptr;
        std::string countingMeshMSL;
        std::string countingMeshRefusal;
    };
    MeshPipelineExecutable meshPipeline;

    bool isMeshPipelineProgram() const {
        return meshPipeline.kind != MeshPipelineExecutable::Kind::None;
    }
    // The executable holds a task stage (task and mesh shaders, or a task
    // shader alone) / a mesh stage (a mesh shader, with or without a task
    // shader).
    bool meshPipelineHasTaskStage() const {
        return meshPipeline.kind == MeshPipelineExecutable::Kind::TaskMesh ||
               meshPipeline.kind == MeshPipelineExecutable::Kind::Task;
    }
    bool meshPipelineHasMeshStage() const {
        return meshPipeline.kind == MeshPipelineExecutable::Kind::Mesh ||
               meshPipeline.kind == MeshPipelineExecutable::Kind::TaskMesh;
    }

    // ADV-8: dirty-generation API for packed default-uniform buffers.
    // `glUniform*` / `glProgramUniform*` call markUniformsDirty(), while
    // translated draws reuse the cached packed vertex/fragment byte buffers
    // until the generation changes. This keeps the public mechanism visible
    // on GLProgramObject without exposing the cache storage details.
    std::uint64_t uniformValueGeneration = 1;
    std::uint64_t packedUniformGeneration = 0;
    std::vector<std::uint8_t> cachedVertexUniformBuffer;
    std::vector<std::uint8_t> cachedFragmentUniformBuffer;

    // Program-static sampler binding recipes. These cache reflection/MSL/
    // uniform-table work; glUniform values, texture-unit bindings, sampler
    // objects, texture dirty bits, and producer drains remain live per draw.
    std::uint64_t samplerBindingRecipeGeneration = 1;
    GLSamplerBindingRecipeCache samplerBindingRecipeCache;
    // C52 sampler-resolve cache: bumped ONLY when an integer uniform write
    // lands on a sampler-typed location (a glUniform1i unit remap changes
    // the resolve result but bumps neither state domain generation — the
    // 99140ca key-gap class, caught at design time). Deliberately NOT the
    // any-write uniformValueGeneration: per-draw scalar uniform updates
    // must not bust the sampler-resolve cache.
    std::uint64_t samplerUniformValueGen = 1;

    bool isUniformBufferDirty() const {
        return packedUniformGeneration != uniformValueGeneration;
    }

    void markUniformsDirty() {
        ++uniformValueGeneration;
        if (uniformValueGeneration == 0) {
            uniformValueGeneration = 1;
            packedUniformGeneration = 0;
        }
    }

    void markUniformBufferClean() {
        packedUniformGeneration = uniformValueGeneration;
    }

    void invalidateUniformBufferCache() {
        cachedVertexUniformBuffer.clear();
        cachedFragmentUniformBuffer.clear();
        packedUniformGeneration = 0;
        markUniformsDirty();
    }

    void invalidateSamplerBindingRecipeCache() {
        samplerBindingRecipeCache = GLSamplerBindingRecipeCache{};
        ++samplerBindingRecipeGeneration;
        if (samplerBindingRecipeGeneration == 0) {
            samplerBindingRecipeGeneration = 1;
        }
    }
};

struct GLQueryObject {
    GLenum target = 0;
    GLenum boundTarget = 0;   // First target used with this query; 0 = unbound
    // Stream index for indexed-query targets (GL 4.0+
    // TRANSFORM_FEEDBACK_STREAM_OVERFLOW and TRANSFORM_FEEDBACK_-
    // PRIMITIVES_WRITTEN). The non-indexed BeginQuery path leaves
    // this at 0. CTS `transform_feedback_overflow_query_ARB.
    // context-state-update` expects GetQueryIndexediv to return
    // the active query only at the specific index it was started
    // on, and 0 on every other index.
    GLuint index = 0;
    bool active = false;
    GLuint64 result = 0;
    // GL 4.6 §4.2: `glGenQueries` reserves names without creating
    // objects — `glIsQuery` returns FALSE until the query is first
    // bound via `glBeginQuery`. `glCreateQueries` (GL 4.5 DSA)
    // creates the object fully. Track the distinction here.
    bool instantiated = false;
    // True when draw-time query hooks have produced a concrete
    // SAMPLES_PASSED / ANY_SAMPLES_PASSED result for the active scope.
    // EndQuery keeps the legacy synthetic-positive fallback only when
    // this remains false.
    bool samplesPassedResolved = false;
    // True once a draw was submitted inside the active scope. EndQuery's
    // synthetic-positive fallback for an unresolved sample query applies
    // only then: an empty scope passed nothing.
    bool sawDrawInScope = false;
    // Metal visibility-result slots the scope armed (one per render pass
    // opened while the query was active). Non-empty means the GPU count
    // supersedes the CPU credit above the first time a result is read.
    std::vector<std::uint32_t> occlusionSlots;
    bool occlusionPending = false;
    // GL 4.6 section 4.3: a TIME_ELAPSED or TIMESTAMP result is a time on
    // the GL clock, in nanoseconds, taken when every command issued before
    // the BeginQuery, EndQuery or QueryCounter call has completed. A mark
    // keeps the clock reading at the call and, when earlier work was still
    // executing then, the completion record of the last command buffer
    // submitted before the call (opaque here); the mark is the later of the
    // call time and that buffer's GPU end time. TIME_ELAPSED is the end mark
    // minus the begin mark, TIMESTAMP the end mark.
    std::uint64_t timerBeginCallNs = 0;
    std::uint64_t timerEndCallNs = 0;
    std::shared_ptr<void> timerBeginWork;
    std::shared_ptr<void> timerEndWork;
    // The result still has to be computed from the marks.
    bool timerResultPending = false;
    // GL_EXT_mesh_shader: counts that mesh-tasks draws make on the GPU for
    // this scope. The draws add to running totals the frame graph keeps; the
    // scope's count is the difference of two snapshots of the totals: the one
    // the first counting draw after BeginQuery takes and the one the first
    // counting draw after EndQuery takes (the totals themselves when no such
    // draw came). BeginQuery and EndQuery record how many counting draws and
    // snapshots there were; a snapshot whose ring slot is about to be reused
    // while this scope still needs it is read back into the words below.
    bool meshCountsPending = false;
    bool meshCountsEnded = false;
    std::uint64_t meshDrawsAtBegin = 0;
    std::uint64_t meshDrawsAtEnd = 0;
    std::uint64_t meshSnapshotAtBegin = 0;
    std::uint64_t meshSnapshotAtEnd = 0;
    bool meshBeginWordsHeld = false;
    bool meshEndWordsHeld = false;
    std::array<std::uint32_t, 16> meshBeginWords{};
    std::array<std::uint32_t, 16> meshEndWords{};
    // GL 4.6 core section 15.3: FRAGMENT_SHADER_INVOCATIONS is counted on
    // the GPU. Each drawing command made while this query was active took a
    // counter slot of its own, which its fragment function adds to: the
    // slots in runs of consecutive slots of one chunk of counter storage
    // (opaque here), each chunk held until the counts are read. The first
    // read of the result waits for the GPU and adds them to the result.
    struct FragmentInvocationSlots {
        std::shared_ptr<void> chunk;
        std::uint32_t firstByteOffset = 0;
        std::uint32_t slotCount = 0;
    };
    std::vector<FragmentInvocationSlots> fragmentInvocationSlots;
};

struct GLSyncObject {
    void* sharedEvent = nullptr;
    GLuint64 signalValue = 0;
};

// GL_EXT_memory_object: a memory object made by CreateMemoryObjectsEXT, with
// its parameter. Memory is associated with an object only by an import
// command, which the runtime does not have, so an object has none.
struct GLMemoryObject {
    bool dedicated = false;  // DEDICATED_MEMORY_OBJECT_EXT, FALSE initially
};

// GL_EXT_semaphore: a name GenSemaphoresEXT returned. A name is associated
// with semaphore state only when an external semaphore is imported to it, so
// the table holds the names in use and no state.
struct GLSemaphoreName {};

// GL_AMD_performance_monitor: a monitor GenPerfMonitorsAMD returned. Its
// selected counters (a bit for each counter of the one group), whether a
// session is active, and whether a session has ended since the last
// selection, which makes its result available. Each selected counter of a
// session counts through a query object the monitor keeps under a reserved
// name (AppGLPerformanceMonitor.mm), invisible to the query commands.
struct GLPerfMonitorObject {
    std::uint32_t selectedCounters = 0;
    bool active = false;
    bool ended = false;
};

struct GLTransformFeedbackObject {
    bool active = false;
    bool paused = false;
    // GL 4.6 §13.2: glGenTransformFeedbacks reserves a name; the
    // object isn't really created until first bound via
    // glBindTransformFeedback. glCreateTransformFeedbacks (DSA)
    // creates fully-instantiated objects. CTS
    // `direct_state_access.xfb_creation` asserts the reserve-only
    // behaviour by `glGenTransformFeedbacks` + `glIsTransformFeedback`
    // → expect FALSE.
    bool instantiated = false;
    bool hasCompleted = false;  // set to true when EndTransformFeedback is called
    GLenum capturedPrimitiveMode = GL_POINTS;  // mode from beginTransformFeedback
    GLsizei capturedPrimitives = 0;  // for glDrawTransformFeedback
    static constexpr std::size_t kMaxTransformFeedbackStreams = 4;
    // Sprint 8 #9-C (CKPT68): vertex count captured during the active
    // Begin/EndTransformFeedback session. Equals primsWritten ×
    // verts-per-prim of the captured mode. Reset at Begin and
    // accumulated by writeGsXfbAndCheckDiscard / VS-only-TF helper
    // TF-write paths.
    //
    // Sprint 18 Bank D-2/G: DrawTransformFeedback* must read the most
    // recently completed capture, even while the same object is active
    // again for feedback-loop capture. Keep that completed draw count
    // separate from this in-progress accumulator.
    // lastCompletedVertexCount is copied from capturedVertexCount at
    // EndTransformFeedback and is the source for DrawTransformFeedback*
    // counts.
    std::array<GLsizei, kMaxTransformFeedbackStreams> lastCompletedVertexCount{};
    // Active-session per-stream accumulator below. Reset to 0 on each
    // glBeginTransformFeedback; accumulated by writeGsXfbAndCheckDiscard /
    // VS-only-TF helper TF-write paths, then snapshotted at End.
    //
    // Sprint 8 #9-C remainder (CKPT94): per-stream tracking. GL 4.0+
    // multi-stream geometry shaders (`EmitStreamVertex(N)` /
    // `layout(stream=N) out`) emit vertices to up to 4 distinct streams
    // per the spec floor (gl_MaxTransformFeedbackStreams ≥ 4). Each
    // stream has its own captured vertex count; `glDrawTransformFeedback-
    // StreamInstanced(stream=K)` reads the K-th stream's count.
    // Single-stream paths (VS-only TF, non-stream GS, tess) write to
    // stream 0 only — this is the existing pre-#9-C behavior preserved
    // under index 0. Sister to CKPT85's per-TF-object state migration
    // (single-component infrastructure pattern, CONFIRMED at 3-instance);
    // here at higher-cardinality scope (array-of-state).
    //
    // CTS `transform_feedback.draw_xfb_stream_instanced_test` is the
    // immediate consumer — its GS uses `EmitStreamVertex(0)` x4 +
    // `EmitStreamVertex(1)` x4 with `layout(stream=1) out vec4 color`.
    std::array<GLsizei, kMaxTransformFeedbackStreams> capturedVertexCount{};
    // Per-TF-object indexed buffer bindings recorded by the DSA
    // `glTransformFeedbackBufferBase` / `glTransformFeedbackBufferRange`
    // entries. Queried back via `glGetTransformFeedbacki_v` /
    // `glGetTransformFeedbacki64_v` with pname =
    // GL_TRANSFORM_FEEDBACK_BUFFER_{BINDING,START,SIZE}.
    // CTS `direct_state_access.xfb_buffers` asserts the round-trip.
    struct BufferBinding {
        GLuint buffer = 0;
        GLintptr offset = 0;  // 0 for BufferBase
        GLsizeiptr size = 0;  // 0 for BufferBase (means "whole buffer")
    };
    static constexpr std::size_t kMaxTfBuffers = 4;  // MAX_TF_BUFFERS
    std::array<BufferBinding, kMaxTfBuffers> bufferBindings{};
};

// GL_EXT_mesh_shader: the task, mesh and fragment stages of a program
// pipeline composed for the mesh-tasks drawing commands. GL 4.6 section 7.4
// takes each stage's executable from the program the pipeline holds for it.
// The composition holds the Metal functions a draw of the three uses, each a
// reference of its own: the task and mesh functions of the stage programs,
// the mesh function compiled again when its outputs are renumbered for the
// fragment program's inputs, the fragment program's function; their text and
// reflections, and the render pipeline states made for them. It is made again
// when a stage changes program or a stage program is relinked (the programs,
// their serials and executable generations below) and released with the
// pipeline. The uniforms, uniform blocks, storage blocks and samplers of each
// stage stay its program's.
struct GLProgramPipelineMeshComposition {
    GLProgramObject::MeshPipelineExecutable executable;
    GLuint taskProgram = 0;
    GLuint meshProgram = 0;
    GLuint fragmentProgram = 0;
    std::uint64_t taskSerial = 0;
    std::uint64_t meshSerial = 0;
    std::uint64_t fragmentSerial = 0;
    std::uint64_t taskGeneration = 0;
    std::uint64_t meshGeneration = 0;
    std::uint64_t fragmentGeneration = 0;
    bool composed = false;
    // Why the composition cannot be drawn; empty when it can.
    std::string refusal;
};

struct GLProgramPipelineObject {
    GLProgramPipelineObject();
    ~GLProgramPipelineObject();
    GLProgramPipelineObject(const GLProgramPipelineObject&) = delete;
    GLProgramPipelineObject& operator=(const GLProgramPipelineObject&) = delete;
    GLProgramPipelineObject(GLProgramPipelineObject&&) noexcept;
    GLProgramPipelineObject& operator=(GLProgramPipelineObject&&) noexcept;

    GLuint vertexProgram = 0;
    GLuint fragmentProgram = 0;
    GLuint geometryProgram = 0;
    GLuint tessControlProgram = 0;
    GLuint tessEvalProgram = 0;
    GLuint computeProgram = 0;
    // GL_EXT_mesh_shader, section 7.4: the programs current for the task and
    // mesh stages (UseProgramStages with TASK_SHADER_BIT_EXT and
    // MESH_SHADER_BIT_EXT, taken while those stages are available).
    GLuint taskProgram = 0;
    GLuint meshProgram = 0;
    GLuint activeShaderProgram = 0;
    bool validated = false;
    // GL 4.6 §7.4: glGenProgramPipelines reserves names; the pipeline
    // isn't real until bound via glBindProgramPipeline. DSA
    // glCreateProgramPipelines fully instantiates. Track the
    // distinction for glIsProgramPipeline.
    bool instantiated = false;
    std::string infoLog;

    // β [metal-tess-TF] — synthesised combined-stage program for
    // pipeline-bound Metal tessellation. The link-time tess probe in
    // GLContext::linkProgram requires TCS + TES + FS MSL to all live
    // on a single GLProgramObject; for separable programs (one stage
    // per program object) that gate fails and the Metal tess PSOs
    // never build. The pipeline-time orchestrator (Impl::ensure
    // PipelineTessSynthesizedProgram) gathers SPIR-V from the
    // pipeline's separable VS+TCS+TES+FS programs, re-translates with
    // cross-stage info (siblingTesInputSpirv on TCS, force
    // VertexForTessellation on VS, force TessEvalAsCompute +
    // tesePatchVertices on TES), runs the same probeTessellation
    // Pipeline call linkProgram does, and stashes the assembled
    // GLProgramObject here. Cached against the stage-program-name
    // snapshot below so a useProgramStages swap invalidates cleanly.
    std::unique_ptr<GLProgramObject> syntheticTessProgram;
    GLuint syntheticTessVsSnapshot = 0;
    GLuint syntheticTessTcsSnapshot = 0;
    GLuint syntheticTessTesSnapshot = 0;
    GLuint syntheticTessFsSnapshot = 0;
    // Set once the orchestrator has attempted a probe for the current
    // (vs, tcs, tes, fs) snapshot, regardless of success. Avoids
    // re-running the (expensive) translation + probe on every draw.
    // Cleared when the snapshot changes.
    bool syntheticTessProbeAttempted = false;
    // GL_EXT_mesh_shader: the composition of the task, mesh and fragment
    // programs for the mesh-tasks drawing commands.
    GLProgramPipelineMeshComposition meshComposition;
};

class GLObjectStore {
public:
    explicit GLObjectStore(GLsizei maxVertexAttribs = 16);

    ObjectTable<GLBufferObject>& buffers();
    ObjectTable<GLTextureObject>& textures();
    ObjectTable<GLSamplerObject>& samplers();
    ObjectTable<GLRenderbufferObject>& renderbuffers();
    ObjectTable<GLFramebufferObject>& framebuffers();
    ObjectTable<GLVertexArrayObject>& vertexArrays();
    ObjectTable<GLShaderObject>& shaders();
    ObjectTable<GLProgramObject>& programs();
    ObjectTable<GLQueryObject>& queries();
    ObjectTable<GLSyncObject>& syncs();
    ObjectTable<GLTransformFeedbackObject>& transformFeedbacks();
    ObjectTable<GLProgramPipelineObject>& programPipelines();
    ObjectTable<GLMemoryObject>& memoryObjects();
    ObjectTable<GLSemaphoreName>& semaphoreNames();
    ObjectTable<GLPerfMonitorObject>& perfMonitors();

    GLsizei maxVertexAttribs() const;
    void initializeVertexArray(GLVertexArrayObject& vertexArray) const;

    // GL 4.6 §7.1 — shader and program names share a single allocation
    // pool. `glCreateShader` and `glCreateProgram` should never return
    // numerically-equal names even though the two objects live in
    // separate tables. Scan both tables and return the lowest unused
    // ID across them.
    GLuint reserveSharedShaderProgramName();

    void deferDelete(std::string label);
    void drainDeferredDeletes();

private:
    GLsizei maxVertexAttribs_ = 16;
    ObjectTable<GLBufferObject> buffers_;
    ObjectTable<GLTextureObject> textures_;
    ObjectTable<GLSamplerObject> samplers_;
    ObjectTable<GLRenderbufferObject> renderbuffers_;
    ObjectTable<GLFramebufferObject> framebuffers_;
    ObjectTable<GLVertexArrayObject> vertexArrays_;
    ObjectTable<GLShaderObject> shaders_;
    ObjectTable<GLProgramObject> programs_;
    ObjectTable<GLQueryObject> queries_;
    ObjectTable<GLSyncObject> syncs_;
    ObjectTable<GLTransformFeedbackObject> transformFeedbacks_;
    ObjectTable<GLProgramPipelineObject> programPipelines_;
    ObjectTable<GLMemoryObject> memoryObjects_;
    ObjectTable<GLSemaphoreName> semaphoreNames_;
    ObjectTable<GLPerfMonitorObject> perfMonitors_;
    std::vector<std::string> deferredDeletes_;
};

template <typename T>
GLuint ObjectTable<T>::create() {
    const GLuint id = reserveName();
    objects_[id] = T{};
    return id;
}

template <typename T>
GLuint ObjectTable<T>::reserveName() {
    while (objects_.contains(nextId_) || nextId_ == 0) {
        ++nextId_;
    }
    const GLuint id = nextId_++;
    objects_.try_emplace(id, T{});
    return id;
}

template <typename T>
T* ObjectTable<T>::insertAt(GLuint id) {
    if (id == 0) return nullptr;
    auto [it, inserted] = objects_.try_emplace(id, T{});
    if (nextId_ <= id) nextId_ = id + 1;
    return &it->second;
}

template <typename T>
T* ObjectTable<T>::insertReserved(GLuint id) {
    if (id == 0) return nullptr;
    auto [it, inserted] = objects_.try_emplace(id, T{});
    (void)inserted;
    return &it->second;
}

template <typename T>
bool ObjectTable<T>::erase(GLuint id) {
    if (id == 0) {
        return false;
    }
    return objects_.erase(id) > 0;
}

template <typename T>
bool ObjectTable<T>::contains(GLuint id) const {
    return id != 0 && objects_.contains(id);
}

template <typename T>
T* ObjectTable<T>::get(GLuint id) {
    const auto found = objects_.find(id);
    if (found == objects_.end()) {
        return nullptr;
    }
    return &found->second;
}

template <typename T>
const T* ObjectTable<T>::get(GLuint id) const {
    const auto found = objects_.find(id);
    if (found == objects_.end()) {
        return nullptr;
    }
    return &found->second;
}

template <typename T>
template <typename Visitor>
void ObjectTable<T>::forEach(Visitor&& visitor) {
    for (auto& [id, object] : objects_) {
        visitor(id, object);
    }
}

// The image a level query (GL 4.6 core section 8.11) of `texture` reads,
// for both glGetTexLevelParameter* and glGetTextureLevelParameter*: the
// texture's own level record (levelForQuery), or for a texture view, which
// keeps no level records of its own, the image it views. By section 8.18
// level `level` of a view is level minlevel + `level` of the texture whose
// data store it shares (a view of a view counts its levels and layers from
// that texture, as viewMinLevel and viewMinLayer do), seen in the view's
// internal format with the view's layers. `viewImage` holds that image's
// description for a view. Returns null when the texture has no such level.
inline const GLTextureDesc* appglTextureLevelDescForQuery(
    const GLTextureObject& texture,
    const ObjectTable<GLTextureObject>& textures,
    GLenum requestTarget,
    GLint level,
    GLTextureDesc& viewImage) {
    if (const GLTextureImageLevel* own = texture.levelForQuery(requestTarget, level)) {
        return &own->desc;
    }
    if (texture.viewSourceTexture == 0 || level < 0) {
        return nullptr;
    }
    const GLint viewLevels =
        texture.viewNumLevels > 0 ? texture.viewNumLevels : texture.desc.levels;
    if (level >= (viewLevels > 0 ? viewLevels : 1)) {
        return nullptr;
    }
    const GLTextureObject* root = textures.get(texture.viewSourceTexture);
    for (int hops = 0; root != nullptr && root->viewSourceTexture != 0; ++hops) {
        if (hops >= 64) {
            return nullptr;
        }
        root = textures.get(root->viewSourceTexture);
    }
    if (root == nullptr) {
        return nullptr;
    }
    const GLint rootLevel = texture.viewMinLevel + level;
    const GLTextureImageLevel* image = root->levelForQuery(requestTarget, rootLevel);
    if (image == nullptr && root->target == GL_TEXTURE_CUBE_MAP) {
        // A cube map whose levels are kept by face: the view's first face.
        const GLint face = texture.viewMinLayer > 0 ? texture.viewMinLayer % 6 : 0;
        image = root->levelForQuery(
            static_cast<GLenum>(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face), rootLevel);
    }
    if (image == nullptr) {
        return nullptr;
    }
    const GLsizei viewLayers =
        texture.viewNumLayers > 0 ? texture.viewNumLayers : texture.desc.layers;
    viewImage = image->desc;
    viewImage.target = texture.target;
    viewImage.internalFormat = texture.desc.internalFormat;
    viewImage.requestedInternalFormat = texture.desc.internalFormat;
    viewImage.levels = texture.desc.levels;
    switch (texture.target) {
        case GL_TEXTURE_1D_ARRAY:
            viewImage.height = viewLayers;
            viewImage.depth = 1;
            viewImage.layers = viewLayers;
            break;
        case GL_TEXTURE_2D_ARRAY:
        case GL_TEXTURE_2D_MULTISAMPLE_ARRAY:
        case GL_TEXTURE_CUBE_MAP_ARRAY:
            viewImage.depth = viewLayers;
            viewImage.layers = viewLayers;
            break;
        case GL_TEXTURE_3D:
            viewImage.layers = 1;
            break;
        case GL_TEXTURE_1D:
            viewImage.height = 1;
            viewImage.depth = 1;
            viewImage.layers = 1;
            break;
        default:
            // Two-dimensional, rectangle, two-dimensional multisample and
            // the faces of a cube map: one image of one layer.
            viewImage.depth = 1;
            viewImage.layers = 1;
            break;
    }
    return &viewImage;
}

}  // namespace appgl
