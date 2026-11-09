#pragma once

#include <cstdint>

#include "../../../include/AppGL/glcorearb.h"

namespace appgl {
class ExtensionContext;
class GLContext;
struct GLTextureObject;
}

namespace appgl::extensions::sparse_texture {

struct MultisampleStorageImageSidecarInfo {
    void* metalTexture = nullptr;
    GLenum target = 0;
    GLenum internalFormat = 0;
    std::uint64_t metalPixelFormat = 0;
    GLsizei width = 0;
    GLsizei height = 0;
    GLsizei layers = 0;
    GLsizei samples = 0;
    GLsizei arrayLength = 0;
    // How many of a texel's samples sit side by side along x. 1: a slice
    // per layer and sample (slice = layer * samples + sample, x as given).
    // The sample count: a slice per layer, the samples of texel x in
    // columns x * samples .. x * samples + samples - 1 (slice = layer),
    // used when a slice per layer and sample would take more slices than
    // a Metal array texture holds; the companion is then width * samples
    // wide.
    GLsizei columns = 1;
};

struct MultisampleStorageImageSidecarInventory {
    std::uint64_t sidecars = 0;
    std::uint64_t sidecarBytes = 0;
};

bool isMultisampleStorageImageTarget(GLenum target);
std::uint32_t multisampleStorageImageSidecarSlice(GLint layer,
                                                  GLint sample,
                                                  GLsizei samples);

bool supportsMultisampleStorageImageSidecar(ExtensionContext& ctx);

bool ensureMultisampleStorageImageSidecar(ExtensionContext& ctx,
                                          GLTextureObject& texture,
                                          MultisampleStorageImageSidecarInfo* outInfo = nullptr);
bool getMultisampleStorageImageSidecar(ExtensionContext& ctx,
                                       const GLTextureObject& texture,
                                       MultisampleStorageImageSidecarInfo& outInfo);

// The companion slices of one layer's samples, as a two-dimensional array
// texture with a slice per sample. A layer of a multisample array texture
// bound to an image unit without layering is a two-dimensional multisample
// image (OpenGL 4.6 section 8.26): its sample s is slice s of the view.
// Null when the texture has no companion, the layer does not exist or the
// companion keeps the samples in columns (no view makes columns slices).
// The view is cached with the companion and released with it.
void* multisampleStorageImageSidecarLayerView(ExtensionContext& ctx,
                                              const GLTextureObject& texture,
                                              GLint layer);

void resetMultisampleStorageImageSidecar(ExtensionContext& ctx,
                                         GLTextureObject& texture);
void destroyMultisampleStorageImageSidecar(ExtensionContext& ctx,
                                           GLTextureObject& texture);
void destroyMultisampleStorageImageSidecars(ExtensionContext& ctx);
MultisampleStorageImageSidecarInventory multisampleStorageImageSidecarInventory(
    const GLContext& context);

}  // namespace appgl::extensions::sparse_texture
