// This file is textually included by GLContext.mm. Do not compile it directly.
// It contains the GLContext method definitions of feedback mode.

#if defined(APPGL_GLCONTEXT_FEEDBACK_MODE)
// GL 4.6 compatibility section 21.3. RenderMode(FEEDBACK) places the GL in
// feedback mode: "framebuffer updates as described in chapter 9 are not
// performed. Instead, information about primitives that would have
// otherwise been rasterized is returned to the application via the
// feedback buffer." Every drawing command reaches one of the entries that
// call feedbackDrawCompat or feedbackImmediateCompat after their own errors
// and the conditional rendering discard, and returns there in feedback mode
// without drawing; Bitmap, DrawPixels and CopyPixels stop at their own
// test of the mode, and Clear and the ClearBuffer commands have no effect.

// FeedbackBuffer (section 21.3): n the maximum number of values, type the
// information fed back for each vertex (table 21.2).
void GLContext::feedbackBufferCompat(GLsizei size, GLenum type, GLfloat* buffer) {
    if (size < 0) {
        pushError(GL_INVALID_VALUE, "glFeedbackBuffer", "n is negative");
        return;
    }
    switch (type) {
        case GL_2D:
        case GL_3D:
        case GL_3D_COLOR:
        case GL_3D_COLOR_TEXTURE:
        case GL_4D_COLOR_TEXTURE:
            break;
        default:
            pushError(GL_INVALID_ENUM, "glFeedbackBuffer",
                      "type is not a feedback type of table 21.2");
            return;
    }
    if (impl_->selection.renderMode == GL_FEEDBACK) {
        pushError(GL_INVALID_OPERATION, "glFeedbackBuffer",
                  "the GL is in feedback mode");
        return;
    }
    auto& feedback = impl_->feedback;
    feedback.buffer = buffer;
    feedback.bufferSize = size;
    feedback.type = type;
    feedback.writeOffset = 0;
    feedback.overflow = false;
    feedback.bufferSpecified = true;
}

// "If writing a value to the feedback buffer would cause more values to be
// written than the specified maximum number of values, then the value is not
// written and an overflow flag is set." A block that does not fit is thus
// written as far as there is room.
void GLContext::writeFeedbackValue(GLfloat value) {
    auto& feedback = impl_->feedback;
    if (feedback.buffer == nullptr || feedback.writeOffset < 0 ||
        feedback.writeOffset >= feedback.bufferSize) {
        feedback.overflow = true;
        return;
    }
    feedback.buffer[feedback.writeOffset] = value;
    ++feedback.writeOffset;
}

// Section 21.3: "each ... bitmap or call to DrawPixels or CopyPixels, if the
// raster position is valid generates a block of values": BITMAP_TOKEN,
// DRAW_PIXEL_TOKEN or COPY_PIXEL_TOKEN, then the current raster position as a
// vertex of the feedback type (its window coordinates, its clip w, its
// colour and its texture coordinates of unit 0). The caller has found the
// raster position valid.
void GLContext::feedbackRasterPositionCompat(GLenum token) {
    const GLenum type = impl_->feedback.type;
    const float* position = impl_->fixedFunctionRasterPosition;
    writeFeedbackValue(static_cast<GLfloat>(token));
    writeFeedbackValue(position[0]);
    writeFeedbackValue(position[1]);
    if (type == GL_2D) {
        return;
    }
    writeFeedbackValue(position[2]);
    if (type == GL_4D_COLOR_TEXTURE) {
        writeFeedbackValue(position[3]);
    }
    if (type == GL_3D) {
        return;
    }
    for (int c = 0; c < 4; ++c) {
        writeFeedbackValue(impl_->fixedFunctionRasterColor[c]);
    }
    if (type == GL_3D_COLOR) {
        return;
    }
    const auto& texcoord = impl_->fixedFunctionRasterTexcoords[0];
    for (int c = 0; c < 4; ++c) {
        writeFeedbackValue(texcoord[static_cast<std::size_t>(c)]);
    }
}

// PassThrough (section 21.3) "may be used as a marker in feedback mode.
// token is returned as if it were a primitive", as PASS_THROUGH_TOKEN
// followed by token, "It has no effect when the GL is not in feedback
// mode." It is placed in a display list under construction (section 21.4.1
// does not name it); in GL_COMPILE mode it executes when the list is
// called.
void GLContext::passThroughCompat(GLfloat token) {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying &&
        recordDisplayListCallback([token](GLContext& replayContext) {
            replayContext.passThroughCompat(token);
        })) {
        return;
    }
    if (impl_->selection.renderMode != GL_FEEDBACK) {
        return;
    }
    writeFeedbackValue(static_cast<GLfloat>(GL_PASS_THROUGH_TOKEN));
    writeFeedbackValue(token);
}

// Defined with the drawing commands below.
namespace {
bool isDrawModeCompatibleWithGs(GLenum drawMode, GLenum gsInputTopo);
}  // namespace

// Whether the vertices of a draw are processed by a stage of the
// application's: a vertex, tessellation or geometry stage of the program in
// use, or of the bound program pipeline when no program is in use, or an
// enabled vertex program (ARB_vertex_program's program mode, drawn through
// the program the assembly route makes current). A program without such a
// stage (a fragment shader alone) leaves vertex processing to the fixed
// function. `evaluationStageActive` receives whether a tessellation
// evaluation stage is active.
bool GLContext::feedbackVertexStageIsApplications(bool& evaluationStageActive) {
    evaluationStageActive = false;
    constexpr GLbitfield kVertexProcessingStages =
        GL_VERTEX_SHADER_BIT | GL_TESS_CONTROL_SHADER_BIT |
        GL_TESS_EVALUATION_SHADER_BIT | GL_GEOMETRY_SHADER_BIT;
    const bool vertexProgramMode =
        assemblyProgramTargetSupported(assembly_tokens::kVertexProgram) &&
        impl_->state->isEnabled(assembly_tokens::kVertexProgram);
    const GLuint programName = impl_->state->currentProgram();
    if (programName != 0) {
        if (programName >= kAssemblyInternalNameBase) {
            return vertexProgramMode;
        }
        const GLProgramObject* program = impl_->objects->programs().get(programName);
        if (program == nullptr || !program->hasExecutable()) {
            return false;
        }
        evaluationStageActive =
            (program->linkedStageBits & GL_TESS_EVALUATION_SHADER_BIT) != 0;
        return (program->applicationStageBits() & kVertexProcessingStages) != 0;
    }
    const GLuint pipelineName = impl_->state->currentProgramPipeline();
    if (pipelineName != 0) {
        if (const GLProgramPipelineObject* pipeline =
                impl_->objects->programPipelines().get(pipelineName)) {
            evaluationStageActive = pipeline->tessEvalProgram != 0;
            return pipeline->vertexProgram != 0 || pipeline->tessControlProgram != 0 ||
                   pipeline->tessEvalProgram != 0 || pipeline->geometryProgram != 0;
        }
    }
    return vertexProgramMode;
}

