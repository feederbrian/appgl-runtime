// GL_EXT_vertex_array: the array specification commands with their count,
// ArrayElementEXT, DrawArraysEXT and GetPointervEXT (the extension's New
// Procedures and Functions), in a context of the compatibility profile.
//
// The extension is the first form of GL 1.1's vertex arrays, and its state
// is the compatibility profile's fixed-function arrays (GL 4.6
// compatibility section 10.3.3): VERTEX_ARRAY_EXT and the other enables, the
// pointers and the size, type and stride of each array are the core state of
// the same numbers. The commands differ from the core ones in their rules:
//  - each pointer command takes the sizes and types of the extension's table
//    ("Command / Sizes / Types"), which are fewer than GL 4.6 takes (no
//    half-float or packed type, no BGRA colour size, no unsigned byte index),
//    and refuses a negative stride or count with INVALID_VALUE. Unlike most
//    commands they may be called between Begin and End ("it is not an error
//    to respecify an array between the execution of Begin and the
//    corresponding execution of End, the result of such respecification is
//    undefined") and, as the core pointer commands, are executed at once
//    while a display list is compiled;
//  - each pointer command takes a count, "the number of [elements], counting
//    from the first, that are static". Static elements "may be cached by the
//    implementation", and changing one makes the later array commands
//    undefined; the other elements "are never accessed until ArrayElementEXT
//    or DrawArraysEXT is issued". Nothing is cached here: every draw reads
//    each array as it is when the draw is issued, so a draw that reads past
//    the count reads the array's data of that moment and raises no error.
//    The count is kept as VERTEX_ARRAY_COUNT_EXT and its five siblings,
//    initially 0;
//  - DrawArraysEXT takes the ten primitive types of GL 1.0 (POINTS to
//    POLYGON) and generates INVALID_ENUM for any other, INVALID_VALUE for a
//    negative count and INVALID_OPERATION between Begin and End, before
//    anything else happens ("Operation of DrawArraysEXT is atomic with
//    respect to error generation"); the draw is then DrawArrays'. A negative
//    first is refused by DrawArrays as GL 4.6 recommends (section 10.4: the
//    behaviour is undefined, and the extension's form reads before the
//    arrays' start);
//  - GetPointervEXT answers the six array pointers of the extension and
//    generates INVALID_ENUM for any other name, where GetPointerv answers
//    more;
//  - ArrayElementEXT is ArrayElement.
//
// While extensions::extVertexArrayAvailable() is false (its flag is off, or
// the context is of the core profile) appglGetProcAddress resolves none of
// the commands, and each returns at once if called through its exported
// symbol.

#include "AppGLRuntime.h"

#include "../context/GLContext.h"
#include "../extensions/ExtensionAdvertising.h"

// The compatibility profile's tokens the core header does not define.
#ifndef GL_QUAD_STRIP
#define GL_QUAD_STRIP 0x0008
#endif
#ifndef GL_POLYGON
#define GL_POLYGON 0x0009
#endif
#ifndef GL_NORMAL_ARRAY
#define GL_NORMAL_ARRAY 0x8075
#endif
#ifndef GL_COLOR_ARRAY
#define GL_COLOR_ARRAY 0x8076
#endif
#ifndef GL_INDEX_ARRAY
#define GL_INDEX_ARRAY 0x8077
#endif
#ifndef GL_TEXTURE_COORD_ARRAY
#define GL_TEXTURE_COORD_ARRAY 0x8078
#endif
#ifndef GL_EDGE_FLAG_ARRAY
#define GL_EDGE_FLAG_ARRAY 0x8079
#endif
#ifndef GL_VERTEX_ARRAY_POINTER
#define GL_VERTEX_ARRAY_POINTER 0x808E
#endif
#ifndef GL_NORMAL_ARRAY_POINTER
#define GL_NORMAL_ARRAY_POINTER 0x808F
#endif
#ifndef GL_COLOR_ARRAY_POINTER
#define GL_COLOR_ARRAY_POINTER 0x8090
#endif
#ifndef GL_INDEX_ARRAY_POINTER
#define GL_INDEX_ARRAY_POINTER 0x8091
#endif
#ifndef GL_TEXTURE_COORD_ARRAY_POINTER
#define GL_TEXTURE_COORD_ARRAY_POINTER 0x8092
#endif
#ifndef GL_EDGE_FLAG_ARRAY_POINTER
#define GL_EDGE_FLAG_ARRAY_POINTER 0x8093
#endif

