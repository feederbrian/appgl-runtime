// GL_EXT_memory_object and GL_EXT_semaphore (EXT_external_objects): memory
// objects and semaphores, their parameters and queries, the storage commands
// that take a memory object, the wait and signal commands and the device and
// driver identifiers.
//
// The extensions define no way to import memory or a semaphore; separate
// platform extensions do (EXT_external_objects_fd, _win32), and none of them
// is implemented here. So:
//  - a memory object made by CreateMemoryObjectsEXT has its parameter and
//    never memory, and every storage command that names one generates
//    INVALID_OPERATION ("memory names a valid memory object which has no
//    associated memory"), after the errors of its other arguments;
//  - a name from GenSemaphoresEXT is used for GenSemaphoresEXT only and is
//    associated with semaphore state only by an import (the extension's
//    section 4.2, as GenTextures in section 8.1), so it never becomes a
//    semaphore: IsSemaphoreEXT returns FALSE and WaitSemaphoreEXT and
//    SignalSemaphoreEXT generate INVALID_VALUE, as WaitSync does for a value
//    that is not the name of a sync object (section 4.1.1);
//  - no semaphore parameter exists for any handle type (the extension's table
//    4.3), so the two parameter commands generate INVALID_ENUM.
// Every command generates INVALID_OPERATION between Begin and End
// (compatibility profile section 10.7.5) and executes at once while a display
// list is compiled (the extension's additions to section 21.4.1).

#import <Metal/Metal.h>

#include "AppGLExternalObjects.h"

#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <mach-o/loader.h>

#include "AppGLRuntime.h"
#include "../extensions/ExtensionAdvertising.h"
#include "../objects/GLObjectStore.h"
#include "../state/GLStateTracker.h"