// The errors of a command that transfers vertices which the drawing
// commands check after the point where feedback mode takes the draw:
// patches need an active tessellation evaluation stage and that stage takes
// nothing but patches (section 11.2), and a geometry shader of the program
// in use takes only the primitive modes of its input type (section 11.3.1).
bool GLContext::feedbackDrawErrorsCompat(GLenum mode, const char* command) {
    bool evaluationStageActive = false;
    (void)feedbackVertexStageIsApplications(evaluationStageActive);
    if ((mode == GL_PATCHES) != evaluationStageActive) {
        pushError(GL_INVALID_OPERATION, command,
                  mode == GL_PATCHES
                      ? "GL_PATCHES needs an active tessellation evaluation shader"
                      : "an active tessellation evaluation shader takes GL_PATCHES only");
        return false;
    }
    const GLuint programName = impl_->state->currentProgram();
    const GLProgramObject* program =
        (programName != 0 && programName < kAssemblyInternalNameBase)
            ? impl_->objects->programs().get(programName)
            : nullptr;
    if (program != nullptr && program->gsPresent && !program->hasTessellation &&
        !isDrawModeCompatibleWithGs(mode, program->gsInputTopology)) {
        pushError(GL_INVALID_OPERATION, command,
                  "the primitive mode is not the geometry shader's input type");
        return false;
    }
    return true;
}

