#pragma once

#include <cstdint>
#include <map>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../objects/GLObjectStore.h"

namespace appgl {

// GL_ARB_bindless_texture: the texture and image handles of one context's
// objects (section 3.9.X of the extension). The runtime shares no objects
// between contexts, so the residency of a handle is the residency in the
// context that owns these objects.
//
// A texture handle names a texture with the sampler state it was created
// with: the texture's own (GetTextureHandleARB) or a sampler object's
// (GetTextureSamplerHandleARB). The sampler state is copied when the handle
// is created: neither the texture's nor the sampler object's parameters may
// change while a handle refers to them, and a handle made from a sampler
// object stays usable after that object's name is deleted while the handle is
// resident (the object is in use until then). An image handle names a level
// of a texture, all of its layers or one, and a format.
//
// A handle's value: bits 0-15 are the entry the handle takes in the
// descriptor tables a shader indexes (a shader takes the entry from bits 0-15
// of the low word), bits 16-19 are zero, bits 20-31 the entry's generation
// (an entry reused after its handle is gone gives a new value), bit 32 marks
// a texture handle and bit 33 an image handle. Zero is never a handle.
// Texture and image handles have separate entries. The entries below
// kTextureUnitEntries (texture tables) and kImageUnitEntries (image tables)
// are the units a sampler or image uniform's value may reference (issue 12 of
// the extension: implementations may reserve a subset of the values for
// units), so a handle's entry starts after them.
class BindlessTextureHandles {
public:
    struct TextureHandle {
        GLuint texture = 0;
        GLuint sampler = 0;  // 0: the texture's own sampler state
        GLTextureParameters samplerState;
        bool resident = false;
        bool samplerNameDeleted = false;
    };
    struct ImageHandle {
        GLuint texture = 0;
        GLint level = 0;
        bool layered = false;
        GLint layer = 0;
        GLenum format = 0;
        GLenum access = 0;
        bool resident = false;
    };

    static constexpr std::uint32_t kEntryBits = 20;
    static constexpr std::uint32_t kMaxEntries = 0xFFFFu;
    static constexpr std::uint32_t kTextureUnitEntries = 144;  // GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS
    static constexpr std::uint32_t kImageUnitEntries = 16;     // GL_MAX_IMAGE_UNITS
    static constexpr GLuint64 kTextureTag = GLuint64{1} << 32;
    static constexpr GLuint64 kImageTag = GLuint64{1} << 33;

    bool empty() const { return textures_.empty() && images_.empty(); }

    // The handle of the pair, made the first time it is asked for; 0 when
    // no entry is left.
    GLuint64 textureHandle(GLuint texture, GLuint sampler, const GLTextureParameters& state) {
        const auto key = std::make_pair(texture, sampler);
        if (const auto it = textureByKey_.find(key); it != textureByKey_.end()) {
            return it->second;
        }
        const GLuint64 value = allocate(textureEntries_, kTextureTag);
        if (value == 0) {
            return 0;
        }
        TextureHandle h;
        h.texture = texture;
        h.sampler = sampler;
        h.samplerState = state;
        textures_.emplace(value, h);
        textureByKey_.emplace(key, value);
        ++textureRefs_[texture];
        if (sampler != 0) {
            ++samplerRefs_[sampler];
        }
        return value;
    }

    // The handle of the pair if one was made, or 0.
    GLuint64 textureHandleIfMade(GLuint texture, GLuint sampler) const {
        const auto it = textureByKey_.find(std::make_pair(texture, sampler));
        return it == textureByKey_.end() ? 0 : it->second;
    }

    GLuint64 imageHandle(GLuint texture, GLint level, bool layered, GLint layer, GLenum format) {
        const auto key = std::make_tuple(texture, level, layered, layered ? 0 : layer, format);
        if (const auto it = imageByKey_.find(key); it != imageByKey_.end()) {
            return it->second;
        }
        const GLuint64 value = allocate(imageEntries_, kImageTag);
        if (value == 0) {
            return 0;
        }
        ImageHandle h;
        h.texture = texture;
        h.level = level;
        h.layered = layered;
        h.layer = layered ? 0 : layer;
        h.format = format;
        images_.emplace(value, h);
        imageByKey_.emplace(key, value);
        ++textureRefs_[texture];
        return value;
    }

    TextureHandle* findTexture(GLuint64 value) {
        const auto it = textures_.find(value);
        return it == textures_.end() ? nullptr : &it->second;
    }
    ImageHandle* findImage(GLuint64 value) {
        const auto it = images_.find(value);
        return it == images_.end() ? nullptr : &it->second;
    }

    bool referencesTexture(GLuint texture) const {
        const auto it = textureRefs_.find(texture);
        return it != textureRefs_.end() && it->second > 0;
    }
    bool referencesSampler(GLuint sampler) const {
        const auto it = samplerRefs_.find(sampler);
        return it != samplerRefs_.end() && it->second > 0;
    }
    template <typename Visitor>
    void forEachReferencedTexture(Visitor&& visitor) const {
        for (const auto& [texture, count] : textureRefs_) {
            if (count > 0) {
                visitor(texture);
            }
        }
    }

