#!/usr/bin/env python3

from __future__ import annotations

import json
import re
import shutil
import sys
import xml.etree.ElementTree as ET
from collections import OrderedDict
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
VENDOR_DIR = ROOT / "tools" / "gen_from_registry" / "khronos"
XML_PATH = VENDOR_DIR / "gl.xml"
SOURCE_HEADER = VENDOR_DIR / "glcorearb.h"
VENDOR_KHR = VENDOR_DIR / "khrplatform.h"

PUBLIC_INCLUDE_DIR = ROOT / "include" / "AppGL"
GENERATED_DIR = ROOT / "src" / "generated"

PUBLIC_HEADER = PUBLIC_INCLUDE_DIR / "glcorearb.h"
PUBLIC_KHR = PUBLIC_INCLUDE_DIR / "khrplatform.h"
DISPATCH_HEADER = GENERATED_DIR / "gl_dispatch.gen.h"
ENTRYPOINTS_CPP = GENERATED_DIR / "gl_entrypoints.gen.cpp"
PROC_ADDRESS_CPP = GENERATED_DIR / "gl_procaddress.gen.cpp"
ALIASES_CPP = GENERATED_DIR / "gl_aliases.gen.cpp"
FIXED_FUNCTION_CPP = GENERATED_DIR / "gl_fixed_function.gen.cpp"
MANIFEST_JSON = GENERATED_DIR / "gl_manifest.gen.json"
ENUMS_HEADER = GENERATED_DIR / "gl_enums.gen.h"
GLSLANG_KNOWN_EXT_HEADER = GENERATED_DIR / "glslang_known_extensions.gen.h"
GLSLANG_MI_DIR = ROOT / "third_party" / "glslang" / "glslang" / "MachineIndependent"
FUNCTION_IDS_HEADER = GENERATED_DIR / "gl_function_ids.gen.h"

SUPPORTED_FEATURES = [
    f"GL_VERSION_{major}_{minor}"
    for major, minor in (
        (1, 0), (1, 1), (1, 2), (1, 3), (1, 4), (1, 5),
        (2, 0), (2, 1),
        (3, 0), (3, 1), (3, 2), (3, 3),
        (4, 0), (4, 1), (4, 2), (4, 3), (4, 4), (4, 5), (4, 6),
    )
]

# Extension blocks whose compile-time API surface is exported from AppGL's
# generated public header even while runtime advertisement remains separately
# gated by GLCapabilities. Commands that need their own dispatch slots still
# belong in EXTRA_EXTENSION_COMMANDS below; aliases can remain generator-owned
# forwarders while sharing these registry-derived prototypes and tokens.
PUBLIC_EXTENSION_FEATURES = [
    "GL_ARB_geometry_shader4",
]

# Registry omissions: aliases the Khronos gl.xml does not declare with an
# explicit <alias> child element, but which the EXT/ARB extension specs
# document as behaviorally identical to a core target. As of the vendored
# gl.xml snapshot, every other FBO/RB EXT command HAS the alias
# declaration — these two are isolated registry holes, not a missing
# extension family. Without these overrides, hosts that load the legacy
# EXT_framebuffer_object names through appglGetProcAddress (e.g. glad's
# default loader) get NULL function pointers and crash at first bind.
#
# Any entry added here must reference a `target` that resolves into the
# core profile command set (so the forwarder has a real implementation
# to delegate into). Use this list sparingly — it exists to paper over
# Khronos registry bugs, not to invent new aliases.
EXTRA_ALIASES = [
    ("glBindFramebufferEXT", "glBindFramebuffer"),
    ("glBindRenderbufferEXT", "glBindRenderbuffer"),
    ("glCheckNamedFramebufferStatusEXT", "glCheckNamedFramebufferStatus"),
    ("glFramebufferDrawBufferEXT", "glNamedFramebufferDrawBuffer"),
    ("glFramebufferDrawBuffersEXT", "glNamedFramebufferDrawBuffers"),
    ("glFramebufferReadBufferEXT", "glNamedFramebufferReadBuffer"),
    ("glGetFramebufferParameterivEXT", "glGetNamedFramebufferParameteriv"),
    ("glGetNamedFramebufferAttachmentParameterivEXT", "glGetNamedFramebufferAttachmentParameteriv"),
    ("glGetNamedRenderbufferParameterivEXT", "glGetNamedRenderbufferParameteriv"),
    ("glNamedFramebufferRenderbufferEXT", "glNamedFramebufferRenderbuffer"),
    ("glNamedFramebufferTextureEXT", "glNamedFramebufferTexture"),
    ("glNamedFramebufferTextureLayerEXT", "glNamedFramebufferTextureLayer"),
    ("glNamedRenderbufferStorageEXT", "glNamedRenderbufferStorage"),
    ("glNamedRenderbufferStorageMultisampleEXT", "glNamedRenderbufferStorageMultisample"),
    # EXT_direct_state_access named-buffer family. gl.xml declares no
    # <alias> for these because EXT DSA nominally accepts names that were
    # only reserved by glGenBuffers, while core DSA is specified against
    # glCreateBuffers. In this runtime ObjectTable::reserveName() already
    # try_emplace()s the object (GLObjectStore.h:2127), so a gen-only name
    # is present in the table and the core entry points accept it — which
    # makes the forwarders behaviourally exact here. Signatures are
    # identical parameter-for-parameter.
    ("glMapNamedBufferEXT", "glMapNamedBuffer"),
    ("glMapNamedBufferRangeEXT", "glMapNamedBufferRange"),
    ("glUnmapNamedBufferEXT", "glUnmapNamedBuffer"),
    ("glFlushMappedNamedBufferRangeEXT", "glFlushMappedNamedBufferRange"),
    ("glGetNamedBufferParameterivEXT", "glGetNamedBufferParameteriv"),
    ("glGetNamedBufferSubDataEXT", "glGetNamedBufferSubData"),
    ("glNamedCopyBufferSubDataEXT", "glCopyNamedBufferSubData"),
    # ARB_gpu_shader_fp64's EXT_direct_state_access interaction. gl.xml
    # declares the <alias> for the float, int and uint glProgramUniform*EXT
    # forms but omits it for the double ones. The extension defines them as
    # the glUniform*d commands applied to the named program instead of the
    # active one, which is the core glProgramUniform*d contract. Signatures
    # are identical parameter-for-parameter.
    ("glProgramUniform1dEXT", "glProgramUniform1d"),
    ("glProgramUniform1dvEXT", "glProgramUniform1dv"),
    ("glProgramUniform2dEXT", "glProgramUniform2d"),
    ("glProgramUniform2dvEXT", "glProgramUniform2dv"),
    ("glProgramUniform3dEXT", "glProgramUniform3d"),
    ("glProgramUniform3dvEXT", "glProgramUniform3dv"),
    ("glProgramUniform4dEXT", "glProgramUniform4d"),
    ("glProgramUniform4dvEXT", "glProgramUniform4dv"),
    ("glProgramUniformMatrix2dvEXT", "glProgramUniformMatrix2dv"),
    ("glProgramUniformMatrix2x3dvEXT", "glProgramUniformMatrix2x3dv"),
    ("glProgramUniformMatrix2x4dvEXT", "glProgramUniformMatrix2x4dv"),
    ("glProgramUniformMatrix3dvEXT", "glProgramUniformMatrix3dv"),
    ("glProgramUniformMatrix3x2dvEXT", "glProgramUniformMatrix3x2dv"),
    ("glProgramUniformMatrix3x4dvEXT", "glProgramUniformMatrix3x4dv"),
    ("glProgramUniformMatrix4dvEXT", "glProgramUniformMatrix4dv"),
    ("glProgramUniformMatrix4x2dvEXT", "glProgramUniformMatrix4x2dv"),
    ("glProgramUniformMatrix4x3dvEXT", "glProgramUniformMatrix4x3dv"),
    # NV_texture_barrier. ARB_texture_barrier promoted the command unchanged
    # (no parameters, same guarantee), but gl.xml declares no <alias> from
    # the NV spelling to the core glTextureBarrier.
    ("glTextureBarrierNV", "glTextureBarrier"),
]