// One vertex as it is specified (section 10.2): object coordinates, the
// primary colour, the normal, texture coordinate set 0 and the edge flag. A
// vertex between Begin and End also keeps the material current when it was
// specified, since Material may be called there (section 12.2.2).
struct GLContext::FeedbackSourceVertex {
    float position[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float color[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float normal[3] = {0.0f, 0.0f, 1.0f};
    float texcoord[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    bool edgeFlag = true;
    bool hasMaterial = false;
    Impl::FixedFunctionMaterial frontMaterial;
    Impl::FixedFunctionMaterial backMaterial;
};

// The texture coordinate generation modes of section 12.1.3 that the
// generated enum header does not hold.
#ifndef GL_NORMAL_MAP
#define GL_NORMAL_MAP 0x8511
#endif
#ifndef GL_REFLECTION_MAP
#define GL_REFLECTION_MAP 0x8512
#endif

namespace {

// A vertex after fixed-function vertex processing (chapters 12 and 13) as
// clipping takes it: clip coordinates, the front and back primary colours,
// texture coordinate set 0 after generation and the texture matrix, the
// eye-coordinate distances to client clip planes 0 to 7, and whether the
// polygon edge that starts at the vertex is a boundary edge.
struct AppglFeedbackVertex {
    float clip[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float front[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float back[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float texcoord[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float planeDistance[8] = {};
    bool edge = true;
};

// Section 13.7.1: a vertex clipping introduces on the edge from a to b is
// t a + (1 - t) b, and so are its colours and texture coordinates.
AppglFeedbackVertex appglFeedbackInterpolate(const AppglFeedbackVertex& a,
                                             const AppglFeedbackVertex& b,
                                             float t) {
    AppglFeedbackVertex out;
    const float s = 1.0f - t;
    for (int c = 0; c < 4; ++c) {
        out.clip[c] = t * a.clip[c] + s * b.clip[c];
        out.front[c] = t * a.front[c] + s * b.front[c];
        out.back[c] = t * a.back[c] + s * b.back[c];
        out.texcoord[c] = t * a.texcoord[c] + s * b.texcoord[c];
    }
    for (int i = 0; i < 8; ++i) {
        out.planeDistance[i] = t * a.planeDistance[i] + s * b.planeDistance[i];
    }
    return out;
}

// The half-spaces of section 13.7 a primitive is clipped to: the view volume
// -wc <= xc <= wc, -wc <= yc <= wc, zmin <= zc <= wc (zmin is -wc under the
// clip depth mode NEGATIVE_ONE_TO_ONE and 0 under ZERO_TO_ONE; depth
// clamping removes the near and the far plane, each on its own under
// AMD_depth_clamp_separate), then each enabled client clip plane.
struct AppglFeedbackClipVolume {
    bool nearPlane = true;
    bool farPlane = true;
    bool zeroToOne = false;
    unsigned userPlanes = 0;

    static constexpr int kPlanes = 14;

    bool active(int plane) const {
        if (plane < 4) {
            return true;
        }
        if (plane == 4) {
            return nearPlane;
        }
        if (plane == 5) {
            return farPlane;
        }
        return ((userPlanes >> (plane - 6)) & 1u) != 0;
    }

    float distance(const AppglFeedbackVertex& v, int plane) const {
        switch (plane) {
            case 0: return v.clip[3] + v.clip[0];
            case 1: return v.clip[3] - v.clip[0];
            case 2: return v.clip[3] + v.clip[1];
            case 3: return v.clip[3] - v.clip[1];
            case 4: return zeroToOne ? v.clip[2] : v.clip[3] + v.clip[2];
            case 5: return v.clip[3] - v.clip[2];
            default: return v.planeDistance[plane - 6];
        }
    }

    bool contains(const AppglFeedbackVertex& v) const {
        for (int plane = 0; plane < kPlanes; ++plane) {
            if (active(plane) && !(distance(v, plane) >= 0.0f)) {
                return false;
            }
        }
        return true;
    }

    // A line segment: false when no part of it is inside.
    bool clipLine(AppglFeedbackVertex& a, AppglFeedbackVertex& b) const {
        for (int plane = 0; plane < kPlanes; ++plane) {
            if (!active(plane)) {
                continue;
            }
            const float da = distance(a, plane);
            const float db = distance(b, plane);
            const bool aInside = da >= 0.0f;
            const bool bInside = db >= 0.0f;
            if (!aInside && !bInside) {
                return false;
            }
            if (!aInside) {
                a = appglFeedbackInterpolate(a, b, db / (db - da));
            } else if (!bInside) {
                b = appglFeedbackInterpolate(b, a, da / (da - db));
            }
        }
        return true;
    }

    // A polygon, plane by plane (section 13.7: clipping may add vertices on
    // the boundary of the clip volume). "Edges introduced by clipping are
    // flagged as boundary (edge flag TRUE), and ... original edges of the
    // polygon that become cut off at these vertices retain their original
    // flags": each vertex carries the flag of the edge that leaves it.
    std::vector<AppglFeedbackVertex> clipPolygon(std::vector<AppglFeedbackVertex> polygon) const {
        for (int plane = 0; plane < kPlanes && !polygon.empty(); ++plane) {
            if (!active(plane)) {
                continue;
            }
            std::vector<AppglFeedbackVertex> out;
            out.reserve(polygon.size() + 2);
            const std::size_t n = polygon.size();
            for (std::size_t i = 0; i < n; ++i) {
                const AppglFeedbackVertex& current = polygon[i];
                const AppglFeedbackVertex& next = polygon[(i + 1) % n];
                const float dc = distance(current, plane);
                const float dn = distance(next, plane);
                const bool currentInside = dc >= 0.0f;
                const bool nextInside = dn >= 0.0f;
                if (currentInside) {
                    out.push_back(current);
                }
                if (currentInside && !nextInside) {
                    if (dc > 0.0f) {
                        // The edge leaving the new vertex runs along the
                        // plane: a boundary edge.
                        AppglFeedbackVertex cut =
                            appglFeedbackInterpolate(current, next, dn / (dn - dc));
                        cut.edge = true;
                        out.push_back(cut);
                    } else {
                        // `current` lies on the plane: the edge leaving it
                        // now runs along the plane.
                        out.back().edge = true;
                    }
                } else if (!currentInside && nextInside && dn > 0.0f) {
                    // The rest of the original edge from `current`.
                    AppglFeedbackVertex cut =
                        appglFeedbackInterpolate(current, next, dn / (dn - dc));
                    cut.edge = current.edge;
                    out.push_back(cut);
                }
            }
            polygon.swap(out);
        }
        return polygon;
    }
};

// The vertices of `count` that form whole primitives of `mode` (sections
// 10.1.1 to 10.1.14): the final vertices of an incomplete independent
// primitive are ignored, and a strip, loop, fan or polygon too short for one
// primitive produces none.
std::size_t appglFeedbackUsedVertexCount(GLenum mode, std::size_t count) {
    switch (mode) {
        case GL_POINTS:
            return count;
        case GL_LINES:
            return count - count % 2;
        case GL_LINE_STRIP:
        case GL_LINE_LOOP:
            return count >= 2 ? count : 0;
        case GL_TRIANGLES:
            return count - count % 3;
        case GL_TRIANGLE_STRIP:
        case GL_TRIANGLE_FAN:
        case GL_POLYGON:
            return count >= 3 ? count : 0;
        case GL_QUADS:
            return count - count % 4;
        case GL_QUAD_STRIP:
            return count >= 4 ? count - count % 2 : 0;
        case GL_LINES_ADJACENCY:
            return count - count % 4;
        case GL_LINE_STRIP_ADJACENCY:
            return count >= 4 ? count : 0;
        case GL_TRIANGLES_ADJACENCY:
            return count - count % 6;
        case GL_TRIANGLE_STRIP_ADJACENCY:
            return count >= 6 ? count - count % 2 : 0;
        default:
            return 0;
    }
}

// Column-major m times v.
void appglFeedbackTransform(const Matrix4& m, const float* v, float* out) {
    for (int row = 0; row < 4; ++row) {
        out[row] = m.m[0 * 4 + row] * v[0] + m.m[1 * 4 + row] * v[1] +
                   m.m[2 * 4 + row] * v[2] + m.m[3 * 4 + row] * v[3];
    }
}

}  // namespace

// The primitives of one Begin and End (or of one draw command, one restart
// segment of it, one instance), through fixed-function vertex processing as
// sections 12.1 to 13.8 and 14.6 define it, into the feedback array (section
// 21.3, figure 21.2):
// - each vertex is transformed by the model-view and projection matrices;
//   its colours are the lit colours of section 12.2.1.1 (the back colours
//   too under two-sided lighting) while LIGHTING is enabled, its colour
//   otherwise, clamped by the vertex colour clamp (section 13.1); texture
//   coordinate set 0 is generated (section 12.1.3) and transformed by
//   texture matrix 0 (no division by q); the colours returned are the
//   primary colours;
// - primitives are assembled by mode (section 10.1, the adjacent vertices of
//   the adjacency modes ignored), flatshaded with the provoking vertex of
//   table 13.2 (section 13.6) and clipped (sections 13.7, 13.7.1);
// - window coordinates follow section 13.8.1 (viewport 0, the depth range,
//   the clip control origin and depth mode), with no polygon offset;
// - a polygon's facing follows the sign of its window-coordinate area
//   (section 14.6.1); it is culled, then PolygonMode makes it one
//   POLYGON_TOKEN block (never decomposed), a LINE_RESET_TOKEN and
//   LINE_TOKEN segment for each boundary edge, or a POINT_TOKEN for each
//   vertex that starts one (section 14.6.4);
// - a line segment is LINE_RESET_TOKEN where the line stipple is reset
//   (section 14.5.2.1: each segment of LINES, the first of a strip or loop),
//   LINE_TOKEN otherwise.
void GLContext::feedbackPrimitivesCompat(GLenum mode,
                                         const FeedbackSourceVertex* source,
                                         std::size_t count) {
    count = appglFeedbackUsedVertexCount(mode, count);
    if (source == nullptr || count == 0 || impl_->feedback.overflow) {
        return;
    }
    const Matrix4 modelView = impl_->matrixState.modelView();
    const Matrix4 projection = impl_->matrixState.projection();
    const Matrix4 textureMatrix = impl_->matrixState.textureMatrix(0);
    const bool lit = impl_->state->isEnabled(GL_LIGHTING);
    const bool twoSide = lit && impl_->lighting.twoSide;
    const Impl::FixedFunctionLightingFrame frame = impl_->fixedFunctionLightingFrame();
    const bool clampColors = impl_->vertexColorClampActive();
    bool generate[4] = {};
    for (GLenum c = 0; c < 4; ++c) {
        generate[c] = impl_->state->isTextureEnableIndexed(GL_TEXTURE_GEN_S + c, 0);
    }
    const auto& texGen = impl_->texGenUnits[0];
    AppglFeedbackClipVolume volume;
    volume.nearPlane = !impl_->state->isEnabled(GL_DEPTH_CLAMP_NEAR_AMD);
    volume.farPlane = !impl_->state->isEnabled(GL_DEPTH_CLAMP_FAR_AMD);
    volume.zeroToOne = impl_->state->clipDepthMode() == GL_ZERO_TO_ONE;
    for (unsigned plane = 0; plane < 8 && plane < impl_->clipPlanes.size(); ++plane) {
        if (impl_->state->isEnabled(GL_CLIP_PLANE0 + plane)) {
            volume.userPlanes |= 1u << plane;
        }
    }

    // Vertex processing.
    std::vector<AppglFeedbackVertex> processed(count);
    for (std::size_t i = 0; i < count; ++i) {
        const FeedbackSourceVertex& in = source[i];
        AppglFeedbackVertex& out = processed[i];
        float eye[4] = {};
        appglFeedbackTransform(modelView, in.position, eye);
        appglFeedbackTransform(projection, eye, out.clip);
        const std::array<float, 3> eyeNormal =
            impl_->fixedFunctionEyeNormal(frame, in.normal);
        if (lit) {
            Impl::FixedFunctionMaterial front =
                in.hasMaterial ? in.frontMaterial : impl_->material.front;
            impl_->applyFixedFunctionColorMaterial(front, false, in.color);
            impl_->fixedFunctionLightVertex(frame, in.position, eyeNormal, front, out.front);
            if (twoSide) {
                Impl::FixedFunctionMaterial back =
                    in.hasMaterial ? in.backMaterial : impl_->material.back;
                impl_->applyFixedFunctionColorMaterial(back, true, in.color);
                const std::array<float, 3> backNormal = {
                    -eyeNormal[0], -eyeNormal[1], -eyeNormal[2]};
                impl_->fixedFunctionLightVertex(frame, in.position, backNormal, back, out.back);
            } else {
                std::memcpy(out.back, out.front, sizeof(out.back));
            }
        } else {
            std::memcpy(out.front, in.color, sizeof(out.front));
            std::memcpy(out.back, in.color, sizeof(out.back));
        }
        if (clampColors) {
            impl_->applyVertexColorClamp(out.front);
            impl_->applyVertexColorClamp(out.back);
        }
        // Section 12.1.3. OBJECT_LINEAR takes the object coordinates and
        // the object plane; EYE_LINEAR the eye coordinates and the eye plane
        // as TexGen stored it; SPHERE_MAP (s and t), REFLECTION_MAP and
        // NORMAL_MAP the unit vector u from the eye to the vertex and the
        // eye-coordinate normal n': r = u - 2 n' (n' . u).
        float texcoord[4] = {in.texcoord[0], in.texcoord[1], in.texcoord[2], in.texcoord[3]};
        if (generate[0] || generate[1] || generate[2] || generate[3]) {
            float u[3] = {eye[0], eye[1], eye[2]};
            if (eye[3] != 0.0f) {
                for (float& component : u) {
                    component /= eye[3];
                }
            }
            const float uLength = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
            if (uLength > 0.0f) {
                for (float& component : u) {
                    component /= uLength;
                }
            }
            const float nDotU =
                eyeNormal[0] * u[0] + eyeNormal[1] * u[1] + eyeNormal[2] * u[2];
            const float r[3] = {u[0] - 2.0f * eyeNormal[0] * nDotU,
                                u[1] - 2.0f * eyeNormal[1] * nDotU,
                                u[2] - 2.0f * eyeNormal[2] * nDotU};
            const float m = 2.0f * std::sqrt(r[0] * r[0] + r[1] * r[1] +
                                             (r[2] + 1.0f) * (r[2] + 1.0f));
            for (int c = 0; c < 4; ++c) {
                if (!generate[c]) {
                    continue;
                }
                const auto& coord = texGen[static_cast<std::size_t>(c)];
                switch (coord.mode) {
                    case GL_OBJECT_LINEAR:
                        texcoord[c] = coord.objectPlane[0] * in.position[0] +
                                      coord.objectPlane[1] * in.position[1] +
                                      coord.objectPlane[2] * in.position[2] +
                                      coord.objectPlane[3] * in.position[3];
                        break;
                    case GL_EYE_LINEAR:
                        texcoord[c] = coord.eyePlane[0] * eye[0] +
                                      coord.eyePlane[1] * eye[1] +
                                      coord.eyePlane[2] * eye[2] +
                                      coord.eyePlane[3] * eye[3];
                        break;
                    case GL_SPHERE_MAP:
                        if (c < 2) {
                            texcoord[c] = m > 0.0f ? r[c] / m + 0.5f : 0.5f;
                        }
                        break;
                    case GL_REFLECTION_MAP:
                        if (c < 3) {
                            texcoord[c] = r[c];
                        }
                        break;
                    case GL_NORMAL_MAP:
                        if (c < 3) {
                            texcoord[c] = eyeNormal[static_cast<std::size_t>(c)];
                        }
                        break;
                    default:
                        break;
                }
            }
        }
        appglFeedbackTransform(textureMatrix, texcoord, out.texcoord);
        for (unsigned plane = 0; plane < 8; ++plane) {
            if ((volume.userPlanes >> plane) & 1u) {
                const auto& eq = impl_->clipPlanes[plane];
                out.planeDistance[plane] = static_cast<float>(
                    eq[0] * eye[0] + eq[1] * eye[1] + eq[2] * eye[2] + eq[3] * eye[3]);
            }
        }
        out.edge = in.edgeFlag;
    }

    // Window coordinates (section 13.8.1) and the values of a vertex (table
    // 21.2: x, y, z, the clip w for 4D_COLOR_TEXTURE, the colour, texture
    // coordinate set 0).
    const auto& viewport = impl_->state->viewport();
    const auto& depthRange = impl_->state->depthRange();
    const GLenum clipOrigin = impl_->state->clipOrigin();
    const bool depthClamped = impl_->state->isEnabled(GL_DEPTH_CLAMP);
    const GLenum type = impl_->feedback.type;
    auto toWindow = [&](const AppglFeedbackVertex& v, float window[3]) {
        const float w = v.clip[3];
        if (!(w > 0.0f) || !std::isfinite(w)) {
            return false;
        }
        const float xd = v.clip[0] / w;
        const float yd = v.clip[1] / w;
        const float zd = v.clip[2] / w;
        window[0] = static_cast<float>(viewport.x) +
                    (xd + 1.0f) * 0.5f * static_cast<float>(viewport.width);
        window[1] = appglClipControlWindowY(clipOrigin, static_cast<GLfloat>(viewport.y),
                                            viewport.height, yd);
        float z = static_cast<float>(depthRange.nearValue) +
                  (volume.zeroToOne ? zd : (zd + 1.0f) * 0.5f) *
                      static_cast<float>(depthRange.farValue - depthRange.nearValue);
        if (depthClamped) {
            z = std::clamp(z,
                           static_cast<float>(std::min(depthRange.nearValue, depthRange.farValue)),
                           static_cast<float>(std::max(depthRange.nearValue, depthRange.farValue)));
        }
        window[2] = z;
        return std::isfinite(window[0]) && std::isfinite(window[1]) && std::isfinite(window[2]);
    };
    auto writeVertex = [&](const AppglFeedbackVertex& v, const float window[3], bool backColor) {
        writeFeedbackValue(window[0]);
        writeFeedbackValue(window[1]);
        if (type == GL_2D) {
            return;
        }
        writeFeedbackValue(window[2]);
        if (type == GL_4D_COLOR_TEXTURE) {
            writeFeedbackValue(v.clip[3]);
        }
        if (type == GL_3D) {
            return;
        }
        const float* color = backColor ? v.back : v.front;
        for (int c = 0; c < 4; ++c) {
            writeFeedbackValue(color[c]);
        }
        if (type == GL_3D_COLOR) {
            return;
        }
        for (int c = 0; c < 4; ++c) {
            writeFeedbackValue(v.texcoord[c]);
        }
    };

    auto emitPoint = [&](const AppglFeedbackVertex& v) {
        float window[3] = {};
        if (!volume.contains(v) || !toWindow(v, window)) {
            return;
        }
        writeFeedbackValue(static_cast<GLfloat>(GL_POINT_TOKEN));
        writeVertex(v, window, false);
    };
    auto emitLine = [&](AppglFeedbackVertex a, AppglFeedbackVertex b, bool stippleReset) {
        float windowA[3] = {};
        float windowB[3] = {};
        if (!volume.clipLine(a, b) || !toWindow(a, windowA) || !toWindow(b, windowB)) {
            return;
        }
        writeFeedbackValue(static_cast<GLfloat>(stippleReset ? GL_LINE_RESET_TOKEN
                                                             : GL_LINE_TOKEN));
        writeVertex(a, windowA, false);
        writeVertex(b, windowB, false);
    };
    const auto& raster = impl_->state->rasterState();
    const float originSign = clipOrigin == GL_UPPER_LEFT ? -1.0f : 1.0f;
    auto emitPolygon = [&](std::vector<AppglFeedbackVertex> polygon) {
        polygon = volume.clipPolygon(std::move(polygon));
        const std::size_t n = polygon.size();
        if (n < 3) {
            return;
        }
        std::vector<std::array<float, 3>> windows(n);
        for (std::size_t i = 0; i < n; ++i) {
            if (!toWindow(polygon[i], windows[i].data())) {
                return;
            }
        }
        double area = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const auto& p = windows[i];
            const auto& q = windows[(i + 1) % n];
            area += static_cast<double>(p[0]) * q[1] - static_cast<double>(q[0]) * p[1];
        }
        area *= 0.5 * originSign;
        const bool frontFacing = raster.frontFace == GL_CW ? area < 0.0 : area > 0.0;
        if (impl_->state->isEnabled(GL_CULL_FACE)) {
            if (raster.cullFaceMode == GL_FRONT_AND_BACK ||
                (raster.cullFaceMode == GL_FRONT && frontFacing) ||
                (raster.cullFaceMode == GL_BACK && !frontFacing)) {
                return;
            }
        }
        const bool backColors = twoSide && !frontFacing;
        const GLenum polygonMode =
            frontFacing ? raster.polygonModeFront : raster.polygonModeBack;
        if (polygonMode == GL_POINT) {
            for (std::size_t i = 0; i < n; ++i) {
                if (polygon[i].edge) {
                    writeFeedbackValue(static_cast<GLfloat>(GL_POINT_TOKEN));
                    writeVertex(polygon[i], windows[i].data(), backColors);
                }
            }
            return;
        }
        if (polygonMode == GL_LINE) {
            bool firstEdge = true;
            for (std::size_t i = 0; i < n; ++i) {
                if (!polygon[i].edge) {
                    continue;
                }
                const std::size_t j = (i + 1) % n;
                writeFeedbackValue(static_cast<GLfloat>(firstEdge ? GL_LINE_RESET_TOKEN
                                                                  : GL_LINE_TOKEN));
                firstEdge = false;
                writeVertex(polygon[i], windows[i].data(), backColors);
                writeVertex(polygon[j], windows[j].data(), backColors);
            }
            return;
        }
        writeFeedbackValue(static_cast<GLfloat>(GL_POLYGON_TOKEN));
        writeFeedbackValue(static_cast<GLfloat>(n));
        for (std::size_t i = 0; i < n; ++i) {
            writeVertex(polygon[i], windows[i].data(), backColors);
        }
    };

    // Primitive assembly (section 10.1) with flatshading (section 13.6).
    const bool flat = impl_->fixedFunctionShadeModel == GL_FLAT;
    const bool provokeFirst =
        impl_->state->provokingVertexMode() == GL_FIRST_VERTEX_CONVENTION;
    // QUADS_FOLLOW_PROVOKING_VERTEX_CONVENTION, as the query answers it.
    const bool quadsFollow = appglAdvertiseCompatProfile();
    auto vertexOf = [&](std::size_t index, std::size_t provoking) {
        AppglFeedbackVertex v = processed[index];
        if (flat) {
            std::memcpy(v.front, processed[provoking].front, sizeof(v.front));
            std::memcpy(v.back, processed[provoking].back, sizeof(v.back));
        }
        return v;
    };
    auto polygonOf = [&](std::initializer_list<std::size_t> indices,
                         std::size_t provoking,
                         bool edgeFlags) {
        std::vector<AppglFeedbackVertex> polygon;
        polygon.reserve(indices.size());
        for (const std::size_t index : indices) {
            AppglFeedbackVertex v = vertexOf(index, provoking);
            // Edge flags apply to polygons, separate triangles and separate
            // quads (section 10.1.17); every other edge is a boundary edge.
            if (!edgeFlags) {
                v.edge = true;
            }
            polygon.push_back(v);
        }
        emitPolygon(std::move(polygon));
    };
    auto done = [&]() { return impl_->feedback.overflow; };
    switch (mode) {
        case GL_POINTS:
            for (std::size_t i = 0; i < count && !done(); ++i) {
                emitPoint(processed[i]);
            }
            break;
        case GL_LINES:
            for (std::size_t i = 0; i + 1 < count && !done(); i += 2) {
                const std::size_t pv = provokeFirst ? i : i + 1;
                emitLine(vertexOf(i, pv), vertexOf(i + 1, pv), true);
            }
            break;
        case GL_LINE_STRIP:
        case GL_LINE_LOOP:
            for (std::size_t i = 0; i + 1 < count && !done(); ++i) {
                const std::size_t pv = provokeFirst ? i : i + 1;
                emitLine(vertexOf(i, pv), vertexOf(i + 1, pv), i == 0);
            }
            if (mode == GL_LINE_LOOP && !done()) {
                const std::size_t pv = provokeFirst ? count - 1 : 0;
                emitLine(vertexOf(count - 1, pv), vertexOf(0, pv), false);
            }
            break;
        case GL_LINES_ADJACENCY:
            for (std::size_t i = 0; i + 3 < count && !done(); i += 4) {
                const std::size_t pv = provokeFirst ? i + 1 : i + 2;
                emitLine(vertexOf(i + 1, pv), vertexOf(i + 2, pv), true);
            }
            break;
        case GL_LINE_STRIP_ADJACENCY:
            for (std::size_t i = 1; i + 2 < count && !done(); ++i) {
                const std::size_t pv = provokeFirst ? i : i + 1;
                emitLine(vertexOf(i, pv), vertexOf(i + 1, pv), i == 1);
            }
            break;
        case GL_TRIANGLES:
            for (std::size_t i = 0; i + 2 < count && !done(); i += 3) {
                polygonOf({i, i + 1, i + 2}, provokeFirst ? i : i + 2, true);
            }
            break;
        case GL_TRIANGLE_STRIP:
            for (std::size_t i = 0; i + 2 < count && !done(); ++i) {
                const bool odd = (i & 1u) != 0;
                polygonOf({odd ? i + 1 : i, odd ? i : i + 1, i + 2},
                          provokeFirst ? i : i + 2, false);
            }
            break;
        case GL_TRIANGLE_FAN:
            for (std::size_t i = 1; i + 1 < count && !done(); ++i) {
                polygonOf({0, i, i + 1}, provokeFirst ? i : i + 1, false);
            }
            break;
        case GL_QUADS:
            for (std::size_t i = 0; i + 3 < count && !done(); i += 4) {
                polygonOf({i, i + 1, i + 2, i + 3},
                          provokeFirst && quadsFollow ? i : i + 3, true);
            }
            break;
        case GL_QUAD_STRIP:
            for (std::size_t i = 0; i + 3 < count && !done(); i += 2) {
                polygonOf({i, i + 1, i + 3, i + 2},
                          provokeFirst && quadsFollow ? i : i + 3, false);
            }
            break;
        case GL_POLYGON: {
            std::vector<AppglFeedbackVertex> polygon;
            polygon.reserve(count);
            for (std::size_t i = 0; i < count; ++i) {
                polygon.push_back(vertexOf(i, 0));
            }
            emitPolygon(std::move(polygon));
            break;
        }
        case GL_TRIANGLES_ADJACENCY:
            for (std::size_t i = 0; i + 5 < count && !done(); i += 6) {
                polygonOf({i, i + 2, i + 4}, provokeFirst ? i : i + 4, true);
            }
            break;
        case GL_TRIANGLE_STRIP_ADJACENCY:
            // Table 10.1: triangle j is 2j+1, 2j+3, 2j+5 (j even) or 2j+3,
            // 2j+1, 2j+5 (j odd) of the vertices numbered from 1.
            for (std::size_t j = 0; 2 * j + 4 < count && !done(); ++j) {
                const std::size_t i = 2 * j;
                const bool odd = (j & 1u) != 0;
                polygonOf({odd ? i + 2 : i, odd ? i : i + 2, i + 4},
                          provokeFirst ? i : i + 4, false);
            }
            break;
        default:
            break;
    }
}

// A drawing command in feedback mode (section 21.3): the elements of the
// fixed-function arrays it transfers (section 10.3: first + i, or the
// indices with baseVertex added; a restart index ends the primitive and
// starts another, section 10.3.6), once for each instance, through
// feedbackPrimitivesCompat. Generic attribute arrays are not read: with no
// vertex stage of the application's, a vertex is the vertex array's.
bool GLContext::feedbackDrawCompat(GLenum mode,
                                   GLint first,
                                   GLsizei count,
                                   const void* indices,
                                   GLenum indexType,
                                   GLint baseVertex,
                                   GLsizei instanceCount,
                                   const char* command) {
    if (count <= 0 || instanceCount <= 0) {
        return true;
    }
    if (!feedbackDrawErrorsCompat(mode, command)) {
        return false;
    }
    bool evaluationStageActive = false;
    if (feedbackVertexStageIsApplications(evaluationStageActive)) {
        return feedbackRefusedDrawCompat(command);
    }
    // Section 14.1: primitives are discarded before rasterization.
    if (impl_->state->isEnabled(GL_RASTERIZER_DISCARD) ||
        !impl_->legacyVertexArray.enabled) {
        return true;
    }
    // The indices of the draw, in order, split where a restart index ends a
    // primitive.
    std::size_t indexSize = 0;
    const std::uint8_t* indexBase = nullptr;
    std::size_t indexAvailableBytes = 0;
    std::uint32_t restartValue = 0;
    bool restart = false;
    if (indexType != 0) {
        switch (indexType) {
            case GL_UNSIGNED_BYTE: indexSize = 1; break;
            case GL_UNSIGNED_SHORT: indexSize = 2; break;
            case GL_UNSIGNED_INT: indexSize = 4; break;
            default: return true;
        }
        const GLuint vaoName = impl_->state->boundVertexArray();
        const GLVertexArrayObject* vao = vaoName != 0
            ? impl_->objects->vertexArrays().get(vaoName)
            : impl_->currentVertexArrayOrDefault();
        const GLuint elementBufferName = vao != nullptr ? vao->elementArrayBuffer : 0;
        if (elementBufferName != 0) {
            GLBufferObject* elementBuffer = impl_->objects->buffers().get(elementBufferName);
            const std::uintptr_t offset = reinterpret_cast<std::uintptr_t>(indices);
            if (elementBuffer == nullptr || elementBuffer->shadowBytes.empty() ||
                offset > elementBuffer->shadowBytes.size()) {
                return true;
            }
            indexBase = impl_->bufferBytesForCpuRead(*elementBuffer) +
                        static_cast<std::size_t>(offset);
            indexAvailableBytes =
                elementBuffer->shadowBytes.size() - static_cast<std::size_t>(offset);
        } else if (indices != nullptr) {
            indexBase = static_cast<const std::uint8_t*>(indices);
            indexAvailableBytes = std::numeric_limits<std::size_t>::max();
        } else {
            return true;
        }
        restart = primitiveRestartValueForIndexedDraw(*impl_->state, indexType, restartValue);
    }
    std::vector<std::vector<GLuint>> segments(1);
    for (GLsizei i = 0; i < count; ++i) {
        if (indexType == 0) {
            const std::int64_t element = static_cast<std::int64_t>(first) + i;
            if (element < 0) {
                return true;
            }
            segments.back().push_back(static_cast<GLuint>(element));
            continue;
        }
        const std::size_t offset = static_cast<std::size_t>(i) * indexSize;
        if (offset > indexAvailableBytes || indexSize > indexAvailableBytes - offset) {
            return true;
        }
        std::uint32_t index = 0;
        switch (indexSize) {
            case 1: index = indexBase[offset]; break;
            case 2: index = appglReadUnalignedScalar<GLushort>(indexBase + offset); break;
            default: index = appglReadUnalignedScalar<GLuint>(indexBase + offset); break;
        }
        if (restart && index == restartValue) {
            segments.emplace_back();
            continue;
        }
        const std::int64_t element = static_cast<std::int64_t>(index) + baseVertex;
        if (element < 0 || element > std::numeric_limits<GLuint>::max()) {
            return true;
        }
        segments.back().push_back(static_cast<GLuint>(element));
    }

    // The elements, read as ArrayElement reads them (section 10.7.4); an
    // array that is disabled or cannot be read gives the current value.
    auto readElement = [&](GLuint element, FeedbackSourceVertex& v) {
        float value[4] = {};
        const auto& vertexArray = impl_->legacyVertexArray;
        if (!impl_->readLegacyArrayElement(vertexArray, element, vertexArray.size, false,
                                           v.position)) {
            return false;
        }
        std::memcpy(v.color, impl_->immediate.currentColor, sizeof(v.color));
        const auto& colorArray = impl_->legacyColorArray;
        const bool bgra = colorArray.size == GL_BGRA;
        if (impl_->readLegacyArrayElement(colorArray, element, bgra ? 4 : colorArray.size,
                                          true, value)) {
            if (bgra) {
                std::swap(value[0], value[2]);
            }
            std::memcpy(v.color, value, sizeof(v.color));
        }
        std::memcpy(v.normal, impl_->lighting.currentNormal, sizeof(v.normal));
        if (impl_->readLegacyArrayElement(impl_->legacyNormalArray, element, 3, true, value)) {
            std::memcpy(v.normal, value, sizeof(v.normal));
        }
        std::memcpy(v.texcoord, impl_->immediate.currentTexcoord, sizeof(v.texcoord));
        const auto& texCoordArray = impl_->legacyTexCoordArrays[0];
        if (impl_->readLegacyArrayElement(texCoordArray, element, texCoordArray.size, false,
                                          value)) {
            std::memcpy(v.texcoord, value, sizeof(v.texcoord));
        }
        v.edgeFlag = impl_->immediate.currentEdgeFlag;
        if (impl_->readLegacyArrayElement(impl_->legacyEdgeFlagArray, element, 1, false,
                                          value)) {
            v.edgeFlag = value[0] != 0.0f;
        }
        return true;
    };
    std::vector<std::vector<FeedbackSourceVertex>> vertices(segments.size());
    for (std::size_t s = 0; s < segments.size(); ++s) {
        const std::size_t used = appglFeedbackUsedVertexCount(mode, segments[s].size());
        vertices[s].resize(used);
        for (std::size_t i = 0; i < used; ++i) {
            if (!readElement(segments[s][i], vertices[s][i])) {
                return true;
            }
        }
    }
    for (GLsizei instance = 0; instance < instanceCount && !impl_->feedback.overflow;
         ++instance) {
        for (const auto& segment : vertices) {
            feedbackPrimitivesCompat(mode, segment.data(), segment.size());
        }
    }
    return true;
}

// The primitive between Begin and End in feedback mode: its captured
// vertices through feedbackPrimitivesCompat. A primitive of mode PATCHES
// needs an active tessellation evaluation stage (section 11.2), which
// feedback does not run.
void GLContext::feedbackImmediateCompat() {
    auto& immediate = impl_->immediate;
    const GLenum mode = immediate.mode;
    const std::size_t count = immediate.vertices.size();
    bool evaluationStageActive = false;
    const bool applicationStage = feedbackVertexStageIsApplications(evaluationStageActive);
    if (count != 0) {
        if (mode == GL_PATCHES && !evaluationStageActive) {
            pushError(GL_INVALID_OPERATION, "glEnd",
                      "GL_PATCHES needs an active tessellation evaluation shader");
        } else if (applicationStage || mode == GL_PATCHES) {
            (void)feedbackRefusedDrawCompat("glEnd");
        } else if (!impl_->state->isEnabled(GL_RASTERIZER_DISCARD)) {
            std::vector<FeedbackSourceVertex> vertices(count);
            const bool primaryColors = immediate.feedbackPrimaryColors.size() == count;
            const bool normals = immediate.normalSnapshots.size() == count;
            const bool edgeFlags = immediate.edgeFlags.size() == count;
            const bool materials = immediate.materialSnapshots.size() == count;
            for (std::size_t i = 0; i < count; ++i) {
                FeedbackSourceVertex& v = vertices[i];
                std::memcpy(v.position, immediate.vertices[i].position, sizeof(v.position));
                if (primaryColors) {
                    std::memcpy(v.color, immediate.feedbackPrimaryColors[i].data(),
                                sizeof(v.color));
                } else {
                    std::memcpy(v.color, immediate.vertices[i].color, sizeof(v.color));
                }
                if (normals) {
                    std::memcpy(v.normal, immediate.normalSnapshots[i].data(),
                                sizeof(v.normal));
                } else {
                    std::memcpy(v.normal, impl_->lighting.currentNormal, sizeof(v.normal));
                }
                std::memcpy(v.texcoord, immediate.vertices[i].texcoord, sizeof(v.texcoord));
                v.edgeFlag = edgeFlags ? immediate.edgeFlags[i] != 0
                                       : immediate.currentEdgeFlag;
                if (materials && immediate.materialSnapshots[i].valid) {
                    const auto& snapshot = immediate.materialSnapshots[i];
                    v.hasMaterial = true;
                    v.frontMaterial = impl_->material.front;
                    v.backMaterial = impl_->material.back;
                    std::memcpy(v.frontMaterial.ambient, snapshot.frontAmbient, sizeof(snapshot.frontAmbient));
                    std::memcpy(v.frontMaterial.diffuse, snapshot.frontDiffuse, sizeof(snapshot.frontDiffuse));
                    std::memcpy(v.frontMaterial.specular, snapshot.frontSpecular, sizeof(snapshot.frontSpecular));
                    std::memcpy(v.frontMaterial.emission, snapshot.frontEmission, sizeof(snapshot.frontEmission));
                    std::memcpy(v.backMaterial.ambient, snapshot.backAmbient, sizeof(snapshot.backAmbient));
                    std::memcpy(v.backMaterial.diffuse, snapshot.backDiffuse, sizeof(snapshot.backDiffuse));
                    std::memcpy(v.backMaterial.specular, snapshot.backSpecular, sizeof(snapshot.backSpecular));
                    std::memcpy(v.backMaterial.emission, snapshot.backEmission, sizeof(snapshot.backEmission));
                    v.frontMaterial.shininess = snapshot.frontShininess;
                    v.backMaterial.shininess = snapshot.backShininess;
                }
            }
            feedbackPrimitivesCompat(mode, vertices.data(), vertices.size());
        }
    }
    immediate.vertices.clear();
    immediate.materialSnapshots.clear();
    immediate.captureGenericAttribSnapshots = false;
    immediate.genericAttribSnapshots.clear();
    immediate.normalSnapshots.clear();
    immediate.edgeFlags.clear();
    immediate.feedbackPrimaryColors.clear();
}

// A draw in feedback mode whose vertices a vertex, tessellation or geometry
// stage of the application's processes, or a mesh draw: feedback would
// return the outputs of those stages, which this implementation does not
// compute on the CPU. The draw updates no framebuffer, returns no values,
// and is named by one debug message.
bool GLContext::feedbackRefusedDrawCompat(const char* command) {
    std::string message = command != nullptr ? command : "draw";
    message += ": feedback mode returns no values for primitives that a vertex, "
               "tessellation, geometry or mesh shader processes";
    emitDebugMessage(GL_DEBUG_SOURCE_API, GL_DEBUG_TYPE_OTHER, 0, GL_DEBUG_SEVERITY_LOW,
                     message);
    return true;
}

#else
#error "GLContextFeedback.inc.mm included without a feedback-mode section selector"
#endif
