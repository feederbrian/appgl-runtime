// This file is textually included by GLContextDraw.inc.mm. Do not compile it directly.
// It holds the GL_EXT_mesh_shader drawing commands DrawMeshTasksEXT,
// DrawMeshTasksIndirectEXT, MultiDrawMeshTasksIndirectEXT and
// MultiDrawMeshTasksIndirectCountEXT (EXT_mesh_shader section X.6), and the
// gate that keeps the classic drawing commands from a program whose stages
// are task, mesh and fragment stages.

namespace {

// DrawMeshTasksIndirectCommandEXT: three tightly packed 32-bit unsigned
// integers, the work group counts x, y and z.
struct MeshTasksIndirectCommandRecord {
    GLuint x;
    GLuint y;
    GLuint z;
};
static_assert(sizeof(MeshTasksIndirectCommandRecord) == 12,
              "DrawMeshTasksIndirectCommandEXT is three uints");
constexpr std::uint64_t kMeshTasksIndirectCommandBytes =
    sizeof(MeshTasksIndirectCommandRecord);

// EXT_mesh_shader X.6: the program whose task stage a draw runs, nullptr when
// no program is active for the task stage. For a program made current by
// UseProgram (pipeline null) that is the program when it holds a task stage;
// for a draw from a program pipeline, the program the pipeline holds for the
// task stage when that program holds a task executable (GL 4.6 section 7.3:
// the current program for a stage is active only when it contains executable
// code for that stage).
GLProgramObject* meshTasksActiveTaskProgram(GLObjectStore& objects,
                                            GLProgramObject& program,
                                            const GLProgramPipelineObject* pipeline) {
    if (pipeline == nullptr) {
        return program.meshPipelineHasTaskStage() ? &program : nullptr;
    }
    GLProgramObject* task = pipeline->taskProgram != 0
        ? objects.programs().get(pipeline->taskProgram)
        : nullptr;
    return task != nullptr && task->meshPipelineHasTaskStage() ? task : nullptr;
}

// The work group count limits of a draw (EXT_mesh_shader X.6): of the task
// stage when the program has one, of the mesh stage otherwise, as the
// context reports them for MAX_{TASK,MESH}_WORK_GROUP_COUNT_EXT (per
// dimension) and MAX_{TASK,MESH}_WORK_GROUP_TOTAL_COUNT_EXT (the product).
struct MeshTasksGroupLimits {
    std::uint64_t perDimension[3] = {0, 0, 0};
    std::uint64_t total = 0;
};

MeshTasksGroupLimits meshTasksGroupLimits(const GLCapabilities& capabilities,
                                          bool taskStage) {
    MeshTasksGroupLimits limits;
    const GLenum countName = taskStage ? GL_MAX_TASK_WORK_GROUP_COUNT_EXT
                                       : GL_MAX_MESH_WORK_GROUP_COUNT_EXT;
    const GLenum totalName = taskStage ? GL_MAX_TASK_WORK_GROUP_TOTAL_COUNT_EXT
                                       : GL_MAX_MESH_WORK_GROUP_TOTAL_COUNT_EXT;
    for (GLuint i = 0; i < 3; ++i) {
        GLint64 value = 0;
        if (capabilities.queryInteger64Indexed(countName, i, &value) && value > 0) {
            limits.perDimension[i] = static_cast<std::uint64_t>(value);
        }
    }
    GLint64 total = 0;
    if (capabilities.queryInteger64(totalName, &total) && total > 0) {
        limits.total = static_cast<std::uint64_t>(total);
    }
    return limits;
}

bool meshTasksGroupsWithinLimits(const MeshTasksGroupLimits& limits,
                                 GLuint x, GLuint y, GLuint z) {
    if (x > limits.perDimension[0] || y > limits.perDimension[1] ||
        z > limits.perDimension[2]) {
        return false;
    }
    return static_cast<std::uint64_t>(x) * y * z <= limits.total;
}

// EXT_mesh_shader X.6: a stride is zero (tightly packed records) or a
// multiple of four that is at least the record's size; a negative sizei is
// INVALID_VALUE as for every command (GL 4.6 section 2.3.1).
bool meshTasksStrideValid(GLsizei stride) {
    if (stride == 0) {
        return true;
    }
    return stride > 0 && (stride % 4) == 0 &&
        static_cast<std::uint64_t>(stride) >= kMeshTasksIndirectCommandBytes;
}

// EXT_mesh_shader X.6: the records a command reads end at
// (count - 1) * stride + offset + the record's size, a stride of zero
// meaning the record's size; the end must not pass the buffer's size.
bool meshTasksRecordsFit(GLsizeiptr bufferSize, GLintptr offset,
                         GLsizei count, GLsizei stride) {
    if (bufferSize < 0 || offset < 0 || count <= 0 || stride < 0) {
        return false;
    }
    const std::uint64_t step = stride == 0
        ? kMeshTasksIndirectCommandBytes
        : static_cast<std::uint64_t>(stride);
    const std::uint64_t end = static_cast<std::uint64_t>(offset) +
        static_cast<std::uint64_t>(count - 1) * step +
        kMeshTasksIndirectCommandBytes;
    return end <= static_cast<std::uint64_t>(bufferSize);
}

// Reads `count` records from the buffer bound to DRAW_INDIRECT_BUFFER at
// `offset`, `stride` bytes apart, through readIndirectBuffer, which waits
// for GPU work that writes the buffer first, as the classic indirect draws
// do. The caller has checked the binding and the range. Record i becomes a
// draw with gl_DrawID i.
bool readMeshTasksIndirectRecords(GLContext& context, GLintptr offset,
                                  GLsizei count, GLsizei stride,
                                  const char* command,
                                  std::vector<GLContext::MeshTasksDrawCall>& records) {
    records.clear();
    if (count <= 0) {
        return true;
    }
    const std::uint64_t step = stride == 0
        ? kMeshTasksIndirectCommandBytes
        : static_cast<std::uint64_t>(stride);
    const std::uint64_t span =
        static_cast<std::uint64_t>(count - 1) * step + kMeshTasksIndirectCommandBytes;
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(span));
    if (!context.readIndirectBuffer(
            GL_DRAW_INDIRECT_BUFFER,
            reinterpret_cast<const void*>(static_cast<std::uintptr_t>(offset)),
            bytes.size(), bytes.data())) {
        return false;
    }
    records.reserve(static_cast<std::size_t>(count));
    for (GLsizei i = 0; i < count; ++i) {
        MeshTasksIndirectCommandRecord record{};
        std::memcpy(&record,
                    bytes.data() + static_cast<std::size_t>(static_cast<std::uint64_t>(i) * step),
                    sizeof(record));
        GLContext::MeshTasksDrawCall call;
        call.groupsX = record.x;
        call.groupsY = record.y;
        call.groupsZ = record.z;
        call.drawIndex = static_cast<GLuint>(i);
        call.command = command;
        records.push_back(call);
    }
    return true;
}

}  // namespace