    // Every resident texture handle: visitor(value, handle).
    template <typename Visitor>
    void forEachResidentTexture(Visitor&& visitor) const {
        for (const auto& [value, h] : textures_) {
            if (h.resident) {
                visitor(value, h);
            }
        }
    }

    // Every resident image handle: visitor(value, handle).
    template <typename Visitor>
    void forEachResidentImage(Visitor&& visitor) const {
        for (const auto& [value, h] : images_) {
            if (h.resident) {
                visitor(value, h);
            }
        }
    }

    // Deleting a texture deletes every texture and image handle made from
    // it: none can be resident in another context, and the texture's name
    // goes with it.
    void textureDeleted(GLuint texture) {
        for (auto it = textures_.begin(); it != textures_.end();) {
            if (it->second.texture == texture) {
                it = eraseTexture(it);
            } else {
                ++it;
            }
        }
        for (auto it = images_.begin(); it != images_.end();) {
            if (it->second.texture == texture) {
                imageByKey_.erase(std::make_tuple(it->second.texture, it->second.level, it->second.layered,
                                                  it->second.layer, it->second.format));
                releaseEntry(imageEntries_, it->first);
                it = images_.erase(it);
            } else {
                ++it;
            }
        }
        textureRefs_.erase(texture);
    }

    // Deleting a sampler object deletes the handles made from it that are
    // not resident; a resident one keeps the sampler state it copied and goes
    // when it is made non-resident (releaseIfSamplerDeleted). The name is
    // free again either way, so a new object of that name is not refused
    // parameter changes.
    void samplerDeleted(GLuint sampler) {
        for (auto it = textures_.begin(); it != textures_.end();) {
            if (it->second.sampler == sampler && !it->second.samplerNameDeleted) {
                if (!it->second.resident) {
                    it = eraseTexture(it);
                    continue;
                }
                // A new sampler object given this name is another pair.
                if (const auto k = textureByKey_.find(std::make_pair(it->second.texture, sampler));
                    k != textureByKey_.end() && k->second == it->first) {
                    textureByKey_.erase(k);
                }
                it->second.samplerNameDeleted = true;
            }
            ++it;
        }
        samplerRefs_.erase(sampler);
    }

    void releaseIfSamplerDeleted(GLuint64 value) {
        const auto it = textures_.find(value);
        if (it != textures_.end() && it->second.samplerNameDeleted && !it->second.resident) {
            eraseTexture(it);
        }
    }

private:
    struct Entries {
        explicit Entries(std::uint32_t firstEntry) : generation(firstEntry, 0) {}
        std::vector<std::uint16_t> generation;
        std::vector<std::uint32_t> freeList;
    };

    static GLuint64 allocate(Entries& entries, GLuint64 tag) {
        std::uint32_t entry = 0;
        if (!entries.freeList.empty()) {
            entry = entries.freeList.back();
            entries.freeList.pop_back();
        } else {
            if (entries.generation.size() > kMaxEntries) {
                return 0;
            }
            entry = static_cast<std::uint32_t>(entries.generation.size());
            entries.generation.push_back(0);
        }
        const GLuint64 generation = entries.generation[entry] & 0xFFFu;
        return tag | (generation << kEntryBits) | GLuint64{entry};
    }
    static void releaseEntry(Entries& entries, GLuint64 value) {
        const std::uint32_t entry = static_cast<std::uint32_t>(value & kMaxEntries);
        if (entry == 0 || entry >= entries.generation.size()) {
            return;
        }
        ++entries.generation[entry];
        entries.freeList.push_back(entry);
    }

    std::unordered_map<GLuint64, TextureHandle>::iterator eraseTexture(
        std::unordered_map<GLuint64, TextureHandle>::iterator it) {
        const TextureHandle& h = it->second;
        if (const auto k = textureByKey_.find(std::make_pair(h.texture, h.sampler));
            k != textureByKey_.end() && k->second == it->first) {
            textureByKey_.erase(k);
        }
        if (const auto r = textureRefs_.find(h.texture); r != textureRefs_.end() && r->second > 0) {
            --r->second;
        }
        if (h.sampler != 0 && !h.samplerNameDeleted) {
            if (const auto r = samplerRefs_.find(h.sampler); r != samplerRefs_.end() && r->second > 0) {
                --r->second;
            }
        }
        releaseEntry(textureEntries_, it->first);
        return textures_.erase(it);
    }

    std::unordered_map<GLuint64, TextureHandle> textures_;
    std::unordered_map<GLuint64, ImageHandle> images_;
    std::map<std::pair<GLuint, GLuint>, GLuint64> textureByKey_;
    std::map<std::tuple<GLuint, GLint, bool, GLint, GLenum>, GLuint64> imageByKey_;
    std::unordered_map<GLuint, std::uint32_t> textureRefs_;
    std::unordered_map<GLuint, std::uint32_t> samplerRefs_;
    Entries textureEntries_{kTextureUnitEntries};
    Entries imageEntries_{kImageUnitEntries};
};

}  // namespace appgl