namespace appgl::impl {
namespace {

// The current context while the extension is available, or null (a call
// through the exported symbol then returns at once).
GLContext* vertexArrayContext() {
    if (!extensions::extVertexArrayAvailable()) {
        return nullptr;
    }
    return Runtime::shared().currentContext();
}

// The extension's table of sizes and types (Additions to Chapter 2):
// vertex, index and texture coordinates take short, int, float and double;
// normals take byte as well; colours take byte, unsigned byte, short,
// unsigned short, int, unsigned int, float and double.
bool typeAcceptedByExtension(GLenum array, GLenum type) {
    switch (type) {
        case GL_SHORT:
        case GL_INT:
        case GL_FLOAT:
        case GL_DOUBLE:
            return true;
        case GL_BYTE:
            return array == GL_NORMAL_ARRAY || array == GL_COLOR_ARRAY;
        case GL_UNSIGNED_BYTE:
        case GL_UNSIGNED_SHORT:
        case GL_UNSIGNED_INT:
            return array == GL_COLOR_ARRAY;
        default:
            return false;
    }
}

// One pointer command of the extension: its errors (the extension's Errors
// section), then the array's state and its count.
void setArrayPointer(const char* command,
                     GLenum array,
                     GLint size,
                     GLint minSize,
                     GLint maxSize,
                     GLenum type,
                     GLsizei stride,
                     GLsizei count,
                     const void* pointer) {
    GLContext* context = vertexArrayContext();
    if (context == nullptr) {
        return;
    }
    if (size < minSize || size > maxSize) {
        context->pushError(GL_INVALID_VALUE, command,
                           "size is not one the extension takes for this array");
        return;
    }
    if (!typeAcceptedByExtension(array, type)) {
        context->pushError(GL_INVALID_ENUM, command,
                           "type is not one the extension takes for this array");
        return;
    }
    if (stride < 0 || count < 0) {
        context->pushError(GL_INVALID_VALUE, command,
                           "stride and count must be non-negative");
        return;
    }
    if (context->setLegacyClientArrayPointer(array, size, type, stride, pointer)) {
        (void)context->setLegacyClientArrayStaticCount(array, count);
    }
}

}  // namespace

void APIENTRY glVertexPointerEXT(GLint size, GLenum type, GLsizei stride, GLsizei count,
                                 const void* pointer) {
    setArrayPointer("glVertexPointerEXT", GL_VERTEX_ARRAY, size, 2, 4, type, stride, count, pointer);
}

void APIENTRY glNormalPointerEXT(GLenum type, GLsizei stride, GLsizei count, const void* pointer) {
    setArrayPointer("glNormalPointerEXT", GL_NORMAL_ARRAY, 3, 3, 3, type, stride, count, pointer);
}

void APIENTRY glColorPointerEXT(GLint size, GLenum type, GLsizei stride, GLsizei count,
                                const void* pointer) {
    setArrayPointer("glColorPointerEXT", GL_COLOR_ARRAY, size, 3, 4, type, stride, count, pointer);
}

void APIENTRY glIndexPointerEXT(GLenum type, GLsizei stride, GLsizei count, const void* pointer) {
    setArrayPointer("glIndexPointerEXT", GL_INDEX_ARRAY, 1, 1, 1, type, stride, count, pointer);
}

void APIENTRY glTexCoordPointerEXT(GLint size, GLenum type, GLsizei stride, GLsizei count,
                                   const void* pointer) {
    setArrayPointer("glTexCoordPointerEXT", GL_TEXTURE_COORD_ARRAY, size, 1, 4, type, stride, count,
                    pointer);
}

void APIENTRY glEdgeFlagPointerEXT(GLsizei stride, GLsizei count, const GLboolean* pointer) {
    GLContext* context = vertexArrayContext();
    if (context == nullptr) {
        return;
    }
    if (stride < 0 || count < 0) {
        context->pushError(GL_INVALID_VALUE, "glEdgeFlagPointerEXT",
                           "stride and count must be non-negative");
        return;
    }
    if (context->setLegacyEdgeFlagPointer(stride, pointer)) {
        (void)context->setLegacyClientArrayStaticCount(GL_EDGE_FLAG_ARRAY, count);
    }
}

void APIENTRY glGetPointervEXT(GLenum pname, void** params) {
    GLContext* context = vertexArrayContext();
    if (context == nullptr) {
        return;
    }
    switch (pname) {
        case GL_VERTEX_ARRAY_POINTER:
        case GL_NORMAL_ARRAY_POINTER:
        case GL_COLOR_ARRAY_POINTER:
        case GL_INDEX_ARRAY_POINTER:
        case GL_TEXTURE_COORD_ARRAY_POINTER:
        case GL_EDGE_FLAG_ARRAY_POINTER:
            (void)context->getPointer(pname, params);
            return;
        default:
            context->pushError(GL_INVALID_ENUM, "glGetPointervEXT",
                               "pname is not one of the extension's six array pointers");
            return;
    }
}

void APIENTRY glArrayElementEXT(GLint i) {
    GLContext* context = vertexArrayContext();
    if (context == nullptr) {
        return;
    }
    context->arrayElementCompat(i);
}

void APIENTRY glDrawArraysEXT(GLenum mode, GLint first, GLsizei count) {
    GLContext* context = vertexArrayContext();
    if (context == nullptr) {
        return;
    }
    if (context->immediateModeActiveCompat()) {
        context->pushError(GL_INVALID_OPERATION, "glDrawArraysEXT",
                           "cannot be called inside glBegin/glEnd");
        return;
    }
    switch (mode) {
        case GL_POINTS:
        case GL_LINES:
        case GL_LINE_LOOP:
        case GL_LINE_STRIP:
        case GL_TRIANGLES:
        case GL_TRIANGLE_STRIP:
        case GL_TRIANGLE_FAN:
        case GL_QUADS:
        case GL_QUAD_STRIP:
        case GL_POLYGON:
            break;
        default:
            context->pushError(GL_INVALID_ENUM, "glDrawArraysEXT",
                               "mode is not one of the extension's ten primitive types");
            return;
    }
    if (count < 0) {
        context->pushError(GL_INVALID_VALUE, "glDrawArraysEXT", "count must be non-negative");
        return;
    }
    glDrawArrays(mode, first, count);
}

}  // namespace appgl::impl