GLProgramObject* GLContext::currentMeshPipelineProgram() {
    // While the task and mesh stages are unavailable no program has them, and
    // nothing is looked up.
    if (impl_->capabilities == nullptr ||
        !impl_->capabilities->meshShaderStagesAvailable()) {
        return nullptr;
    }
    // GL 4.6 section 7.3: a program made current by UseProgram is current for
    // every stage. (The stages a bound program pipeline holds are looked up by
    // activeMeshStageProgram and by the classic-draw gate below.)
    const GLuint programName = impl_->state->currentProgram();
    if (programName == 0) {
        return nullptr;
    }
    GLProgramObject* program = impl_->objects->programs().get(programName);
    if (program == nullptr || !program->isMeshPipelineProgram()) {
        return nullptr;
    }
    return program;
}

GLProgramObject* GLContext::activeMeshStageProgram(GLProgramPipelineObject*& pipeline) {
    pipeline = nullptr;
    if (impl_->capabilities == nullptr ||
        !impl_->capabilities->meshShaderStagesAvailable()) {
        return nullptr;
    }
    // GL 4.6 section 7.3: the program made current by UseProgram is current
    // for every stage; without one, the program the bound program pipeline
    // holds for a stage is (section 7.4). Either is active for the mesh stage
    // only when it contains executable code for that stage.
    GLProgramObject* program = nullptr;
    GLProgramPipelineObject* bound = nullptr;
    if (const GLuint programName = impl_->state->currentProgram(); programName != 0) {
        program = impl_->objects->programs().get(programName);
    } else if (const GLuint pipelineName = impl_->state->currentProgramPipeline();
               pipelineName != 0) {
        bound = impl_->objects->programPipelines().get(pipelineName);
        if (bound != nullptr && bound->meshProgram != 0) {
            program = impl_->objects->programs().get(bound->meshProgram);
        }
    }
    if (program == nullptr || !program->linked || !program->meshPipelineHasMeshStage()) {
        return nullptr;
    }
    pipeline = bound;
    return program;
}