namespace appgl {
namespace {

constexpr std::size_t kUuidSize = GL_UUID_SIZE_EXT;

// The current context, or null while the command's name is not requested (a
// call through the exported symbol then returns at once) or no context is
// current.
GLContext* externalObjectsContext(bool requested) {
    if (!requested) {
        return nullptr;
    }
    return Runtime::shared().currentContext();
}

bool outsideBeginEnd(GLContext* context, const char* command) {
    if (context->immediateModeActiveCompat()) {
        context->pushError(GL_INVALID_OPERATION, command,
                           "cannot be called inside glBegin/glEnd");
        return false;
    }
    return true;
}

// The driver's identifier: the UUID of the library's own image (LC_UUID), the
// same for every context of one build and different for another build.
void driverUuid(GLubyte out[kUuidSize]) {
    std::memset(out, 0, kUuidSize);
    Dl_info info{};
    if (dladdr(reinterpret_cast<const void*>(&driverUuid), &info) == 0 ||
        info.dli_fbase == nullptr) {
        return;
    }
    const auto* header = static_cast<const mach_header_64*>(info.dli_fbase);
    if (header->magic != MH_MAGIC_64) {
        return;
    }
    const auto* command = reinterpret_cast<const load_command*>(header + 1);
    for (std::uint32_t i = 0; i < header->ncmds; ++i) {
        if (command->cmd == LC_UUID) {
            std::memcpy(out, reinterpret_cast<const uuid_command*>(command)->uuid,
                        kUuidSize);
            return;
        }
        command = reinterpret_cast<const load_command*>(
            reinterpret_cast<const char*>(command) + command->cmdsize);
    }
}

// The identifier of the one device a context uses (NUM_DEVICE_UUIDS_EXT is
// 1): the Metal device's registry ID, little endian, in the first eight bytes.
void deviceUuid(GLubyte out[kUuidSize]) {
    static const std::uint64_t registry = [] {
        std::uint64_t value = 0;
        @autoreleasepool {
            id<MTLDevice> device = MTLCreateSystemDefaultDevice();
            if (device != nil) {
                value = device.registryID;
                [device release];
            }
        }
        return value;
    }();
    std::memset(out, 0, kUuidSize);
    for (std::size_t i = 0; i < 8; ++i) {
        out[i] = static_cast<GLubyte>((registry >> (8 * i)) & 0xffu);
    }
}

// The texture storage command families the memory forms extend, by their
// targets (GL 4.6 section 8.19, with the proxy targets of the plain forms).
enum class StorageFamily { Tex1D, Tex2D, Tex3D, Tex2DMultisample, Tex3DMultisample };

bool targetInFamily(StorageFamily family, GLenum target, bool proxyAllowed) {
    switch (family) {
        case StorageFamily::Tex1D:
            return target == GL_TEXTURE_1D ||
                   (proxyAllowed && target == GL_PROXY_TEXTURE_1D);
        case StorageFamily::Tex2D:
            return target == GL_TEXTURE_2D || target == GL_TEXTURE_1D_ARRAY ||
                   target == GL_TEXTURE_RECTANGLE || target == GL_TEXTURE_CUBE_MAP ||
                   (proxyAllowed &&
                    (target == GL_PROXY_TEXTURE_2D || target == GL_PROXY_TEXTURE_1D_ARRAY ||
                     target == GL_PROXY_TEXTURE_RECTANGLE ||
                     target == GL_PROXY_TEXTURE_CUBE_MAP));
        case StorageFamily::Tex3D:
            return target == GL_TEXTURE_3D || target == GL_TEXTURE_2D_ARRAY ||
                   target == GL_TEXTURE_CUBE_MAP_ARRAY ||
                   (proxyAllowed &&
                    (target == GL_PROXY_TEXTURE_3D || target == GL_PROXY_TEXTURE_2D_ARRAY ||
                     target == GL_PROXY_TEXTURE_CUBE_MAP_ARRAY));
        case StorageFamily::Tex2DMultisample:
            return target == GL_TEXTURE_2D_MULTISAMPLE ||
                   (proxyAllowed && target == GL_PROXY_TEXTURE_2D_MULTISAMPLE);
        case StorageFamily::Tex3DMultisample:
            return target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY ||
                   (proxyAllowed && target == GL_PROXY_TEXTURE_2D_MULTISAMPLE_ARRAY);
    }
    return false;
}

bool isBufferStorageTarget(GLenum target) {
    switch (target) {
        case GL_ARRAY_BUFFER:
        case GL_ATOMIC_COUNTER_BUFFER:
        case GL_COPY_READ_BUFFER:
        case GL_COPY_WRITE_BUFFER:
        case GL_DISPATCH_INDIRECT_BUFFER:
        case GL_DRAW_INDIRECT_BUFFER:
        case GL_ELEMENT_ARRAY_BUFFER:
        case GL_PARAMETER_BUFFER:
        case GL_PIXEL_PACK_BUFFER:
        case GL_PIXEL_UNPACK_BUFFER:
        case GL_QUERY_BUFFER:
        case GL_SHADER_STORAGE_BUFFER:
        case GL_TEXTURE_BUFFER:
        case GL_TRANSFORM_FEEDBACK_BUFFER:
        case GL_UNIFORM_BUFFER:
            return true;
        default:
            return false;
    }
}

// The last errors of a storage command whose other arguments were accepted:
// a value that is not the name of a memory object is INVALID_VALUE, as memory
// zero is; a memory object, which never has memory, is INVALID_OPERATION.
void pushMemoryObjectStateError(GLContext* context, const char* command, GLuint memory) {
    if (!context->objects().memoryObjects().contains(memory)) {
        context->pushError(GL_INVALID_VALUE, command,
                           "memory is not the name of a memory object");
        return;
    }
    context->pushError(GL_INVALID_OPERATION, command,
                       "the memory object has no associated memory (no import command)");
}

// TexStorageMem*EXT: the target and the sizes as for TexStorage*, then the
// memory object. levelsOrSamples is levels, or samples for the multisample
// forms.
void texStorageMem(const char* command, StorageFamily family, GLenum target,
                   GLsizei levelsOrSamples, GLsizei width, GLsizei height,
                   GLsizei depth, GLuint memory) {
    GLContext* context = externalObjectsContext(extensions::extMemoryObjectRequested());
    if (context == nullptr || !outsideBeginEnd(context, command)) {
        return;
    }
    if (!targetInFamily(family, target, /*proxyAllowed=*/true)) {
        context->pushError(GL_INVALID_ENUM, command, "target is not a target of this command");
        return;
    }
    if (levelsOrSamples < 1 || width < 1 || height < 1 || depth < 1) {
        context->pushError(GL_INVALID_VALUE, command,
                           "levels, samples, width, height or depth is less than one");
        return;
    }
    if (memory == 0) {
        context->pushError(GL_INVALID_VALUE, command, "memory is zero");
        return;
    }
    pushMemoryObjectStateError(context, command, memory);
}

// TextureStorageMem*EXT: the sizes, then the texture object and its target as
// for TextureStorage* (the effective target of a texture without one is
// TEXTURE_2D, as there), then the memory object.
void textureStorageMem(const char* command, StorageFamily family, GLuint texture,
                       GLsizei levelsOrSamples, GLsizei width, GLsizei height,
                       GLsizei depth, GLuint memory) {
    GLContext* context = externalObjectsContext(extensions::extMemoryObjectRequested());
    if (context == nullptr || !outsideBeginEnd(context, command)) {
        return;
    }
    if (levelsOrSamples < 1 || width < 1 || height < 1 || depth < 1) {
        context->pushError(GL_INVALID_VALUE, command,
                           "levels, samples, width, height or depth is less than one");
        return;
    }
    if (memory == 0) {
        context->pushError(GL_INVALID_VALUE, command, "memory is zero");
        return;
    }
    const GLTextureObject* object =
        texture != 0 ? context->objects().textures().get(texture) : nullptr;
    if (object == nullptr) {
        context->pushError(GL_INVALID_OPERATION, command,
                           "texture is not the name of an existing texture object");
        return;
    }
    const GLenum effectiveTarget = object->target != 0 ? object->target : GL_TEXTURE_2D;
    if (!targetInFamily(family, effectiveTarget, /*proxyAllowed=*/false)) {
        context->pushError(GL_INVALID_OPERATION, command,
                           "the texture's target is not a target of this command");
        return;
    }
    pushMemoryObjectStateError(context, command, memory);
}

// BufferStorageMemEXT and NamedBufferStorageMemEXT: the buffer as for
// BufferStorage and NamedBufferStorage (bound or named, not immutable), the
// size, then the memory object.
void bufferStorageMem(GLContext* context, const char* command, GLBufferObject* buffer,
                      GLsizeiptr size, GLuint memory) {
    if (buffer == nullptr) {
        context->pushError(GL_INVALID_OPERATION, command, "no buffer object");
        return;
    }
    if (buffer->immutable) {
        context->pushError(GL_INVALID_OPERATION, command, "the buffer's storage is immutable");
        return;
    }
    if (size <= 0) {
        context->pushError(GL_INVALID_VALUE, command, "size is not positive");
        return;
    }
    if (memory == 0) {
        context->pushError(GL_INVALID_VALUE, command, "memory is zero");
        return;
    }
    pushMemoryObjectStateError(context, command, memory);
}

// --- The commands of both extensions -------------------------------------

// GetUnsignedBytevEXT: DRIVER_UUID_EXT, DEVICE_UUID_EXT (the one device's)
// and NUM_DEVICE_UUIDS_EXT; another name is not state this command queries.
void APIENTRY glGetUnsignedBytevEXT(GLenum pname, GLubyte* data) {
    GLContext* context = externalObjectsContext(extensions::extExternalObjectsRequested());
    if (context == nullptr || !outsideBeginEnd(context, "glGetUnsignedBytevEXT")) {
        return;
    }
    switch (pname) {
        case GL_DRIVER_UUID_EXT:
            if (data != nullptr) driverUuid(data);
            return;
        case GL_DEVICE_UUID_EXT:
            if (data != nullptr) deviceUuid(data);
            return;
        case GL_NUM_DEVICE_UUIDS_EXT:
            if (data != nullptr) data[0] = 1;
            return;
        default:
            context->pushError(GL_INVALID_ENUM, "glGetUnsignedBytevEXT",
                               "pname is not state queriable with this command");
            return;
    }
}

// GetUnsignedBytei_vEXT: DEVICE_UUID_EXT of device index, which is below
// NUM_DEVICE_UUIDS_EXT (section 22.1: INVALID_VALUE for an index outside the
// range, INVALID_ENUM for a name that is not indexed state).
void APIENTRY glGetUnsignedBytei_vEXT(GLenum target, GLuint index, GLubyte* data) {
    GLContext* context = externalObjectsContext(extensions::extExternalObjectsRequested());
    if (context == nullptr || !outsideBeginEnd(context, "glGetUnsignedBytei_vEXT")) {
        return;
    }
    if (target != GL_DEVICE_UUID_EXT) {
        context->pushError(GL_INVALID_ENUM, "glGetUnsignedBytei_vEXT",
                           "target is not indexed state queriable with this command");
        return;
    }
    if (index >= 1) {
        context->pushError(GL_INVALID_VALUE, "glGetUnsignedBytei_vEXT",
                           "index is not below NUM_DEVICE_UUIDS_EXT");
        return;
    }
    if (data != nullptr) deviceUuid(data);
}

// --- GL_EXT_memory_object ------------------------------------------------

void APIENTRY glCreateMemoryObjectsEXT(GLsizei n, GLuint* memoryObjects) {
    GLContext* context = externalObjectsContext(extensions::extMemoryObjectRequested());
    if (context == nullptr || !outsideBeginEnd(context, "glCreateMemoryObjectsEXT")) {
        return;
    }
    if (n < 0) {
        context->pushError(GL_INVALID_VALUE, "glCreateMemoryObjectsEXT", "n is negative");
        return;
    }
    if (memoryObjects == nullptr) {
        return;
    }
    for (GLsizei i = 0; i < n; ++i) {
        memoryObjects[i] = context->objects().memoryObjects().create();
    }
}

void APIENTRY glDeleteMemoryObjectsEXT(GLsizei n, const GLuint* memoryObjects) {
    GLContext* context = externalObjectsContext(extensions::extMemoryObjectRequested());
    if (context == nullptr || !outsideBeginEnd(context, "glDeleteMemoryObjectsEXT")) {
        return;
    }
    if (n < 0) {
        context->pushError(GL_INVALID_VALUE, "glDeleteMemoryObjectsEXT", "n is negative");
        return;
    }
    if (memoryObjects == nullptr) {
        return;
    }
    // Unused names and zero are ignored.
    for (GLsizei i = 0; i < n; ++i) {
        context->objects().memoryObjects().erase(memoryObjects[i]);
    }
}

GLboolean APIENTRY glIsMemoryObjectEXT(GLuint memoryObject) {
    GLContext* context = externalObjectsContext(extensions::extMemoryObjectRequested());
    if (context == nullptr || !outsideBeginEnd(context, "glIsMemoryObjectEXT")) {
        return GL_FALSE;
    }
    return context->objects().memoryObjects().contains(memoryObject) ? GL_TRUE : GL_FALSE;
}

// DEDICATED_MEMORY_OBJECT_EXT is the one parameter (PROTECTED_MEMORY_OBJECT_EXT
// needs EXT_protected_textures, which is not available); it stays mutable, as
// no import makes an object immutable.
void APIENTRY glMemoryObjectParameterivEXT(GLuint memoryObject, GLenum pname, const GLint* params) {
    GLContext* context = externalObjectsContext(extensions::extMemoryObjectRequested());
    if (context == nullptr || !outsideBeginEnd(context, "glMemoryObjectParameterivEXT")) {
        return;
    }
    if (pname != GL_DEDICATED_MEMORY_OBJECT_EXT) {
        context->pushError(GL_INVALID_ENUM, "glMemoryObjectParameterivEXT",
                           "pname is not a memory object parameter");
        return;
    }
    GLMemoryObject* object = context->objects().memoryObjects().get(memoryObject);
    if (object == nullptr) {
        context->pushError(GL_INVALID_VALUE, "glMemoryObjectParameterivEXT",
                           "memoryObject is not the name of a memory object");
        return;
    }
    if (params != nullptr) {
        object->dedicated = params[0] != 0;
    }
}

void APIENTRY glGetMemoryObjectParameterivEXT(GLuint memoryObject, GLenum pname, GLint* params) {
    GLContext* context = externalObjectsContext(extensions::extMemoryObjectRequested());
    if (context == nullptr || !outsideBeginEnd(context, "glGetMemoryObjectParameterivEXT")) {
        return;
    }
    if (pname != GL_DEDICATED_MEMORY_OBJECT_EXT) {
        context->pushError(GL_INVALID_ENUM, "glGetMemoryObjectParameterivEXT",
                           "pname is not a memory object parameter");
        return;
    }
    const GLMemoryObject* object = context->objects().memoryObjects().get(memoryObject);
    if (object == nullptr) {
        context->pushError(GL_INVALID_VALUE, "glGetMemoryObjectParameterivEXT",
                           "memoryObject is not the name of a memory object");
        return;
    }
    if (params != nullptr) {
        params[0] = object->dedicated ? GL_TRUE : GL_FALSE;
    }
}

void APIENTRY glTexStorageMem1DEXT(GLenum target, GLsizei levels, GLenum, GLsizei width,
                                   GLuint memory, GLuint64) {
    texStorageMem("glTexStorageMem1DEXT", StorageFamily::Tex1D, target, levels, width, 1, 1,
                  memory);
}

void APIENTRY glTexStorageMem2DEXT(GLenum target, GLsizei levels, GLenum, GLsizei width,
                                   GLsizei height, GLuint memory, GLuint64) {
    texStorageMem("glTexStorageMem2DEXT", StorageFamily::Tex2D, target, levels, width, height,
                  1, memory);
}

void APIENTRY glTexStorageMem2DMultisampleEXT(GLenum target, GLsizei samples, GLenum,
                                              GLsizei width, GLsizei height, GLboolean,
                                              GLuint memory, GLuint64) {
    texStorageMem("glTexStorageMem2DMultisampleEXT", StorageFamily::Tex2DMultisample, target,
                  samples, width, height, 1, memory);
}

void APIENTRY glTexStorageMem3DEXT(GLenum target, GLsizei levels, GLenum, GLsizei width,
                                   GLsizei height, GLsizei depth, GLuint memory, GLuint64) {
    texStorageMem("glTexStorageMem3DEXT", StorageFamily::Tex3D, target, levels, width, height,
                  depth, memory);
}

void APIENTRY glTexStorageMem3DMultisampleEXT(GLenum target, GLsizei samples, GLenum,
                                              GLsizei width, GLsizei height, GLsizei depth,
                                              GLboolean, GLuint memory, GLuint64) {
    texStorageMem("glTexStorageMem3DMultisampleEXT", StorageFamily::Tex3DMultisample, target,
                  samples, width, height, depth, memory);
}

void APIENTRY glTextureStorageMem1DEXT(GLuint texture, GLsizei levels, GLenum, GLsizei width,
                                       GLuint memory, GLuint64) {
    textureStorageMem("glTextureStorageMem1DEXT", StorageFamily::Tex1D, texture, levels, width,
                      1, 1, memory);
}

void APIENTRY glTextureStorageMem2DEXT(GLuint texture, GLsizei levels, GLenum, GLsizei width,
                                       GLsizei height, GLuint memory, GLuint64) {
    textureStorageMem("glTextureStorageMem2DEXT", StorageFamily::Tex2D, texture, levels, width,
                      height, 1, memory);
}

void APIENTRY glTextureStorageMem2DMultisampleEXT(GLuint texture, GLsizei samples, GLenum,
                                                  GLsizei width, GLsizei height, GLboolean,
                                                  GLuint memory, GLuint64) {
    textureStorageMem("glTextureStorageMem2DMultisampleEXT", StorageFamily::Tex2DMultisample,
                      texture, samples, width, height, 1, memory);
}

void APIENTRY glTextureStorageMem3DEXT(GLuint texture, GLsizei levels, GLenum, GLsizei width,
                                       GLsizei height, GLsizei depth, GLuint memory, GLuint64) {
    textureStorageMem("glTextureStorageMem3DEXT", StorageFamily::Tex3D, texture, levels, width,
                      height, depth, memory);
}

void APIENTRY glTextureStorageMem3DMultisampleEXT(GLuint texture, GLsizei samples, GLenum,
                                                  GLsizei width, GLsizei height, GLsizei depth,
                                                  GLboolean, GLuint memory, GLuint64) {
    textureStorageMem("glTextureStorageMem3DMultisampleEXT", StorageFamily::Tex3DMultisample,
                      texture, samples, width, height, depth, memory);
}

void APIENTRY glBufferStorageMemEXT(GLenum target, GLsizeiptr size, GLuint memory, GLuint64) {
    GLContext* context = externalObjectsContext(extensions::extMemoryObjectRequested());
    if (context == nullptr || !outsideBeginEnd(context, "glBufferStorageMemEXT")) {
        return;
    }
    if (!isBufferStorageTarget(target)) {
        context->pushError(GL_INVALID_ENUM, "glBufferStorageMemEXT",
                           "target is not a buffer object target");
        return;
    }
    const GLuint name = context->state().boundBuffer(target);
    bufferStorageMem(context, "glBufferStorageMemEXT",
                     name != 0 ? context->objects().buffers().get(name) : nullptr, size,
                     memory);
}

void APIENTRY glNamedBufferStorageMemEXT(GLuint buffer, GLsizeiptr size, GLuint memory,
                                         GLuint64) {
    GLContext* context = externalObjectsContext(extensions::extMemoryObjectRequested());
    if (context == nullptr || !outsideBeginEnd(context, "glNamedBufferStorageMemEXT")) {
        return;
    }
    bufferStorageMem(context, "glNamedBufferStorageMemEXT",
                     buffer != 0 ? context->objects().buffers().get(buffer) : nullptr, size,
                     memory);
}

// --- GL_EXT_semaphore ----------------------------------------------------

void APIENTRY glGenSemaphoresEXT(GLsizei n, GLuint* semaphores) {
    GLContext* context = externalObjectsContext(extensions::extSemaphoreRequested());
    if (context == nullptr || !outsideBeginEnd(context, "glGenSemaphoresEXT")) {
        return;
    }
    if (n < 0) {
        context->pushError(GL_INVALID_VALUE, "glGenSemaphoresEXT", "n is negative");
        return;
    }
    if (semaphores == nullptr) {
        return;
    }
    for (GLsizei i = 0; i < n; ++i) {
        semaphores[i] = context->objects().semaphoreNames().reserveName();
    }
}

void APIENTRY glDeleteSemaphoresEXT(GLsizei n, const GLuint* semaphores) {
    GLContext* context = externalObjectsContext(extensions::extSemaphoreRequested());
    if (context == nullptr || !outsideBeginEnd(context, "glDeleteSemaphoresEXT")) {
        return;
    }
    if (n < 0) {
        context->pushError(GL_INVALID_VALUE, "glDeleteSemaphoresEXT", "n is negative");
        return;
    }
    if (semaphores == nullptr) {
        return;
    }
    // Unused names and zero are ignored.
    for (GLsizei i = 0; i < n; ++i) {
        context->objects().semaphoreNames().erase(semaphores[i]);
    }
}

// No name is associated with semaphore state without an import.
GLboolean APIENTRY glIsSemaphoreEXT(GLuint) {
    GLContext* context = externalObjectsContext(extensions::extSemaphoreRequested());
    if (context != nullptr) {
        (void)outsideBeginEnd(context, "glIsSemaphoreEXT");
    }
    return GL_FALSE;
}

void APIENTRY glSemaphoreParameterui64vEXT(GLuint, GLenum, const GLuint64*) {
    GLContext* context = externalObjectsContext(extensions::extSemaphoreRequested());
    if (context == nullptr || !outsideBeginEnd(context, "glSemaphoreParameterui64vEXT")) {
        return;
    }
    context->pushError(GL_INVALID_ENUM, "glSemaphoreParameterui64vEXT",
                       "no semaphore parameter exists for the available handle types");
}

void APIENTRY glGetSemaphoreParameterui64vEXT(GLuint, GLenum, GLuint64*) {
    GLContext* context = externalObjectsContext(extensions::extSemaphoreRequested());
    if (context == nullptr || !outsideBeginEnd(context, "glGetSemaphoreParameterui64vEXT")) {
        return;
    }
    context->pushError(GL_INVALID_ENUM, "glGetSemaphoreParameterui64vEXT",
                       "no semaphore parameter exists for the available handle types");
}

void APIENTRY glWaitSemaphoreEXT(GLuint, GLuint, const GLuint*, GLuint, const GLuint*,
                                 const GLenum*) {
    GLContext* context = externalObjectsContext(extensions::extSemaphoreRequested());
    if (context == nullptr || !outsideBeginEnd(context, "glWaitSemaphoreEXT")) {
        return;
    }
    context->pushError(GL_INVALID_VALUE, "glWaitSemaphoreEXT",
                       "semaphore is not the name of a semaphore (no import command)");
}

void APIENTRY glSignalSemaphoreEXT(GLuint, GLuint, const GLuint*, GLuint, const GLuint*,
                                   const GLenum*) {
    GLContext* context = externalObjectsContext(extensions::extSemaphoreRequested());
    if (context == nullptr || !outsideBeginEnd(context, "glSignalSemaphoreEXT")) {
        return;
    }
    context->pushError(GL_INVALID_VALUE, "glSignalSemaphoreEXT",
                       "semaphore is not the name of a semaphore (no import command)");
}

}  // namespace

bool queryExternalObjectsState(GLenum pname, GLint64& value) {
    if (pname != GL_NUM_DEVICE_UUIDS_EXT || !extensions::extExternalObjectsRequested()) {
        return false;
    }
    value = 1;
    return true;
}

void installExternalObjectsDispatch(GLDispatchTable& dispatch, CoverageStore& coverage) {
    // appglGetProcAddress resolves each command only while its name is
    // requested at launch; see ExtensionAdvertising.h.
    dispatch.glGetUnsignedBytevEXT = &glGetUnsignedBytevEXT;
    dispatch.glGetUnsignedBytei_vEXT = &glGetUnsignedBytei_vEXT;
    dispatch.glCreateMemoryObjectsEXT = &glCreateMemoryObjectsEXT;
    dispatch.glDeleteMemoryObjectsEXT = &glDeleteMemoryObjectsEXT;
    dispatch.glIsMemoryObjectEXT = &glIsMemoryObjectEXT;
    dispatch.glMemoryObjectParameterivEXT = &glMemoryObjectParameterivEXT;
    dispatch.glGetMemoryObjectParameterivEXT = &glGetMemoryObjectParameterivEXT;
    dispatch.glTexStorageMem1DEXT = &glTexStorageMem1DEXT;
    dispatch.glTexStorageMem2DEXT = &glTexStorageMem2DEXT;
    dispatch.glTexStorageMem2DMultisampleEXT = &glTexStorageMem2DMultisampleEXT;
    dispatch.glTexStorageMem3DEXT = &glTexStorageMem3DEXT;
    dispatch.glTexStorageMem3DMultisampleEXT = &glTexStorageMem3DMultisampleEXT;
    dispatch.glBufferStorageMemEXT = &glBufferStorageMemEXT;
    dispatch.glTextureStorageMem1DEXT = &glTextureStorageMem1DEXT;
    dispatch.glTextureStorageMem2DEXT = &glTextureStorageMem2DEXT;
    dispatch.glTextureStorageMem2DMultisampleEXT = &glTextureStorageMem2DMultisampleEXT;
    dispatch.glTextureStorageMem3DEXT = &glTextureStorageMem3DEXT;
    dispatch.glTextureStorageMem3DMultisampleEXT = &glTextureStorageMem3DMultisampleEXT;
    dispatch.glNamedBufferStorageMemEXT = &glNamedBufferStorageMemEXT;
    dispatch.glGenSemaphoresEXT = &glGenSemaphoresEXT;
    dispatch.glDeleteSemaphoresEXT = &glDeleteSemaphoresEXT;
    dispatch.glIsSemaphoreEXT = &glIsSemaphoreEXT;
    dispatch.glSemaphoreParameterui64vEXT = &glSemaphoreParameterui64vEXT;
    dispatch.glGetSemaphoreParameterui64vEXT = &glGetSemaphoreParameterui64vEXT;
    dispatch.glWaitSemaphoreEXT = &glWaitSemaphoreEXT;
    dispatch.glSignalSemaphoreEXT = &glSignalSemaphoreEXT;
    for (auto id : {FunctionId::glGetUnsignedBytevEXT,
                    FunctionId::glGetUnsignedBytei_vEXT,
                    FunctionId::glCreateMemoryObjectsEXT,
                    FunctionId::glDeleteMemoryObjectsEXT,
                    FunctionId::glIsMemoryObjectEXT,
                    FunctionId::glMemoryObjectParameterivEXT,
                    FunctionId::glGetMemoryObjectParameterivEXT,
                    FunctionId::glTexStorageMem1DEXT,
                    FunctionId::glTexStorageMem2DEXT,
                    FunctionId::glTexStorageMem2DMultisampleEXT,
                    FunctionId::glTexStorageMem3DEXT,
                    FunctionId::glTexStorageMem3DMultisampleEXT,
                    FunctionId::glBufferStorageMemEXT,
                    FunctionId::glTextureStorageMem1DEXT,
                    FunctionId::glTextureStorageMem2DEXT,
                    FunctionId::glTextureStorageMem2DMultisampleEXT,
                    FunctionId::glTextureStorageMem3DEXT,
                    FunctionId::glTextureStorageMem3DMultisampleEXT,
                    FunctionId::glNamedBufferStorageMemEXT,
                    FunctionId::glGenSemaphoresEXT,
                    FunctionId::glDeleteSemaphoresEXT,
                    FunctionId::glIsSemaphoreEXT,
                    FunctionId::glSemaphoreParameterui64vEXT,
                    FunctionId::glGetSemaphoreParameterui64vEXT,
                    FunctionId::glWaitSemaphoreEXT,
                    FunctionId::glSignalSemaphoreEXT}) {
        coverage.markImplemented(id, "GL_EXT_memory_object / GL_EXT_semaphore command.");
    }
}

}  // namespace appgl
