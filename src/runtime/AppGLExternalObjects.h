#pragma once

#include "../debug/CoverageStore.h"
#include "../generated/gl_dispatch.gen.h"

namespace appgl {

// GL_EXT_memory_object and GL_EXT_semaphore (AppGLExternalObjects.mm): the
// commands of the two extensions, resolved while their names are requested
// (extensions::extMemoryObjectRequested, extSemaphoreRequested).
void installExternalObjectsDispatch(GLDispatchTable& dispatch, CoverageStore& coverage);

// NUM_DEVICE_UUIDS_EXT, a state value of either extension, for the Get
// commands while either name is requested; false for every other name.
bool queryExternalObjectsState(GLenum pname, GLint64& value);

}  // namespace appgl