bool GLContext::classicDrawRefusedForMeshPipeline(const char* command) {
    // GL 4.6 section 7.3: with no active program for the vertex stage the
    // results of vertex processing are undefined, and it is not an error. A
    // program linked from task, mesh and fragment shaders has no vertex stage
    // and nothing the classic drawing commands can run, so the command draws
    // nothing and names itself on stderr.
    if (currentMeshPipelineProgram() != nullptr) {
        reportMeshTasksDrawRefusal(
            "classic-draw-with-mesh-program", command, impl_->state->currentProgram(),
            "the current program has task and mesh stages and no vertex stage; "
            "it is drawn by the mesh-tasks drawing commands only");
        return true;
    }
    // The same for a bound program pipeline (no program made current by
    // UseProgram, section 7.4) that holds a task or mesh program and no vertex
    // program. A pipeline the draw-time validation refuses is left to the
    // command, which reports INVALID_OPERATION (section 11.1.3.11).
    if (impl_->state->currentProgram() != 0 || impl_->capabilities == nullptr ||
        !impl_->capabilities->meshShaderStagesAvailable()) {
        return false;
    }
    const GLuint pipelineName = impl_->state->currentProgramPipeline();
    const GLProgramPipelineObject* pipeline = pipelineName != 0
        ? impl_->objects->programPipelines().get(pipelineName)
        : nullptr;
    if (pipeline == nullptr || pipeline->vertexProgram != 0 ||
        (pipeline->taskProgram == 0 && pipeline->meshProgram == 0) ||
        !pipelineValidForDraw(*impl_->objects, *pipeline)) {
        return false;
    }
    reportMeshTasksDrawRefusal(
        "classic-draw-with-mesh-program", command,
        pipeline->meshProgram != 0 ? pipeline->meshProgram : pipeline->taskProgram,
        "the bound program pipeline has task or mesh stages and no vertex stage; "
        "they are drawn by the mesh-tasks drawing commands only");
    return true;
}

bool GLContext::drawMeshTasksRecords(GLProgramObject& program,
                                     const MeshTasksDrawCall* records,
                                     std::size_t count) {
    // GL 4.6 section 9.4.4: a rendering command into a draw framebuffer
    // object that is not complete is INVALID_FRAMEBUFFER_OPERATION, whether
    // or not it produces fragments.
    if (impl_->state->boundDrawFramebuffer() != 0 &&
        checkFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        pushError(GL_INVALID_FRAMEBUFFER_OPERATION);
        return false;
    }
    // GL 4.6 section 7.11: samplers of different types that use one texture
    // unit are INVALID_OPERATION at the rendering command, as for every draw.
    if (!impl_->validateCurrentProgramPipelineForDraw()) {
        return false;
    }
    // GL 4.6 section 10.9: conditional rendering discards the command.
    if (impl_->shouldSkipDrawForConditionalRender()) {
        return true;
    }
    // A zero count in any dimension launches no work group: such a record
    // draws nothing (EXT_mesh_shader X.6).
    bool anyWorkGroups = false;
    for (std::size_t i = 0; i < count; ++i) {
        if (records[i].groupsX != 0 && records[i].groupsY != 0 &&
            records[i].groupsZ != 0) {
            anyWorkGroups = true;
            break;
        }
    }
    if (!anyWorkGroups) {
        return true;
    }
    // A draw from the bound program pipeline (no program made current by
    // UseProgram): its task, mesh and fragment stages come from the programs
    // the pipeline holds for them (GL 4.6 section 7.4), and the draw path does
    // not compose them yet. Such a command draws nothing and names itself on
    // stderr; it is not a GL error.
    GLProgramPipelineObject* pipeline = nullptr;
    (void)activeMeshStageProgram(pipeline);
    if (pipeline != nullptr) {
        reportMeshTasksDrawRefusal(
            "pipeline-stages-not-composed", records[0].command, pipeline->meshProgram,
            "the stages of a program pipeline are not composed for mesh-tasks "
            "draws yet");
        return true;
    }
    // A clear of the default framebuffer that is still pending reaches
    // Metal before the first record's render pass, as before every other
    // drawing command: encoded after the draw it would overwrite the
    // draw's result.
    impl_->ensureDefaultDrawableForViewportExtent();
    impl_->encodePendingWork();
    impl_->noteDrawInQueryScope();
    const MeshTasksGroupLimits limits = meshTasksGroupLimits(
        *impl_->capabilities,
        meshTasksActiveTaskProgram(*impl_->objects, program, pipeline) != nullptr);
    const GLuint programName = pipeline != nullptr ? pipeline->meshProgram
                                                   : impl_->state->currentProgram();
    for (std::size_t i = 0; i < count; ++i) {
        const MeshTasksDrawCall& record = records[i];
        if (record.groupsX == 0 || record.groupsY == 0 || record.groupsZ == 0) {
            continue;
        }
        // EXT_mesh_shader X.6: counts read from the indirect buffer above
        // the limits make the results undefined. Such a record is not drawn
        // and is named on stderr; the command's other records are drawn.
        if (!meshTasksGroupsWithinLimits(limits, record.groupsX, record.groupsY,
                                         record.groupsZ)) {
            reportMeshTasksDrawRefusal(
                "indirect-record-above-limit", record.command, programName,
                "record " + std::to_string(record.drawIndex) + " has " +
                    std::to_string(record.groupsX) + " x " +
                    std::to_string(record.groupsY) + " x " +
                    std::to_string(record.groupsZ) +
                    " work groups, above the work group count limits");
            continue;
        }
        // A refused record has named itself on stderr and is not a GL error:
        // the command goes on with its next record.
        (void)encodeMeshTasksDraw(program, record);
    }
    return true;
}