# Extension commands whose names aren't reachable through the core-
# feature walk (because the ARB/KHR extension lacks a core target and
# the registry doesn't expose the extension in our SUPPORTED_FEATURES
# list) but which we implement by hand. The generator emits a forward
# declaration + proc-table entry for each; the real definition lives
# somewhere under src/runtime or src/context and matches the signature
# below.
#
# Each entry is (name, return_type, args_decl). Kept in sync with the
# matching `extern "C"` definition in the hand-written source file.
MANUAL_EXTENSION_COMMANDS = [
    # GL_ARB_parallel_shader_compile / GL_KHR_parallel_shader_compile —
    # hand-written in src/runtime/AppGLGroup8.cpp. Our compile path
    # is synchronous, so the count argument is stored for query
    # round-trips but has no threading effect.
    ("glMaxShaderCompilerThreadsARB", "void", "GLuint count"),
    ("glMaxShaderCompilerThreadsKHR", "void", "GLuint count"),
    # GL_ARB_shading_language_include — hand-written in src/runtime/AppGLGroup8.cpp;
    # the context keeps the named-string tree and hands the translator an includer.
    ("glNamedStringARB", "void",
     "GLenum type, GLint namelen, const GLchar *name, GLint stringlen, const GLchar *string"),
    ("glDeleteNamedStringARB", "void", "GLint namelen, const GLchar *name"),
    ("glCompileShaderIncludeARB", "void",
     "GLuint shader, GLsizei count, const GLchar *const*path, const GLint *length"),
    ("glIsNamedStringARB", "GLboolean", "GLint namelen, const GLchar *name"),
    ("glGetNamedStringARB", "void",
     "GLint namelen, const GLchar *name, GLsizei bufSize, GLint *stringlen, GLchar *string"),
    ("glGetNamedStringivARB", "void",
     "GLint namelen, const GLchar *name, GLenum pname, GLint *params"),
    # GL_EXT_direct_state_access named-buffer creation. NOT a plain alias:
    # EXT DSA says an unknown or since-deleted buffer name is created on
    # first use ("the GL first creates a new state vector"), while core
    # glNamedBufferData raises INVALID_OPERATION for the same name. The
    # hand-written definition in src/runtime/AppGLGroup8.cpp materialises
    # the name and then forwards to the core entry point.
    ("glNamedBufferDataEXT", "void",
     "GLuint buffer, GLsizeiptr size, const void *data, GLenum usage"),
    ("glGetNamedBufferPointervEXT", "void",
     "GLuint buffer, GLenum pname, void **params"),
    # GL_APPLE_vertex_array_object bind. NOT a plain alias: binding an unused
    # name creates the vertex array object (APPLE_vertex_array_object,
    # chapter 5), while core glBindVertexArray raises INVALID_OPERATION for a
    # name glGenVertexArrays did not return. The hand-written definition in
    # src/runtime/AppGLGroup8.cpp creates the name and then forwards to the
    # core entry point. Gen, Delete and Is are registry aliases of the core
    # commands.
    ("glBindVertexArrayAPPLE", "void", "GLuint array"),
    # GL_ARB_compute_variable_group_size, hand-written in
    # src/runtime/AppGLGroup8.cpp: the dispatch of a program whose compute
    # shader declares local_size_variable, with the workgroup size the
    # command gives.
    ("glDispatchComputeGroupSizeARB", "void",
     "GLuint num_groups_x, GLuint num_groups_y, GLuint num_groups_z, GLuint group_size_x, GLuint group_size_y, GLuint group_size_z"),
    # GL_APPLE_object_purgeable, hand-written in src/runtime/AppGLGroup8.cpp:
    # the PURGEABLE_APPLE state of texture, buffer and renderbuffer objects
    # (the extension's section 3.8.16 and its query).
    ("glObjectPurgeableAPPLE", "GLenum",
     "GLenum objectType, GLuint name, GLenum option"),
    ("glObjectUnpurgeableAPPLE", "GLenum",
     "GLenum objectType, GLuint name, GLenum option"),
    ("glGetObjectParameterivAPPLE", "void",
     "GLenum objectType, GLuint name, GLenum pname, GLint *params"),
    # GL_EXT_direct_state_access named buffer clears (ARB_clear_buffer_object's
    # DSA interaction) — hand-written in src/runtime/AppGLGroup8.cpp as forwards
    # to the core named clears, preceded by the EXT create-on-first-use.
    ("glClearNamedBufferDataEXT", "void",
     "GLuint buffer, GLenum internalformat, GLenum format, GLenum type, const void *data"),
    ("glClearNamedBufferSubDataEXT", "void",
     "GLuint buffer, GLenum internalformat, GLsizeiptr offset, GLsizeiptr size, GLenum format, GLenum type, const void *data"),
    # GL_NV_copy_image — hand-written in src/runtime/AppGLGroup8.cpp. The
    # core copy with NV_copy_image's stricter rule: the source and
    # destination internal formats must be identical (ARB_copy_image
    # relaxed this to view-compatible formats), so it is not a plain alias.
    ("glCopyImageSubDataNV", "void",
     "GLuint srcName, GLenum srcTarget, GLint srcLevel, GLint srcX, GLint srcY, GLint srcZ, GLuint dstName, GLenum dstTarget, GLint dstLevel, GLint dstX, GLint dstY, GLint dstZ, GLsizei width, GLsizei height, GLsizei depth"),
    # GL_EXT_debug_label — hand-written in src/runtime/AppGLGroup8.cpp. The
    # KHR_debug object labels under the EXT object-type tokens, with the
    # EXT length and error rules (zero length means null-terminated; a name
    # that is not an object of the type is INVALID_OPERATION).
    ("glLabelObjectEXT", "void",
     "GLenum type, GLuint object, GLsizei length, const GLchar *label"),
    ("glGetObjectLabelEXT", "void",
     "GLenum type, GLuint object, GLsizei bufSize, GLsizei *length, GLchar *label"),
    # GL_NV_half_float, hand-written in src/runtime/AppGLImmediateMode.cpp:
    # each command converts its half-precision arguments and calls the
    # single-precision command (the vertex weight pair is not exported).
    ("glVertex2hNV", "void", "GLhalfNV x, GLhalfNV y"),
    ("glVertex2hvNV", "void", "const GLhalfNV *v"),
    ("glVertex3hNV", "void", "GLhalfNV x, GLhalfNV y, GLhalfNV z"),
    ("glVertex3hvNV", "void", "const GLhalfNV *v"),
    ("glVertex4hNV", "void", "GLhalfNV x, GLhalfNV y, GLhalfNV z, GLhalfNV w"),
    ("glVertex4hvNV", "void", "const GLhalfNV *v"),
    ("glNormal3hNV", "void", "GLhalfNV nx, GLhalfNV ny, GLhalfNV nz"),
    ("glNormal3hvNV", "void", "const GLhalfNV *v"),
    ("glColor3hNV", "void", "GLhalfNV red, GLhalfNV green, GLhalfNV blue"),
    ("glColor3hvNV", "void", "const GLhalfNV *v"),
    ("glColor4hNV", "void", "GLhalfNV red, GLhalfNV green, GLhalfNV blue, GLhalfNV alpha"),
    ("glColor4hvNV", "void", "const GLhalfNV *v"),
    ("glTexCoord1hNV", "void", "GLhalfNV s"),
    ("glTexCoord1hvNV", "void", "const GLhalfNV *v"),
    ("glTexCoord2hNV", "void", "GLhalfNV s, GLhalfNV t"),
    ("glTexCoord2hvNV", "void", "const GLhalfNV *v"),
    ("glTexCoord3hNV", "void", "GLhalfNV s, GLhalfNV t, GLhalfNV r"),
    ("glTexCoord3hvNV", "void", "const GLhalfNV *v"),
    ("glTexCoord4hNV", "void", "GLhalfNV s, GLhalfNV t, GLhalfNV r, GLhalfNV q"),
    ("glTexCoord4hvNV", "void", "const GLhalfNV *v"),
    ("glMultiTexCoord1hNV", "void", "GLenum target, GLhalfNV s"),
    ("glMultiTexCoord1hvNV", "void", "GLenum target, const GLhalfNV *v"),
    ("glMultiTexCoord2hNV", "void", "GLenum target, GLhalfNV s, GLhalfNV t"),
    ("glMultiTexCoord2hvNV", "void", "GLenum target, const GLhalfNV *v"),
    ("glMultiTexCoord3hNV", "void", "GLenum target, GLhalfNV s, GLhalfNV t, GLhalfNV r"),
    ("glMultiTexCoord3hvNV", "void", "GLenum target, const GLhalfNV *v"),
    ("glMultiTexCoord4hNV", "void", "GLenum target, GLhalfNV s, GLhalfNV t, GLhalfNV r, GLhalfNV q"),
    ("glMultiTexCoord4hvNV", "void", "GLenum target, const GLhalfNV *v"),
    ("glFogCoordhNV", "void", "GLhalfNV fog"),
    ("glFogCoordhvNV", "void", "const GLhalfNV *fog"),
    ("glSecondaryColor3hNV", "void", "GLhalfNV red, GLhalfNV green, GLhalfNV blue"),
    ("glSecondaryColor3hvNV", "void", "const GLhalfNV *v"),
    ("glVertexAttrib1hNV", "void", "GLuint index, GLhalfNV x"),
    ("glVertexAttrib1hvNV", "void", "GLuint index, const GLhalfNV *v"),
    ("glVertexAttrib2hNV", "void", "GLuint index, GLhalfNV x, GLhalfNV y"),
    ("glVertexAttrib2hvNV", "void", "GLuint index, const GLhalfNV *v"),
    ("glVertexAttrib3hNV", "void", "GLuint index, GLhalfNV x, GLhalfNV y, GLhalfNV z"),
    ("glVertexAttrib3hvNV", "void", "GLuint index, const GLhalfNV *v"),
    ("glVertexAttrib4hNV", "void", "GLuint index, GLhalfNV x, GLhalfNV y, GLhalfNV z, GLhalfNV w"),
    ("glVertexAttrib4hvNV", "void", "GLuint index, const GLhalfNV *v"),
    ("glVertexAttribs1hvNV", "void", "GLuint index, GLsizei n, const GLhalfNV *v"),
    ("glVertexAttribs2hvNV", "void", "GLuint index, GLsizei n, const GLhalfNV *v"),
    ("glVertexAttribs3hvNV", "void", "GLuint index, GLsizei n, const GLhalfNV *v"),
    ("glVertexAttribs4hvNV", "void", "GLuint index, GLsizei n, const GLhalfNV *v"),
    # GL_ARB_framebuffer_no_attachments' EXT_direct_state_access forms,
    # hand-written in src/runtime/AppGLGroup8.cpp. NOT plain aliases of the
    # core named commands: a name GenFramebuffers did not return is
    # INVALID_VALUE (core: INVALID_OPERATION), and a name it returned that
    # was never bound is created on first use.
    ("glNamedFramebufferParameteriEXT", "void",
     "GLuint framebuffer, GLenum pname, GLint param"),
    ("glGetNamedFramebufferParameterivEXT", "void",
     "GLuint framebuffer, GLenum pname, GLint *params"),
    # GL_EXT_direct_state_access named texture and multitexture
    # compatibility entry points. These need target-aware named-texture
    # binding, per-texture-unit fixed-function state, and display-list
    # capture, so the hand-written definitions live in
    # src/runtime/AppGLImmediateMode.cpp.
    ("glBindMultiTextureEXT", "void",
     "GLenum texunit, GLenum target, GLuint texture"),
    ("glTextureParameterfEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, GLfloat param"),
    ("glTextureParameterfvEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, const GLfloat *params"),
    ("glTextureParameteriEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, GLint param"),
    ("glTextureParameterivEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, const GLint *params"),
    ("glTextureParameterIivEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, const GLint *params"),
    ("glTextureParameterIuivEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, const GLuint *params"),
    ("glGetTextureParameterfvEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, GLfloat *params"),
    ("glGetTextureParameterivEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, GLint *params"),
    ("glGetTextureParameterIivEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, GLint *params"),
    ("glGetTextureParameterIuivEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, GLuint *params"),
    ("glTextureImage1DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint internalformat, GLsizei width, GLint border, GLenum format, GLenum type, const void *pixels"),
    ("glTextureImage2DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void *pixels"),
    ("glTextureImage3DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLsizei depth, GLint border, GLenum format, GLenum type, const void *pixels"),
    ("glTextureSubImage1DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint xoffset, GLsizei width, GLenum format, GLenum type, const void *pixels"),
    ("glTextureSubImage2DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const void *pixels"),
    ("glTextureSubImage3DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLenum type, const void *pixels"),
    ("glTextureStorage1DEXT", "void",
     "GLuint texture, GLenum target, GLsizei levels, GLenum internalformat, GLsizei width"),
    ("glTextureStorage2DEXT", "void",
     "GLuint texture, GLenum target, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height"),
    ("glTextureStorage3DEXT", "void",
     "GLuint texture, GLenum target, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth"),
    # GL_ARB_texture_buffer_range's EXT_direct_state_access form. It is
    # not a plain alias: the named texture is bound (created on first use)
    # around the core range attachment, as the other EXT DSA texture
    # commands in this block do.
    ("glTextureBufferRangeEXT", "void",
     "GLuint texture, GLenum target, GLenum internalformat, GLuint buffer, GLintptr offset, GLsizeiptr size"),
    ("glCopyTextureImage1DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLenum internalformat, GLint x, GLint y, GLsizei width, GLint border"),
    ("glCopyTextureImage2DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLenum internalformat, GLint x, GLint y, GLsizei width, GLsizei height, GLint border"),
    ("glCopyTextureSubImage1DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint xoffset, GLint x, GLint y, GLsizei width"),
    ("glCopyTextureSubImage2DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint x, GLint y, GLsizei width, GLsizei height"),
    ("glCopyTextureSubImage3DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLint x, GLint y, GLsizei width, GLsizei height"),
    ("glGetTextureImageEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLenum format, GLenum type, void *pixels"),
    ("glGetTextureLevelParameterfvEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLenum pname, GLfloat *params"),
    ("glGetTextureLevelParameterivEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLenum pname, GLint *params"),
    ("glMultiTexEnvfEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLfloat param"),
    ("glMultiTexEnvfvEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, const GLfloat *params"),
    ("glMultiTexEnviEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLint param"),
    ("glMultiTexEnvivEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, const GLint *params"),
    ("glGetMultiTexEnvfvEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLfloat *params"),
    ("glGetMultiTexEnvivEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLint *params"),
    ("glMultiTexGenfEXT", "void",
     "GLenum texunit, GLenum coord, GLenum pname, GLfloat param"),
    ("glMultiTexGenfvEXT", "void",
     "GLenum texunit, GLenum coord, GLenum pname, const GLfloat *params"),
    ("glMultiTexGendEXT", "void",
     "GLenum texunit, GLenum coord, GLenum pname, GLdouble param"),
    ("glMultiTexGendvEXT", "void",
     "GLenum texunit, GLenum coord, GLenum pname, const GLdouble *params"),
    ("glMultiTexGeniEXT", "void",
     "GLenum texunit, GLenum coord, GLenum pname, GLint param"),
    ("glMultiTexGenivEXT", "void",
     "GLenum texunit, GLenum coord, GLenum pname, const GLint *params"),
    ("glGetMultiTexGenfvEXT", "void",
     "GLenum texunit, GLenum coord, GLenum pname, GLfloat *params"),
    ("glGetMultiTexGenivEXT", "void",
     "GLenum texunit, GLenum coord, GLenum pname, GLint *params"),
    ("glGetMultiTexGendvEXT", "void",
     "GLenum texunit, GLenum coord, GLenum pname, GLdouble *params"),
    ("glMultiTexCoordPointerEXT", "void",
     "GLenum texunit, GLint size, GLenum type, GLsizei stride, const void *pointer"),
    ("glMultiTexParameterfEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLfloat param"),
    ("glMultiTexParameterfvEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, const GLfloat *params"),
    ("glMultiTexParameteriEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLint param"),
    ("glMultiTexParameterivEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, const GLint *params"),
    ("glMultiTexParameterIivEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, const GLint *params"),
    ("glMultiTexParameterIuivEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, const GLuint *params"),
    ("glGetMultiTexParameterfvEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLfloat *params"),
    ("glGetMultiTexParameterivEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLint *params"),
    ("glGetMultiTexParameterIivEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLint *params"),
    ("glGetMultiTexParameterIuivEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLuint *params"),
    ("glMultiTexImage1DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint internalformat, GLsizei width, GLint border, GLenum format, GLenum type, const void *pixels"),
    ("glMultiTexImage2DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void *pixels"),
    ("glMultiTexImage3DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLsizei depth, GLint border, GLenum format, GLenum type, const void *pixels"),
    ("glMultiTexSubImage1DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint xoffset, GLsizei width, GLenum format, GLenum type, const void *pixels"),
    ("glMultiTexSubImage2DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const void *pixels"),
    ("glMultiTexSubImage3DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLenum type, const void *pixels"),
    ("glCopyMultiTexImage1DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLenum internalformat, GLint x, GLint y, GLsizei width, GLint border"),
    ("glCopyMultiTexImage2DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLenum internalformat, GLint x, GLint y, GLsizei width, GLsizei height, GLint border"),
    ("glCopyMultiTexSubImage1DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint xoffset, GLint x, GLint y, GLsizei width"),
    ("glCopyMultiTexSubImage2DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint x, GLint y, GLsizei width, GLsizei height"),
    ("glCopyMultiTexSubImage3DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLint x, GLint y, GLsizei width, GLsizei height"),
    ("glGetMultiTexImageEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLenum format, GLenum type, void *pixels"),
    ("glGetMultiTexLevelParameterfvEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLenum pname, GLfloat *params"),
    ("glGetMultiTexLevelParameterivEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLenum pname, GLint *params"),
    # GL_EXT_direct_state_access compressed texture-object and multitexture
    # images: CompressedTexImage*, CompressedTexSubImage* and
    # GetCompressedTexImage on a named texture or a texture unit, compiled
    # into display lists like the uncompressed forms above, so the
    # hand-written definitions live beside them in
    # src/runtime/AppGLImmediateMode.cpp.
    ("glCompressedTextureImage1DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLenum internalformat, GLsizei width, GLint border, GLsizei imageSize, const void *bits"),
    ("glCompressedTextureImage2DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLenum internalformat, GLsizei width, GLsizei height, GLint border, GLsizei imageSize, const void *bits"),
    ("glCompressedTextureImage3DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth, GLint border, GLsizei imageSize, const void *bits"),
    ("glCompressedTextureSubImage1DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint xoffset, GLsizei width, GLenum format, GLsizei imageSize, const void *bits"),
    ("glCompressedTextureSubImage2DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLsizei imageSize, const void *bits"),
    ("glCompressedTextureSubImage3DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLsizei imageSize, const void *bits"),
    ("glGetCompressedTextureImageEXT", "void",
     "GLuint texture, GLenum target, GLint lod, void *img"),
    ("glCompressedMultiTexImage1DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLenum internalformat, GLsizei width, GLint border, GLsizei imageSize, const void *bits"),
    ("glCompressedMultiTexImage2DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLenum internalformat, GLsizei width, GLsizei height, GLint border, GLsizei imageSize, const void *bits"),
    ("glCompressedMultiTexImage3DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth, GLint border, GLsizei imageSize, const void *bits"),
    ("glCompressedMultiTexSubImage1DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint xoffset, GLsizei width, GLenum format, GLsizei imageSize, const void *bits"),
    ("glCompressedMultiTexSubImage2DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLsizei imageSize, const void *bits"),
    ("glCompressedMultiTexSubImage3DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLsizei imageSize, const void *bits"),
    ("glGetCompressedMultiTexImageEXT", "void",
     "GLenum texunit, GLenum target, GLint lod, void *img"),
    # GL_EXT_direct_state_access indexed client-state and pointer queries.
    # These are compat-profile surface entry points, not core aliases:
    # the EXT spec restricts the client-state Indexed/i forms to
    # TEXTURE_COORD_ARRAY and routes pointer queries through the legacy
    # client-array state. Hand-written definitions live in
    # src/runtime/AppGLImmediateMode.cpp next to the corresponding
    # glEnableClientState/glTexCoordPointer compat entry points.
    ("glEnableClientStateIndexedEXT", "void", "GLenum array, GLuint index"),
    ("glDisableClientStateIndexedEXT", "void", "GLenum array, GLuint index"),
    ("glEnableClientStateiEXT", "void", "GLenum array, GLuint index"),
    ("glDisableClientStateiEXT", "void", "GLenum array, GLuint index"),
    ("glGetPointerIndexedvEXT", "void", "GLenum target, GLuint index, void **data"),
    ("glGetPointeri_vEXT", "void", "GLenum pname, GLuint index, void **params"),
    # GL_EXT_direct_state_access VAO compatibility entry points. These
    # target a named VAO but otherwise mirror legacy client-array,
    # generic-attrib, and pointer-query state. Hand-written definitions
    # live in src/runtime/AppGLImmediateMode.cpp with the compat client
    # array commands they reuse.
    ("glVertexArrayVertexOffsetEXT", "void",
     "GLuint vaobj, GLuint buffer, GLint size, GLenum type, GLsizei stride, GLintptr offset"),
    ("glVertexArrayColorOffsetEXT", "void",
     "GLuint vaobj, GLuint buffer, GLint size, GLenum type, GLsizei stride, GLintptr offset"),
    ("glVertexArrayEdgeFlagOffsetEXT", "void",
     "GLuint vaobj, GLuint buffer, GLsizei stride, GLintptr offset"),
    ("glVertexArrayIndexOffsetEXT", "void",
     "GLuint vaobj, GLuint buffer, GLenum type, GLsizei stride, GLintptr offset"),
    ("glVertexArrayNormalOffsetEXT", "void",
     "GLuint vaobj, GLuint buffer, GLenum type, GLsizei stride, GLintptr offset"),
    ("glVertexArrayTexCoordOffsetEXT", "void",
     "GLuint vaobj, GLuint buffer, GLint size, GLenum type, GLsizei stride, GLintptr offset"),
    ("glVertexArrayMultiTexCoordOffsetEXT", "void",
     "GLuint vaobj, GLuint buffer, GLenum texunit, GLint size, GLenum type, GLsizei stride, GLintptr offset"),
    ("glVertexArrayFogCoordOffsetEXT", "void",
     "GLuint vaobj, GLuint buffer, GLenum type, GLsizei stride, GLintptr offset"),
    ("glVertexArraySecondaryColorOffsetEXT", "void",
     "GLuint vaobj, GLuint buffer, GLint size, GLenum type, GLsizei stride, GLintptr offset"),
    ("glVertexArrayVertexAttribOffsetEXT", "void",
     "GLuint vaobj, GLuint buffer, GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, GLintptr offset"),
    ("glVertexArrayVertexAttribIOffsetEXT", "void",
     "GLuint vaobj, GLuint buffer, GLuint index, GLint size, GLenum type, GLsizei stride, GLintptr offset"),
    ("glVertexArrayVertexAttribLOffsetEXT", "void",
     "GLuint vaobj, GLuint buffer, GLuint index, GLint size, GLenum type, GLsizei stride, GLintptr offset"),
    ("glEnableVertexArrayEXT", "void", "GLuint vaobj, GLenum array"),
    ("glDisableVertexArrayEXT", "void", "GLuint vaobj, GLenum array"),
    ("glEnableVertexArrayAttribEXT", "void", "GLuint vaobj, GLuint index"),
    ("glDisableVertexArrayAttribEXT", "void", "GLuint vaobj, GLuint index"),
    ("glGetVertexArrayIntegervEXT", "void", "GLuint vaobj, GLenum pname, GLint *param"),
    ("glGetVertexArrayIntegeri_vEXT", "void", "GLuint vaobj, GLuint index, GLenum pname, GLint *param"),
    ("glGetVertexArrayPointervEXT", "void", "GLuint vaobj, GLenum pname, void **param"),
    ("glGetVertexArrayPointeri_vEXT", "void", "GLuint vaobj, GLuint index, GLenum pname, void **param"),
    # GL_EXT_direct_state_access matrix commands. These are not aliases:
    # the first argument names the matrix stack to update, and GL_TEXTUREi
    # selectors must temporarily redirect the active texture unit while
    # preserving caller-visible MATRIX_MODE/ACTIVE_TEXTURE state. The
    # hand-written definitions live in src/runtime/AppGLMatrixOverrides.cpp
    # and route through GLContext's display-list-aware matrix executor.
    ("glMatrixLoadfEXT", "void", "GLenum mode, const GLfloat *m"),
    ("glMatrixLoaddEXT", "void", "GLenum mode, const GLdouble *m"),
    ("glMatrixMultfEXT", "void", "GLenum mode, const GLfloat *m"),
    ("glMatrixMultdEXT", "void", "GLenum mode, const GLdouble *m"),
    ("glMatrixLoadIdentityEXT", "void", "GLenum mode"),
    ("glMatrixRotatefEXT", "void",
     "GLenum mode, GLfloat angle, GLfloat x, GLfloat y, GLfloat z"),
    ("glMatrixRotatedEXT", "void",
     "GLenum mode, GLdouble angle, GLdouble x, GLdouble y, GLdouble z"),
    ("glMatrixScalefEXT", "void",
     "GLenum mode, GLfloat x, GLfloat y, GLfloat z"),
    ("glMatrixScaledEXT", "void",
     "GLenum mode, GLdouble x, GLdouble y, GLdouble z"),
    ("glMatrixTranslatefEXT", "void",
     "GLenum mode, GLfloat x, GLfloat y, GLfloat z"),
    ("glMatrixTranslatedEXT", "void",
     "GLenum mode, GLdouble x, GLdouble y, GLdouble z"),
    ("glMatrixOrthoEXT", "void",
     "GLenum mode, GLdouble left, GLdouble right, GLdouble bottom, GLdouble top, GLdouble zNear, GLdouble zFar"),
    ("glMatrixFrustumEXT", "void",
     "GLenum mode, GLdouble left, GLdouble right, GLdouble bottom, GLdouble top, GLdouble zNear, GLdouble zFar"),
    ("glMatrixPushEXT", "void", "GLenum mode"),
    ("glMatrixPopEXT", "void", "GLenum mode"),
    ("glMatrixLoadTransposefEXT", "void", "GLenum mode, const GLfloat *m"),
    ("glMatrixLoadTransposedEXT", "void", "GLenum mode, const GLdouble *m"),
    ("glMatrixMultTransposefEXT", "void", "GLenum mode, const GLfloat *m"),
    ("glMatrixMultTransposedEXT", "void", "GLenum mode, const GLdouble *m"),
    # GL_EXT_direct_state_access texture and multi-texture commands. These
    # are compat/extension entry points with target or texunit selectors, so
    # they are implemented by hand instead of using core aliases.
    ("glBindMultiTextureEXT", "void", "GLenum texunit, GLenum target, GLuint texture"),
    ("glTextureParameterfEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, GLfloat param"),
    ("glTextureParameterfvEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, const GLfloat *params"),
    ("glTextureParameteriEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, GLint param"),
    ("glTextureParameterivEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, const GLint *params"),
    ("glTextureParameterIivEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, const GLint *params"),
    ("glTextureParameterIuivEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, const GLuint *params"),
    ("glGetTextureParameterfvEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, GLfloat *params"),
    ("glGetTextureParameterivEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, GLint *params"),
    ("glGetTextureParameterIivEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, GLint *params"),
    ("glGetTextureParameterIuivEXT", "void",
     "GLuint texture, GLenum target, GLenum pname, GLuint *params"),
    ("glTextureImage1DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint internalformat, GLsizei width, GLint border, GLenum format, GLenum type, const void *pixels"),
    ("glTextureImage2DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void *pixels"),
    ("glTextureImage3DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLsizei depth, GLint border, GLenum format, GLenum type, const void *pixels"),
    ("glTextureSubImage1DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint xoffset, GLsizei width, GLenum format, GLenum type, const void *pixels"),
    ("glTextureSubImage2DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const void *pixels"),
    ("glTextureSubImage3DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLenum type, const void *pixels"),
    ("glCopyTextureImage1DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLenum internalformat, GLint x, GLint y, GLsizei width, GLint border"),
    ("glCopyTextureImage2DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLenum internalformat, GLint x, GLint y, GLsizei width, GLsizei height, GLint border"),
    ("glCopyTextureSubImage1DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint xoffset, GLint x, GLint y, GLsizei width"),
    ("glCopyTextureSubImage2DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint x, GLint y, GLsizei width, GLsizei height"),
    ("glCopyTextureSubImage3DEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLint x, GLint y, GLsizei width, GLsizei height"),
    ("glGetTextureImageEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLenum format, GLenum type, void *pixels"),
    ("glGetTextureLevelParameterfvEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLenum pname, GLfloat *params"),
    ("glGetTextureLevelParameterivEXT", "void",
     "GLuint texture, GLenum target, GLint level, GLenum pname, GLint *params"),
    ("glMultiTexEnvfEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLfloat param"),
    ("glMultiTexEnvfvEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, const GLfloat *params"),
    ("glMultiTexEnviEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLint param"),
    ("glMultiTexEnvivEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, const GLint *params"),
    ("glGetMultiTexEnvfvEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLfloat *params"),
    ("glGetMultiTexEnvivEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLint *params"),
    ("glMultiTexGenfEXT", "void",
     "GLenum texunit, GLenum coord, GLenum pname, GLfloat param"),
    ("glMultiTexGenfvEXT", "void",
     "GLenum texunit, GLenum coord, GLenum pname, const GLfloat *params"),
    ("glMultiTexGendEXT", "void",
     "GLenum texunit, GLenum coord, GLenum pname, GLdouble param"),
    ("glMultiTexGendvEXT", "void",
     "GLenum texunit, GLenum coord, GLenum pname, const GLdouble *params"),
    ("glMultiTexGeniEXT", "void",
     "GLenum texunit, GLenum coord, GLenum pname, GLint param"),
    ("glMultiTexGenivEXT", "void",
     "GLenum texunit, GLenum coord, GLenum pname, const GLint *params"),
    ("glGetMultiTexGenfvEXT", "void",
     "GLenum texunit, GLenum coord, GLenum pname, GLfloat *params"),
    ("glGetMultiTexGenivEXT", "void",
     "GLenum texunit, GLenum coord, GLenum pname, GLint *params"),
    ("glGetMultiTexGendvEXT", "void",
     "GLenum texunit, GLenum coord, GLenum pname, GLdouble *params"),
    ("glMultiTexCoordPointerEXT", "void",
     "GLenum texunit, GLint size, GLenum type, GLsizei stride, const void *pointer"),
    ("glMultiTexParameterfEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLfloat param"),
    ("glMultiTexParameterfvEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, const GLfloat *params"),
    ("glMultiTexParameteriEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLint param"),
    ("glMultiTexParameterivEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, const GLint *params"),
    ("glMultiTexParameterIivEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, const GLint *params"),
    ("glMultiTexParameterIuivEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, const GLuint *params"),
    ("glGetMultiTexParameterfvEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLfloat *params"),
    ("glGetMultiTexParameterivEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLint *params"),
    ("glGetMultiTexParameterIivEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLint *params"),
    ("glGetMultiTexParameterIuivEXT", "void",
     "GLenum texunit, GLenum target, GLenum pname, GLuint *params"),
    ("glMultiTexImage1DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint internalformat, GLsizei width, GLint border, GLenum format, GLenum type, const void *pixels"),
    ("glMultiTexImage2DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void *pixels"),
    ("glMultiTexImage3DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLsizei depth, GLint border, GLenum format, GLenum type, const void *pixels"),
    ("glMultiTexSubImage1DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint xoffset, GLsizei width, GLenum format, GLenum type, const void *pixels"),
    ("glMultiTexSubImage2DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const void *pixels"),
    ("glMultiTexSubImage3DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLenum type, const void *pixels"),
    ("glCopyMultiTexImage1DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLenum internalformat, GLint x, GLint y, GLsizei width, GLint border"),
    ("glCopyMultiTexImage2DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLenum internalformat, GLint x, GLint y, GLsizei width, GLsizei height, GLint border"),
    ("glCopyMultiTexSubImage1DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint xoffset, GLint x, GLint y, GLsizei width"),
    ("glCopyMultiTexSubImage2DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint x, GLint y, GLsizei width, GLsizei height"),
    ("glCopyMultiTexSubImage3DEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLint x, GLint y, GLsizei width, GLsizei height"),
    ("glGetMultiTexImageEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLenum format, GLenum type, void *pixels"),
    ("glGetMultiTexLevelParameterfvEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLenum pname, GLfloat *params"),
    ("glGetMultiTexLevelParameterivEXT", "void",
     "GLenum texunit, GLenum target, GLint level, GLenum pname, GLint *params"),
]

# Extension commands that are intentionally promoted into the generated
# public header, dispatch table, entry-point wrappers, function IDs, and
# proc-address table even though the generator's core-feature walk would not
# discover them. The real implementation lives in hand-written runtime code
# and is installed into GLDispatchTable like any core command.
#
# This is scaffold-only: adding a command here does not advertise the
# corresponding extension at runtime. The extension string remains owned by
# GLCapabilities::initializeExtensions() and kAppGLExtensionList.
EXTRA_EXTENSION_COMMANDS = [
    (
        "glClearColorIiEXT",
        "void",
        "GLint red, GLint green, GLint blue, GLint alpha",
        "GL_EXT_texture_integer",
    ),
    (
        "glClearColorIuiEXT",
        "void",
        "GLuint red, GLuint green, GLuint blue, GLuint alpha",
        "GL_EXT_texture_integer",
    ),
    (
        "glBindBufferOffsetEXT",
        "void",
        "GLenum target, GLuint index, GLuint buffer, GLintptr offset",
        "GL_EXT_transform_feedback",
    ),
    (
        "glBufferPageCommitmentARB",
        "void",
        "GLenum target, GLintptr offset, GLsizeiptr size, GLboolean commit",
        "ARB_sparse_buffer",
    ),
    (
        "glNamedBufferPageCommitmentARB",
        "void",
        "GLuint buffer, GLintptr offset, GLsizeiptr size, GLboolean commit",
        "ARB_sparse_buffer",
    ),
    (
        "glNamedBufferPageCommitmentEXT",
        "void",
        "GLuint buffer, GLintptr offset, GLsizeiptr size, GLboolean commit",
        "ARB_sparse_buffer",
    ),
    (
        "glTexPageCommitmentARB",
        "void",
        "GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLboolean commit",
        "ARB_sparse_texture",
    ),
    (
        "glTexturePageCommitmentEXT",
        "void",
        "GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLboolean commit",
        "ARB_sparse_texture",
    ),
    (
        "glGetFragmentShadingRatesEXT",
        "void",
        "GLsizei samples, GLsizei maxCount, GLsizei *count, GLenum *shadingRates",
        "GL_EXT_fragment_shading_rate",
    ),
    (
        "glShadingRateEXT",
        "void",
        "GLenum rate",
        "GL_EXT_fragment_shading_rate",
    ),
    (
        "glShadingRateCombinerOpsEXT",
        "void",
        "GLenum combinerOp0, GLenum combinerOp1",
        "GL_EXT_fragment_shading_rate",
    ),
    (
        "glFramebufferShadingRateEXT",
        "void",
        "GLenum target, GLenum attachment, GLuint texture, GLint baseLayer, GLsizei numLayers, GLsizei texelWidth, GLsizei texelHeight",
        "GL_EXT_fragment_shading_rate",
    ),
    (
        "glBlendBarrier",
        "void",
        "void",
        "GL_KHR_blend_equation_advanced",
    ),
    (
        "glBlendBarrierKHR",
        "void",
        "void",
        "GL_KHR_blend_equation_advanced",
    ),
    (
        "glFramebufferTextureMultiviewOVR",
        "void",
        "GLenum target, GLenum attachment, GLuint texture, GLint level, GLint baseViewIndex, GLsizei numViews",
        "GL_OVR_multiview",
    ),
    (
        "glNamedFramebufferTextureMultiviewOVR",
        "void",
        "GLuint framebuffer, GLenum attachment, GLuint texture, GLint level, GLint baseViewIndex, GLsizei numViews",
        "GL_OVR_multiview",
    ),
    (
        "glVertexArrayVertexAttribDivisorEXT",
        "void",
        "GLuint vaobj, GLuint index, GLuint divisor",
        "GL_EXT_direct_state_access",
    ),
    (
        "glGenerateTextureMipmapEXT",
        "void",
        "GLuint texture, GLenum target",
        "GL_EXT_direct_state_access",
    ),
    (
        "glNamedFramebufferTexture1DEXT",
        "void",
        "GLuint framebuffer, GLenum attachment, GLenum textarget, GLuint texture, GLint level",
        "GL_EXT_direct_state_access",
    ),
    (
        "glNamedFramebufferTexture2DEXT",
        "void",
        "GLuint framebuffer, GLenum attachment, GLenum textarget, GLuint texture, GLint level",
        "GL_EXT_direct_state_access",
    ),
    (
        "glNamedFramebufferTexture3DEXT",
        "void",
        "GLuint framebuffer, GLenum attachment, GLenum textarget, GLuint texture, GLint level, GLint zoffset",
        "GL_EXT_direct_state_access",
    ),
    (
        "glNamedFramebufferTextureFaceEXT",
        "void",
        "GLuint framebuffer, GLenum attachment, GLuint texture, GLint level, GLenum face",
        "GL_EXT_direct_state_access",
    ),
    (
        "glNamedRenderbufferStorageMultisampleCoverageEXT",
        "void",
        "GLuint renderbuffer, GLsizei coverageSamples, GLsizei colorSamples, GLenum internalformat, GLsizei width, GLsizei height",
        "GL_EXT_direct_state_access",
    ),
    (
        "glFramebufferTextureLayerARB",
        "void",
        "GLenum target, GLenum attachment, GLuint texture, GLint level, GLint layer",
        "GL_ARB_geometry_shader4",
    ),
    (
        "glFramebufferTextureFaceARB",
        "void",
        "GLenum target, GLenum attachment, GLuint texture, GLint level, GLenum face",
        "GL_ARB_geometry_shader4",
    ),
    (
        "glUniform1i64ARB",
        "void",
        "GLint location, GLint64 x",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glUniform1i64vARB",
        "void",
        "GLint location, GLsizei count, const GLint64 *value",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glUniform2i64ARB",
        "void",
        "GLint location, GLint64 x, GLint64 y",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glUniform2i64vARB",
        "void",
        "GLint location, GLsizei count, const GLint64 *value",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glUniform3i64ARB",
        "void",
        "GLint location, GLint64 x, GLint64 y, GLint64 z",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glUniform3i64vARB",
        "void",
        "GLint location, GLsizei count, const GLint64 *value",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glUniform4i64ARB",
        "void",
        "GLint location, GLint64 x, GLint64 y, GLint64 z, GLint64 w",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glUniform4i64vARB",
        "void",
        "GLint location, GLsizei count, const GLint64 *value",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glUniform1ui64ARB",
        "void",
        "GLint location, GLuint64 x",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glUniform1ui64vARB",
        "void",
        "GLint location, GLsizei count, const GLuint64 *value",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glUniform2ui64ARB",
        "void",
        "GLint location, GLuint64 x, GLuint64 y",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glUniform2ui64vARB",
        "void",
        "GLint location, GLsizei count, const GLuint64 *value",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glUniform3ui64ARB",
        "void",
        "GLint location, GLuint64 x, GLuint64 y, GLuint64 z",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glUniform3ui64vARB",
        "void",
        "GLint location, GLsizei count, const GLuint64 *value",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glUniform4ui64ARB",
        "void",
        "GLint location, GLuint64 x, GLuint64 y, GLuint64 z, GLuint64 w",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glUniform4ui64vARB",
        "void",
        "GLint location, GLsizei count, const GLuint64 *value",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glProgramUniform1i64ARB",
        "void",
        "GLuint program, GLint location, GLint64 x",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glProgramUniform1i64vARB",
        "void",
        "GLuint program, GLint location, GLsizei count, const GLint64 *value",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glProgramUniform2i64ARB",
        "void",
        "GLuint program, GLint location, GLint64 x, GLint64 y",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glProgramUniform2i64vARB",
        "void",
        "GLuint program, GLint location, GLsizei count, const GLint64 *value",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glProgramUniform3i64ARB",
        "void",
        "GLuint program, GLint location, GLint64 x, GLint64 y, GLint64 z",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glProgramUniform3i64vARB",
        "void",
        "GLuint program, GLint location, GLsizei count, const GLint64 *value",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glProgramUniform4i64ARB",
        "void",
        "GLuint program, GLint location, GLint64 x, GLint64 y, GLint64 z, GLint64 w",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glProgramUniform4i64vARB",
        "void",
        "GLuint program, GLint location, GLsizei count, const GLint64 *value",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glProgramUniform1ui64ARB",
        "void",
        "GLuint program, GLint location, GLuint64 x",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glProgramUniform1ui64vARB",
        "void",
        "GLuint program, GLint location, GLsizei count, const GLuint64 *value",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glProgramUniform2ui64ARB",
        "void",
        "GLuint program, GLint location, GLuint64 x, GLuint64 y",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glProgramUniform2ui64vARB",
        "void",
        "GLuint program, GLint location, GLsizei count, const GLuint64 *value",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glProgramUniform3ui64ARB",
        "void",
        "GLuint program, GLint location, GLuint64 x, GLuint64 y, GLuint64 z",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glProgramUniform3ui64vARB",
        "void",
        "GLuint program, GLint location, GLsizei count, const GLuint64 *value",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glProgramUniform4ui64ARB",
        "void",
        "GLuint program, GLint location, GLuint64 x, GLuint64 y, GLuint64 z, GLuint64 w",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glProgramUniform4ui64vARB",
        "void",
        "GLuint program, GLint location, GLsizei count, const GLuint64 *value",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glGetUniformi64vARB",
        "void",
        "GLuint program, GLint location, GLint64 *params",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glGetUniformui64vARB",
        "void",
        "GLuint program, GLint location, GLuint64 *params",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glGetnUniformi64vARB",
        "void",
        "GLuint program, GLint location, GLsizei bufSize, GLint64 *params",
        "GL_ARB_gpu_shader_int64",
    ),
    (
        "glGetnUniformui64vARB",
        "void",
        "GLuint program, GLint location, GLsizei bufSize, GLuint64 *params",
        "GL_ARB_gpu_shader_int64",
    ),
]

