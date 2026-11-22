#pragma once

#include <stddef.h>
#include "khrplatform.h"
#include "glcorearb.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct AppGLContext AppGLContext;

AppGLContext* appglCreateContextForLayer(void* layer);
AppGLContext* appglCreateOffscreenContext(int width, int height);

/**
 * Context creation with attributes. `attributes` is NULL or a list of
 * name, value pairs ended by a name of 0, in the manner of the window-system
 * context creation calls. The two entries above are these with a NULL list.
 *
 * Names:
 *   GL_CONTEXT_FLAGS  the mask of GL_CONTEXT_FLAG_* bits the context is
 *                     created with; glGetIntegerv(GL_CONTEXT_FLAGS) reports
 *                     it. Default 0.
 *     GL_CONTEXT_FLAG_FORWARD_COMPATIBLE_BIT  no deprecated features: the
 *         context must be a core profile one, and the features the core
 *         profile only deprecates are removed too (wide lines, the
 *         MAX_VARYING_COMPONENTS and compressed-texture-format list
 *         queries, the LSB_FIRST pixel store state).
 *     GL_CONTEXT_FLAG_DEBUG_BIT  a debug context: GL_DEBUG_OUTPUT starts
 *         enabled.
 *     GL_CONTEXT_FLAG_NO_ERROR_BIT  glGetError reports only GL_NO_ERROR
 *         and GL_OUT_OF_MEMORY. Not accepted together with the debug bit.
 *   GL_ALPHA_BITS  the number of alpha bitplanes the colour buffers of the
 *                  default framebuffer have: 0 or 8. With 0 the window has
 *                  no alpha: GL_ALPHA_BITS and the alpha size of its colour
 *                  buffers read 0, the alpha read from them is 1, and
 *                  blending takes the destination alpha as 1 (GL 4.6 core
 *                  section 17.3.6.6). Framebuffer objects are not affected.
 *                  Default 8, as is any value above 0.
 *
 * Returns NULL, creating nothing, when the list holds a name or a flag bit
 * not listed here, or a request the runtime cannot provide: robust access,
 * or a forward-compatible context while the process provides the
 * compatibility profile. The profile and the version are process-wide and
 * are chosen before the first context exists; they are not attributes.
 */
AppGLContext* appglCreateContextForLayerWithAttributes(void* layer, const int* attributes);
AppGLContext* appglCreateOffscreenContextWithAttributes(int width, int height, const int* attributes);
void appglDestroyContext(AppGLContext* context);
void appglMakeCurrent(AppGLContext* context);
void appglSwapBuffers(AppGLContext* context);

/**
 * Opaque function-pointer type returned by appglGetProcAddress. Callers
 * cast this back to the appropriate PFNGL<NAME>PROC type before invoking
 * the entry point, matching the GLX/WGL/EGL get-proc-address convention.
 */
typedef void (*AppGLProc)(void);

/**
 * Canonical loader entry point. Resolves an OpenGL 4.6 core entry point
 * name (e.g. "glClearColor", "glDrawArrays") to a callable function
 * pointer, or returns NULL if the name is not part of the generated core
 * manifest. This is the supported surface for external GL loaders (glad /
 * GLEW / in-engine loaders in Recoil/BAR) to populate their dispatch
 * tables against the AppGL runtime without linking against the generated
 * entry points directly.
 *
 * Resolution is O(log N) across the generated sorted table and does not
 * require a current AppGL context — the loader pattern wants to run at
 * program startup before any context is made current.
 */
AppGLProc appglGetProcAddress(const char* name);
size_t appglCoverageSnapshotJSON(char* out, size_t cap);
size_t appglRunGauntletJSON(const char* phaseFilter, char* out, size_t cap);
size_t appglRunBenchmarkJSON(char* out, size_t cap);
size_t appglDiagnosticsJSON(char* out, size_t cap);
/**
 * Lightweight poll-friendly diagnostics dump. Emits only the fields that can
 * change frame-to-frame (pipeline cache metrics, shader translations, error
 * log) without walking the object store. Safe to call every frame from an
 * engine integration hook — the cost is bounded by the internal ring buffer
 * sizes (32 shader translations + 64 error records) and a single metrics read.
 *
 * Prefer this over appglDiagnosticsJSON for in-frame polling; use the full
 * variant for startup/shutdown snapshots where the O(N) object-store walk
 * is acceptable.
 */
size_t appglLiveDiagnosticsJSON(char* out, size_t cap);

#ifdef __cplusplus
}
#endif