bool GLContext::drawMeshTasks(GLuint numGroupsX, GLuint numGroupsY, GLuint numGroupsZ) {
    // EXT_mesh_shader X.6: INVALID_OPERATION when there is no active program
    // for the mesh shader stage: the program made current by UseProgram, or
    // the bound program pipeline's program for that stage.
    GLProgramPipelineObject* pipeline = nullptr;
    GLProgramObject* program = activeMeshStageProgram(pipeline);
    if (program == nullptr) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // INVALID_VALUE when a count exceeds MAX_{TASK,MESH}_WORK_GROUP_COUNT_EXT
    // or the product exceeds MAX_{TASK,MESH}_WORK_GROUP_TOTAL_COUNT_EXT: the
    // task stage's limits when a program is active for the task stage, the
    // mesh stage's otherwise.
    const MeshTasksGroupLimits limits = meshTasksGroupLimits(
        *impl_->capabilities,
        meshTasksActiveTaskProgram(*impl_->objects, *program, pipeline) != nullptr);
    if (!meshTasksGroupsWithinLimits(limits, numGroupsX, numGroupsY, numGroupsZ)) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    MeshTasksDrawCall call;
    call.groupsX = numGroupsX;
    call.groupsY = numGroupsY;
    call.groupsZ = numGroupsZ;
    call.drawIndex = 0;
    call.command = "glDrawMeshTasksEXT";
    return drawMeshTasksRecords(*program, &call, 1);
}

bool GLContext::drawMeshTasksIndirect(GLintptr indirect) {
    // EXT_mesh_shader X.6: one record at `indirect`; its errors are the
    // multi-draw command's for one tightly packed record.
    return multiDrawMeshTasksIndirect(indirect, 1, 0, "glDrawMeshTasksIndirectEXT");
}

