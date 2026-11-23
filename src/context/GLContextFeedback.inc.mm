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

// A drawing command in feedback mode: it updates no framebuffer and returns
// no primitive values.
bool GLContext::feedbackDrawCompat(GLenum mode,
                                   GLint first,
                                   GLsizei count,
                                   const void* indices,
                                   GLenum indexType,
                                   GLint baseVertex,
                                   GLsizei instanceCount,
                                   const char* command) {
    (void)first;
    (void)indices;
    (void)indexType;
    (void)baseVertex;
    if (count <= 0 || instanceCount <= 0) {
        return true;
    }
    return feedbackDrawErrorsCompat(mode, command);
}

// The primitive between Begin and End in feedback mode: the captured
// vertices are dropped and nothing is drawn. A primitive of mode PATCHES
// needs an active tessellation evaluation stage (section 11.2).
void GLContext::feedbackImmediateCompat() {
    auto& immediate = impl_->immediate;
    bool evaluationStageActive = false;
    (void)feedbackVertexStageIsApplications(evaluationStageActive);
    if (!immediate.vertices.empty() && immediate.mode == GL_PATCHES &&
        !evaluationStageActive) {
        pushError(GL_INVALID_OPERATION, "glEnd",
                  "GL_PATCHES needs an active tessellation evaluation shader");
    }
    immediate.vertices.clear();
    immediate.materialSnapshots.clear();
    immediate.captureGenericAttribSnapshots = false;
    immediate.genericAttribSnapshots.clear();
    immediate.normalSnapshots.clear();
    immediate.edgeFlags.clear();
}

bool GLContext::feedbackRefusedDrawCompat(const char* command) {
    (void)command;
    return true;
}

#else
#error "GLContextFeedback.inc.mm included without a feedback-mode section selector"
#endif