# Commands of an extension the runtime exposes only while a launch switch is on.
# Each one is generated like an EXTRA_EXTENSION_COMMANDS entry (dispatch slot,
# extern "C" entry point, FunctionId, public prototype), and appglGetProcAddress
# resolves it only while its switch function returns true: while the switch is
# off the name resolves to null, as a name the library does not know. Each entry
# is (name, return_type, args_decl, introduced_version, switch function), the
# switch function being a C++ function of the runtime that returns bool, given
# as (namespace, name).
SWITCHED_EXTENSION_COMMANDS = [
    # GL_EXT_mesh_shader drawing commands (EXT_mesh_shader section X.6),
    # behind the launch switch of the task and mesh stages
    # (src/extensions/ExtensionAdvertising.h).
    (
        "glDrawMeshTasksEXT",
        "void",
        "GLuint num_groups_x, GLuint num_groups_y, GLuint num_groups_z",
        "GL_EXT_mesh_shader",
        ("appgl::extensions", "meshShaderStagesRequested"),
    ),
    (
        "glDrawMeshTasksIndirectEXT",
        "void",
        "GLintptr indirect",
        "GL_EXT_mesh_shader",
        ("appgl::extensions", "meshShaderStagesRequested"),
    ),
    (
        "glMultiDrawMeshTasksIndirectEXT",
        "void",
        "GLintptr indirect, GLsizei drawcount, GLsizei stride",
        "GL_EXT_mesh_shader",
        ("appgl::extensions", "meshShaderStagesRequested"),
    ),
    (
        "glMultiDrawMeshTasksIndirectCountEXT",
        "void",
        "GLintptr indirect, GLintptr drawcount, GLsizei maxdrawcount, GLsizei stride",
        "GL_EXT_mesh_shader",
        ("appgl::extensions", "meshShaderStagesRequested"),
    ),
    # GL_EXT_separate_shader_objects (its New Procedures and Functions): the
    # program one stage uses, the program the Uniform commands update and a
    # program made from one shader string, behind the extension's own launch
    # flag (src/extensions/ExtensionAdvertising.h).
    (
        "glUseShaderProgramEXT",
        "void",
        "GLenum type, GLuint program",
        "GL_EXT_separate_shader_objects",
        ("appgl::extensions", "extSeparateShaderObjectsRequested"),
    ),
    (
        "glActiveProgramEXT",
        "void",
        "GLuint program",
        "GL_EXT_separate_shader_objects",
        ("appgl::extensions", "extSeparateShaderObjectsRequested"),
    ),
    (
        "glCreateShaderProgramEXT",
        "GLuint",
        "GLenum type, const GLchar *string",
        "GL_EXT_separate_shader_objects",
        ("appgl::extensions", "extSeparateShaderObjectsRequested"),
    ),
    # GL_ARB_shader_objects: the generic object commands, which take a shader
    # or a program object by its handle, behind the extension's own launch
    # flag (src/extensions/ExtensionAdvertising.h). The other commands of the
    # extension are aliases of the core shader and program commands.
    (
        "glDeleteObjectARB",
        "void",
        "GLhandleARB obj",
        "GL_ARB_shader_objects",
        ("appgl::extensions", "arbShaderObjectsRequested"),
    ),
    (
        "glGetHandleARB",
        "GLhandleARB",
        "GLenum pname",
        "GL_ARB_shader_objects",
        ("appgl::extensions", "arbShaderObjectsRequested"),
    ),
    (
        "glGetObjectParameterfvARB",
        "void",
        "GLhandleARB obj, GLenum pname, GLfloat *params",
        "GL_ARB_shader_objects",
        ("appgl::extensions", "arbShaderObjectsRequested"),
    ),
    (
        "glGetObjectParameterivARB",
        "void",
        "GLhandleARB obj, GLenum pname, GLint *params",
        "GL_ARB_shader_objects",
        ("appgl::extensions", "arbShaderObjectsRequested"),
    ),
    (
        "glGetInfoLogARB",
        "void",
        "GLhandleARB obj, GLsizei maxLength, GLsizei *length, GLcharARB *infoLog",
        "GL_ARB_shader_objects",
        ("appgl::extensions", "arbShaderObjectsRequested"),
    ),
    (
        "glGetAttachedObjectsARB",
        "void",
        "GLhandleARB containerObj, GLsizei maxCount, GLsizei *count, GLhandleARB *obj",
        "GL_ARB_shader_objects",
        ("appgl::extensions", "arbShaderObjectsRequested"),
    ),
    # GL_ARB_bindless_texture: texture and image handles, their residency, the
    # handle uniform commands and the 64-bit vertex attribute commands it takes
    # from NV_vertex_attrib_integer_64bit, behind the extension's own launch
    # flag (src/extensions/ExtensionAdvertising.h).
    (
        "glGetTextureHandleARB",
        "GLuint64",
        "GLuint texture",
        "GL_ARB_bindless_texture",
        ("appgl::extensions", "bindlessTextureRequested"),
    ),
    (
        "glGetTextureSamplerHandleARB",
        "GLuint64",
        "GLuint texture, GLuint sampler",
        "GL_ARB_bindless_texture",
        ("appgl::extensions", "bindlessTextureRequested"),
    ),
    (
        "glMakeTextureHandleResidentARB",
        "void",
        "GLuint64 handle",
        "GL_ARB_bindless_texture",
        ("appgl::extensions", "bindlessTextureRequested"),
    ),
    (
        "glMakeTextureHandleNonResidentARB",
        "void",
        "GLuint64 handle",
        "GL_ARB_bindless_texture",
        ("appgl::extensions", "bindlessTextureRequested"),
    ),
    (
        "glGetImageHandleARB",
        "GLuint64",
        "GLuint texture, GLint level, GLboolean layered, GLint layer, GLenum format",
        "GL_ARB_bindless_texture",
        ("appgl::extensions", "bindlessTextureRequested"),
    ),
    (
        "glMakeImageHandleResidentARB",
        "void",
        "GLuint64 handle, GLenum access",
        "GL_ARB_bindless_texture",
        ("appgl::extensions", "bindlessTextureRequested"),
    ),
    (
        "glMakeImageHandleNonResidentARB",
        "void",
        "GLuint64 handle",
        "GL_ARB_bindless_texture",
        ("appgl::extensions", "bindlessTextureRequested"),
    ),
    (
        "glUniformHandleui64ARB",
        "void",
        "GLint location, GLuint64 value",
        "GL_ARB_bindless_texture",
        ("appgl::extensions", "bindlessTextureRequested"),
    ),
    (
        "glUniformHandleui64vARB",
        "void",
        "GLint location, GLsizei count, const GLuint64 *value",
        "GL_ARB_bindless_texture",
        ("appgl::extensions", "bindlessTextureRequested"),
    ),
    (
        "glProgramUniformHandleui64ARB",
        "void",
        "GLuint program, GLint location, GLuint64 value",
        "GL_ARB_bindless_texture",
        ("appgl::extensions", "bindlessTextureRequested"),
    ),
    (
        "glProgramUniformHandleui64vARB",
        "void",
        "GLuint program, GLint location, GLsizei count, const GLuint64 *values",
        "GL_ARB_bindless_texture",
        ("appgl::extensions", "bindlessTextureRequested"),
    ),
    (
        "glIsTextureHandleResidentARB",
        "GLboolean",
        "GLuint64 handle",
        "GL_ARB_bindless_texture",
        ("appgl::extensions", "bindlessTextureRequested"),
    ),
    (
        "glIsImageHandleResidentARB",
        "GLboolean",
        "GLuint64 handle",
        "GL_ARB_bindless_texture",
        ("appgl::extensions", "bindlessTextureRequested"),
    ),
    (
        "glVertexAttribL1ui64ARB",
        "void",
        "GLuint index, GLuint64EXT x",
        "GL_ARB_bindless_texture",
        ("appgl::extensions", "bindlessTextureRequested"),
    ),
    (
        "glVertexAttribL1ui64vARB",
        "void",
        "GLuint index, const GLuint64EXT *v",
        "GL_ARB_bindless_texture",
        ("appgl::extensions", "bindlessTextureRequested"),
    ),
    (
        "glGetVertexAttribLui64vARB",
        "void",
        "GLuint index, GLenum pname, GLuint64EXT *params",
        "GL_ARB_bindless_texture",
        ("appgl::extensions", "bindlessTextureRequested"),
    ),
    # The program object commands of GL_ARB_vertex_program and
    # GL_ARB_fragment_program (section 2.14.1 of the vertex program text
    # and its query section 6.1.12), shared by both extensions and resolved
    # while either of them is requested
    # (src/extensions/ExtensionAdvertising.h).
    (
        "glBindProgramARB",
        "void",
        "GLenum target, GLuint program",
        "GL_ARB_vertex_program",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glDeleteProgramsARB",
        "void",
        "GLsizei n, const GLuint *programs",
        "GL_ARB_vertex_program",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glGenProgramsARB",
        "void",
        "GLsizei n, GLuint *programs",
        "GL_ARB_vertex_program",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glGetProgramEnvParameterdvARB",
        "void",
        "GLenum target, GLuint index, GLdouble *params",
        "GL_ARB_vertex_program",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glGetProgramEnvParameterfvARB",
        "void",
        "GLenum target, GLuint index, GLfloat *params",
        "GL_ARB_vertex_program",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glGetProgramLocalParameterdvARB",
        "void",
        "GLenum target, GLuint index, GLdouble *params",
        "GL_ARB_vertex_program",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glGetProgramLocalParameterfvARB",
        "void",
        "GLenum target, GLuint index, GLfloat *params",
        "GL_ARB_vertex_program",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glGetProgramStringARB",
        "void",
        "GLenum target, GLenum pname, void *string",
        "GL_ARB_vertex_program",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glGetProgramivARB",
        "void",
        "GLenum target, GLenum pname, GLint *params",
        "GL_ARB_vertex_program",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glIsProgramARB",
        "GLboolean",
        "GLuint program",
        "GL_ARB_vertex_program",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glProgramEnvParameter4dARB",
        "void",
        "GLenum target, GLuint index, GLdouble x, GLdouble y, GLdouble z, GLdouble w",
        "GL_ARB_vertex_program",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glProgramEnvParameter4dvARB",
        "void",
        "GLenum target, GLuint index, const GLdouble *params",
        "GL_ARB_vertex_program",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glProgramEnvParameter4fARB",
        "void",
        "GLenum target, GLuint index, GLfloat x, GLfloat y, GLfloat z, GLfloat w",
        "GL_ARB_vertex_program",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glProgramEnvParameter4fvARB",
        "void",
        "GLenum target, GLuint index, const GLfloat *params",
        "GL_ARB_vertex_program",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glProgramLocalParameter4dARB",
        "void",
        "GLenum target, GLuint index, GLdouble x, GLdouble y, GLdouble z, GLdouble w",
        "GL_ARB_vertex_program",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glProgramLocalParameter4dvARB",
        "void",
        "GLenum target, GLuint index, const GLdouble *params",
        "GL_ARB_vertex_program",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glProgramLocalParameter4fARB",
        "void",
        "GLenum target, GLuint index, GLfloat x, GLfloat y, GLfloat z, GLfloat w",
        "GL_ARB_vertex_program",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glProgramLocalParameter4fvARB",
        "void",
        "GLenum target, GLuint index, const GLfloat *params",
        "GL_ARB_vertex_program",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glProgramStringARB",
        "void",
        "GLenum target, GLenum format, GLsizei len, const void *string",
        "GL_ARB_vertex_program",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    # GL_EXT_direct_state_access: the commands over ARB_vertex_program and
    # ARB_fragment_program program objects, resolved while either language
    # is requested.
    (
        "glNamedProgramStringEXT",
        "void",
        "GLuint program, GLenum target, GLenum format, GLsizei len, const void *string",
        "GL_EXT_direct_state_access",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glNamedProgramLocalParameter4dEXT",
        "void",
        "GLuint program, GLenum target, GLuint index, GLdouble x, GLdouble y, GLdouble z, GLdouble w",
        "GL_EXT_direct_state_access",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glNamedProgramLocalParameter4dvEXT",
        "void",
        "GLuint program, GLenum target, GLuint index, const GLdouble *params",
        "GL_EXT_direct_state_access",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glNamedProgramLocalParameter4fEXT",
        "void",
        "GLuint program, GLenum target, GLuint index, GLfloat x, GLfloat y, GLfloat z, GLfloat w",
        "GL_EXT_direct_state_access",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glNamedProgramLocalParameter4fvEXT",
        "void",
        "GLuint program, GLenum target, GLuint index, const GLfloat *params",
        "GL_EXT_direct_state_access",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glGetNamedProgramLocalParameterdvEXT",
        "void",
        "GLuint program, GLenum target, GLuint index, GLdouble *params",
        "GL_EXT_direct_state_access",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glGetNamedProgramLocalParameterfvEXT",
        "void",
        "GLuint program, GLenum target, GLuint index, GLfloat *params",
        "GL_EXT_direct_state_access",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glGetNamedProgramivEXT",
        "void",
        "GLuint program, GLenum target, GLenum pname, GLint *params",
        "GL_EXT_direct_state_access",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    (
        "glGetNamedProgramStringEXT",
        "void",
        "GLuint program, GLenum target, GLenum pname, void *string",
        "GL_EXT_direct_state_access",
        ("appgl::extensions", "assemblyProgramCommandsRequested"),
    ),
    # GL_EXT_shader_framebuffer_fetch_non_coherent (its New Procedures and
    # Functions): the boundary after which earlier writes to the framebuffer
    # are visible to the fragment shader reads of it, behind the extension's
    # own launch flag (src/extensions/ExtensionAdvertising.h).
    (
        "glFramebufferFetchBarrierEXT",
        "void",
        "void",
        "GL_EXT_shader_framebuffer_fetch_non_coherent",
        ("appgl::extensions", "extShaderFramebufferFetchNonCoherentRequested"),
    ),
    # GL_NV_primitive_restart (its New Procedures and Functions): the
    # restart of a primitive between Begin and End and the restart index,
    # behind the extension's own launch flag, in a context of the
    # compatibility profile (src/extensions/ExtensionAdvertising.h).
    (
        "glPrimitiveRestartNV",
        "void",
        "void",
        "GL_NV_primitive_restart",
        ("appgl::extensions", "nvPrimitiveRestartAvailable"),
    ),
    (
        "glPrimitiveRestartIndexNV",
        "void",
        "GLuint index",
        "GL_NV_primitive_restart",
        ("appgl::extensions", "nvPrimitiveRestartAvailable"),
    ),
    # GL_EXT_vertex_array (its New Procedures and Functions): the array
    # specification commands with their count, ArrayElementEXT,
    # DrawArraysEXT and GetPointervEXT, behind the extension's own launch
    # flag, in a context of the compatibility profile
    # (src/extensions/ExtensionAdvertising.h). Each has the extension's own
    # rules; the registry's aliases of three of them to the core commands
    # are not generated, as the core commands take more than the extension.
    (
        "glArrayElementEXT",
        "void",
        "GLint i",
        "GL_EXT_vertex_array",
        ("appgl::extensions", "extVertexArrayAvailable"),
    ),
    (
        "glDrawArraysEXT",
        "void",
        "GLenum mode, GLint first, GLsizei count",
        "GL_EXT_vertex_array",
        ("appgl::extensions", "extVertexArrayAvailable"),
    ),
    (
        "glVertexPointerEXT",
        "void",
        "GLint size, GLenum type, GLsizei stride, GLsizei count, const void *pointer",
        "GL_EXT_vertex_array",
        ("appgl::extensions", "extVertexArrayAvailable"),
    ),
    (
        "glNormalPointerEXT",
        "void",
        "GLenum type, GLsizei stride, GLsizei count, const void *pointer",
        "GL_EXT_vertex_array",
        ("appgl::extensions", "extVertexArrayAvailable"),
    ),
    (
        "glColorPointerEXT",
        "void",
        "GLint size, GLenum type, GLsizei stride, GLsizei count, const void *pointer",
        "GL_EXT_vertex_array",
        ("appgl::extensions", "extVertexArrayAvailable"),
    ),
    (
        "glIndexPointerEXT",
        "void",
        "GLenum type, GLsizei stride, GLsizei count, const void *pointer",
        "GL_EXT_vertex_array",
        ("appgl::extensions", "extVertexArrayAvailable"),
    ),
    (
        "glTexCoordPointerEXT",
        "void",
        "GLint size, GLenum type, GLsizei stride, GLsizei count, const void *pointer",
        "GL_EXT_vertex_array",
        ("appgl::extensions", "extVertexArrayAvailable"),
    ),
    (
        "glEdgeFlagPointerEXT",
        "void",
        "GLsizei stride, GLsizei count, const GLboolean *pointer",
        "GL_EXT_vertex_array",
        ("appgl::extensions", "extVertexArrayAvailable"),
    ),
    (
        "glGetPointervEXT",
        "void",
        "GLenum pname, void **params",
        "GL_EXT_vertex_array",
        ("appgl::extensions", "extVertexArrayAvailable"),
    ),
    # GL_ATI_envmap_bumpmap (its New Procedures and Functions): the rotation
    # of a bump map's texels and the bump queries, behind the extension's own
    # launch flag, in a context of the compatibility profile
    # (src/extensions/ExtensionAdvertising.h).
    (
        "glTexBumpParameterivATI",
        "void",
        "GLenum pname, const GLint *param",
        "GL_ATI_envmap_bumpmap",
        ("appgl::extensions", "atiEnvmapBumpmapAvailable"),
    ),
    (
        "glTexBumpParameterfvATI",
        "void",
        "GLenum pname, const GLfloat *param",
        "GL_ATI_envmap_bumpmap",
        ("appgl::extensions", "atiEnvmapBumpmapAvailable"),
    ),
    (
        "glGetTexBumpParameterivATI",
        "void",
        "GLenum pname, GLint *param",
        "GL_ATI_envmap_bumpmap",
        ("appgl::extensions", "atiEnvmapBumpmapAvailable"),
    ),
    (
        "glGetTexBumpParameterfvATI",
        "void",
        "GLenum pname, GLfloat *param",
        "GL_ATI_envmap_bumpmap",
        ("appgl::extensions", "atiEnvmapBumpmapAvailable"),
    ),
    # GL_ATI_fragment_shader (its New Procedures and Functions): the fragment
    # shader objects, their definition and constants, behind the extension's
    # own launch flag, in a context of the compatibility profile
    # (src/extensions/ExtensionAdvertising.h).
    (
        "glGenFragmentShadersATI",
        "GLuint",
        "GLuint range",
        "GL_ATI_fragment_shader",
        ("appgl::extensions", "atiFragmentShaderAvailable"),
    ),
    (
        "glBindFragmentShaderATI",
        "void",
        "GLuint id",
        "GL_ATI_fragment_shader",
        ("appgl::extensions", "atiFragmentShaderAvailable"),
    ),
    (
        "glDeleteFragmentShaderATI",
        "void",
        "GLuint id",
        "GL_ATI_fragment_shader",
        ("appgl::extensions", "atiFragmentShaderAvailable"),
    ),
    (
        "glBeginFragmentShaderATI",
        "void",
        "void",
        "GL_ATI_fragment_shader",
        ("appgl::extensions", "atiFragmentShaderAvailable"),
    ),
    (
        "glEndFragmentShaderATI",
        "void",
        "void",
        "GL_ATI_fragment_shader",
        ("appgl::extensions", "atiFragmentShaderAvailable"),
    ),
    (
        "glPassTexCoordATI",
        "void",
        "GLuint dst, GLuint coord, GLenum swizzle",
        "GL_ATI_fragment_shader",
        ("appgl::extensions", "atiFragmentShaderAvailable"),
    ),
    (
        "glSampleMapATI",
        "void",
        "GLuint dst, GLuint interp, GLenum swizzle",
        "GL_ATI_fragment_shader",
        ("appgl::extensions", "atiFragmentShaderAvailable"),
    ),
    (
        "glColorFragmentOp1ATI",
        "void",
        "GLenum op, GLuint dst, GLuint dstMask, GLuint dstMod, GLuint arg1, GLuint arg1Rep, GLuint arg1Mod",
        "GL_ATI_fragment_shader",
        ("appgl::extensions", "atiFragmentShaderAvailable"),
    ),
    (
        "glColorFragmentOp2ATI",
        "void",
        "GLenum op, GLuint dst, GLuint dstMask, GLuint dstMod, GLuint arg1, GLuint arg1Rep, GLuint arg1Mod, "
        "GLuint arg2, GLuint arg2Rep, GLuint arg2Mod",
        "GL_ATI_fragment_shader",
        ("appgl::extensions", "atiFragmentShaderAvailable"),
    ),
    (
        "glColorFragmentOp3ATI",
        "void",
        "GLenum op, GLuint dst, GLuint dstMask, GLuint dstMod, GLuint arg1, GLuint arg1Rep, GLuint arg1Mod, "
        "GLuint arg2, GLuint arg2Rep, GLuint arg2Mod, GLuint arg3, GLuint arg3Rep, GLuint arg3Mod",
        "GL_ATI_fragment_shader",
        ("appgl::extensions", "atiFragmentShaderAvailable"),
    ),
    (
        "glAlphaFragmentOp1ATI",
        "void",
        "GLenum op, GLuint dst, GLuint dstMod, GLuint arg1, GLuint arg1Rep, GLuint arg1Mod",
        "GL_ATI_fragment_shader",
        ("appgl::extensions", "atiFragmentShaderAvailable"),
    ),
    (
        "glAlphaFragmentOp2ATI",
        "void",
        "GLenum op, GLuint dst, GLuint dstMod, GLuint arg1, GLuint arg1Rep, GLuint arg1Mod, "
        "GLuint arg2, GLuint arg2Rep, GLuint arg2Mod",
        "GL_ATI_fragment_shader",
        ("appgl::extensions", "atiFragmentShaderAvailable"),
    ),
    (
        "glAlphaFragmentOp3ATI",
        "void",
        "GLenum op, GLuint dst, GLuint dstMod, GLuint arg1, GLuint arg1Rep, GLuint arg1Mod, "
        "GLuint arg2, GLuint arg2Rep, GLuint arg2Mod, GLuint arg3, GLuint arg3Rep, GLuint arg3Mod",
        "GL_ATI_fragment_shader",
        ("appgl::extensions", "atiFragmentShaderAvailable"),
    ),
    (
        "glSetFragmentShaderConstantATI",
        "void",
        "GLuint dst, const GLfloat *value",
        "GL_ATI_fragment_shader",
        ("appgl::extensions", "atiFragmentShaderAvailable"),
    ),
    # GL_NV_alpha_to_coverage_dither_control (its New Procedures and
    # Functions): the dither mode of alpha to coverage, behind the
    # extension's own launch flag (src/extensions/ExtensionAdvertising.h).
    (
        "glAlphaToCoverageDitherControlNV",
        "void",
        "GLenum mode",
        "GL_NV_alpha_to_coverage_dither_control",
        ("appgl::extensions", "nvAlphaToCoverageDitherControlRequested"),
    ),
    # GL_ARB_sample_locations (its New Procedures and Functions): a
    # framebuffer's programmable sample locations and the evaluation of its
    # depth values at them, behind the extension's own launch flag
    # (src/extensions/ExtensionAdvertising.h).
    (
        "glFramebufferSampleLocationsfvARB",
        "void",
        "GLenum target, GLuint start, GLsizei count, const GLfloat *v",
        "GL_ARB_sample_locations",
        ("appgl::extensions", "arbSampleLocationsRequested"),
    ),
    (
        "glNamedFramebufferSampleLocationsfvARB",
        "void",
        "GLuint framebuffer, GLuint start, GLsizei count, const GLfloat *v",
        "GL_ARB_sample_locations",
        ("appgl::extensions", "arbSampleLocationsRequested"),
    ),
    (
        "glEvaluateDepthValuesARB",
        "void",
        "void",
        "GL_ARB_sample_locations",
        ("appgl::extensions", "arbSampleLocationsRequested"),
    ),
    # GL_AMD_framebuffer_multisample_advanced (its New Procedures and
    # Functions): renderbuffer storage with a number of samples and a number
    # of storage samples, behind the extension's own launch flag
    # (src/extensions/ExtensionAdvertising.h).
    (
        "glRenderbufferStorageMultisampleAdvancedAMD",
        "void",
        "GLenum target, GLsizei samples, GLsizei storageSamples, GLenum internalformat, GLsizei width, GLsizei height",
        "GL_AMD_framebuffer_multisample_advanced",
        ("appgl::extensions", "amdFramebufferMultisampleAdvancedRequested"),
    ),
    (
        "glNamedRenderbufferStorageMultisampleAdvancedAMD",
        "void",
        "GLuint renderbuffer, GLsizei samples, GLsizei storageSamples, GLenum internalformat, GLsizei width, GLsizei height",
        "GL_AMD_framebuffer_multisample_advanced",
        ("appgl::extensions", "amdFramebufferMultisampleAdvancedRequested"),
    ),
    # GL_AMD_performance_monitor (its New Procedures and Functions): the
    # counter groups and counters, the monitors, their sessions and their
    # results, behind the extension's own launch flag
    # (src/extensions/ExtensionAdvertising.h).
    (
        "glGetPerfMonitorGroupsAMD",
        "void",
        "GLint *numGroups, GLsizei groupsSize, GLuint *groups",
        "GL_AMD_performance_monitor",
        ("appgl::extensions", "amdPerformanceMonitorRequested"),
    ),
    (
        "glGetPerfMonitorCountersAMD",
        "void",
        "GLuint group, GLint *numCounters, GLint *maxActiveCounters, GLsizei counterSize, GLuint *counters",
        "GL_AMD_performance_monitor",
        ("appgl::extensions", "amdPerformanceMonitorRequested"),
    ),
    (
        "glGetPerfMonitorGroupStringAMD",
        "void",
        "GLuint group, GLsizei bufSize, GLsizei *length, GLchar *groupString",
        "GL_AMD_performance_monitor",
        ("appgl::extensions", "amdPerformanceMonitorRequested"),
    ),
    (
        "glGetPerfMonitorCounterStringAMD",
        "void",
        "GLuint group, GLuint counter, GLsizei bufSize, GLsizei *length, GLchar *counterString",
        "GL_AMD_performance_monitor",
        ("appgl::extensions", "amdPerformanceMonitorRequested"),
    ),
    (
        "glGetPerfMonitorCounterInfoAMD",
        "void",
        "GLuint group, GLuint counter, GLenum pname, void *data",
        "GL_AMD_performance_monitor",
        ("appgl::extensions", "amdPerformanceMonitorRequested"),
    ),
    (
        "glGenPerfMonitorsAMD",
        "void",
        "GLsizei n, GLuint *monitors",
        "GL_AMD_performance_monitor",
        ("appgl::extensions", "amdPerformanceMonitorRequested"),
    ),
    (
        "glDeletePerfMonitorsAMD",
        "void",
        "GLsizei n, GLuint *monitors",
        "GL_AMD_performance_monitor",
        ("appgl::extensions", "amdPerformanceMonitorRequested"),
    ),
    (
        "glSelectPerfMonitorCountersAMD",
        "void",
        "GLuint monitor, GLboolean enable, GLuint group, GLint numCounters, GLuint *counterList",
        "GL_AMD_performance_monitor",
        ("appgl::extensions", "amdPerformanceMonitorRequested"),
    ),
    (
        "glBeginPerfMonitorAMD",
        "void",
        "GLuint monitor",
        "GL_AMD_performance_monitor",
        ("appgl::extensions", "amdPerformanceMonitorRequested"),
    ),
    (
        "glEndPerfMonitorAMD",
        "void",
        "GLuint monitor",
        "GL_AMD_performance_monitor",
        ("appgl::extensions", "amdPerformanceMonitorRequested"),
    ),
    (
        "glGetPerfMonitorCounterDataAMD",
        "void",
        "GLuint monitor, GLenum pname, GLsizei dataSize, GLuint *data, GLint *bytesWritten",
        "GL_AMD_performance_monitor",
        ("appgl::extensions", "amdPerformanceMonitorRequested"),
    ),
    # GL_EXT_memory_object and GL_EXT_semaphore (their New Procedures and
    # Functions): the two unsigned byte queries of the device and driver
    # identifiers, resolved while either name is requested
    # (src/extensions/ExtensionAdvertising.h).
    (
        "glGetUnsignedBytevEXT",
        "void",
        "GLenum pname, GLubyte *data",
        "GL_EXT_memory_object",
        ("appgl::extensions", "extExternalObjectsRequested"),
    ),
    (
        "glGetUnsignedBytei_vEXT",
        "void",
        "GLenum target, GLuint index, GLubyte *data",
        "GL_EXT_memory_object",
        ("appgl::extensions", "extExternalObjectsRequested"),
    ),
    # GL_EXT_memory_object: memory objects, their parameters and the storage
    # commands that take one. No command imports external memory, so a
    # memory object never has memory and each storage command ends in an
    # error.
    (
        "glCreateMemoryObjectsEXT",
        "void",
        "GLsizei n, GLuint *memoryObjects",
        "GL_EXT_memory_object",
        ("appgl::extensions", "extMemoryObjectRequested"),
    ),
    (
        "glDeleteMemoryObjectsEXT",
        "void",
        "GLsizei n, const GLuint *memoryObjects",
        "GL_EXT_memory_object",
        ("appgl::extensions", "extMemoryObjectRequested"),
    ),
    (
        "glIsMemoryObjectEXT",
        "GLboolean",
        "GLuint memoryObject",
        "GL_EXT_memory_object",
        ("appgl::extensions", "extMemoryObjectRequested"),
    ),
    (
        "glMemoryObjectParameterivEXT",
        "void",
        "GLuint memoryObject, GLenum pname, const GLint *params",
        "GL_EXT_memory_object",
        ("appgl::extensions", "extMemoryObjectRequested"),
    ),
    (
        "glGetMemoryObjectParameterivEXT",
        "void",
        "GLuint memoryObject, GLenum pname, GLint *params",
        "GL_EXT_memory_object",
        ("appgl::extensions", "extMemoryObjectRequested"),
    ),
    (
        "glTexStorageMem1DEXT",
        "void",
        "GLenum target, GLsizei levels, GLenum internalFormat, GLsizei width, GLuint memory, GLuint64 offset",
        "GL_EXT_memory_object",
        ("appgl::extensions", "extMemoryObjectRequested"),
    ),
    (
        "glTexStorageMem2DEXT",
        "void",
        "GLenum target, GLsizei levels, GLenum internalFormat, GLsizei width, GLsizei height, GLuint memory, GLuint64 offset",
        "GL_EXT_memory_object",
        ("appgl::extensions", "extMemoryObjectRequested"),
    ),
    (
        "glTexStorageMem2DMultisampleEXT",
        "void",
        "GLenum target, GLsizei samples, GLenum internalFormat, GLsizei width, GLsizei height, GLboolean fixedSampleLocations, GLuint memory, GLuint64 offset",
        "GL_EXT_memory_object",
        ("appgl::extensions", "extMemoryObjectRequested"),
    ),
    (
        "glTexStorageMem3DEXT",
        "void",
        "GLenum target, GLsizei levels, GLenum internalFormat, GLsizei width, GLsizei height, GLsizei depth, GLuint memory, GLuint64 offset",
        "GL_EXT_memory_object",
        ("appgl::extensions", "extMemoryObjectRequested"),
    ),
    (
        "glTexStorageMem3DMultisampleEXT",
        "void",
        "GLenum target, GLsizei samples, GLenum internalFormat, GLsizei width, GLsizei height, GLsizei depth, GLboolean fixedSampleLocations, GLuint memory, GLuint64 offset",
        "GL_EXT_memory_object",
        ("appgl::extensions", "extMemoryObjectRequested"),
    ),
    (
        "glBufferStorageMemEXT",
        "void",
        "GLenum target, GLsizeiptr size, GLuint memory, GLuint64 offset",
        "GL_EXT_memory_object",
        ("appgl::extensions", "extMemoryObjectRequested"),
    ),
    (
        "glTextureStorageMem1DEXT",
        "void",
        "GLuint texture, GLsizei levels, GLenum internalFormat, GLsizei width, GLuint memory, GLuint64 offset",
        "GL_EXT_memory_object",
        ("appgl::extensions", "extMemoryObjectRequested"),
    ),
    (
        "glTextureStorageMem2DEXT",
        "void",
        "GLuint texture, GLsizei levels, GLenum internalFormat, GLsizei width, GLsizei height, GLuint memory, GLuint64 offset",
        "GL_EXT_memory_object",
        ("appgl::extensions", "extMemoryObjectRequested"),
    ),
    (
        "glTextureStorageMem2DMultisampleEXT",
        "void",
        "GLuint texture, GLsizei samples, GLenum internalFormat, GLsizei width, GLsizei height, GLboolean fixedSampleLocations, GLuint memory, GLuint64 offset",
        "GL_EXT_memory_object",
        ("appgl::extensions", "extMemoryObjectRequested"),
    ),
    (
        "glTextureStorageMem3DEXT",
        "void",
        "GLuint texture, GLsizei levels, GLenum internalFormat, GLsizei width, GLsizei height, GLsizei depth, GLuint memory, GLuint64 offset",
        "GL_EXT_memory_object",
        ("appgl::extensions", "extMemoryObjectRequested"),
    ),
    (
        "glTextureStorageMem3DMultisampleEXT",
        "void",
        "GLuint texture, GLsizei samples, GLenum internalFormat, GLsizei width, GLsizei height, GLsizei depth, GLboolean fixedSampleLocations, GLuint memory, GLuint64 offset",
        "GL_EXT_memory_object",
        ("appgl::extensions", "extMemoryObjectRequested"),
    ),
    (
        "glNamedBufferStorageMemEXT",
        "void",
        "GLuint buffer, GLsizeiptr size, GLuint memory, GLuint64 offset",
        "GL_EXT_memory_object",
        ("appgl::extensions", "extMemoryObjectRequested"),
    ),
    # GL_EXT_semaphore: semaphore names, their parameters and the wait and
    # signal commands. No command imports an external semaphore, so a name
    # never becomes a semaphore.
    (
        "glGenSemaphoresEXT",
        "void",
        "GLsizei n, GLuint *semaphores",
        "GL_EXT_semaphore",
        ("appgl::extensions", "extSemaphoreRequested"),
    ),
    (
        "glDeleteSemaphoresEXT",
        "void",
        "GLsizei n, const GLuint *semaphores",
        "GL_EXT_semaphore",
        ("appgl::extensions", "extSemaphoreRequested"),
    ),
    (
        "glIsSemaphoreEXT",
        "GLboolean",
        "GLuint semaphore",
        "GL_EXT_semaphore",
        ("appgl::extensions", "extSemaphoreRequested"),
    ),
    (
        "glSemaphoreParameterui64vEXT",
        "void",
        "GLuint semaphore, GLenum pname, const GLuint64 *params",
        "GL_EXT_semaphore",
        ("appgl::extensions", "extSemaphoreRequested"),
    ),
    (
        "glGetSemaphoreParameterui64vEXT",
        "void",
        "GLuint semaphore, GLenum pname, GLuint64 *params",
        "GL_EXT_semaphore",
        ("appgl::extensions", "extSemaphoreRequested"),
    ),
    (
        "glWaitSemaphoreEXT",
        "void",
        "GLuint semaphore, GLuint numBufferBarriers, const GLuint *buffers, GLuint numTextureBarriers, const GLuint *textures, const GLenum *srcLayouts",
        "GL_EXT_semaphore",
        ("appgl::extensions", "extSemaphoreRequested"),
    ),
    (
        "glSignalSemaphoreEXT",
        "void",
        "GLuint semaphore, GLuint numBufferBarriers, const GLuint *buffers, GLuint numTextureBarriers, const GLuint *textures, const GLenum *dstLayouts",
        "GL_EXT_semaphore",
        ("appgl::extensions", "extSemaphoreRequested"),
    ),
    # GL_EXT_window_rectangles (its New Procedures and Functions): the
    # window rectangles of the scissor group, behind the extension's own
    # launch flag (src/extensions/ExtensionAdvertising.h).
    (
        "glWindowRectanglesEXT",
        "void",
        "GLenum mode, GLsizei count, const GLint *box",
        "GL_EXT_window_rectangles",
        ("appgl::extensions", "extWindowRectanglesRequested"),
    ),
    # GL_EXT_depth_bounds_test (its New Procedures and Functions): the
    # bounds of the depth bounds test, behind the extension's own launch
    # flag (src/extensions/ExtensionAdvertising.h).
    (
        "glDepthBoundsEXT",
        "void",
        "GLclampd zmin, GLclampd zmax",
        "GL_EXT_depth_bounds_test",
        ("appgl::extensions", "extDepthBoundsTestRequested"),
    ),
    # GL_EXT_shader_image_load_store (its New Procedures and Functions):
    # BindImageTexture with an int format and MemoryBarrier under the
    # extension's names, behind the extension's own launch flag
    # (src/extensions/ExtensionAdvertising.h). The registry's alias of
    # MemoryBarrierEXT to the core command is not generated: the command
    # follows the flag, as BindImageTextureEXT does.
    (
        "glBindImageTextureEXT",
        "void",
        "GLuint index, GLuint texture, GLint level, GLboolean layered, GLint layer, GLenum access, GLint format",
        "GL_EXT_shader_image_load_store",
        ("appgl::extensions", "extShaderImageLoadStoreRequested"),
    ),
    (
        "glMemoryBarrierEXT",
        "void",
        "GLbitfield barriers",
        "GL_EXT_shader_image_load_store",
        ("appgl::extensions", "extShaderImageLoadStoreRequested"),
    ),
    # GL_NV_viewport_swizzle (its New Procedures and Functions): the swizzle
    # of each viewport of the viewport group, behind the extension's own
    # launch flag (src/extensions/ExtensionAdvertising.h).
    (
        "glViewportSwizzleNV",
        "void",
        "GLuint index, GLenum swizzlex, GLenum swizzley, GLenum swizzlez, GLenum swizzlew",
        "GL_NV_viewport_swizzle",
        ("appgl::extensions", "nvViewportSwizzleRequested"),
    ),
]

# Commands of an extension that are another command of the runtime under the
# extension's name, which the registry declares with no <alias> element and
# the runtime exposes only while a launch switch is on. Each one is generated
# like a registry alias (an extern "C" forwarder into its target with the
# target's signature, in gl_aliases.gen.cpp), and appglGetProcAddress resolves
# it only while its switch function returns true, as SWITCHED_EXTENSION_COMMANDS
# are resolved. Each entry is (alias, target, extension, switch function), the
# switch function given as (namespace, name).
SWITCHED_EXTENSION_ALIASES = [
    # GL_ARB_robustness: the reset status and the bounded queries, which GL 4.5
    # took into the core and compatibility profiles with the same parameters
    # and errors, behind the extension's own launch flag
    # (src/extensions/ExtensionAdvertising.h). ReadnPixelsARB is an alias in
    # the registry and is resolved whatever the flag says. GetnColorTableARB,
    # GetnConvolutionFilterARB, GetnSeparableFilterARB, GetnHistogramARB and
    # GetnMinmaxARB are not supported without the ARB_imaging subset (the
    # extension's dependencies), which is not advertised.
    ("glGetGraphicsResetStatusARB", "glGetGraphicsResetStatus",
     "GL_ARB_robustness", ("appgl::extensions", "arbRobustnessRequested")),
    ("glGetnTexImageARB", "glGetnTexImage",
     "GL_ARB_robustness", ("appgl::extensions", "arbRobustnessRequested")),
    ("glGetnCompressedTexImageARB", "glGetnCompressedTexImage",
     "GL_ARB_robustness", ("appgl::extensions", "arbRobustnessRequested")),
    ("glGetnUniformfvARB", "glGetnUniformfv",
     "GL_ARB_robustness", ("appgl::extensions", "arbRobustnessRequested")),
    ("glGetnUniformivARB", "glGetnUniformiv",
     "GL_ARB_robustness", ("appgl::extensions", "arbRobustnessRequested")),
    ("glGetnUniformuivARB", "glGetnUniformuiv",
     "GL_ARB_robustness", ("appgl::extensions", "arbRobustnessRequested")),
    ("glGetnUniformdvARB", "glGetnUniformdv",
     "GL_ARB_robustness", ("appgl::extensions", "arbRobustnessRequested")),
    ("glGetnMapdvARB", "glGetnMapdv",
     "GL_ARB_robustness", ("appgl::extensions", "arbRobustnessRequested")),
    ("glGetnMapfvARB", "glGetnMapfv",
     "GL_ARB_robustness", ("appgl::extensions", "arbRobustnessRequested")),
    ("glGetnMapivARB", "glGetnMapiv",
     "GL_ARB_robustness", ("appgl::extensions", "arbRobustnessRequested")),
    ("glGetnPixelMapfvARB", "glGetnPixelMapfv",
     "GL_ARB_robustness", ("appgl::extensions", "arbRobustnessRequested")),
    ("glGetnPixelMapuivARB", "glGetnPixelMapuiv",
     "GL_ARB_robustness", ("appgl::extensions", "arbRobustnessRequested")),
    ("glGetnPixelMapusvARB", "glGetnPixelMapusv",
     "GL_ARB_robustness", ("appgl::extensions", "arbRobustnessRequested")),
    ("glGetnPolygonStippleARB", "glGetnPolygonStipple",
     "GL_ARB_robustness", ("appgl::extensions", "arbRobustnessRequested")),
]

EXTRA_EXTENSION_ENUMS = [
    ("GL_SPARSE_STORAGE_BIT_ARB", "0x0400"),
    ("GL_SPARSE_BUFFER_PAGE_SIZE_ARB", "0x82F8"),
    ("GL_VIRTUAL_PAGE_SIZE_X_ARB", "0x9195"),
    ("GL_VIRTUAL_PAGE_SIZE_Y_ARB", "0x9196"),
    ("GL_VIRTUAL_PAGE_SIZE_Z_ARB", "0x9197"),
    ("GL_MAX_SPARSE_TEXTURE_SIZE_ARB", "0x9198"),
    ("GL_MAX_SPARSE_3D_TEXTURE_SIZE_ARB", "0x9199"),
    ("GL_MAX_SPARSE_ARRAY_TEXTURE_LAYERS_ARB", "0x919A"),
    ("GL_TEXTURE_SPARSE_ARB", "0x91A6"),
    ("GL_VIRTUAL_PAGE_SIZE_INDEX_ARB", "0x91A7"),
    ("GL_NUM_VIRTUAL_PAGE_SIZES_ARB", "0x91A8"),
    ("GL_SPARSE_TEXTURE_FULL_ARRAY_CUBE_MIPMAPS_ARB", "0x91A9"),
    ("GL_NUM_SPARSE_LEVELS_ARB", "0x91AA"),
    ("GL_TEXTURE_REDUCTION_MODE_ARB", "0x9366"),
    ("GL_WEIGHTED_AVERAGE_ARB", "0x9367"),
    ("GL_TEXTURE_CUBE_MAP_ARRAY_ARB", "0x9009"),
    ("GL_TEXTURE_BINDING_CUBE_MAP_ARRAY_ARB", "0x900A"),
    ("GL_PROXY_TEXTURE_CUBE_MAP_ARRAY_ARB", "0x900B"),
    ("GL_SAMPLER_CUBE_MAP_ARRAY_ARB", "0x900C"),
    ("GL_SAMPLER_CUBE_MAP_ARRAY_SHADOW_ARB", "0x900D"),
    ("GL_INT_SAMPLER_CUBE_MAP_ARRAY_ARB", "0x900E"),
    ("GL_UNSIGNED_INT_SAMPLER_CUBE_MAP_ARRAY_ARB", "0x900F"),
    ("GL_MAX_PROGRAM_TEXTURE_GATHER_COMPONENTS_ARB", "0x8F9F"),
    ("GL_TEXTURE_SWIZZLE_R_EXT", "0x8E42"),
    ("GL_TEXTURE_SWIZZLE_G_EXT", "0x8E43"),
    ("GL_TEXTURE_SWIZZLE_B_EXT", "0x8E44"),
    ("GL_TEXTURE_SWIZZLE_A_EXT", "0x8E45"),
    ("GL_TEXTURE_SWIZZLE_RGBA_EXT", "0x8E46"),
    ("GL_SHADING_RATE_1X1_PIXELS_EXT", "0x96A6"),
    ("GL_SHADING_RATE_1X2_PIXELS_EXT", "0x96A7"),
    ("GL_SHADING_RATE_2X1_PIXELS_EXT", "0x96A8"),
    ("GL_SHADING_RATE_2X2_PIXELS_EXT", "0x96A9"),
    ("GL_SHADING_RATE_1X4_PIXELS_EXT", "0x96AA"),
    ("GL_SHADING_RATE_4X1_PIXELS_EXT", "0x96AB"),
    ("GL_SHADING_RATE_4X2_PIXELS_EXT", "0x96AC"),
    ("GL_SHADING_RATE_2X4_PIXELS_EXT", "0x96AD"),
    ("GL_SHADING_RATE_4X4_PIXELS_EXT", "0x96AE"),
    ("GL_SHADING_RATE_EXT", "0x96D0"),
    ("GL_SHADING_RATE_ATTACHMENT_EXT", "0x96D1"),
    ("GL_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_EXT", "0x96D2"),
    ("GL_FRAGMENT_SHADING_RATE_COMBINER_OP_REPLACE_EXT", "0x96D3"),
    ("GL_FRAGMENT_SHADING_RATE_COMBINER_OP_MIN_EXT", "0x96D4"),
    ("GL_FRAGMENT_SHADING_RATE_COMBINER_OP_MAX_EXT", "0x96D5"),
    ("GL_FRAGMENT_SHADING_RATE_COMBINER_OP_MUL_EXT", "0x96D6"),
    ("GL_MIN_FRAGMENT_SHADING_RATE_ATTACHMENT_TEXEL_WIDTH_EXT", "0x96D7"),
    ("GL_MAX_FRAGMENT_SHADING_RATE_ATTACHMENT_TEXEL_WIDTH_EXT", "0x96D8"),
    ("GL_MIN_FRAGMENT_SHADING_RATE_ATTACHMENT_TEXEL_HEIGHT_EXT", "0x96D9"),
    ("GL_MAX_FRAGMENT_SHADING_RATE_ATTACHMENT_TEXEL_HEIGHT_EXT", "0x96DA"),
    ("GL_MAX_FRAGMENT_SHADING_RATE_ATTACHMENT_TEXEL_ASPECT_RATIO_EXT", "0x96DB"),
    ("GL_MAX_FRAGMENT_SHADING_RATE_ATTACHMENT_LAYERS_EXT", "0x96DC"),
    ("GL_FRAGMENT_SHADING_RATE_WITH_SHADER_DEPTH_STENCIL_WRITES_SUPPORTED_EXT", "0x96DD"),
    ("GL_FRAGMENT_SHADING_RATE_WITH_SAMPLE_MASK_SUPPORTED_EXT", "0x96DE"),
    ("GL_FRAGMENT_SHADING_RATE_ATTACHMENT_WITH_DEFAULT_FRAMEBUFFER_SUPPORTED_EXT", "0x96DF"),
    ("GL_FRAGMENT_SHADING_RATE_NON_TRIVIAL_COMBINERS_SUPPORTED_EXT", "0x8F6F"),
    ("GL_FRAGMENT_SHADING_RATE_PRIMITIVE_RATE_WITH_MULTI_VIEWPORT_SUPPORTED_EXT", "0x9780"),
    ("GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_NUM_VIEWS_OVR", "0x9630"),
    ("GL_MAX_VIEWS_OVR", "0x9631"),
    ("GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_BASE_VIEW_INDEX_OVR", "0x9632"),
    ("GL_FRAMEBUFFER_INCOMPLETE_VIEW_TARGETS_OVR", "0x9633"),
    ("GL_COMPRESSED_ALPHA", "0x84E9"),
    ("GL_COMPRESSED_LUMINANCE", "0x84EA"),
    ("GL_COMPRESSED_LUMINANCE_ALPHA", "0x84EB"),
    ("GL_COMPRESSED_INTENSITY", "0x84EC"),
    ("GL_COMPRESSED_RGB_S3TC_DXT1_EXT", "0x83F0"),
    ("GL_COMPRESSED_RGBA_S3TC_DXT1_EXT", "0x83F1"),
    ("GL_COMPRESSED_RGBA_S3TC_DXT3_EXT", "0x83F2"),
    ("GL_COMPRESSED_RGBA_S3TC_DXT5_EXT", "0x83F3"),
    ("GL_COMPRESSED_RGBA_ASTC_4x4_KHR", "0x93B0"),
    ("GL_COMPRESSED_RGBA_ASTC_5x4_KHR", "0x93B1"),
    ("GL_COMPRESSED_RGBA_ASTC_5x5_KHR", "0x93B2"),
    ("GL_COMPRESSED_RGBA_ASTC_6x5_KHR", "0x93B3"),
    ("GL_COMPRESSED_RGBA_ASTC_6x6_KHR", "0x93B4"),
    ("GL_COMPRESSED_RGBA_ASTC_8x5_KHR", "0x93B5"),
    ("GL_COMPRESSED_RGBA_ASTC_8x6_KHR", "0x93B6"),
    ("GL_COMPRESSED_RGBA_ASTC_8x8_KHR", "0x93B7"),
    ("GL_COMPRESSED_RGBA_ASTC_10x5_KHR", "0x93B8"),
    ("GL_COMPRESSED_RGBA_ASTC_10x6_KHR", "0x93B9"),
    ("GL_COMPRESSED_RGBA_ASTC_10x8_KHR", "0x93BA"),
    ("GL_COMPRESSED_RGBA_ASTC_10x10_KHR", "0x93BB"),
    ("GL_COMPRESSED_RGBA_ASTC_12x10_KHR", "0x93BC"),
    ("GL_COMPRESSED_RGBA_ASTC_12x12_KHR", "0x93BD"),
    ("GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4_KHR", "0x93D0"),
    ("GL_COMPRESSED_SRGB8_ALPHA8_ASTC_5x4_KHR", "0x93D1"),
    ("GL_COMPRESSED_SRGB8_ALPHA8_ASTC_5x5_KHR", "0x93D2"),
    ("GL_COMPRESSED_SRGB8_ALPHA8_ASTC_6x5_KHR", "0x93D3"),
    ("GL_COMPRESSED_SRGB8_ALPHA8_ASTC_6x6_KHR", "0x93D4"),
    ("GL_COMPRESSED_SRGB8_ALPHA8_ASTC_8x5_KHR", "0x93D5"),
    ("GL_COMPRESSED_SRGB8_ALPHA8_ASTC_8x6_KHR", "0x93D6"),
    ("GL_COMPRESSED_SRGB8_ALPHA8_ASTC_8x8_KHR", "0x93D7"),
    ("GL_COMPRESSED_SRGB8_ALPHA8_ASTC_10x5_KHR", "0x93D8"),
    ("GL_COMPRESSED_SRGB8_ALPHA8_ASTC_10x6_KHR", "0x93D9"),
    ("GL_COMPRESSED_SRGB8_ALPHA8_ASTC_10x8_KHR", "0x93DA"),
    ("GL_COMPRESSED_SRGB8_ALPHA8_ASTC_10x10_KHR", "0x93DB"),
    ("GL_COMPRESSED_SRGB8_ALPHA8_ASTC_12x10_KHR", "0x93DC"),
    ("GL_COMPRESSED_SRGB8_ALPHA8_ASTC_12x12_KHR", "0x93DD"),
    ("GL_BLEND_ADVANCED_COHERENT_KHR", "0x9285"),
    ("GL_MULTIPLY_KHR", "0x9294"),
    ("GL_SCREEN_KHR", "0x9295"),
    ("GL_OVERLAY_KHR", "0x9296"),
    ("GL_DARKEN_KHR", "0x9297"),
    ("GL_LIGHTEN_KHR", "0x9298"),
    ("GL_COLORDODGE_KHR", "0x9299"),
    ("GL_COLORBURN_KHR", "0x929A"),
    ("GL_HARDLIGHT_KHR", "0x929B"),
    ("GL_SOFTLIGHT_KHR", "0x929C"),
    ("GL_DIFFERENCE_KHR", "0x929E"),
    ("GL_EXCLUSION_KHR", "0x92A0"),
    ("GL_HSL_HUE_KHR", "0x92AD"),
    ("GL_HSL_SATURATION_KHR", "0x92AE"),
    ("GL_HSL_COLOR_KHR", "0x92AF"),
    ("GL_HSL_LUMINOSITY_KHR", "0x92B0"),
    ("GL_INT64_ARB", "0x140E"),
    ("GL_UNSIGNED_INT64_ARB", "0x140F"),
    ("GL_INT64_VEC2_ARB", "0x8FE9"),
    ("GL_INT64_VEC3_ARB", "0x8FEA"),
    ("GL_INT64_VEC4_ARB", "0x8FEB"),
    ("GL_UNSIGNED_INT64_VEC2_ARB", "0x8FF5"),
    ("GL_UNSIGNED_INT64_VEC3_ARB", "0x8FF6"),
    ("GL_UNSIGNED_INT64_VEC4_ARB", "0x8FF7"),
    # GL_EXT_mesh_shader: the task and mesh stages, their limits, queries and
    # pipeline bits. Defined in the generated headers; whether the stages can
    # be used is decided at run time (GLCapabilities::meshShaderStagesAvailable).
    ("GL_MESH_SHADER_EXT", "0x9559"),
    ("GL_TASK_SHADER_EXT", "0x955A"),
    ("GL_MAX_MESH_UNIFORM_BLOCKS_EXT", "0x8E60"),
    ("GL_MAX_MESH_TEXTURE_IMAGE_UNITS_EXT", "0x8E61"),
    ("GL_MAX_MESH_IMAGE_UNIFORMS_EXT", "0x8E62"),
    ("GL_MAX_MESH_UNIFORM_COMPONENTS_EXT", "0x8E63"),
    ("GL_MAX_MESH_ATOMIC_COUNTER_BUFFERS_EXT", "0x8E64"),
    ("GL_MAX_MESH_ATOMIC_COUNTERS_EXT", "0x8E65"),
    ("GL_MAX_MESH_SHADER_STORAGE_BLOCKS_EXT", "0x8E66"),
    ("GL_MAX_COMBINED_MESH_UNIFORM_COMPONENTS_EXT", "0x8E67"),
    ("GL_MAX_TASK_UNIFORM_BLOCKS_EXT", "0x8E68"),
    ("GL_MAX_TASK_TEXTURE_IMAGE_UNITS_EXT", "0x8E69"),
    ("GL_MAX_TASK_IMAGE_UNIFORMS_EXT", "0x8E6A"),
    ("GL_MAX_TASK_UNIFORM_COMPONENTS_EXT", "0x8E6B"),
    ("GL_MAX_TASK_ATOMIC_COUNTER_BUFFERS_EXT", "0x8E6C"),
    ("GL_MAX_TASK_ATOMIC_COUNTERS_EXT", "0x8E6D"),
    ("GL_MAX_TASK_SHADER_STORAGE_BLOCKS_EXT", "0x8E6E"),
    ("GL_MAX_COMBINED_TASK_UNIFORM_COMPONENTS_EXT", "0x8E6F"),
    ("GL_MAX_TASK_WORK_GROUP_TOTAL_COUNT_EXT", "0x9740"),
    ("GL_MAX_MESH_WORK_GROUP_TOTAL_COUNT_EXT", "0x9741"),
    ("GL_MAX_MESH_WORK_GROUP_INVOCATIONS_EXT", "0x9757"),
    ("GL_MAX_TASK_WORK_GROUP_INVOCATIONS_EXT", "0x9759"),
    ("GL_MAX_TASK_PAYLOAD_SIZE_EXT", "0x9742"),
    ("GL_MAX_TASK_SHARED_MEMORY_SIZE_EXT", "0x9743"),
    ("GL_MAX_MESH_SHARED_MEMORY_SIZE_EXT", "0x9744"),
    ("GL_MAX_TASK_PAYLOAD_AND_SHARED_MEMORY_SIZE_EXT", "0x9745"),
    ("GL_MAX_MESH_PAYLOAD_AND_SHARED_MEMORY_SIZE_EXT", "0x9746"),
    ("GL_MAX_MESH_OUTPUT_MEMORY_SIZE_EXT", "0x9747"),
    ("GL_MAX_MESH_PAYLOAD_AND_OUTPUT_MEMORY_SIZE_EXT", "0x9748"),
    ("GL_MAX_MESH_OUTPUT_VERTICES_EXT", "0x9538"),
    ("GL_MAX_MESH_OUTPUT_PRIMITIVES_EXT", "0x9756"),
    ("GL_MAX_MESH_OUTPUT_COMPONENTS_EXT", "0x9749"),
    ("GL_MAX_MESH_OUTPUT_LAYERS_EXT", "0x974A"),
    ("GL_MAX_MESH_MULTIVIEW_VIEW_COUNT_EXT", "0x9557"),
    ("GL_MESH_OUTPUT_PER_VERTEX_GRANULARITY_EXT", "0x92DF"),
    ("GL_MESH_OUTPUT_PER_PRIMITIVE_GRANULARITY_EXT", "0x9543"),
    ("GL_MAX_PREFERRED_TASK_WORK_GROUP_INVOCATIONS_EXT", "0x974B"),
    ("GL_MAX_PREFERRED_MESH_WORK_GROUP_INVOCATIONS_EXT", "0x974C"),
    ("GL_MESH_PREFERS_LOCAL_INVOCATION_VERTEX_OUTPUT_EXT", "0x974D"),
    ("GL_MESH_PREFERS_LOCAL_INVOCATION_PRIMITIVE_OUTPUT_EXT", "0x974E"),
    ("GL_MESH_PREFERS_COMPACT_VERTEX_OUTPUT_EXT", "0x974F"),
    ("GL_MESH_PREFERS_COMPACT_PRIMITIVE_OUTPUT_EXT", "0x9750"),
    ("GL_MAX_TASK_WORK_GROUP_COUNT_EXT", "0x9751"),
    ("GL_MAX_MESH_WORK_GROUP_COUNT_EXT", "0x9752"),
    ("GL_MAX_MESH_WORK_GROUP_SIZE_EXT", "0x9758"),
    ("GL_MAX_TASK_WORK_GROUP_SIZE_EXT", "0x975A"),
    ("GL_MESH_WORK_GROUP_SIZE_EXT", "0x953E"),
    ("GL_TASK_WORK_GROUP_SIZE_EXT", "0x953F"),
    ("GL_MESH_VERTICES_OUT_EXT", "0x9579"),
    ("GL_MESH_PRIMITIVES_OUT_EXT", "0x957A"),
    ("GL_MESH_OUTPUT_TYPE_EXT", "0x957B"),
    ("GL_UNIFORM_BLOCK_REFERENCED_BY_MESH_SHADER_EXT", "0x959C"),
    ("GL_UNIFORM_BLOCK_REFERENCED_BY_TASK_SHADER_EXT", "0x959D"),
    ("GL_REFERENCED_BY_MESH_SHADER_EXT", "0x95A0"),
    ("GL_REFERENCED_BY_TASK_SHADER_EXT", "0x95A1"),
    ("GL_TASK_SHADER_INVOCATIONS_EXT", "0x9753"),
    ("GL_MESH_SHADER_INVOCATIONS_EXT", "0x9754"),
    ("GL_MESH_PRIMITIVES_GENERATED_EXT", "0x9755"),
    ("GL_MESH_SHADER_BIT_EXT", "0x00000040"),
    ("GL_TASK_SHADER_BIT_EXT", "0x00000080"),
    ("GL_MESH_SUBROUTINE_EXT", "0x957C"),
    ("GL_TASK_SUBROUTINE_EXT", "0x957D"),
    ("GL_MESH_SUBROUTINE_UNIFORM_EXT", "0x957E"),
    ("GL_TASK_SUBROUTINE_UNIFORM_EXT", "0x957F"),
    ("GL_ATOMIC_COUNTER_BUFFER_REFERENCED_BY_MESH_SHADER_EXT", "0x959E"),
    ("GL_ATOMIC_COUNTER_BUFFER_REFERENCED_BY_TASK_SHADER_EXT", "0x959F"),
    # GL_EXT_vertex_array: the count of each array (its New State); the
    # extension's other tokens are the core values of the same numbers.
    ("GL_VERTEX_ARRAY_COUNT_EXT", "0x807D"),
    ("GL_NORMAL_ARRAY_COUNT_EXT", "0x8080"),
    ("GL_COLOR_ARRAY_COUNT_EXT", "0x8084"),
    ("GL_INDEX_ARRAY_COUNT_EXT", "0x8087"),
    ("GL_TEXTURE_COORD_ARRAY_COUNT_EXT", "0x808B"),
    ("GL_EDGE_FLAG_ARRAY_COUNT_EXT", "0x808D"),
    # GL_ATI_envmap_bumpmap: the bump map's rotation and its queries, the
    # DUDV formats, the BUMP_ENVMAP_ATI combiner function and the bump
    # target of a texture environment.
    ("GL_BUMP_ROT_MATRIX_ATI", "0x8775"),
    ("GL_BUMP_ROT_MATRIX_SIZE_ATI", "0x8776"),
    ("GL_BUMP_NUM_TEX_UNITS_ATI", "0x8777"),
    ("GL_BUMP_TEX_UNITS_ATI", "0x8778"),
    ("GL_DUDV_ATI", "0x8779"),
    ("GL_DU8DV8_ATI", "0x877A"),
    ("GL_BUMP_ENVMAP_ATI", "0x877B"),
    ("GL_BUMP_TARGET_ATI", "0x877C"),
    # GL_ATI_fragment_shader: its enable, registers, constants, instructions,
    # the secondary colour interpolator, the queries the text keeps for
    # compatibility, the coordinate swizzles and the destination and argument
    # modifier bits (the registry's block, REG_n_ATI and CON_n_ATI to n = 31).
    ("GL_FRAGMENT_SHADER_ATI", "0x8920"),
    *[(f"GL_REG_{n}_ATI", f"0x{0x8921 + n:04X}") for n in range(32)],
    *[(f"GL_CON_{n}_ATI", f"0x{0x8941 + n:04X}") for n in range(32)],
    ("GL_MOV_ATI", "0x8961"),
    ("GL_ADD_ATI", "0x8963"),
    ("GL_MUL_ATI", "0x8964"),
    ("GL_SUB_ATI", "0x8965"),
    ("GL_DOT3_ATI", "0x8966"),
    ("GL_DOT4_ATI", "0x8967"),
    ("GL_MAD_ATI", "0x8968"),
    ("GL_LERP_ATI", "0x8969"),
    ("GL_CND_ATI", "0x896A"),
    ("GL_CND0_ATI", "0x896B"),
    ("GL_DOT2_ADD_ATI", "0x896C"),
    ("GL_SECONDARY_INTERPOLATOR_ATI", "0x896D"),
    ("GL_NUM_FRAGMENT_REGISTERS_ATI", "0x896E"),
    ("GL_NUM_FRAGMENT_CONSTANTS_ATI", "0x896F"),
    ("GL_NUM_PASSES_ATI", "0x8970"),
    ("GL_NUM_INSTRUCTIONS_PER_PASS_ATI", "0x8971"),
    ("GL_NUM_INSTRUCTIONS_TOTAL_ATI", "0x8972"),
    ("GL_NUM_INPUT_INTERPOLATOR_COMPONENTS_ATI", "0x8973"),
    ("GL_NUM_LOOPBACK_COMPONENTS_ATI", "0x8974"),
    ("GL_COLOR_ALPHA_PAIRING_ATI", "0x8975"),
    ("GL_SWIZZLE_STR_ATI", "0x8976"),
    ("GL_SWIZZLE_STQ_ATI", "0x8977"),
    ("GL_SWIZZLE_STR_DR_ATI", "0x8978"),
    ("GL_SWIZZLE_STQ_DQ_ATI", "0x8979"),
    ("GL_SWIZZLE_STRQ_ATI", "0x897A"),
    ("GL_SWIZZLE_STRQ_DQ_ATI", "0x897B"),
    ("GL_RED_BIT_ATI", "0x00000001"),
    ("GL_GREEN_BIT_ATI", "0x00000002"),
    ("GL_BLUE_BIT_ATI", "0x00000004"),
    ("GL_2X_BIT_ATI", "0x00000001"),
    ("GL_4X_BIT_ATI", "0x00000002"),
    ("GL_8X_BIT_ATI", "0x00000004"),
    ("GL_HALF_BIT_ATI", "0x00000008"),
    ("GL_QUARTER_BIT_ATI", "0x00000010"),
    ("GL_EIGHTH_BIT_ATI", "0x00000020"),
    ("GL_SATURATE_BIT_ATI", "0x00000040"),
    ("GL_COMP_BIT_ATI", "0x00000002"),
    ("GL_NEGATE_BIT_ATI", "0x00000004"),
    ("GL_BIAS_BIT_ATI", "0x00000008"),
    # GL_NV_texture_env_combine4: the COMBINE4_NV texture function and the
    # source and operand of its fourth argument.
    ("GL_COMBINE4_NV", "0x8503"),
    ("GL_SOURCE3_RGB_NV", "0x8583"),
    ("GL_SOURCE3_ALPHA_NV", "0x858B"),
    ("GL_OPERAND3_RGB_NV", "0x8593"),
    ("GL_OPERAND3_ALPHA_NV", "0x859B"),
    # GL_NV_alpha_to_coverage_dither_control: the three modes and the state
    # value.
    ("GL_ALPHA_TO_COVERAGE_DITHER_DEFAULT_NV", "0x934D"),
    ("GL_ALPHA_TO_COVERAGE_DITHER_ENABLE_NV", "0x934E"),
    ("GL_ALPHA_TO_COVERAGE_DITHER_DISABLE_NV", "0x934F"),
    ("GL_ALPHA_TO_COVERAGE_DITHER_MODE_NV", "0x92BF"),
    # GL_ARB_sample_locations: the queries of the sample location grid and
    # table, the programmable location of GetMultisamplefv (SAMPLE_LOCATION_ARB
    # is SAMPLE_POSITION) and the two framebuffer parameters.
    ("GL_SAMPLE_LOCATION_SUBPIXEL_BITS_ARB", "0x933D"),
    ("GL_SAMPLE_LOCATION_PIXEL_GRID_WIDTH_ARB", "0x933E"),
    ("GL_SAMPLE_LOCATION_PIXEL_GRID_HEIGHT_ARB", "0x933F"),
    ("GL_PROGRAMMABLE_SAMPLE_LOCATION_TABLE_SIZE_ARB", "0x9340"),
    ("GL_SAMPLE_LOCATION_ARB", "0x8E50"),
    ("GL_PROGRAMMABLE_SAMPLE_LOCATION_ARB", "0x9341"),
    ("GL_FRAMEBUFFER_PROGRAMMABLE_SAMPLE_LOCATIONS_ARB", "0x9342"),
    ("GL_FRAMEBUFFER_SAMPLE_LOCATION_PIXEL_GRID_ARB", "0x9343"),
    # GL_AMD_framebuffer_multisample_advanced: the storage samples of a
    # renderbuffer and the implementation-dependent values.
    ("GL_RENDERBUFFER_STORAGE_SAMPLES_AMD", "0x91B2"),
    ("GL_MAX_COLOR_FRAMEBUFFER_SAMPLES_AMD", "0x91B3"),
    ("GL_MAX_COLOR_FRAMEBUFFER_STORAGE_SAMPLES_AMD", "0x91B4"),
    ("GL_MAX_DEPTH_STENCIL_FRAMEBUFFER_SAMPLES_AMD", "0x91B5"),
    ("GL_NUM_SUPPORTED_MULTISAMPLE_MODES_AMD", "0x91B6"),
    ("GL_SUPPORTED_MULTISAMPLE_MODES_AMD", "0x91B7"),
    # GL_AMD_performance_monitor: the counter information names, the counter
    # types and the result names.
    ("GL_COUNTER_TYPE_AMD", "0x8BC0"),
    ("GL_COUNTER_RANGE_AMD", "0x8BC1"),
    ("GL_UNSIGNED_INT64_AMD", "0x8BC2"),
    ("GL_PERCENTAGE_AMD", "0x8BC3"),
    ("GL_PERFMON_RESULT_AVAILABLE_AMD", "0x8BC4"),
    ("GL_PERFMON_RESULT_SIZE_AMD", "0x8BC5"),
    ("GL_PERFMON_RESULT_AMD", "0x8BC6"),
    # GL_EXT_memory_object and GL_EXT_semaphore: the tiling parameter and
    # queries, the memory object parameters, the device and driver
    # identifiers and the texture layouts of the semaphore commands.
    ("GL_TEXTURE_TILING_EXT", "0x9580"),
    ("GL_DEDICATED_MEMORY_OBJECT_EXT", "0x9581"),
    ("GL_PROTECTED_MEMORY_OBJECT_EXT", "0x959B"),
    ("GL_NUM_TILING_TYPES_EXT", "0x9582"),
    ("GL_TILING_TYPES_EXT", "0x9583"),
    ("GL_OPTIMAL_TILING_EXT", "0x9584"),
    ("GL_LINEAR_TILING_EXT", "0x9585"),
    ("GL_NUM_DEVICE_UUIDS_EXT", "0x9596"),
    ("GL_DEVICE_UUID_EXT", "0x9597"),
    ("GL_DRIVER_UUID_EXT", "0x9598"),
    ("GL_UUID_SIZE_EXT", "16"),
    ("GL_LAYOUT_GENERAL_EXT", "0x958D"),
    ("GL_LAYOUT_COLOR_ATTACHMENT_EXT", "0x958E"),
    ("GL_LAYOUT_DEPTH_STENCIL_ATTACHMENT_EXT", "0x958F"),
    ("GL_LAYOUT_DEPTH_STENCIL_READ_ONLY_EXT", "0x9590"),
    ("GL_LAYOUT_SHADER_READ_ONLY_EXT", "0x9591"),
    ("GL_LAYOUT_TRANSFER_SRC_EXT", "0x9592"),
    ("GL_LAYOUT_TRANSFER_DST_EXT", "0x9593"),
    ("GL_LAYOUT_DEPTH_READ_ONLY_STENCIL_ATTACHMENT_EXT", "0x9530"),
    ("GL_LAYOUT_DEPTH_ATTACHMENT_STENCIL_READ_ONLY_EXT", "0x9531"),
    # GL_EXT_window_rectangles: the two modes, the indexed box and the
    # three state values.
    ("GL_INCLUSIVE_EXT", "0x8F10"),
    ("GL_EXCLUSIVE_EXT", "0x8F11"),
    ("GL_WINDOW_RECTANGLE_EXT", "0x8F12"),
    ("GL_WINDOW_RECTANGLE_MODE_EXT", "0x8F13"),
    ("GL_MAX_WINDOW_RECTANGLES_EXT", "0x8F14"),
    ("GL_NUM_WINDOW_RECTANGLES_EXT", "0x8F15"),
    # GL_NV_viewport_swizzle: the eight swizzle values and the four
    # components of a viewport's swizzle.
    ("GL_VIEWPORT_SWIZZLE_POSITIVE_X_NV", "0x9350"),
    ("GL_VIEWPORT_SWIZZLE_NEGATIVE_X_NV", "0x9351"),
    ("GL_VIEWPORT_SWIZZLE_POSITIVE_Y_NV", "0x9352"),
    ("GL_VIEWPORT_SWIZZLE_NEGATIVE_Y_NV", "0x9353"),
    ("GL_VIEWPORT_SWIZZLE_POSITIVE_Z_NV", "0x9354"),
    ("GL_VIEWPORT_SWIZZLE_NEGATIVE_Z_NV", "0x9355"),
    ("GL_VIEWPORT_SWIZZLE_POSITIVE_W_NV", "0x9356"),
    ("GL_VIEWPORT_SWIZZLE_NEGATIVE_W_NV", "0x9357"),
    ("GL_VIEWPORT_SWIZZLE_X_NV", "0x9358"),
    ("GL_VIEWPORT_SWIZZLE_Y_NV", "0x9359"),
    ("GL_VIEWPORT_SWIZZLE_Z_NV", "0x935A"),
    ("GL_VIEWPORT_SWIZZLE_W_NV", "0x935B"),
    # GL_NV_fill_rectangle: the polygon mode that fills each triangle's
    # window-aligned bounding box.
    ("GL_FILL_RECTANGLE_NV", "0x933C"),
    # GL_EXT_depth_bounds_test: the test's enable and its bounds.
    ("GL_DEPTH_BOUNDS_TEST_EXT", "0x8890"),
    ("GL_DEPTH_BOUNDS_EXT", "0x8891"),
]

# Fixed-function entry points whose silent-stub bodies in
# gl_fixed_function.gen.cpp must be SUPPRESSED so a hand-written file
# elsewhere in the runtime can provide the real `extern "C" APIENTRY`
# definition. Names listed here:
#   - Are still discovered by parse_registry() and stay in the
#     fixed_function command list (so they appear in the proc address
#     table emitted by generate_proc_address_cpp() and in the manifest).
#   - Get a forward declaration in gl_procaddress.gen.cpp like every
#     other fixed-function entry — at link time the declaration resolves
#     to the hand-written symbol instead of a generated stub.
#   - Are skipped from generate_fixed_function_cpp() body emission so
#     the linker doesn't see a duplicate definition.
#
# This is the same pattern as EXTRA_ALIASES — codegen escape hatch for
# entry points that need real behavior but where rewriting the entire
# 1.x compat-profile bag of tricks isn't worth it. The compat-shader
# rewriter (src/shader/CompatShaderRewrite.h) needs the matrix family
# to actually produce real values that flow into the synthesized
# `appgl_*` uniforms at draw time, so the matrix stack entry points
# go here. Everything else stays on the silent-stub path.
#
# Hand-written definitions live in src/runtime/AppGLMatrixOverrides.cpp and
# src/runtime/AppGLImmediateMode.cpp. The matrix-stack entries route into
# the per-context `MatrixStateMirror`; the immediate-mode geometry entries
# (glBegin/glVertex*/glColor*/glTexCoord*/glMultiTexCoord*/glEnd) land in
# a capture state on `GLContext` and drain into `MetalFrameGraph::
# encodeImmediateModeDraw` from `glEnd`. Both families must stay in
# `MANUAL_FIXED_FUNCTION_OVERRIDES` so the codegen does NOT emit a
# no-op `recordFixedFunctionStub` body that would collide at link time
# with the hand-written real definitions.
MANUAL_FIXED_FUNCTION_OVERRIDES = {
    # Matrix stack (routed to MatrixStateMirror).
    "glMatrixMode",
    "glLoadIdentity",
    "glLoadMatrixf",
    "glLoadMatrixd",
    "glLoadTransposeMatrixf",
    "glLoadTransposeMatrixd",
    "glMultMatrixf",
    "glMultMatrixd",
    "glMultTransposeMatrixf",
    "glMultTransposeMatrixd",
    "glPushMatrix",
    "glPopMatrix",
    "glTranslatef",
    "glTranslated",
    "glRotatef",
    "glRotated",
    "glScalef",
    "glScaled",
    "glOrtho",
    "glFrustum",
    # Phase 8X Group 4d follow-up¹⁷ — immediate-mode geometry capture
    # for Chobby / Chili widget chrome. Routes into
    # GLContext::{beginImmediate, immediateVertex, immediateColor,
    # immediateTexCoord, endImmediate} and drains into
    # MetalFrameGraph::encodeImmediateModeDraw on glEnd. glLightModel*
    # is silently accepted as a no-op — BAR Chobby sets
    # GL_LIGHT_MODEL_TWO_SIDE during its compat init step but nothing
    # downstream actually reads it.
    "glBegin",
    "glEnd",
    # Display-list lifecycle and replay are routed through a bounded
    # GLContext command recorder so Piglit GL 1.1 display-list smoke
    # tests exercise real clear/immediate-mode replay instead of the
    # generic silent stubs.
    "glNewList",
    "glEndList",
    "glCallList",
    "glCallLists",
    "glDeleteLists",
    "glGenLists",
    "glIsList",
    "glListBase",
    # glRect* expands to an immediate-mode quad, but in display lists it
    # must replay as an atomic draw command so it can raise
    # INVALID_OPERATION without leaking vertices when called inside a
    # surrounding glBegin/glEnd.
    "glRectd",
    "glRectdv",
    "glRectf",
    "glRectfv",
    "glRecti",
    "glRectiv",
    "glRects",
    "glRectsv",
    "glShadeModel",
    "glPushAttrib",
    "glPopAttrib",
    # The client attribute stack saves and restores the client vertex
    # arrays and the pixel-store state in the context.
    "glPushClientAttrib",
    "glPopClientAttrib",
    # Compat alpha-test state is real under AppGLCompatFeature::AlphaTest
    # admission and feeds fragment-discard synthesis.
    "glAlphaFunc",
    "glVertexPointer",
    "glColorPointer",
    "glSecondaryColorPointer",
    "glTexCoordPointer",
    "glNormalPointer",
    "glIndexPointer",
    "glFogCoordPointer",
    "glClientActiveTexture",
    "glEnableClientState",
    "glDisableClientState",
    "glRasterPos2d",
    "glRasterPos2dv",
    "glRasterPos2f",
    "glRasterPos2fv",
    "glRasterPos2i",
    "glRasterPos2iv",
    "glRasterPos2s",
    "glRasterPos2sv",
    "glRasterPos3d",
    "glRasterPos3dv",
    "glRasterPos3f",
    "glRasterPos3fv",
    "glRasterPos3i",
    "glRasterPos3iv",
    "glRasterPos3s",
    "glRasterPos3sv",
    "glRasterPos4d",
    "glRasterPos4dv",
    "glRasterPos4f",
    "glRasterPos4fv",
    "glRasterPos4i",
    "glRasterPos4iv",
    "glRasterPos4s",
    "glRasterPos4sv",
    "glWindowPos2i",
    "glWindowPos2iv",
    "glWindowPos2f",
    "glWindowPos2fv",
    "glWindowPos2d",
    "glWindowPos2dv",
    "glWindowPos2s",
    "glWindowPos2sv",
    "glWindowPos3f",
    "glWindowPos3fv",
    "glWindowPos3d",
    "glWindowPos3dv",
    "glWindowPos3i",
    "glWindowPos3iv",
    "glWindowPos3s",
    "glWindowPos3sv",
    "glBitmap",
    "glCopyPixels",
    "glClearAccum",
    "glAccum",
    "glDrawPixels",
    "glPixelZoom",
    "glPixelMapfv",
    "glPixelMapuiv",
    "glPixelMapusv",
    "glGetPixelMapfv",
    "glGetPixelMapuiv",
    "glGetPixelMapusv",
    "glGetnPixelMapfv",
    "glGetnPixelMapuiv",
    "glGetnPixelMapusv",
    "glPixelTransferf",
    "glPixelTransferi",
    "glClipPlane",
    "glLineStipple",
    "glPolygonStipple",
    "glGetPolygonStipple",
    "glGetnPolygonStipple",
    "glColorMaterial",
    "glMaterialf",
    "glMaterialfv",
    "glMateriali",
    "glMaterialiv",
    "glGetMaterialfv",
    "glGetMaterialiv",
    "glFogf",
    "glFogfv",
    "glFogi",
    "glFogiv",
    "glLightf",
    "glLightfv",
    "glLighti",
    "glLightiv",
    "glNormal3b",
    "glNormal3bv",
    "glNormal3d",
    "glNormal3dv",
    "glNormal3f",
    "glNormal3fv",
    "glNormal3i",
    "glNormal3iv",
    "glNormal3s",
    "glNormal3sv",
    "glTexEnvf",
    "glTexEnvfv",
    "glTexEnvi",
    "glTexEnviv",
    "glGetTexEnvfv",
    "glGetTexEnviv",
    "glTexGend",
    "glTexGendv",
    "glTexGenf",
    "glTexGenfv",
    "glTexGeni",
    "glTexGeniv",
    "glGetTexGendv",
    "glGetTexGenfv",
    "glGetTexGeniv",
    "glSelectBuffer",
    "glRenderMode",
    "glInitNames",
    "glPushName",
    "glPopName",
    "glLoadName",
    # Feedback mode (GL 4.6 compatibility section 21.3): FeedbackBuffer and
    # PassThrough are defined in src/runtime/AppGLImmediateMode.cpp.
    "glFeedbackBuffer",
    "glPassThrough",
    "glVertex2d",
    "glVertex2dv",
    "glVertex2f",
    "glVertex2fv",
    "glVertex2i",
    "glVertex2iv",
    "glVertex2s",
    "glVertex2sv",
    "glVertex3d",
    "glVertex3dv",
    "glVertex3f",
    "glVertex3fv",
    "glVertex3i",
    "glVertex3iv",
    "glVertex3s",
    "glVertex3sv",
    "glVertex4d",
    "glVertex4dv",
    "glVertex4f",
    "glVertex4fv",
    "glVertex4i",
    "glVertex4iv",
    "glVertex4s",
    "glVertex4sv",
    "glColor3f",
    "glColor3fv",
    "glColor4f",
    "glColor4fv",
    "glSecondaryColor3f",
    "glSecondaryColor3fv",
    "glColor3ub",
    "glColor3ubv",
    "glColor4ub",
    "glColor4ubv",
    # The Color commands with byte, short, int, unsigned short, unsigned int
    # and double components convert their values (GL 4.6 compatibility
    # section 12.2: equations 2.1 and 2.2 for the integer forms) and set the
    # current color through glColor4f's path; the definitions live in
    # src/runtime/AppGLImmediateMode.cpp.
    "glColor3b",
    "glColor3bv",
    "glColor3d",
    "glColor3dv",
    "glColor3i",
    "glColor3iv",
    "glColor3s",
    "glColor3sv",
    "glColor3ui",
    "glColor3uiv",
    "glColor3us",
    "glColor3usv",
    "glColor4b",
    "glColor4bv",
    "glColor4d",
    "glColor4dv",
    "glColor4i",
    "glColor4iv",
    "glColor4s",
    "glColor4sv",
    "glColor4ui",
    "glColor4uiv",
    "glColor4us",
    "glColor4usv",
    # The FogCoord commands set the current fog coordinate (GL 4.6
    # compatibility section 10.2.2), between Begin and End and in display
    # lists as the other current values; the definitions live in
    # src/runtime/AppGLImmediateMode.cpp.
    "glFogCoordd",
    "glFogCoorddv",
    "glFogCoordf",
    "glFogCoordfv",
    "glTexCoord1f",
    "glTexCoord1fv",
    "glTexCoord2f",
    "glTexCoord2fv",
    "glTexCoord3f",
    "glTexCoord3fv",
    "glTexCoord4f",
    "glTexCoord4fv",
    "glMultiTexCoord1f",
    "glMultiTexCoord1fv",
    "glMultiTexCoord2f",
    "glMultiTexCoord2fv",
    "glMultiTexCoord3f",
    "glMultiTexCoord3fv",
    "glMultiTexCoord4f",
    "glMultiTexCoord4fv",
    # The TexCoord and MultiTexCoord commands with short, int and double
    # components set the current texture coordinates through the float
    # path (GL 4.6 compatibility section 10.2.2), their integer values
    # converted to floating point directly; the definitions live in
    # src/runtime/AppGLImmediateMode.cpp.
    "glTexCoord1d",
    "glTexCoord1dv",
    "glTexCoord1i",
    "glTexCoord1iv",
    "glTexCoord1s",
    "glTexCoord1sv",
    "glTexCoord2d",
    "glTexCoord2dv",
    "glTexCoord2i",
    "glTexCoord2iv",
    "glTexCoord2s",
    "glTexCoord2sv",
    "glTexCoord3d",
    "glTexCoord3dv",
    "glTexCoord3i",
    "glTexCoord3iv",
    "glTexCoord3s",
    "glTexCoord3sv",
    "glTexCoord4d",
    "glTexCoord4dv",
    "glTexCoord4i",
    "glTexCoord4iv",
    "glTexCoord4s",
    "glTexCoord4sv",
    "glMultiTexCoord1d",
    "glMultiTexCoord1dv",
    "glMultiTexCoord1i",
    "glMultiTexCoord1iv",
    "glMultiTexCoord1s",
    "glMultiTexCoord1sv",
    "glMultiTexCoord2d",
    "glMultiTexCoord2dv",
    "glMultiTexCoord2i",
    "glMultiTexCoord2iv",
    "glMultiTexCoord2s",
    "glMultiTexCoord2sv",
    "glMultiTexCoord3d",
    "glMultiTexCoord3dv",
    "glMultiTexCoord3i",
    "glMultiTexCoord3iv",
    "glMultiTexCoord3s",
    "glMultiTexCoord3sv",
    "glMultiTexCoord4d",
    "glMultiTexCoord4dv",
    "glMultiTexCoord4i",
    "glMultiTexCoord4iv",
    "glMultiTexCoord4s",
    "glMultiTexCoord4sv",
    "glLightModelf",
    "glLightModelfv",
    "glLightModeli",
    "glLightModeliv",
    # Packed 2_10_10_10_REV immediates (ARB_vertex_type_2_10_10_10_rev,
    # compatibility profile). Each unpacks its word and forwards to the
    # matching float command above; the definitions live in
    # src/runtime/AppGLImmediateMode.cpp.
    "glVertexP2ui",
    "glVertexP2uiv",
    "glVertexP3ui",
    "glVertexP3uiv",
    "glVertexP4ui",
    "glVertexP4uiv",
    "glTexCoordP1ui",
    "glTexCoordP1uiv",
    "glTexCoordP2ui",
    "glTexCoordP2uiv",
    "glTexCoordP3ui",
    "glTexCoordP3uiv",
    "glTexCoordP4ui",
    "glTexCoordP4uiv",
    "glMultiTexCoordP1ui",
    "glMultiTexCoordP1uiv",
    "glMultiTexCoordP2ui",
    "glMultiTexCoordP2uiv",
    "glMultiTexCoordP3ui",
    "glMultiTexCoordP3uiv",
    "glMultiTexCoordP4ui",
    "glMultiTexCoordP4uiv",
    "glNormalP3ui",
    "glNormalP3uiv",
    "glColorP3ui",
    "glColorP3uiv",
    "glColorP4ui",
    "glColorP4uiv",
    "glSecondaryColorP3ui",
    "glSecondaryColorP3uiv",
    # Edge flags. Polygon-mode GL_LINE decomposition in
    # GLContextImmediate.inc.mm needs the per-vertex boundary bit to
    # decide which polygon edges become lines; a silent stub drew every
    # edge, which is what `spec@!opengl 1.0@gl-1.0-edgeflag` measures.
    "glEdgeFlag",
    "glEdgeFlagv",
    "glEdgeFlagPointer",
    # ArrayElement transfers the element of every enabled array as the
    # immediate commands would (GL 4.6 compatibility section 10.7.4);
    # the definition lives in src/runtime/AppGLImmediateMode.cpp.
    "glArrayElement",
}

IMPLEMENTED_FUNCTIONS = {
    "glClearColor": {
        "state": "Smoke-tested",
        "firstPassingTestId": "bootstrap.clear-loop",
        "notes": "Animated clear loop drives the Metal-backed default framebuffer.",
    },
    "glClear": {
        "state": "Smoke-tested",
        "firstPassingTestId": "bootstrap.clear-loop",
        "notes": "Bootstrap clear path encodes a Metal render pass and presents it.",
    },
    "glViewport": {
        "state": "Smoke-tested",
        "firstPassingTestId": "bootstrap.clear-loop",
        "notes": "Viewport updates drive the drawable size.",
    },
    "glFlush": {
        "state": "Smoke-tested",
        "firstPassingTestId": "bootstrap.clear-loop",
        "notes": "Bootstrap flush presents the pending default framebuffer work.",
    },
    "glGetString": {
        "state": "Smoke-tested",
        "firstPassingTestId": "bootstrap.clear-loop",
        "notes": "AppGL reports conservative bootstrap identity strings.",
    },
    "glGetError": {
        "state": "Smoke-tested",
        "firstPassingTestId": "bootstrap.clear-loop",
        "notes": "Bootstrap runtime maintains a per-context error FIFO.",
    },
    "glDebugMessageCallback": {
        "state": "Smoke-tested",
        "firstPassingTestId": "bootstrap.clear-loop",
        "notes": "Bootstrap debug callback receives unsupported-entry-point diagnostics.",
    },
}

FEATURE_ENUM_RE = re.compile(r"^GL_VERSION_(\d+)_(\d+)$")
HEADER_TYPE_SPLIT_RE = re.compile(r"^#ifndef GL_VERSION_1_0$")
XML_PROTO_NAME_RE = re.compile(r"<name>([^<]+)</name>")
IDENTIFIER_RE = re.compile(r"[A-Za-z_][A-Za-z0-9_]*$")


def generate_glslang_known_extensions_header() -> str:
    """The extension names the vendored glslang front end REGISTERS (Versions.cpp
    extensionBehavior[...]), resolved to their string values through Versions.h. This is
    the "known" side of the runtime's unadvertised-extension derivation; a hand list here
    would drift the first time the fork changed."""
    versions_h = (GLSLANG_MI_DIR / "Versions.h").read_text()
    versions_cpp = (GLSLANG_MI_DIR / "Versions.cpp").read_text()
    constants = dict(re.findall(r'const char\* const (E_GL_\w+)\s*=\s*"([^"]+)"', versions_h))
    registered = sorted({constants[c] for c in re.findall(r'extensionBehavior\[(E_GL_\w+)\]', versions_cpp) if c in constants})
    if len(registered) < 100:
        raise RuntimeError(f"glslang extension table parse yielded only {len(registered)} names")
    lines = [
        "// Generated by tools/gen_from_registry/generate_from_registry.py -- do not edit.",
        "// Extension names registered by the vendored glslang front end (Versions.cpp).",
        "#pragma once",
        "#include <cstddef>",
        "",
        "namespace appgl {",
        "",
        "inline constexpr const char* const kGlslangKnownExtensions[] = {",
    ]
    lines.extend(f'    "{name}",' for name in registered)
    lines.extend([
        "};",
        f"inline constexpr std::size_t kGlslangKnownExtensionCount = {len(registered)};",
        "",
        "}  // namespace appgl",
        "",
    ])
    return "\n".join(lines)


def normalize_c_decl(text: str) -> str:
    text = text.replace("\n", " ")
    text = re.sub(r"\s+", " ", text).strip()
    text = re.sub(r"\s+\*", " *", text)
    text = re.sub(r"\*\s+", "* ", text)
    text = re.sub(r"\s+\(", "(", text)
    text = re.sub(r"\(\s+", "(", text)
    text = re.sub(r"\s+\)", ")", text)
    text = re.sub(r"\s+,", ",", text)
    text = re.sub(r",\s*", ", ", text)
    return text


def flatten_xml(element: ET.Element) -> str:
    if element.tag == "apientry":
        return "APIENTRY"
    parts: list[str] = []
    if element.text:
        parts.append(element.text)
    for child in element:
        parts.append(flatten_xml(child))
        if child.tail:
            parts.append(child.tail)
    return "".join(parts)


def flatten_xml_without_name(element: ET.Element) -> str:
    parts: list[str] = []
    if element.text:
        parts.append(element.text)
    for child in element:
        if child.tag == "name":
            if child.tail:
                parts.append(child.tail)
            continue
        parts.append(flatten_xml(child))
        if child.tail:
            parts.append(child.tail)
    return "".join(parts)


def feature_version_string(feature_name: str) -> str:
    match = FEATURE_ENUM_RE.match(feature_name)
    if match is None:
        raise RuntimeError(f"Unexpected feature name: {feature_name}")
    return f"{match.group(1)}.{match.group(2)}"


def extract_command_signature(command: ET.Element) -> dict[str, object]:
    proto = command.find("proto")
    if proto is None:
        raise RuntimeError("Command missing <proto> block.")

    name_element = proto.find("name")
    if name_element is None or not name_element.text:
        raise RuntimeError("Command missing <proto><name>.")
    name = name_element.text

    return_type = normalize_c_decl(flatten_xml_without_name(proto))

    params: list[dict[str, str]] = []
    for param in command.findall("param"):
        declaration = normalize_c_decl(flatten_xml(param))
        name_node = param.find("name")
        if name_node is None or not name_node.text:
            raise RuntimeError(f"Command {name} has a param without a name.")
        params.append({"decl": declaration, "name": name_node.text})

    args_decl = "void" if not params else ", ".join(param["decl"] for param in params)
    return {
        "name": name,
        "return_type": return_type,
        "args_decl": args_decl,
        "params": params,
        "pfn": f"PFN{name.upper()}PROC",
    }


def make_manual_command_signature(
    name: str,
    return_type: str,
    args_decl: str,
    introduced_version: str,
) -> dict[str, object]:
    params: list[dict[str, str]] = []
    if args_decl != "void":
        for raw_decl in args_decl.split(","):
            declaration = normalize_c_decl(raw_decl)
            match = IDENTIFIER_RE.search(declaration)
            if match is None:
                raise RuntimeError(f"Manual command {name} has an unparsable argument: {raw_decl}")
            params.append({"decl": declaration, "name": match.group(0)})
    return {
        "name": name,
        "return_type": return_type,
        "args_decl": args_decl,
        "params": params,
        "pfn": f"PFN{name.upper()}PROC",
        "introduced_version": introduced_version,
    }


def parse_registry() -> tuple[
    ET.Element,
    list[dict[str, object]],
    list[dict[str, str]],
    list[str],
    list[dict[str, object]],
    list[dict[str, object]],
]:
    if not XML_PATH.exists():
        raise FileNotFoundError(f"Missing registry XML: {XML_PATH}")

    tree = ET.parse(XML_PATH)
    root = tree.getroot()

    commands_by_name: dict[str, ET.Element] = {}
    for command in root.findall("./commands/command"):
        proto_name = command.findtext("./proto/name")
        if proto_name:
            commands_by_name[proto_name] = command

    enums_by_name: dict[str, str] = {}
    for enum in root.findall(".//enum"):
        name = enum.attrib.get("name")
        value = enum.attrib.get("value")
        if name and value and name not in enums_by_name:
            enums_by_name[name] = value

    ordered_commands: "OrderedDict[str, str]" = OrderedDict()
    ordered_enums: "OrderedDict[str, str]" = OrderedDict()

    # Track every command that was ever required by a feature (with any
    # profile), regardless of whether the core profile later removed it.
    # The set difference against `ordered_commands` yields the compat-only
    # fixed-function entry points (matrix stack, immediate mode, display
    # lists, etc.) that we emit as no-op stubs in Landing C 3e.
    all_feature_commands: set[str] = set()

    for feature_name in SUPPORTED_FEATURES:
        feature = root.find(f"./feature[@api='gl'][@name='{feature_name}']")
        if feature is None:
            raise RuntimeError(f"Missing feature block: {feature_name}")

        for child in feature:
            profile = child.attrib.get("profile")
            if child.tag not in {"require", "remove"}:
                continue

            if child.tag == "require":
                # Track any required command regardless of profile so we
                # can later diff against the core set to find the
                # compat-only fixed-function entry points.
                for command_node in child.findall("command"):
                    all_feature_commands.add(command_node.attrib["name"])

            if profile not in (None, "core"):
                continue

            if child.tag == "require":
                for enum_node in child.findall("enum"):
                    enum_name = enum_node.attrib["name"]
                    if enum_name not in enums_by_name:
                        raise RuntimeError(f"Enum {enum_name} required by {feature_name} missing from registry.")
                    ordered_enums.pop(enum_name, None)
                    ordered_enums[enum_name] = enums_by_name[enum_name]
                for command_node in child.findall("command"):
                    command_name = command_node.attrib["name"]
                    if command_name not in commands_by_name:
                        raise RuntimeError(f"Command {command_name} required by {feature_name} missing from registry.")
                    ordered_commands.pop(command_name, None)
                    ordered_commands[command_name] = feature_name
            else:
                for enum_node in child.findall("enum"):
                    ordered_enums.pop(enum_node.attrib["name"], None)
                for command_node in child.findall("command"):
                    ordered_commands.pop(command_node.attrib["name"], None)

    commands = []
    for name, feature_name in ordered_commands.items():
        signature = extract_command_signature(commands_by_name[name])
        signature["introduced_version"] = feature_version_string(feature_name)
        commands.append(signature)

    command_names = {command["name"] for command in commands}
    for name, return_type, args_decl, introduced_version in EXTRA_EXTENSION_COMMANDS:
        if name in command_names:
            continue
        commands.append(make_manual_command_signature(name, return_type, args_decl, introduced_version))
        command_names.add(name)
    for name, return_type, args_decl, introduced_version, _switch in SWITCHED_EXTENSION_COMMANDS:
        if name in command_names:
            raise RuntimeError(
                f"Switched command {name} is already generated as an ordinary command; "
                f"it would resolve whatever its switch says."
            )
        commands.append(make_manual_command_signature(name, return_type, args_decl, introduced_version))
        command_names.add(name)

    core_names = set(ordered_commands.keys())
    fixed_function_names = all_feature_commands - core_names

    # --- Landing C 3e: aliases forwarding into the core set ---------------
    # Walk every command in the registry; if it declares <alias name="X"/>
    # where X is in the core set and the alias source itself is NOT in core,
    # it's a forwardable alias (glBindBufferARB -> glBindBuffer and so on).
    # We emit the stub with the CORE target's signature under the alias
    # name — C linkage means only the symbol name matters at link time,
    # and external loaders resolve these via appglGetProcAddress and cast
    # the returned function pointer to whatever type they need.
    #
    # Aliases whose target lives in the FIXED-FUNCTION set (e.g.
    # glClientActiveTextureARB → glClientActiveTexture, the entire
    # glMultiTexCoord*ARB family → glMultiTexCoord*) are also emitted as
    # forwarders. The fixed-function target is itself a no-op stub from
    # generate_fixed_function_cpp(), so the alias forwarder ends up as a
    # no-op-via-indirection — but it resolves through appglGetProcAddress
    # to a real function pointer instead of NULL, which is the only
    # contract glad's loader cares about. Without this, hosts that probe
    # the ARB names crash on first call.
    aliases: list[dict[str, object]] = []
    fixed_function_signatures: dict[str, dict[str, object]] = {}

    def lookup_target_signature(target_name: str) -> dict[str, object] | None:
        target_signature = next(
            (c for c in commands if c["name"] == target_name), None
        )
        if target_signature is not None:
            return target_signature
        if target_name in fixed_function_names:
            cached = fixed_function_signatures.get(target_name)
            if cached is None:
                target_command = commands_by_name.get(target_name)
                if target_command is None:
                    return None
                cached = extract_command_signature(target_command)
                fixed_function_signatures[target_name] = cached
            return cached
        return None

    for alias_name, alias_cmd in commands_by_name.items():
        alias_node = alias_cmd.find("alias")
        if alias_node is None:
            continue
        target_name = alias_node.attrib.get("name")
        if target_name is None:
            continue
        if target_name not in core_names and target_name not in fixed_function_names:
            continue
        if alias_name in command_names:
            # The alias spelling already has its own generated dispatch slot
            # (core or explicitly promoted extension command), so emitting a
            # forwarding body would create a duplicate symbol.
            continue
        if alias_name in fixed_function_names:
            # The alias name is itself in the compat-only feature set, so
            # generate_fixed_function_cpp() already emits a no-op stub for
            # it. Avoid colliding by skipping the forwarder.
            continue
        target_signature = lookup_target_signature(target_name)
        if target_signature is None:
            raise RuntimeError(
                f"Alias {alias_name} targets command {target_name} "
                f"but no signature is available in either the core or "
                f"fixed-function tables."
            )
        aliases.append(
            {
                "name": alias_name,
                "target": target_name,
                "target_is_core": target_name in core_names,
                "return_type": target_signature["return_type"],
                "args_decl": target_signature["args_decl"],
                "params": target_signature["params"],
            }
        )

    # Inject EXTRA_ALIASES — registry omissions documented at the top of
    # this file. Each entry must point at a core target; the lookup will
    # error out if the override references a non-existent or fixed-function
    # target (use the regular registry path for fixed-function aliases).
    existing_alias_names = {entry["name"] for entry in aliases}
    for alias_name, target_name in EXTRA_ALIASES:
        if alias_name in core_names:
            continue
        if alias_name in existing_alias_names:
            # Registry has caught up — the override is now redundant. Skip
            # silently rather than failing so this list can stay in place
            # across registry updates.
            continue
        if target_name not in core_names:
            raise RuntimeError(
                f"EXTRA_ALIASES entry {alias_name} -> {target_name} "
                f"references a non-core target. Overrides must point at "
                f"the canonical core symbol."
            )
        target_signature = next(
            (c for c in commands if c["name"] == target_name), None
        )
        if target_signature is None:
            raise RuntimeError(
                f"EXTRA_ALIASES entry {alias_name} -> {target_name} "
                f"references unknown core command."
            )
        aliases.append(
            {
                "name": alias_name,
                "target": target_name,
                "target_is_core": True,
                "return_type": target_signature["return_type"],
                "args_decl": target_signature["args_decl"],
                "params": target_signature["params"],
            }
        )
        existing_alias_names.add(alias_name)

    # Inject SWITCHED_EXTENSION_ALIASES: forwarders like the aliases above,
    # each resolved by appglGetProcAddress only while its switch is on. A
    # name that is already a command, a fixed-function stub or an alias would
    # resolve whatever its switch says, so it is an error here.
    for alias_name, target_name, _extension, switch in SWITCHED_EXTENSION_ALIASES:
        if (alias_name in command_names or alias_name in fixed_function_names
                or alias_name in existing_alias_names):
            raise RuntimeError(
                f"Switched alias {alias_name} is already generated as a "
                f"command, a stub or an alias; it would resolve whatever its "
                f"switch says."
            )
        target_signature = lookup_target_signature(target_name)
        if target_signature is None:
            raise RuntimeError(
                f"Switched alias {alias_name} targets command {target_name} "
                f"but no signature is available in either the core or "
                f"fixed-function tables."
            )
        aliases.append(
            {
                "name": alias_name,
                "target": target_name,
                "target_is_core": target_name in core_names,
                "return_type": target_signature["return_type"],
                "args_decl": target_signature["args_decl"],
                "params": target_signature["params"],
                "switch": switch,
            }
        )
        existing_alias_names.add(alias_name)

    aliases.sort(key=lambda entry: entry["name"])

    # --- Landing C 3e: fixed-function compat-only entry points ------------
    # The compat profile kept a long tail of GL 1.x-era entry points
    # (matrix stack, immediate mode, display lists, fog, lighting, pixel
    # transfer) that core removed. Engines like Recoil/BAR sometimes
    # probe these names during extension detection even though they
    # don't actually drive rendering through them. We emit no-op stubs
    # so appglGetProcAddress returns a valid (if inert) function pointer
    # instead of null, letting extension checks complete cleanly.
    fixed_function: list[dict[str, object]] = []
    for name in sorted(fixed_function_names):
        command = commands_by_name.get(name)
        if command is None:
            raise RuntimeError(
                f"Fixed-function command {name} missing from registry command table."
            )
        signature = extract_command_signature(command)
        fixed_function.append(signature)

    for enum_name, enum_value in EXTRA_EXTENSION_ENUMS:
        ordered_enums.pop(enum_name, None)
        ordered_enums[enum_name] = enum_value

    enums = [{"name": name, "value": value} for name, value in ordered_enums.items()]
    return (
        root,
        commands,
        enums,
        list(ordered_commands.values()),
        aliases,
        fixed_function,
    )


def extract_public_extension_surface(
    root: ET.Element,
) -> tuple[list[dict[str, object]], list[dict[str, str]]]:
    commands_by_name: dict[str, ET.Element] = {}
    for command in root.findall("./commands/command"):
        proto_name = command.findtext("./proto/name")
        if proto_name:
            commands_by_name[proto_name] = command

    enums_by_name: dict[str, str] = {}
    for enum in root.findall(".//enum"):
        name = enum.attrib.get("name")
        value = enum.attrib.get("value")
        if name and value and name not in enums_by_name:
            enums_by_name[name] = value

    extension_commands: "OrderedDict[str, dict[str, object]]" = OrderedDict()
    extension_enums: "OrderedDict[str, str]" = OrderedDict()
    for extension_name in PUBLIC_EXTENSION_FEATURES:
        extension = root.find(f"./extensions/extension[@name='{extension_name}']")
        if extension is None:
            raise RuntimeError(f"Missing public extension block: {extension_name}")
        supported_apis = extension.attrib.get("supported", "").split("|")
        if "gl" not in supported_apis and "glcore" not in supported_apis:
            raise RuntimeError(f"Public extension {extension_name} does not support desktop GL.")
        for requirement in extension.findall("require"):
            api = requirement.attrib.get("api")
            if api not in (None, "gl"):
                continue
            for enum_node in requirement.findall("enum"):
                enum_name = enum_node.attrib["name"]
                enum_value = enums_by_name.get(enum_name)
                if enum_value is None:
                    raise RuntimeError(
                        f"Enum {enum_name} required by {extension_name} missing from registry."
                    )
                extension_enums[enum_name] = enum_value
            for command_node in requirement.findall("command"):
                command_name = command_node.attrib["name"]
                command = commands_by_name.get(command_name)
                if command is None:
                    raise RuntimeError(
                        f"Command {command_name} required by {extension_name} missing from registry."
                    )
                signature = extract_command_signature(command)
                signature["introduced_version"] = extension_name
                extension_commands[command_name] = signature

    return list(extension_commands.values()), [
        {"name": name, "value": value}
        for name, value in extension_enums.items()
    ]


def extract_header_preamble(source_lines: list[str]) -> list[str]:
    preamble: list[str] = []
    for line in source_lines:
        if HEADER_TYPE_SPLIT_RE.match(line):
            break
        normalized = line.rstrip("\n").replace("#include <KHR/khrplatform.h>", '#include "khrplatform.h"')
        preamble.append(normalized)
    if not preamble:
        raise RuntimeError("Unable to extract glcorearb preamble from vendored header.")
    return preamble


def extract_type_block(root: ET.Element) -> list[str]:
    type_lines: list[str] = []
    for type_node in root.findall("./types/type"):
        if type_node.attrib.get("api") not in (None, "gl"):
            continue
        if type_node.attrib.get("name") == "khrplatform":
            type_lines.append('#include "khrplatform.h"')
            continue
        raw = flatten_xml(type_node).strip()
        if not raw:
            continue
        if "#" in raw:
            type_lines.extend(line.rstrip() for line in raw.splitlines() if line.strip())
        else:
            type_lines.append(normalize_c_decl(raw))
    if not type_lines:
        raise RuntimeError("Unable to extract GL type block from registry XML.")
    return type_lines


def generate_public_header(
    preamble: list[str],
    type_block: list[str],
    commands: list[dict[str, object]],
    enums: list[dict[str, str]],
    public_extensions: list[str],
) -> str:
    lines: list[str] = []
    lines.append("/*")
    lines.append(" * Generated by appgl-runtime/tools/gen_from_registry/generate_from_registry.py")
    lines.append(" * Inputs:")
    lines.append(" *   - appgl-runtime/tools/gen_from_registry/khronos/gl.xml")
    lines.append(" *   - appgl-runtime/tools/gen_from_registry/khronos/glcorearb.h")
    lines.append(" *   - appgl-runtime/tools/gen_from_registry/khronos/khrplatform.h")
    lines.append(" */")
    lines.append("")
    lines.extend(preamble)
    lines.append("")
    lines.extend(type_block)
    lines.append("")
    for feature_name in SUPPORTED_FEATURES:
        lines.append(f"#ifndef {feature_name}")
        lines.append(f"#define {feature_name} 1")
        lines.append("#endif")
    for extension_name in public_extensions:
        lines.append(f"#ifndef {extension_name}")
        lines.append(f"#define {extension_name} 1")
        lines.append("#endif")
    lines.append("")
    for enum in enums:
        lines.append(f"#ifndef {enum['name']}")
        lines.append(f"#define {enum['name']} {enum['value']}")
        lines.append("#endif")
    lines.append("")
    for command in commands:
        lines.append(
            f"typedef {command['return_type']} (APIENTRYP {command['pfn']})({command['args_decl']});"
        )
    lines.append("")
    for command in commands:
        lines.append(
            f"GLAPI {command['return_type']} APIENTRY {command['name']}({command['args_decl']});"
        )
    lines.append("")
    lines.append("#ifdef __cplusplus")
    lines.append("}")
    lines.append("#endif")
    lines.append("")
    lines.append("#endif")
    lines.append("")
    return "\n".join(lines)


def generate_enums_header(enums: list[dict[str, str]]) -> str:
    lines = [
        "#pragma once",
        "",
        "// Generated by appgl-runtime/tools/gen_from_registry/generate_from_registry.py",
        "",
    ]
    for enum in enums:
        lines.append(f"#ifndef {enum['name']}")
        lines.append(f"#define {enum['name']} {enum['value']}")
        lines.append("#endif")
    lines.append("")
    return "\n".join(lines)


def classify_subsystem(name: str) -> str:
    def contains_any(*needles: str) -> bool:
        return any(needle in name for needle in needles)

    dsa_prefixes = (
        "glCreateBuffers",
        "glNamedBuffer",
        "glClearNamedBuffer",
        "glMapNamedBuffer",
        "glUnmapNamedBuffer",
        "glFlushMappedNamedBufferRange",
        "glCreateFramebuffers",
        "glNamedFramebuffer",
        "glBlitNamedFramebuffer",
        "glCheckNamedFramebuffer",
        "glClearNamedFramebuffer",
        "glInvalidateNamedFramebuffer",
        "glCreateRenderbuffers",
        "glNamedRenderbuffer",
        "glCreateTextures",
        "glTexture",
        "glCompressedTexture",
        "glCopyTexture",
        "glGenerateTextureMipmap",
        "glBindTextureUnit",
        "glGetTexture",
        "glCreateVertexArrays",
        "glVertexArray",
        "glCreateSamplers",
        "glCreateQueries",
        "glCreateTransformFeedbacks",
    )
    if name.startswith(dsa_prefixes):
        return "direct state access"

    if contains_any("ProgramPipeline") or name == "glBindProgramPipeline":
        return "shaders and programs"

    shader_prefixes = (
        "glAttachShader",
        "glBindAttribLocation",
        "glBindFragDataLocation",
        "glCompileShader",
        "glCreateProgram",
        "glCreateShader",
        "glDeleteProgram",
        "glDeleteShader",
        "glDetachShader",
        "glGetActiveAttrib",
        "glGetActiveSubroutine",
        "glGetActiveSubroutineName",
        "glGetActiveUniform",
        "glGetActiveUniformBlock",
        "glGetActiveUniformName",
        "glGetAttachedShaders",
        "glGetAttribLocation",
        "glGetFragData",
        "glGetProgram",
        "glGetShader",
        "glGetSubroutine",
        "glGetUniform",
        "glGetUniformBlock",
        "glGetUniformIndices",
        "glGetUniformLocation",
        "glGetProgramBinary",
        "glGetProgramInterface",
        "glGetProgramPipeline",
        "glGetProgramResource",
        "glGetProgramStage",
        "glGetShaderPrecisionFormat",
        "glGetShaderSource",
        "glGetSubroutineIndex",
        "glGetSubroutineUniformLocation",
        "glIsProgram",
        "glIsShader",
        "glLinkProgram",
        "glProgramBinary",
        "glProgramParameteri",
        "glProgramUniform",
        "glShaderBinary",
        "glShaderSource",
        "glSpecializeShader",
        "glUniform",
        "glUniformBlockBinding",
        "glUseProgram",
        "glUseProgramStages",
        "glValidateProgram",
        "glCreateProgramPipelines",
        "glBindProgramPipeline",
        "glActiveShaderProgram",
        "glDeleteProgramPipelines",
        "glGenProgramPipelines",
        "glIsProgramPipeline",
        # ARB_shader_objects: the generic object commands take a shader or a
        # program object.
        "glDeleteObjectARB",
        "glGetHandleARB",
        "glGetObjectParameterfvARB",
        "glGetObjectParameterivARB",
        "glGetInfoLogARB",
        "glGetAttachedObjectsARB",
        # GL_ATI_fragment_shader's instructions of a fragment shader.
        "glPassTexCoordATI",
        "glSampleMapATI",
        "glColorFragmentOp",
        "glAlphaFragmentOp",
    )
    if name.startswith(shader_prefixes) or contains_any(
        "Shader",
        "Program",
        "Uniform",
        "Subroutine",
        "FragData",
        "AtomicCounter",
        "AttribLocation",
    ):
        return "shaders and programs"

    framebuffer_prefixes = (
        "glBindFramebuffer",
        "glBindRenderbuffer",
        "glBlitFramebuffer",
        "glCheckFramebufferStatus",
        "glClearBuffer",
        "glDeleteFramebuffers",
        "glDeleteRenderbuffers",
        "glEvaluateDepthValues",
        "glFramebuffer",
        "glGenFramebuffers",
        "glGenRenderbuffers",
        "glGenerateMipmap",
        "glGetFramebuffer",
        "glGetRenderbuffer",
        "glInvalidateFramebuffer",
        "glInvalidateSubFramebuffer",
        "glIsFramebuffer",
        "glIsRenderbuffer",
        "glReadBuffer",
        "glReadPixels",
        "glReadnPixels",
        "glRenderbuffer",
        "glDrawBuffers",
    )
    if name.startswith(framebuffer_prefixes) or contains_any("Framebuffer", "Renderbuffer"):
        return "framebuffers and renderbuffers"

    transform_feedback_prefixes = (
        "glBeginTransformFeedback",
        "glBindTransformFeedback",
        "glDeleteTransformFeedbacks",
        "glDrawTransformFeedback",
        "glEndTransformFeedback",
        "glGenTransformFeedbacks",
        "glGetTransformFeedback",
        "glGetTransformFeedbacki",
        "glGetTransformFeedbackiv",
        "glGetTransformFeedbackVarying",
        "glIsTransformFeedback",
        "glPauseTransformFeedback",
        "glResumeTransformFeedback",
        "glTransformFeedback",
    )
    if name.startswith(transform_feedback_prefixes):
        return "transform feedback"

    query_prefixes = (
        "glBeginConditionalRender",
        "glBeginQuery",
        "glDeleteQueries",
        "glDeleteSync",
        "glEndConditionalRender",
        "glEndQuery",
        "glFenceSync",
        "glGenQueries",
        "glGetQuery",
        "glGetQueryObject",
        "glGetSync",
        "glIsQuery",
        "glIsSync",
        "glQueryCounter",
        "glClientWaitSync",
        "glWaitSync",
        # GL_EXT_semaphore
        "glGenSemaphores",
        "glDeleteSemaphores",
        "glIsSemaphore",
        "glSemaphoreParameter",
        "glGetSemaphoreParameter",
        "glWaitSemaphore",
        "glSignalSemaphore",
        # GL_AMD_performance_monitor
        "glGetPerfMonitor",
        "glGenPerfMonitors",
        "glDeletePerfMonitors",
        "glSelectPerfMonitorCounters",
        "glBeginPerfMonitor",
        "glEndPerfMonitor",
    )
    if name.startswith(query_prefixes):
        return "queries and sync"

    compute_prefixes = (
        "glDispatchCompute",
        "glMemoryBarrier",
    )
    if name.startswith(compute_prefixes):
        return "compute"

    debug_prefixes = (
        "glDebugMessage",
        "glGetDebugMessageLog",
        "glGetGraphicsResetStatus",
        "glGetObjectLabel",
        "glGetObjectPtrLabel",
        "glObjectLabel",
        "glObjectPtrLabel",
        "glPopDebugGroup",
        "glPushDebugGroup",
    )
    if name.startswith(debug_prefixes):
        return "debug and introspection"

    texture_prefixes = (
        "glActiveTexture",
        "glBindSampler",
        "glBindTexture",
        "glCompressedTex",
        "glCopyTex",
        "glDeleteSamplers",
        "glDeleteTextures",
        "glGenSamplers",
        "glGenTextures",
        "glBindImageTexture",
        "glGetCompressedTexImage",
        "glGetMultisamplefv",
        "glGetSampler",
        "glGetTex",
        "glIsSampler",
        "glIsTexture",
        "glSampler",
        "glTex",
    )
    if name.startswith(texture_prefixes) or contains_any("Texture", "Sampler", "Image"):
        return "textures and samplers"

    buffer_prefixes = (
        "glBindBuffer",
        "glBindBuffers",
        "glBufferData",
        "glBufferStorage",
        "glBufferSubData",
        "glClearBufferData",
        "glClearBufferSubData",
        "glCopyBufferSubData",
        "glDeleteBuffers",
        "glFlushMappedBufferRange",
        "glGenBuffers",
        "glGetBuffer",
        "glGetNamedBuffer",
        "glGetnUniform",
        "glInvalidateBuffer",
        "glIsBuffer",
        "glMapBuffer",
        "glMapBufferRange",
        "glUnmapBuffer",
        # GL_EXT_memory_object
        "glCreateMemoryObjects",
        "glDeleteMemoryObjects",
        "glIsMemoryObject",
        "glMemoryObjectParameter",
        "glGetMemoryObjectParameter",
    )
    if name.startswith(buffer_prefixes) or (
        contains_any("Buffer") and not contains_any("Framebuffer", "Renderbuffer", "AtomicCounter")
    ):
        return "buffers and memory"

    draw_prefixes = (
        "glBindVertexArray",
        "glDeleteVertexArrays",
        "glDisableVertexAttrib",
        "glDraw",
        "glEnableVertexAttrib",
        "glGenVertexArrays",
        "glGetVertexAttrib",
        "glIsVertexArray",
        "glMultiDraw",
        "glPatchParameter",
        "glPrimitiveRestart",
        "glVertexAttrib",
        "glVertexBindingDivisor",
        # GL_EXT_vertex_array's array commands.
        "glArrayElementEXT",
        "glColorPointerEXT",
        "glEdgeFlagPointerEXT",
        "glIndexPointerEXT",
        "glNormalPointerEXT",
        "glTexCoordPointerEXT",
        "glVertexPointerEXT",
    )
    if name.startswith(draw_prefixes) or contains_any("VertexArray", "VertexAttrib"):
        return "vertex input and drawing"

    state_prefixes = (
        "glAlphaToCoverageDitherControl",
        "glBlend",
        "glClampColor",
        "glClear",
        "glClipControl",
        "glColorMask",
        "glCullFace",
        "glDepth",
        "glDisable",
        "glEnable",
        "glFinish",
        "glFlush",
        "glFrontFace",
        "glGetBoolean",
        "glGetDouble",
        "glGetError",
        "glGetFloat",
        "glGetFragmentShadingRate",
        "glGetInteger",
        "glGetInternalform",
        "glGetPointer",
        "glGetString",
        "glGetUnsignedByte",
        "glHint",
        "glIsEnabled",
        "glLineWidth",
        "glLogicOp",
        "glMinSampleShading",
        "glPixelStore",
        "glPointParameter",
        "glPointSize",
        "glPolygonMode",
        "glPolygonOffset",
        "glPolygonOffsetClamp",
        "glProvokingVertex",
        "glReleaseShaderCompiler",
        "glSampleCoverage",
        "glSampleMaski",
        "glScissor",
        "glShadingRate",
        "glStencil",
        "glViewport",
        "glWindowRectangles",
    )
    if name.startswith(state_prefixes):
        return "context and state"

    raise RuntimeError(f"Unresolved subsystem for function: {name}")


def generate_function_ids_header(commands: list[dict[str, object]]) -> str:
    lines = [
        "#pragma once",
        "",
        "#include <cstddef>",
        "",
        "namespace appgl {",
        "",
        "enum class FunctionId : std::size_t {",
    ]
    for command in commands:
        lines.append(f"    {command['name']},")
    lines.extend(
        [
            "    Count,",
            "};",
            "",
            "struct GLFunctionMetadata {",
            "    FunctionId id;",
            "    const char* name;",
            "    const char* subsystem;",
            "    const char* introducedVersion;",
            "};",
            "",
            "inline constexpr GLFunctionMetadata kGLFunctionMetadata[] = {",
        ]
    )
    for command in commands:
        subsystem = classify_subsystem(command["name"])
        lines.append(
            f'    {{FunctionId::{command["name"]}, "{command["name"]}", "{subsystem}", "{command["introduced_version"]}"}},'
        )
    lines.extend(
        [
            "};",
            "",
            "inline constexpr std::size_t kGLFunctionCount = static_cast<std::size_t>(FunctionId::Count);",
            "",
            "}  // namespace appgl",
            "",
        ]
    )
    return "\n".join(lines)


def generate_dispatch_header(commands: list[dict[str, object]]) -> str:
    lines = [
        "#pragma once",
        "",
        '#include "../../include/AppGL/glcorearb.h"',
        '#include "gl_function_ids.gen.h"',
        "",
        "namespace appgl {",
        "",
        "struct GLDispatchTable {",
    ]
    for command in commands:
        lines.append(f"    {command['pfn']} {command['name']} = nullptr;")
    lines.extend(
        [
            "};",
            "",
            "}  // namespace appgl",
            "",
        ]
    )
    return "\n".join(lines)


def generate_entrypoints_cpp(commands: list[dict[str, object]]) -> str:
    lines = [
        "// Generated by appgl-runtime/tools/gen_from_registry/generate_from_registry.py",
        "",
        '#include "gl_dispatch.gen.h"',
        '#include "../runtime/AppGLRuntime.h"',
        "",
    ]
    for command in commands:
        call_args = ", ".join(param["name"] for param in command["params"])
        lines.append(
            f'extern "C" {command["return_type"]} APIENTRY {command["name"]}({command["args_decl"]}) {{'
        )
        lines.append(
            f'    const bool refused = appgl::Runtime::shared().recordFunctionInvocation(appgl::FunctionId::{command["name"]}, "{command["name"]}");'
        )
        lines.append(
            f'    if (auto fn = refused ? nullptr : appgl::Runtime::shared().dispatch().{command["name"]}) {{'
        )
        if command["return_type"] == "void":
            lines.append(f"        fn({call_args});" if call_args else "        fn();")
            lines.append("        return;")
            lines.append("    }")
            lines.append(
                f'    appgl::unimplementedReturn<void>(appgl::FunctionId::{command["name"]}, "{command["name"]}");'
            )
        else:
            lines.append(
                f"        return fn({call_args});" if call_args else "        return fn();"
            )
            lines.append("    }")
            lines.append(
                f'    return appgl::unimplementedReturn<{command["return_type"]}>(appgl::FunctionId::{command["name"]}, "{command["name"]}");'
            )
        lines.append("}")
        lines.append("")
    return "\n".join(lines)


def generate_proc_address_cpp(
    commands: list[dict[str, object]],
    aliases: list[dict[str, object]],
    fixed_function: list[dict[str, object]],
) -> str:
    # appglGetProcAddress is the canonical loader entry point used by
    # external GL loaders (glad / GLEW / in-engine loaders in Recoil/BAR)
    # to populate their dispatch tables against AppGL's generated extern
    # "C" entry points. The table is sorted so the runtime resolver can
    # binary-search without needing an unordered_map or a sort at startup.
    #
    # Landing C 3e extends the table with EXT/ARB alias forwarders and
    # fixed-function no-op stubs so engines that query legacy names
    # (glBindBufferARB, glMatrixMode, ...) get a non-null function
    # pointer and not a load failure.
    all_names = set(command["name"] for command in commands)
    for entry in aliases:
        all_names.add(entry["name"])
    for entry in fixed_function:
        all_names.add(entry["name"])
    for name, _ret, _args in MANUAL_EXTENSION_COMMANDS:
        all_names.add(name)
    # A switched command is looked up in a table of its own, consulted only
    # while its switch is on (SWITCHED_EXTENSION_COMMANDS), and so is a
    # switched alias (SWITCHED_EXTENSION_ALIASES): (name, switch) pairs.
    switched = sorted(
        [(entry[0], entry[4]) for entry in SWITCHED_EXTENSION_COMMANDS]
        + [(entry["name"], entry["switch"]) for entry in aliases
           if "switch" in entry],
        key=lambda entry: entry[0],
    )
    all_names.difference_update(name for name, _switch in switched)
    sorted_names = sorted(all_names)

    lines = [
        "// Generated by appgl-runtime/tools/gen_from_registry/generate_from_registry.py",
        "",
        "#include <cstddef>",
        "#include <cstring>",
        "",
        '#include "../../include/AppGL/AppGL.h"',
        '#include "../../include/AppGL/glcorearb.h"',
        "",
        "// Forward declarations for alias + fixed-function stubs emitted in",
        "// gl_aliases.gen.cpp / gl_fixed_function.gen.cpp. Declaring them",
        "// here (rather than including those files' generated headers)",
        "// keeps the codegen graph simple and avoids a second include layer.",
        'extern "C" {',
    ]
    for entry in aliases:
        lines.append(
            f'{entry["return_type"]} APIENTRY {entry["name"]}({entry["args_decl"]});'
        )
    for entry in fixed_function:
        lines.append(
            f'{entry["return_type"]} APIENTRY {entry["name"]}({entry["args_decl"]});'
        )
    for name, ret, args in MANUAL_EXTENSION_COMMANDS:
        lines.append(f'{ret} APIENTRY {name}({args});')
    lines.extend(["}  // extern \"C\"", ""])
    for namespace, function in sorted({switch for _name, switch in switched}):
        lines.extend(
            [
                f"namespace {namespace} {{",
                f"bool {function}();",
                f"}}  // namespace {namespace}",
                "",
            ]
        )
    lines.extend(
        [
            "namespace {",
            "",
            "struct ProcEntry {",
            "    const char* name;",
            "    AppGLProc proc;",
            "};",
            "",
            "// Sorted alphabetically so appglGetProcAddress can binary-search",
            "// without sorting at startup. The table is const rather than",
            "// constexpr because reinterpret_cast between function pointer",
            "// types is not a constant expression — but function addresses are",
            "// link-time constants, so the const array still ends up in rodata.",
            "const ProcEntry kProcTable[] = {",
        ]
    )
    for name in sorted_names:
        lines.append(
            f'    {{"{name}", reinterpret_cast<AppGLProc>(&::{name})}},'
        )
    lines.extend(
        [
            "};",
            "",
            "constexpr std::size_t kProcTableSize = sizeof(kProcTable) / sizeof(kProcTable[0]);  // sizeof-based size is still a constant expression.",
            "",
        ]
    )
    if switched:
        lines.extend(
            [
                "// Commands resolved only while the launch switch of the feature that",
                "// owns them is on; while it is off appglGetProcAddress resolves them",
                "// to null, as names the library does not know.",
                "struct SwitchedProcEntry {",
                "    const char* name;",
                "    AppGLProc proc;",
                "    bool (*switchOn)();",
                "};",
                "",
                "const SwitchedProcEntry kSwitchedProcTable[] = {",
            ]
        )
        for name, (namespace, function) in switched:
            lines.append(
                f'    {{"{name}", reinterpret_cast<AppGLProc>(&::{name}), &{namespace}::{function}}},'
            )
        lines.extend(["};", ""])
    lines.extend(
        [
            "}  // namespace",
            "",
            'extern "C" AppGLProc appglGetProcAddress(const char* name) {',
            "    if (name == nullptr) {",
            "        return nullptr;",
            "    }",
            "    std::size_t lo = 0;",
            "    std::size_t hi = kProcTableSize;",
            "    while (lo < hi) {",
            "        const std::size_t mid = lo + (hi - lo) / 2;",
            "        const int cmp = std::strcmp(name, kProcTable[mid].name);",
            "        if (cmp == 0) {",
            "            return kProcTable[mid].proc;",
            "        }",
            "        if (cmp < 0) {",
            "            hi = mid;",
            "        } else {",
            "            lo = mid + 1;",
            "        }",
            "    }",
        ]
    )
    if switched:
        lines.extend(
            [
                "    for (const SwitchedProcEntry& entry : kSwitchedProcTable) {",
                "        if (std::strcmp(name, entry.name) == 0) {",
                "            return entry.switchOn() ? entry.proc : nullptr;",
                "        }",
                "    }",
            ]
        )
    lines.extend(["    return nullptr;", "}", ""])
    return "\n".join(lines)


def generate_aliases_cpp(aliases: list[dict[str, object]]) -> str:
    # Emits extern "C" forwarders from each EXT/ARB alias name into its
    # canonical target. Most aliases delegate into a core entry point
    # declared in glcorearb.h; the rest delegate into a fixed-function
    # compat-profile stub emitted by generate_fixed_function_cpp() — for
    # those, we forward-declare the target inside the same extern "C"
    # block so the forwarder body can call it without pulling in a
    # second generated header.
    #
    # Signatures use the target's parameter types, not the alias's.
    # 27 aliases have type-mismatched legacy parameters
    # (GLhandleARB, GLsizeiptrARB, GLcharARB, ...) — because extern "C"
    # linkage matches only on symbol name and the underlying ABI types
    # are identical (khronos_ssize_t / GLuint / char), engines that
    # resolve via appglGetProcAddress and cast the returned pointer see
    # no ABI mismatch at the machine-code level.
    lines = [
        "// Generated by appgl-runtime/tools/gen_from_registry/generate_from_registry.py",
        "//",
        "// EXT/ARB alias forwarders — each extern \"C\" entry point below",
        "// delegates into its canonical target (core entry point or",
        "// fixed-function compat stub). External loaders can resolve",
        "// these legacy names via appglGetProcAddress and get a",
        "// functional (not null) function pointer.",
        "",
        '#include "../../include/AppGL/glcorearb.h"',
        "",
    ]

    # Forward declarations for fixed-function targets. These live in
    # gl_fixed_function.gen.cpp (linked into the same library), so the
    # forwarders only need a name + signature visible at compile time.
    fixed_function_targets: dict[str, dict[str, object]] = {}
    for entry in aliases:
        if entry.get("target_is_core"):
            continue
        target = str(entry["target"])
        if target in fixed_function_targets:
            continue
        fixed_function_targets[target] = entry

    if fixed_function_targets:
        lines.append("// Forward declarations for fixed-function targets defined in")
        lines.append("// gl_fixed_function.gen.cpp. The alias forwarder body needs the")
        lines.append("// target's prototype visible at compile time; the actual symbol")
        lines.append("// is resolved at link time within libAppGL.")
        lines.append('extern "C" {')
        for target_name in sorted(fixed_function_targets.keys()):
            entry = fixed_function_targets[target_name]
            lines.append(
                f'{entry["return_type"]} APIENTRY {target_name}({entry["args_decl"]});'
            )
        lines.append('}  // extern "C"')
        lines.append("")

    for entry in aliases:
        call_args = ", ".join(param["name"] for param in entry["params"])
        lines.append(
            f'extern "C" {entry["return_type"]} APIENTRY {entry["name"]}({entry["args_decl"]}) {{'
        )
        if entry["return_type"] == "void":
            lines.append(
                f"    ::{entry['target']}({call_args});" if call_args else f"    ::{entry['target']}();"
            )
        else:
            lines.append(
                f"    return ::{entry['target']}({call_args});" if call_args else f"    return ::{entry['target']}();"
            )
        lines.append("}")
        lines.append("")
    return "\n".join(lines)


def generate_fixed_function_cpp(fixed_function: list[dict[str, object]]) -> str:
    # Fixed-function compat-profile entry points (matrix stack, immediate
    # mode, display lists, pixel transfer, lighting, fog, etc.). Core
    # profile removed all of these but some engines still probe the
    # names during extension detection. Each stub records a trace into
    # the unimplemented coverage table so diagnostic tooling can surface
    # which legacy entry points a client is touching, then returns a
    # sensible default for the handful of non-void entries.
    #
    # Names listed in MANUAL_FIXED_FUNCTION_OVERRIDES are SKIPPED from
    # body emission here — a hand-written translation unit elsewhere in
    # the runtime provides the real `extern "C" APIENTRY` definition for
    # each one. The proc address table forward declarations
    # (generate_proc_address_cpp) still cover them, so engines that
    # resolve the name through appglGetProcAddress get a non-null
    # function pointer that lands in the hand-written code.
    suppressed = set(MANUAL_FIXED_FUNCTION_OVERRIDES)

    lines = [
        "// Generated by appgl-runtime/tools/gen_from_registry/generate_from_registry.py",
        "//",
        "// Fixed-function compat-only entry points emitted as no-op stubs so",
        "// extension probing from legacy engines succeeds. Every stub records",
        "// an unimplemented trace (so Runtime::coverageStore flags that the",
        "// client is touching a legacy path) and then no-ops. The remaining",
        "// non-void entries return conservative defaults: glGenLists → 0,",
        "// glIsList → GL_FALSE, glAreTexturesResident → GL_FALSE.",
        "//",
        "// A small set of fixed-function entries listed in",
        "// MANUAL_FIXED_FUNCTION_OVERRIDES (see generate_from_registry.py)",
        "// is intentionally absent from this file. Those entries are defined",
        "// by hand in a runtime translation unit so they can route into the",
        "// real per-context state — the matrix stack mirror, in particular,",
        "// feeds the synthesized fixed-function shader uniforms produced by",
        "// the compat-shader rewriter.",
        "",
        '#include "../../include/AppGL/glcorearb.h"',
        '#include "../runtime/AppGLRuntime.h"',
        "",
    ]

    nonvoid_defaults = {
        "glAreTexturesResident": "GL_FALSE",
        "glGenLists": "0u",
        "glIsList": "GL_FALSE",
        "glRenderMode": "0",
    }

    suppressed_seen = set()
    for entry in fixed_function:
        name = entry["name"]
        if name in suppressed:
            suppressed_seen.add(name)
            continue
        # Suppress unused-parameter warnings by casting each parameter
        # to void inside the stub. The cast is free at runtime and keeps
        # -Wunused-parameter quiet across 387 void stubs.
        ret = entry["return_type"]
        lines.append(
            f'extern "C" {ret} APIENTRY {name}({entry["args_decl"]}) {{'
        )
        for param in entry["params"]:
            lines.append(f"    (void){param['name']};")
        lines.append(
            f'    appgl::Runtime::shared().recordFixedFunctionStub("{name}");'
        )
        if ret == "void":
            lines.append("    return;")
        else:
            default = nonvoid_defaults.get(name)
            if default is None:
                raise RuntimeError(
                    f"Fixed-function entry {name} has non-void return {ret} "
                    f"but no default value configured in the codegen."
                )
            lines.append(f"    return {default};")
        lines.append("}")
        lines.append("")

    # Sanity check: every override must correspond to a real fixed-function
    # entry. A typo in MANUAL_FIXED_FUNCTION_OVERRIDES would otherwise
    # silently leak the hand-written symbol unbacked by a forward decl.
    missing = suppressed - suppressed_seen
    if missing:
        raise RuntimeError(
            "MANUAL_FIXED_FUNCTION_OVERRIDES references unknown fixed-function "
            f"entries: {sorted(missing)}"
        )

    return "\n".join(lines)


def generate_manifest(commands: list[dict[str, object]]) -> str:
    functions = []
    for command in commands:
        state = IMPLEMENTED_FUNCTIONS.get(command["name"], {})
        functions.append(
            {
                "name": command["name"],
                "subsystem": classify_subsystem(command["name"]),
                "introducedVersion": command["introduced_version"],
                "state": state.get("state", "Unimplemented"),
                "firstPassingTestId": state.get("firstPassingTestId", ""),
                "firstPassingBenchmarkId": "",
                "notes": state.get("notes", ""),
            }
        )

    payload = {
        "source": "Khronos OpenGL Registry gl.xml",
        "profile": "core",
        "api": "gl",
        "versionRange": ["1.0", "4.6"],
        "functions": functions,
    }
    return json.dumps(payload, indent=2) + "\n"


def main() -> None:
    if not SOURCE_HEADER.exists():
        raise FileNotFoundError(f"Missing vendored glcorearb.h: {SOURCE_HEADER}")
    if not VENDOR_KHR.exists():
        raise FileNotFoundError(f"Missing vendored khrplatform.h: {VENDOR_KHR}")

    root, commands, enums, _, aliases, fixed_function = parse_registry()
    extension_commands, extension_enums = extract_public_extension_surface(root)

    generated_enum_names = {entry["name"] for entry in enums}
    enums.extend(
        entry for entry in extension_enums
        if entry["name"] not in generated_enum_names
    )

    public_commands = list(commands)
    public_command_names = {entry["name"] for entry in public_commands}
    public_commands.extend(
        entry for entry in extension_commands
        if entry["name"] not in public_command_names
    )

    PUBLIC_INCLUDE_DIR.mkdir(parents=True, exist_ok=True)
    GENERATED_DIR.mkdir(parents=True, exist_ok=True)

    source_lines = SOURCE_HEADER.read_text().splitlines()
    preamble = extract_header_preamble(source_lines)
    type_block = extract_type_block(root)
    PUBLIC_HEADER.write_text(
        generate_public_header(
            preamble,
            type_block,
            public_commands,
            enums,
            PUBLIC_EXTENSION_FEATURES,
        )
    )
    shutil.copyfile(VENDOR_KHR, PUBLIC_KHR)
    ENUMS_HEADER.write_text(generate_enums_header(enums))
    FUNCTION_IDS_HEADER.write_text(generate_function_ids_header(commands))
    DISPATCH_HEADER.write_text(generate_dispatch_header(commands))
    ENTRYPOINTS_CPP.write_text(generate_entrypoints_cpp(commands))
    ALIASES_CPP.write_text(generate_aliases_cpp(aliases))
    FIXED_FUNCTION_CPP.write_text(generate_fixed_function_cpp(fixed_function))
    PROC_ADDRESS_CPP.write_text(generate_proc_address_cpp(commands, aliases, fixed_function))
    MANIFEST_JSON.write_text(generate_manifest(commands))
    GLSLANG_KNOWN_EXT_HEADER.write_text(generate_glslang_known_extensions_header())

    print(
        f"Generated {len(commands)} entry points, "
        f"{len(aliases)} EXT/ARB alias forwarders, "
        f"{len(fixed_function)} fixed-function stubs."
    )


if __name__ == "__main__":
    try:
        main()
    except Exception as error:  # pragma: no cover - build-time script
        print(f"error: {error}", file=sys.stderr)
        raise