bool GLContext::multiDrawMeshTasksIndirect(GLintptr indirect, GLsizei drawcount,
                                           GLsizei stride, const char* command) {
    // EXT_mesh_shader X.6, the errors of DrawMeshTasksIndirectEXT and of
    // MultiDrawMeshTasksIndirectEXT.
    // INVALID_OPERATION: no active program for the mesh shader stage.
    GLProgramPipelineObject* pipeline = nullptr;
    GLProgramObject* program = activeMeshStageProgram(pipeline);
    if (program == nullptr) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // INVALID_VALUE: indirect is negative or not a multiple of the size of
    // uint.
    if (indirect < 0 || (indirect % 4) != 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // INVALID_VALUE: stride is neither zero nor a multiple of four, or is
    // non-zero and less than the record's size.
    if (!meshTasksStrideValid(stride)) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // INVALID_VALUE: drawcount is not positive.
    if (drawcount <= 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // INVALID_OPERATION: zero is bound to DRAW_INDIRECT_BUFFER (in every
    // profile: the commands take no client-memory records).
    const GLuint indirectName = impl_->state->boundBuffer(GL_DRAW_INDIRECT_BUFFER);
    if (indirectName == 0) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // INVALID_OPERATION: the records would be sourced beyond the end of the
    // buffer.
    const GLBufferObject* indirectBuffer = impl_->objects->buffers().get(indirectName);
    if (indirectBuffer == nullptr || !indirectBuffer->instantiated ||
        !meshTasksRecordsFit(indirectBuffer->size, indirect, drawcount, stride)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    std::vector<MeshTasksDrawCall> records;
    if (!readMeshTasksIndirectRecords(*this, indirect, drawcount, stride, command, records)) {
        return false;
    }
    return drawMeshTasksRecords(*program, records.data(), records.size());
}

bool GLContext::multiDrawMeshTasksIndirectCount(GLintptr indirect, GLintptr drawcount,
                                                GLsizei maxdrawcount, GLsizei stride) {
    const char* command = "glMultiDrawMeshTasksIndirectCountEXT";
    // EXT_mesh_shader X.6, the errors of MultiDrawMeshTasksIndirectCountEXT,
    // with those of MultiDrawMeshTasksIndirectEXT: the latter's draw count
    // rule applies to maxdrawcount, its range rule to maxdrawcount records.
    // INVALID_OPERATION: no active program for the mesh shader stage.
    GLProgramPipelineObject* pipeline = nullptr;
    GLProgramObject* program = activeMeshStageProgram(pipeline);
    if (program == nullptr) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // INVALID_VALUE: indirect is negative or not a multiple of the size of
    // uint.
    if (indirect < 0 || (indirect % 4) != 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // INVALID_VALUE: stride is neither zero nor a multiple of four, or is
    // non-zero and less than the record's size.
    if (!meshTasksStrideValid(stride)) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // INVALID_VALUE: maxdrawcount is not positive.
    if (maxdrawcount <= 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // INVALID_VALUE: drawcount, the offset of the count, is negative or not
    // a multiple of four.
    if (drawcount < 0 || (drawcount % 4) != 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // INVALID_OPERATION: zero is bound to DRAW_INDIRECT_BUFFER.
    const GLuint indirectName = impl_->state->boundBuffer(GL_DRAW_INDIRECT_BUFFER);
    if (indirectName == 0) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // INVALID_OPERATION: no buffer is bound to PARAMETER_BUFFER, or reading
    // the count from it at drawcount is out of bounds.
    const GLuint parameterName = impl_->state->boundBuffer(GL_PARAMETER_BUFFER);
    const GLBufferObject* parameterBuffer = parameterName != 0
        ? impl_->objects->buffers().get(parameterName)
        : nullptr;
    if (parameterBuffer == nullptr || !parameterBuffer->instantiated ||
        static_cast<std::uint64_t>(drawcount) + sizeof(GLsizei) >
            static_cast<std::uint64_t>(std::max<GLsizeiptr>(parameterBuffer->size, 0))) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // INVALID_OPERATION: maxdrawcount records would be sourced beyond the
    // end of the indirect buffer.
    const GLBufferObject* indirectBuffer = impl_->objects->buffers().get(indirectName);
    if (indirectBuffer == nullptr || !indirectBuffer->instantiated ||
        !meshTasksRecordsFit(indirectBuffer->size, indirect, maxdrawcount, stride)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // The count, read on the CPU after the GPU work that writes the
    // parameter buffer, and clamped to maxdrawcount: draws stop after
    // maxdrawcount records.
    GLsizei actualDrawcount = 0;
    if (!resolveIndirectDrawCount(drawcount, maxdrawcount, actualDrawcount)) {
        return false;
    }
    std::vector<MeshTasksDrawCall> records;
    if (!readMeshTasksIndirectRecords(*this, indirect, actualDrawcount, stride, command, records)) {
        return false;
    }
    return drawMeshTasksRecords(*program, records.data(), records.size());
}
