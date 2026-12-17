// This file is textually included by GLContextDraw.inc.mm. Do not compile it directly.
// It holds the GL_EXT_mesh_shader draw encoder: one draw of a program linked
// from a mesh shader, an optional task shader and an optional fragment shader
// (GLProgramObject::MeshPipelineExecutable), or of the stages a program
// pipeline holds for those stages (GLContext::MeshTasksPipelineStages), for
// one record of a mesh-tasks draw command (GLContext::MeshTasksDrawCall).

namespace {

// GL_EXT_mesh_shader X.7 and 13.Y: the mesh function of a mesh pipeline
// program, rewritten to count for the queries whose counts mesh-tasks draws
// make on the GPU. Invocation 0 of each mesh work group adds the work group's
// invocations when the work group starts and, once the counts
// SetMeshOutputsEXT set are final, the primitives the work group emits and a
// one when it emits any, to running totals in a buffer argument at a slot no
// other argument takes (_appgl_MeshQueryTotals: three 64-bit totals, each a
// low and a high 32-bit word; an addition that wraps the low word carries
// into the high one). The rewrite anchors on the two statements the
// translator emits around a mesh function's outputs: the primitive count set
// to zero as the function starts, and set_primitive_count after the barrier
// that follows the shader's own code. False, with the reason, when the text
// does not hold each of them exactly once in the entry point.
constexpr const char* kMeshQueryTotalsArgument = "_appgl_MeshQueryTotals";
constexpr const char* kMeshQueryAddFunction = "_appgl_MeshQueryAdd";

bool meshFunctionMslWithQueryCounters(const std::string& msl,
                                      std::uint32_t invocationsPerWorkGroup,
                                      std::string& out, std::string& reason) {
    static const std::string kStartStatement =
        "if (gl_LocalInvocationIndex == 0) spvMeshSizes.y = 0u;";
    static const std::string kCountStatement =
        "spvMesh.set_primitive_count(spvMeshSizes.y);";
    out.clear();
    if (msl.find(kMeshQueryTotalsArgument) != std::string::npos ||
        msl.find(kMeshQueryAddFunction) != std::string::npos) {
        reason = "the mesh function already uses the names of the counters";
        return false;
    }
    // The entry point: the first "main0(" that does not end a longer name,
    // declared on a line of its own that starts with the mesh attribute.
    std::size_t open = std::string::npos;
    for (std::size_t at = msl.find("main0("); at != std::string::npos;
         at = msl.find("main0(", at + 1)) {
        const char before = at > 0 ? msl[at - 1] : ' ';
        if (std::isalnum(static_cast<unsigned char>(before)) || before == '_') {
            continue;
        }
        open = at + std::strlen("main0");
        break;
    }
    if (open == std::string::npos) {
        reason = "no entry point main0 in the mesh function";
        return false;
    }
    const std::size_t declarationLine = msl.rfind('\n', open);
    const std::size_t declaration =
        declarationLine == std::string::npos ? 0 : declarationLine + 1;
    if (msl.compare(declaration, std::strlen("[[mesh]]"), "[[mesh]]") != 0) {
        reason = "the entry point's line does not start with the mesh attribute";
        return false;
    }
    std::size_t close = std::string::npos;
    int depth = 0;
    for (std::size_t i = open; i < msl.size(); ++i) {
        if (msl[i] == '(') {
            ++depth;
        } else if (msl[i] == ')' && --depth == 0) {
            close = i;
            break;
        }
    }
    const std::size_t body = close == std::string::npos
        ? std::string::npos
        : msl.find_first_not_of(" \t\r\n", close + 1);
    if (body == std::string::npos || msl[body] != '{') {
        reason = "the entry point's parameter list or body was not found";
        return false;
    }
    auto onceAfter = [&msl](const std::string& statement, std::size_t from) {
        const std::size_t at = msl.find(statement);
        if (at == std::string::npos || at < from ||
            msl.find(statement, at + 1) != std::string::npos) {
            return std::string::npos;
        }
        return at;
    };
    const std::size_t start = onceAfter(kStartStatement, body);
    const std::size_t count = onceAfter(kCountStatement, body);
    if (start == std::string::npos || count == std::string::npos || count < start) {
        reason = "the statements around the mesh outputs were not found once each";
        return false;
    }
    auto indentOf = [&msl](std::size_t at, std::string& indent) {
        const std::size_t line = msl.rfind('\n', at);
        const std::size_t first = line == std::string::npos ? 0 : line + 1;
        indent = msl.substr(first, at - first);
        return indent.find_first_not_of(" \t") == std::string::npos;
    };
    std::string startIndent;
    std::string countIndent;
    if (!indentOf(start, startIndent) || !indentOf(count, countIndent)) {
        reason = "a statement around the mesh outputs does not start its line";
        return false;
    }
    // The highest buffer slot no argument of the entry point takes.
    bool used[31] = {};
    for (std::size_t at = msl.find("[[buffer(", open);
         at != std::string::npos && at < close;
         at = msl.find("[[buffer(", at + 1)) {
        std::size_t cursor = at + std::strlen("[[buffer(");
        std::uint32_t slot = 0;
        bool digits = false;
        while (cursor < close &&
               std::isdigit(static_cast<unsigned char>(msl[cursor]))) {
            slot = slot * 10u + static_cast<std::uint32_t>(msl[cursor] - '0');
            digits = true;
            ++cursor;
        }
        if (digits && slot <= 30u) {
            used[slot] = true;
        }
    }
    int slot = 30;
    while (slot >= 0 && used[slot]) {
        --slot;
    }
    if (slot < 0) {
        reason = "every buffer slot of the mesh function is taken";
        return false;
    }
    const bool hasParameters =
        msl.find_first_not_of(" \t\r\n", open + 1) < close;
    const std::string totals = kMeshQueryTotalsArgument;
    const std::string add = kMeshQueryAddFunction;
    const std::string helper =
        "static inline __attribute__((always_inline))\n"
        "void " + add + "(device atomic_uint* counter, uint value)\n"
        "{\n"
        "    const uint previous = atomic_fetch_add_explicit(&counter[0], value, memory_order_relaxed);\n"
        "    if (previous > 0xFFFFFFFFu - value)\n"
        "    {\n"
        "        atomic_fetch_add_explicit(&counter[1], 1u, memory_order_relaxed);\n"
        "    }\n"
        "}\n\n";
    const std::string parameter =
        std::string(hasParameters ? ", " : "") + "device atomic_uint* " + totals +
        " [[buffer(" + std::to_string(slot) + ")]]";
    const std::string atStart =
        "\n" + startIndent + "if (gl_LocalInvocationIndex == 0) " + add + "(&" + totals +
        "[0], " + std::to_string(invocationsPerWorkGroup) + "u);";
    const std::string beforeCount =
        "if (gl_LocalInvocationIndex == 0)\n" +
        countIndent + "{\n" +
        countIndent + "    " + add + "(&" + totals + "[2], spvMeshSizes.y);\n" +
        countIndent + "    " + add + "(&" + totals + "[4], 1u);\n" +
        countIndent + "}\n" + countIndent;
    const std::size_t startEnd = start + kStartStatement.size();
    out.reserve(msl.size() + helper.size() + parameter.size() + atStart.size() +
                beforeCount.size());
    out.append(msl, 0, declaration);
    out.append(helper);
    out.append(msl, declaration, close - declaration);
    out.append(parameter);
    out.append(msl, close, startEnd - close);
    out.append(atStart);
    out.append(msl, startEnd, count - startEnd);
    out.append(beforeCount);
    out.append(msl, count, std::string::npos);
    return true;
}

}  // namespace

bool GLContext::encodeMeshTasksDraw(GLProgramObject& program,
                                    const MeshTasksDrawCall& call) {
    // One record is one Metal drawMeshThreadgroups of the object, mesh and
    // fragment functions the program's link compiled. The draw's state is
    // captured as for a translated draw (fixed-function state, framebuffer
    // targets, fragment output locations), each stage's resources are
    // resolved by the translated route's resolvers, and the frame graph
    // encodes the draw into the frame's current command buffer: no wait is
    // added for the draw. A record that cannot be drawn right is refused by
    // name and draws nothing.
    using MeshKind = GLProgramObject::MeshPipelineExecutable::Kind;
    // A draw from a program pipeline (call.pipelineStages) runs each stage
    // from the program the pipeline holds for it, with that program's
    // uniforms and resource bindings: `program` holds the mesh stage, and the
    // pipeline's composition holds the functions the stages draw with.
    // Otherwise every stage is `program`'s own.
    const MeshTasksPipelineStages* pipelineStages = call.pipelineStages;
    auto& mesh = pipelineStages != nullptr
        ? pipelineStages->composition->executable
        : program.meshPipeline;
    GLProgramObject& taskProgram =
        pipelineStages != nullptr && pipelineStages->task != nullptr
            ? *pipelineStages->task
            : program;
    GLProgramObject& fragmentProgram =
        pipelineStages != nullptr && pipelineStages->fragment != nullptr
            ? *pipelineStages->fragment
            : program;
    const GLuint programName = pipelineStages != nullptr
        ? pipelineStages->meshProgramName
        : (impl_->state != nullptr ? impl_->state->currentProgram() : 0u);
    auto refuse = [&](const char* reason, const std::string& detail) {
        reportMeshTasksDrawRefusal(reason, call.command, programName, detail);
        return false;
    };
    if (impl_->state == nullptr || impl_->objects == nullptr ||
        impl_->frameGraph == nullptr) {
        return refuse("no-render-target", "the context has no Metal frame graph");
    }
    const bool hasTaskStage = mesh.kind == MeshKind::TaskMesh;
    if (!program.linked || !program.isMeshPipelineProgram() ||
        mesh.meshFunction == nullptr ||
        (hasTaskStage && mesh.taskFunction == nullptr) ||
        (mesh.hasFragmentStage && mesh.fragmentFunction == nullptr)) {
        return refuse("program-not-executable",
                      "the program holds no linked mesh pipeline executable");
    }
    if (call.firstGroupX != 0 || call.firstGroupY != 0 || call.firstGroupZ != 0) {
        return refuse("work-group-offset",
                      "a record that starts at a work group other than zero is "
                      "not drawn");
    }
    if (call.groupsX == 0 || call.groupsY == 0 || call.groupsZ == 0) {
        // A zero count generates no work group (EXT_mesh_shader X.6).
        return true;
    }
    // GL 4.6 section 14.6.4: in polygon mode POINT the vertices of a polygon
    // are drawn as points. The triangles a mesh function emits keep their
    // topology in Metal, which has no point fill mode, so a draw in which a
    // face that is not culled is in that mode is not made yet; with
    // rasterization discarded nothing is drawn and the draw runs its stages.
    {
        const auto& raster = impl_->state->rasterState();
        const bool culling = impl_->state->isEnabled(GL_CULL_FACE);
        const bool frontDrawn = !culling || (raster.cullFaceMode != GL_FRONT &&
                                             raster.cullFaceMode != GL_FRONT_AND_BACK);
        const bool backDrawn = !culling || (raster.cullFaceMode != GL_BACK &&
                                            raster.cullFaceMode != GL_FRONT_AND_BACK);
        if (mesh.outputType == GL_TRIANGLES &&
            ((frontDrawn && raster.polygonModeFront == GL_POINT) ||
             (backDrawn && raster.polygonModeBack == GL_POINT)) &&
            !impl_->state->isEnabled(GL_RASTERIZER_DISCARD)) {
            return refuse("polygon-mode-point",
                          "polygon mode POINT is not applied to the triangles "
                          "of mesh draws yet");
        }
        // GL_NV_fill_rectangle: in the FILL_RECTANGLE_NV mode each triangle
        // is rasterized as its window-aligned bounding box; the triangles a
        // mesh function emits reach the rasterizer as they are.
        if (mesh.outputType == GL_TRIANGLES && (frontDrawn || backDrawn) &&
            impl_->state->fillRectangleRasterization() &&
            !impl_->state->isEnabled(GL_RASTERIZER_DISCARD)) {
            appglReportFillRectangleRefusal("mesh-tasks", "triangles-not-filled");
            return refuse("polygon-mode-fill-rectangle",
                          "polygon mode FILL_RECTANGLE_NV is not applied to the "
                          "triangles of mesh draws");
        }
    }
    // Each stage's reflection is its own program's (equal to the copy a
    // pipeline's composition holds), so that its resources resolve against
    // that program's members.
    const ShaderReflection* stageReflections[3] = {
        hasTaskStage ? &taskProgram.meshPipeline.taskReflection : nullptr,
        &program.meshPipeline.meshReflection,
        mesh.hasFragmentStage ? &fragmentProgram.fragmentReflection : nullptr,
    };
    // Storage blocks holding double-precision values are carried through a
    // transport copy that the mesh route does not write back yet.
    for (const ShaderReflection* reflection : stageReflections) {
        if (reflection == nullptr) {
            continue;
        }
        for (const auto& block : reflection->storageBuffers) {
            if (resourceNeedsFp64BindingShim(*reflection, block)) {
                return refuse("fp64-storage-block",
                              "storage block " + block.name +
                              " holds double-precision values; such blocks "
                              "are not bound for mesh draws yet");
            }
        }
    }

    // The draw's state, as the translated draw builders capture it. The
    // record's gl_DrawID reaches the task and mesh stages through
    // _appgl_DrawID, written with the other synthesized uniforms before the
    // default blocks are packed.
    thread_local TranslatedDrawInfo meshDrawState;
    resetReusableTranslatedDrawInfo(meshDrawState);
    TranslatedDrawInfo& tdi = meshDrawState;
    populateTranslatedDrawFixedFunctionState(
        tdi, *impl_->state, GL_SHADING_RATE_1X1_PIXELS_EXT, this);
    assignTranslatedDrawProgramMsl(tdi, fragmentProgram);
    tdi.vertexMSL = nullptr;
    tdi.vertexReflection = nullptr;
    tdi.fragmentReflection =
        mesh.hasFragmentStage ? &fragmentProgram.fragmentReflection : nullptr;
    tdi.mode = mesh.outputType;
    tdi.program = programName;
    // A mesh shader that writes the viewport index selects among every
    // viewport and scissor rectangle; the frame graph binds the arrays when
    // they hold more than one entry, so they are taken whole here even when
    // the entries agree.
    if (tdi.viewportArrayCount <= 1 &&
        meshFunctionWritesViewportIndex(mesh.meshMSL)) {
        appgl::GLStateTracker::IndexedViewportEntry viewports[
            TranslatedDrawInfo::kMaxDrawViewports];
        std::size_t viewportCount = 0;
        impl_->state->getViewportArray(
            viewports, TranslatedDrawInfo::kMaxDrawViewports, &viewportCount);
        if (viewportCount > 1) {
            for (std::size_t i = 0; i < viewportCount; ++i) {
                tdi.viewportArray[i].originX = viewports[i].x;
                tdi.viewportArray[i].originY = viewports[i].y;
                tdi.viewportArray[i].width = viewports[i].width;
                tdi.viewportArray[i].height = viewports[i].height;
                tdi.viewportArray[i].depthNear = viewports[i].depthNear;
                tdi.viewportArray[i].depthFar = viewports[i].depthFar;
            }
            tdi.viewportArrayCount = viewportCount;
            appgl::GLStateTracker::IndexedScissorEntry scissors[
                TranslatedDrawInfo::kMaxDrawViewports];
            std::size_t scissorCount = 0;
            impl_->state->getScissorArray(
                scissors, TranslatedDrawInfo::kMaxDrawViewports, &scissorCount);
            for (std::size_t i = 0; i < std::min(viewportCount, scissorCount); ++i) {
                tdi.scissorArray[i].x = scissors[i].x;
                tdi.scissorArray[i].y = scissors[i].y;
                tdi.scissorArray[i].width = scissors[i].width;
                tdi.scissorArray[i].height = scissors[i].height;
                tdi.scissorArray[i].enabled = scissors[i].enabled;
            }
        }
    }
    impl_->prepareBindingConstructionUniformBuffers(
        fragmentProgram, programName, call.drawIndex, tdi, "mesh-tasks-draw");
    // The default uniform blocks of the task and mesh stages, each packed
    // from the uniforms of the program that holds the stage into that
    // program's executable. A pipeline's task or mesh program that is not its
    // fragment program gets the record's gl_DrawID written the same way
    // first.
    auto packStageUniforms = [&](GLProgramObject& owner) {
        auto& executable = owner.meshPipeline;
        if (&owner != &fragmentProgram) {
            thread_local TranslatedDrawInfo ownerScratch;
            resetReusableTranslatedDrawInfo(ownerScratch);
            impl_->prepareBindingConstructionUniformBuffers(
                owner, programName, call.drawIndex, ownerScratch, "mesh-tasks-draw");
        }
        if (!executable.uniformLayoutsComputed) {
            computeStageUniformLayout(executable.taskUniformLayout,
                                      executable.taskReflection, owner.uniforms);
            computeStageUniformLayout(executable.meshUniformLayout,
                                      executable.meshReflection, owner.uniforms);
            executable.uniformLayoutsComputed = true;
            executable.packedUniformGeneration = 0;
        }
        if (executable.packedUniformGeneration != owner.uniformValueGeneration) {
            if (owner.meshPipelineHasTaskStage()) {
                buildStageUniformBuffer(executable.cachedTaskUniformBuffer,
                                        executable.taskReflection, owner.uniformValues,
                                        executable.taskUniformLayout);
            } else {
                executable.cachedTaskUniformBuffer.clear();
            }
            buildStageUniformBuffer(executable.cachedMeshUniformBuffer,
                                    executable.meshReflection, owner.uniformValues,
                                    executable.meshUniformLayout);
            executable.packedUniformGeneration = owner.uniformValueGeneration;
        }
    };
    packStageUniforms(program);
    if (hasTaskStage && &taskProgram != &program) {
        packStageUniforms(taskProgram);
    }

    // Framebuffer targets, as the translated draw builders resolve them.
    const GLuint drawFboName = impl_->state->boundDrawFramebuffer();
    if (drawFboName != 0) {
        GLsizei fboW = 0, fboH = 0;
        void* fboDSTex = nullptr;
        std::uint32_t fboArrayLen = 0;
        std::uint32_t fboDSSlice = 0;
        std::uint32_t fboDSLevel = 0;
        std::array<void*, 7> extraColTex = {};
        std::array<std::uint32_t, 8> colSlices = {};
        std::array<std::uint32_t, 8> colLevels = {};
        std::array<TranslatedDrawInfo::FboColorAlphaMode, 8> colAlphaModes = {};
        void* fboColTex = impl_->resolveFBOColorTarget(
            fboW, fboH, fboDSTex, &fboArrayLen,
            &extraColTex, &colSlices, &colLevels,
            &colAlphaModes,
            &fboDSSlice, &fboDSLevel);
        if (fboColTex != nullptr || fboDSTex != nullptr ||
            std::any_of(extraColTex.begin(), extraColTex.end(),
                        [](void* tex) { return tex != nullptr; })) {
            tdi.fboColorTexture = fboColTex;
            tdi.fboAdditionalColorTextures = extraColTex;
            tdi.fboColorSlices = colSlices;
            tdi.fboColorLevels = colLevels;
            tdi.fboColorAlphaModes = colAlphaModes;
            tdi.fboColorArrayLength = fboArrayLen;
            tdi.fboDepthStencilTexture = fboDSTex;
            tdi.fboStencilTexture = impl_->resolveFBOSeparateStencilTarget(
                &tdi.fboStencilSlice, &tdi.fboStencilLevel);
            tdi.fboDepthStencilSlice = fboDSSlice;
            tdi.fboDepthStencilLevel = fboDSLevel;
            tdi.fboWidth = fboW;
            tdi.fboHeight = fboH;
        }
    }
    impl_->applyAttachmentlessDrawTarget(tdi, drawFboName);
    if (drawFboName != 0) {
        // A framebuffer without a depth (stencil) image has no depth
        // (stencil) test, as for every translated draw.
        if (const GLFramebufferObject* drawFbo =
                impl_->objects->framebuffers().get(drawFboName)) {
            auto attachmentLive = [&](GLenum attachment) {
                auto it = drawFbo->attachments.find(attachment);
                return it != drawFbo->attachments.end() &&
                       it->second.kind != GLFramebufferAttachment::Kind::None &&
                       it->second.object != 0;
            };
            if (!attachmentLive(GL_DEPTH_ATTACHMENT) &&
                !attachmentLive(GL_DEPTH_STENCIL_ATTACHMENT)) {
                tdi.depthTestEnabled = false;
                tdi.depthWriteMask = false;
            }
            if (!attachmentLive(GL_STENCIL_ATTACHMENT) &&
                !attachmentLive(GL_DEPTH_STENCIL_ATTACHMENT)) {
                tdi.stencilTestEnabled = false;
            }
        }
    }

    // Each stage's textures, samplers, uniform blocks and storage blocks,
    // resolved one stage at a time: the task and mesh stages as the vertex
    // stage is (no implicit level of detail), the fragment stage as itself.
    // Storage images are resolved with each stage's own Metal text and join
    // the stage's textures; the images any stage reads or writes are kept
    // for the draw's hazard tracking.
    appgl::MetalFrameGraph::MetalMeshTasksDrawInfo info;
    thread_local TranslatedDrawInfo stageScratch;
    std::vector<GLuint> writtenImageTextureNames;
    // The atomic counter buffers a stage references (GL 4.6 section 7.7): the
    // buffer bound to each counter binding, live, at 8 + binding in the
    // object and mesh functions (the compute stage's slots). The fragment
    // function's are resolved with the translated route's (22 + binding).
    auto appendStageAtomicCounters =
        [&](const GLProgramObject& owner, GLbitfield referencedBit,
            std::vector<TranslatedDrawInfo::AtomicCounterBinding>& out) {
            for (const auto& counterBuffer : owner.resourceAtomicCounterBuffers) {
                if ((counterBuffer.referencedBy & referencedBit) == 0 ||
                    counterBuffer.binding < 0) {
                    continue;
                }
                const GLuint binding = static_cast<GLuint>(counterBuffer.binding);
                const GLIndexedBufferBinding bound =
                    impl_->state->indexedBufferBinding(GL_ATOMIC_COUNTER_BUFFER, binding);
                if (bound.buffer == 0) {
                    continue;
                }
                GLBufferObject* buffer = impl_->objects->buffers().get(bound.buffer);
                if (buffer == nullptr || buffer->metalBuffer == nullptr) {
                    continue;
                }
                impl_->drainPendingGpuProducers({
                    {GLContext::Impl::GpuResourceAccess::Kind::Buffer,
                     bound.buffer, kProducerAll},
                });
                TranslatedDrawInfo::AtomicCounterBinding counters;
                counters.metalSlot = computeAtomicCounterMetalSlot(binding);
                counters.metalBuffer = buffer->metalBuffer;
                counters.glBufferName = bound.buffer;
                counters.offset = static_cast<std::size_t>(bound.offset);
                out.push_back(counters);
            }
        };
    // `program` in here is the program that holds the stage: each stage's
    // samplers, uniform blocks, storage blocks, storage images and atomic
    // counters resolve against its own program's uniforms and binding points.
    auto resolveStage =
        [&](GLProgramObject& program, const ShaderReflection* reflection,
            const std::string* msl, bool fragmentStage, GLbitfield referencedBit,
            appgl::MetalFrameGraph::MetalMeshTasksDrawInfo::StageResources& out) {
            out.msl = msl;
            if (reflection == nullptr) {
                return;
            }
            resetReusableTranslatedDrawInfo(stageScratch);
            stageScratch.program = 0;
            if (fragmentStage) {
                stageScratch.fragmentReflection = reflection;
                stageScratch.fragmentMSL = msl;
            } else {
                stageScratch.vertexReflection = reflection;
                stageScratch.vertexMSL = msl;
            }
            impl_->resolveSamplerBindings(program, stageScratch);
            impl_->resolveUBOBindings(program, stageScratch);
            impl_->resolveSSBOBindings(program, stageScratch);
            impl_->resolveImageBindings(program, stageScratch,
                                        fragmentStage ? nullptr : msl,
                                        fragmentStage ? msl : nullptr);
            writtenImageTextureNames.insert(
                writtenImageTextureNames.end(),
                stageScratch.writtenImageTextureNames.begin(),
                stageScratch.writtenImageTextureNames.end());
            if (fragmentStage) {
                markDefaultFramebufferFboColorSampleYFlip(
                    stageScratch, impl_->objects.get(), drawFboName);
            }
            out.textures = fragmentStage ? stageScratch.fragmentTextures
                                         : stageScratch.vertexTextures;
            out.uniformBlocks = stageScratch.uboBindings;
            out.storageBlocks = stageScratch.ssboBindings;
            out.atomicCounters.clear();
            if (fragmentStage) {
                for (const auto& counters : stageScratch.atomicCounterBindings) {
                    if (counters.isFragment) {
                        out.atomicCounters.push_back(counters);
                    }
                }
            } else {
                appendStageAtomicCounters(program, referencedBit, out.atomicCounters);
            }
            out.multisampleSampleCounts =
                stageScratch.multisampleStorageImageSampleCounts;
            out.usesMultisampleSampleCounts = fragmentStage
                ? stageScratch.fragmentUsesMultisampleStorageImageSampleCounts
                : stageScratch.vertexUsesMultisampleStorageImageSampleCounts;
            out.multisampleSampleCountSlot = fragmentStage
                ? stageScratch.fragmentMultisampleStorageImageSampleCountSlot
                : stageScratch.vertexMultisampleStorageImageSampleCountSlot;
        };
    // GL_REFERENCED_BY_*: 0x40 task, 0x80 mesh, 0x02 fragment.
    resolveStage(taskProgram, stageReflections[0], &mesh.taskMSL, false, 0x40,
                 info.object);
    resolveStage(program, stageReflections[1], &mesh.meshMSL, false, 0x80, info.mesh);
    resolveStage(fragmentProgram, stageReflections[2], &fragmentProgram.fragmentMSL,
                 true, 0x02, info.fragment);
    // A storage buffer one stage writes is bound as the live buffer in every
    // stage of the draw, never as a snapshot taken before the draw.
    {
        std::unordered_set<GLuint> writtenBuffers;
        for (auto* stage : {&info.object, &info.mesh, &info.fragment}) {
            for (const auto& block : stage->storageBlocks) {
                if (block.shaderWrites) {
                    writtenBuffers.insert(block.glBufferName);
                }
            }
        }
        for (auto* stage : {&info.object, &info.mesh, &info.fragment}) {
            for (auto& block : stage->storageBlocks) {
                if (!block.shaderWrites &&
                    writtenBuffers.count(block.glBufferName) != 0) {
                    block.shaderWrites = true;
                    block.ownedData.clear();
                }
            }
        }
    }
    info.object.uniformData = taskProgram.meshPipeline.cachedTaskUniformBuffer.data();
    info.object.uniformSize = taskProgram.meshPipeline.cachedTaskUniformBuffer.size();
    info.mesh.uniformData = program.meshPipeline.cachedMeshUniformBuffer.data();
    info.mesh.uniformSize = program.meshPipeline.cachedMeshUniformBuffer.size();
    info.fragment.uniformData = tdi.fragmentUniformData;
    info.fragment.uniformSize = tdi.fragmentUniformSize;
    info.program = programName;
    info.objectFunction = hasTaskStage ? mesh.taskFunction : nullptr;
    info.meshFunction = mesh.meshFunction;
    info.fragmentFunction = mesh.hasFragmentStage ? mesh.fragmentFunction : nullptr;
    info.objectThreads = mesh.taskLocalSize;
    info.meshThreads = mesh.meshLocalSize;
    info.groups = {call.groupsX, call.groupsY, call.groupsZ};
    info.payloadBytes = hasTaskStage
        ? std::max(mesh.taskPayloadBytes, mesh.meshPayloadBytes)
        : mesh.meshPayloadBytes;
    info.outputType = mesh.outputType;
    info.depthClampEnabled = impl_->state->isEnabled(GL_DEPTH_CLAMP);
    info.programPointSizeEnabled = impl_->state->isEnabled(GL_PROGRAM_POINT_SIZE);
    // GL 4.6 section 9.8: a framebuffer is layered when every populated
    // attachment is a whole layered texture level.
    info.layeredFramebuffer = false;
    if (drawFboName != 0) {
        if (const GLFramebufferObject* drawFbo =
                impl_->objects->framebuffers().get(drawFboName)) {
            bool populated = false;
            bool everyLayered = true;
            for (const auto& kv : drawFbo->attachments) {
                const GLFramebufferAttachment& attachment = kv.second;
                if (attachment.kind == GLFramebufferAttachment::Kind::None ||
                    attachment.object == 0) {
                    continue;
                }
                populated = true;
                everyLayered = everyLayered &&
                    attachment.kind == GLFramebufferAttachment::Kind::Texture &&
                    attachment.layered && !attachment.multiview;
            }
            info.layeredFramebuffer = populated && everyLayered;
        }
    }
    info.state = &tdi;
    info.pipelineStateCache = &mesh.pipelineStateCache;
    info.pipelineStateKeys = &mesh.pipelineStateKeys;
    info.gridSplitMeshFunction = &mesh.gridSplitMeshFunction;
    info.gridSplitMeshMSL = &mesh.gridSplitMeshMSL;
    info.gridSplitRefusal = &mesh.gridSplitRefusal;
    info.variantMeshFunctions = &mesh.variantMeshFunctions;
    info.taskGridReport = &mesh.taskGridReport;
    info.command = call.command;
    if (hasTaskStage && !mesh.taskGridClampRefusal.empty() &&
        !mesh.taskGridClampRefusalNamed) {
        // Drawn as linked: its task work groups' launches above the device's
        // mesh grid limit are not kept within it (named once per program).
        mesh.taskGridClampRefusalNamed = true;
        std::fprintf(stderr,
                     "[APPGL mesh-draw-clamped] reason=task-grid-not-checked command=%s program=%u "
                     "count=1 detail=%s\n",
                     call.command != nullptr ? call.command : "(none)", programName,
                     mesh.taskGridClampRefusal.c_str());
    }

    // OVR_multiview: the views of the draw framebuffer's multiview
    // attachments (completeness makes the count the same for every populated
    // attachment); a framebuffer without one has one view. A record drawn
    // into more views than MAX_MESH_MULTIVIEW_VIEW_COUNT_EXT is not drawn.
    std::uint32_t viewCount = 1;
    if (drawFboName != 0) {
        if (const GLFramebufferObject* drawFbo =
                impl_->objects->framebuffers().get(drawFboName)) {
            for (const auto& kv : drawFbo->attachments) {
                const GLFramebufferAttachment& attachment = kv.second;
                if (attachment.multiview &&
                    attachment.kind == GLFramebufferAttachment::Kind::Texture &&
                    attachment.object != 0 && attachment.numViews > 1) {
                    viewCount = std::max(
                        viewCount, static_cast<std::uint32_t>(attachment.numViews));
                }
            }
        }
    }
    if (viewCount > 1) {
        GLint maxViews = 1;
        if (impl_->capabilities == nullptr ||
            !impl_->capabilities->queryInteger(GL_MAX_MESH_MULTIVIEW_VIEW_COUNT_EXT,
                                               &maxViews) ||
            maxViews < 1) {
            maxViews = 1;
        }
        if (viewCount > static_cast<std::uint32_t>(maxViews)) {
            return refuse("multiview-view-count",
                          "the draw framebuffer has " + std::to_string(viewCount) +
                              " views; MAX_MESH_MULTIVIEW_VIEW_COUNT_EXT is " +
                              std::to_string(maxViews));
        }
    }

    // EXT_mesh_shader X.7 and 13.Y: while a query whose counts mesh-tasks
    // draws make on the GPU is active, the draw takes the program's mesh
    // function rewritten to count (made at the first such draw and kept with
    // the executable) and binds the running totals. A draw that cannot count
    // is drawn without counting and named on stderr.
    if (meshDrawCountsWanted()) {
        if (mesh.countingMeshFunction == nullptr && mesh.countingMeshRefusal.empty()) {
            std::string countingMSL;
            std::string reason;
            const std::uint32_t invocations =
                mesh.meshLocalSize[0] * mesh.meshLocalSize[1] * mesh.meshLocalSize[2];
            if (!meshFunctionMslWithQueryCounters(mesh.meshMSL, invocations,
                                                  countingMSL, reason)) {
                mesh.countingMeshRefusal = reason;
            } else {
                std::string error;
                void* function =
                    impl_->frameGraph->compileMeshStageMSLFunction(countingMSL, &error);
                if (function == nullptr) {
                    mesh.countingMeshRefusal =
                        "the counting mesh function did not compile: " + error;
                } else {
                    mesh.countingMeshFunction = function;
                    mesh.countingMeshMSL = std::move(countingMSL);
                }
            }
        }
        if (mesh.countingMeshFunction == nullptr) {
            reportMeshTasksQueryNotCounted("counting-function-refused", call.command,
                                           programName, mesh.countingMeshRefusal);
        } else if (!prepareMeshDrawCounting()) {
            reportMeshTasksQueryNotCounted(
                "counting-buffers-unavailable", call.command, programName,
                "the running totals or their snapshots could not be kept");
        } else {
            info.meshFunction = mesh.countingMeshFunction;
            info.mesh.msl = &mesh.countingMeshMSL;
            info.countQueries = true;
            // A grid split into several Metal draws counts through a split
            // function made from the counting text, kept apart from the one
            // made from the program's own text.
            info.gridSplitMeshFunction = &mesh.gridSplitCountingMeshFunction;
            info.gridSplitMeshMSL = &mesh.gridSplitCountingMeshMSL;
            info.gridSplitRefusal = &mesh.gridSplitCountingRefusal;
        }
    }

    // Work recorded on the CPU side of the draw framebuffer reaches Metal
    // first, as before every translated draw: the default framebuffer's
    // authoritative CPU copy, and deferred clears of its attachments.
    if (drawFboName == 0 &&
        impl_->defaultFramebufferShadowValid &&
        !impl_->defaultFbShadowClearPending &&
        impl_->defaultFramebufferShadowWidth > 0 &&
        impl_->defaultFramebufferShadowHeight > 0) {
        const std::size_t shadowRowBytes =
            static_cast<std::size_t>(impl_->defaultFramebufferShadowWidth) * 4u;
        const std::size_t shadowByteCount =
            shadowRowBytes *
            static_cast<std::size_t>(impl_->defaultFramebufferShadowHeight);
        if (!impl_->defaultFramebufferRGBA8.empty() &&
            impl_->defaultFramebufferRGBA8.size() >= shadowByteCount) {
            (void)impl_->frameGraph->writeDefaultColorRegion(
                0, 0,
                impl_->defaultFramebufferShadowWidth,
                impl_->defaultFramebufferShadowHeight,
                impl_->defaultFramebufferRGBA8.data(),
                shadowRowBytes);
        }
    }
    if (!impl_->materializeLazyFboCanonicalClearsForDrawFramebuffer(drawFboName)) {
        return refuse("no-render-target",
                      "a deferred clear of the draw framebuffer was not written");
    }
    impl_->keepDrawFramebufferDepthStencilRowOrder(
        tdi.clipOrigin == GL_LOWER_LEFT,
        Impl::drawStateWritesDepth(tdi),
        Impl::drawStateWritesStencil(tdi),
        "mesh-draw");
    // Each colour image keeps one row order before the draw stores its rows
    // in the order its records name after it (keepDrawFramebufferColorRowOrder):
    // top-first under either origin. A draw whose fragment stage samples one
    // of its own colour images runs in Metal's row order and leaves marks
    // of its own (below): it is left as it is.
    if (const GLFramebufferObject* drawFbo =
            impl_->objects->framebuffers().get(drawFboName)) {
        bool samplesOwnColorImage = false;
        for (const auto& kv : drawFbo->attachments) {
            if (samplesOwnColorImage || !isColorAttachment(kv.first) ||
                kv.second.kind != GLFramebufferAttachment::Kind::Texture) {
                continue;
            }
            const auto self = impl_->resolveTextureAttachmentStorage(kv.second);
            if (!self.valid || self.storageTexture == nullptr ||
                self.storageTexture->metalTexture == nullptr) {
                continue;
            }
            for (const auto& binding : info.fragment.textures) {
                if (binding.metalTexture == self.storageTexture->metalTexture) {
                    samplesOwnColorImage = true;
                    break;
                }
            }
        }
        if (!samplesOwnColorImage) {
            impl_->keepDrawFramebufferColorRowOrder(
                tdi.clipOrigin == GL_LOWER_LEFT ||
                    translatedDrawMapsUpperLeftInClipSpace(tdi),
                "mesh-draw");
        }
    }
    // An image a stage writes takes its pending clear before the draw, and
    // its CPU copies are dropped, as before every translated draw.
    for (GLuint texName : writtenImageTextureNames) {
        impl_->prepareLazyFboCanonicalClearForTextureGpuWrite(
            texName, "mesh-tasks-draw-storage-image-write");
    }

    // OVR_multiview, section 9.2.8: a drawing command into a multiview
    // framebuffer has the effect of the same command issued for each view i
    // with every multiview attachment set to its layer baseViewIndex + i and
    // gl_ViewID_OVR set to i. The record is encoded once per view, each in a
    // render pass of that view's layers, with the view index bound for the
    // stages that read it; the task and mesh stages run again for each view.
    const std::array<std::uint32_t, 8> baseColorSlices = tdi.fboColorSlices;
    const std::uint32_t baseDepthStencilSlice = tdi.fboDepthStencilSlice;
    const std::uint32_t baseStencilSlice = tdi.fboStencilSlice;
    std::uint32_t viewsDrawn = 0;
    for (std::uint32_t view = 0; view < viewCount; ++view) {
        if (viewCount > 1) {
            for (std::size_t i = 0; i < baseColorSlices.size(); ++i) {
                tdi.fboColorSlices[i] = baseColorSlices[i] + view;
            }
            tdi.fboDepthStencilSlice = baseDepthStencilSlice + view;
            tdi.fboStencilSlice = baseStencilSlice + view;
            // Each view's pass renders one layer.
            tdi.fboColorArrayLength = 0;
        }
        info.viewIndex = view;
        if (impl_->frameGraph->encodeMetalMeshTasksDraw(info)) {
            ++viewsDrawn;
            continue;
        }
        const char* reason =
            info.refusal != nullptr ? info.refusal : "pipeline-refused";
        if (view == 0) {
            return refuse(reason, viewCount > 1 ? "view 0: " + info.detail
                                                : info.detail);
        }
        // A later view refused after an earlier one was drawn (the pass or
        // the command buffer was not available): the refusal is named and
        // what was drawn is recorded below.
        (void)refuse(reason, "view " + std::to_string(view) + " of " +
                                 std::to_string(viewCount) + ": " + info.detail);
        break;
    }
    (void)viewsDrawn;

    // EXT_mesh_shader X.7: the task shader invocations of the record: its work
    // groups times the task stage's local work group size (the draw launches
    // every invocation of every one of its work groups).
    if (hasTaskStage &&
        (impl_->activeQueryTargetMask &
         activeQueryTargetBit(ActiveQueryTaskShaderInvocations)) != 0) {
        // OVR_multiview 9.2.8: a record drawn once per view runs its task
        // stage once per view.
        const GLuint64 taskInvocations =
            static_cast<GLuint64>(viewsDrawn) * call.groupsX * call.groupsY * call.groupsZ *
            mesh.taskLocalSize[0] * mesh.taskLocalSize[1] * mesh.taskLocalSize[2];
        impl_->objects->queries().forEach(
            [taskInvocations](GLuint /*id*/, GLQueryObject& q) {
                if (q.active && q.target == GL_TASK_SHADER_INVOCATIONS_EXT) {
                    q.result += taskInvocations;
                }
            });
    }

    // What the draw wrote: storage buffers the stages write and the draw
    // framebuffer's images, recorded as producers so that a later CPU read
    // waits for this command buffer; the framebuffer's CPU copies are
    // invalidated and its images marked with the row order the draw used,
    // as after every translated draw.
    GLContext::Impl::GpuResourceWriteSet producerWrites;
    if (drawFboName != 0) {
        if (const GLFramebufferObject* drawFbo =
                impl_->objects->framebuffers().get(drawFboName)) {
            impl_->appendFramebufferAttachmentWrites(producerWrites, *drawFbo);
        }
    }
    for (auto* stage : {&info.object, &info.mesh, &info.fragment}) {
        for (const auto& block : stage->storageBlocks) {
            if (block.shaderWrites) {
                producerWrites.push_back(
                    {GLContext::Impl::GpuResourceAccess::Kind::Buffer,
                     block.glBufferName, kProducerShaderStorageWrite});
            }
        }
    }
    for (GLuint texName : writtenImageTextureNames) {
        producerWrites.push_back(
            {GLContext::Impl::GpuResourceAccess::Kind::Texture, texName,
             kProducerStorageImageWrite});
        impl_->appendTextureBufferImageBackingWrite(producerWrites, texName);
    }
    for (auto* stage : {&info.object, &info.mesh, &info.fragment}) {
        for (const auto& counters : stage->atomicCounters) {
            producerWrites.push_back(
                {GLContext::Impl::GpuResourceAccess::Kind::Buffer,
                 counters.glBufferName, kProducerAtomicCounterWrite});
        }
    }
    impl_->markGpuResourceWrites(producerWrites);
    if (drawFboName == 0) {
        impl_->invalidateDefaultFramebufferShadow();
        return true;
    }
    GLFramebufferObject* fbo = impl_->objects->framebuffers().get(drawFboName);
    if (fbo == nullptr) {
        return true;
    }
    for (const auto& kv : fbo->attachments) {
        if (!isColorAttachment(kv.first) ||
            kv.second.kind != GLFramebufferAttachment::Kind::Renderbuffer) {
            continue;
        }
        if (GLRenderbufferObject* rb =
                impl_->objects->renderbuffers().get(kv.second.object)) {
            impl_->invalidateRenderbufferColorShadow(*rb);
        }
    }
    for (const auto& kv : fbo->attachments) {
        if (!isColorAttachment(kv.first) ||
            kv.second.kind != GLFramebufferAttachment::Kind::Texture) {
            continue;
        }
        const auto resolved = impl_->resolveTextureAttachmentStorage(kv.second);
        GLTextureObject* tex = resolved.storageTexture;
        if (!resolved.valid || tex == nullptr) {
            continue;
        }
        impl_->finishLazyFboCanonicalClearTextureGpuWrite(
            kv.second.object, "mesh-tasks-draw-fbo-color-write");
        setTextureLevelFramebufferYFlipped(
            *tex, resolved.level, tdi.clipOrigin == GL_LOWER_LEFT,
            framebufferWriteCubeFace(*tex, kv.second, resolved.layer));
        if (tex->metalTexture == nullptr) {
            continue;
        }
        if (metalTextureFromRaw(tex->metalTexture).sampleCount > 1) {
            tex->msaaFramebufferWriteNeedsSamplerFlush = true;
        }
    }
    // The viewport's Y flip under LOWER_LEFT stores rows in reverse; a
    // fragment stage that samples one of its own colour attachments runs in
    // Metal row order instead (the same rule as the translated route).
    bool fragmentSamplesColorAttachment = false;
    for (const auto& kv : fbo->attachments) {
        if (fragmentSamplesColorAttachment || !isColorAttachment(kv.first) ||
            kv.second.kind != GLFramebufferAttachment::Kind::Texture) {
            continue;
        }
        const auto resolvedSelf = impl_->resolveTextureAttachmentStorage(kv.second);
        if (!resolvedSelf.valid || resolvedSelf.storageTexture == nullptr ||
            resolvedSelf.storageTexture->metalTexture == nullptr) {
            continue;
        }
        for (const auto& binding : info.fragment.textures) {
            if (binding.metalTexture == resolvedSelf.storageTexture->metalTexture) {
                fragmentSamplesColorAttachment = true;
                break;
            }
        }
    }
    // A draw under UPPER_LEFT maps the origin in clip space
    // (translatedDrawMapsUpperLeftInClipSpace) and stores its rows as under
    // LOWER_LEFT: it is marked so.
    const bool rowsTopFirst =
        tdi.clipOrigin == GL_LOWER_LEFT ||
        translatedDrawMapsUpperLeftInClipSpace(tdi);
    const bool lowerLeftReadbackFlip =
        rowsTopFirst && !fragmentSamplesColorAttachment;
    // Primitives drawn through the viewport array under LOWER_LEFT mark the
    // colour images as the translated route marks a draw that writes the
    // viewport index: a renderbuffer's and a texture image's readback undo
    // the row order.
    const bool viewportArrayReadbackFlip =
        rowsTopFirst && tdi.viewportArrayCount > 1 &&
        meshFunctionWritesViewportIndex(mesh.meshMSL);
    for (const auto& kv : fbo->attachments) {
        if (!isColorAttachment(kv.first)) {
            continue;
        }
        if (kv.second.kind == GLFramebufferAttachment::Kind::Renderbuffer) {
            if (lowerLeftReadbackFlip || viewportArrayReadbackFlip) {
                if (GLRenderbufferObject* rb =
                        impl_->objects->renderbuffers().get(kv.second.object)) {
                    rb->framebufferReadbackYFlip = true;
                }
            }
            continue;
        }
        if (kv.second.kind != GLFramebufferAttachment::Kind::Texture) {
            continue;
        }
        if (GLTextureObject* tex = impl_->objects->textures().get(kv.second.object)) {
            if (lowerLeftReadbackFlip) {
                tex->wasFramebufferRenderedTo = true;
            } else if (fragmentSamplesColorAttachment && rowsTopFirst) {
                tex->wasFramebufferRenderedTo = false;
            }
            // Under UPPER_LEFT the level's readers follow the order its last
            // writer recorded: the top-first rows the draw stored.
            if (tdi.clipOrigin == GL_UPPER_LEFT) {
                const auto resolved =
                    impl_->resolveTextureAttachmentStorage(kv.second);
                if (resolved.valid && resolved.storageTexture != nullptr) {
                    setTextureLevelFramebufferYFlipped(
                        *resolved.storageTexture, resolved.level, rowsTopFirst,
                        framebufferWriteCubeFace(*resolved.storageTexture,
                                                 kv.second, resolved.layer));
                }
            }
            if (viewportArrayReadbackFlip) {
                tex->wasViewportRenderedTo = true;
            }
        }
    }
    for (GLenum attachment : {GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT,
                              GL_DEPTH_STENCIL_ATTACHMENT}) {
        auto it = fbo->attachments.find(attachment);
        if (it == fbo->attachments.end()) {
            continue;
        }
        if (it->second.kind == GLFramebufferAttachment::Kind::Renderbuffer) {
            if (GLRenderbufferObject* rb =
                    impl_->objects->renderbuffers().get(it->second.object)) {
                if (attachment != GL_STENCIL_ATTACHMENT) {
                    rb->wasMetalDepthRendered = true;
                    rb->framebufferReadbackYFlip =
                        rowsTopFirst && !fragmentSamplesColorAttachment;
                }
                if (attachment != GL_DEPTH_ATTACHMENT) {
                    rb->wasMetalStencilRendered = true;
                }
            }
            continue;
        }
        if (it->second.kind != GLFramebufferAttachment::Kind::Texture) {
            continue;
        }
        if (GLTextureObject* tex = impl_->objects->textures().get(it->second.object)) {
            tex->depthStencilShadowAuthoritative = false;
            impl_->maybeDropStaleDepth32FRgba8ShadowForAttachment(*tex, it->second);
            if (rowsTopFirst) {
                tex->wasFramebufferRenderedTo = true;
                tex->wasViewportRenderedTo = true;
            }
            // Under either clip origin the draw changed the contents a
            // cached sampling copy was made from, and the level it wrote
            // records the row order it stored, that of its colour levels.
            impl_->markDepthStencilSamplingCopyStale(
                *tex, it->second.object, "mesh-draw");
            const bool writesDepthPlane =
                tdi.depthTestEnabled && tdi.depthWriteMask;
            const bool writesStencilPlane =
                tdi.stencilTestEnabled &&
                (stencilFaceWritesStencil(tdi.stencilFrontWriteMask,
                                          tdi.stencilFrontFail,
                                          tdi.stencilFrontDepthFail,
                                          tdi.stencilFrontDepthPass) ||
                 stencilFaceWritesStencil(tdi.stencilBackWriteMask,
                                          tdi.stencilBackFail,
                                          tdi.stencilBackDepthFail,
                                          tdi.stencilBackDepthPass));
            if ((attachment != GL_STENCIL_ATTACHMENT && writesDepthPlane) ||
                (attachment != GL_DEPTH_ATTACHMENT && writesStencilPlane)) {
                impl_->recordDepthStencilAttachmentRows(
                    it->second, rowsTopFirst, "mesh-draw");
            }
        }
    }
    return true;
}
