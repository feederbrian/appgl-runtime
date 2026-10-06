// This file is textually included by GLContextDraw.inc.mm. Do not compile it directly.
// It holds the GL_EXT_mesh_shader draw encoder: one draw of a program linked
// from a mesh shader, an optional task shader and an optional fragment shader
// (GLProgramObject::MeshPipelineExecutable) for one record of a mesh-tasks
// draw command (GLContext::MeshTasksDrawCall).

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
    auto& mesh = program.meshPipeline;
    const GLuint programName =
        impl_->state != nullptr ? impl_->state->currentProgram() : 0u;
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
                      "not drawn: a mesh grid is not split");
    }
    if (call.groupsX == 0 || call.groupsY == 0 || call.groupsZ == 0) {
        // A zero count generates no work group (EXT_mesh_shader X.6).
        return true;
    }
    // Storage blocks holding double-precision values are carried through a
    // transport copy that the mesh route does not write back yet.
    const ShaderReflection* stageReflections[3] = {
        hasTaskStage ? &mesh.taskReflection : nullptr,
        &mesh.meshReflection,
        mesh.hasFragmentStage ? &program.fragmentReflection : nullptr,
    };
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
    assignTranslatedDrawProgramMsl(tdi, program);
    tdi.vertexMSL = nullptr;
    tdi.vertexReflection = nullptr;
    tdi.fragmentReflection =
        mesh.hasFragmentStage ? &program.fragmentReflection : nullptr;
    tdi.mode = mesh.outputType;
    tdi.program = programName;
    impl_->prepareBindingConstructionUniformBuffers(
        program, programName, call.drawIndex, tdi, "mesh-tasks-draw");
    if (!mesh.uniformLayoutsComputed) {
        computeStageUniformLayout(mesh.taskUniformLayout, mesh.taskReflection,
                                  program.uniforms);
        computeStageUniformLayout(mesh.meshUniformLayout, mesh.meshReflection,
                                  program.uniforms);
        mesh.uniformLayoutsComputed = true;
        mesh.packedUniformGeneration = 0;
    }
    if (mesh.packedUniformGeneration != program.uniformValueGeneration) {
        if (hasTaskStage) {
            buildStageUniformBuffer(mesh.cachedTaskUniformBuffer,
                                    mesh.taskReflection, program.uniformValues,
                                    mesh.taskUniformLayout);
        } else {
            mesh.cachedTaskUniformBuffer.clear();
        }
        buildStageUniformBuffer(mesh.cachedMeshUniformBuffer,
                                mesh.meshReflection, program.uniformValues,
                                mesh.meshUniformLayout);
        mesh.packedUniformGeneration = program.uniformValueGeneration;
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
        [&](GLbitfield referencedBit,
            std::vector<TranslatedDrawInfo::AtomicCounterBinding>& out) {
            for (const auto& counterBuffer : program.resourceAtomicCounterBuffers) {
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
    auto resolveStage =
        [&](const ShaderReflection* reflection, const std::string* msl,
            bool fragmentStage, GLbitfield referencedBit,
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
                appendStageAtomicCounters(referencedBit, out.atomicCounters);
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
    resolveStage(stageReflections[0], &mesh.taskMSL, false, 0x40, info.object);
    resolveStage(stageReflections[1], &mesh.meshMSL, false, 0x80, info.mesh);
    resolveStage(stageReflections[2], &program.fragmentMSL, true, 0x02, info.fragment);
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
    info.object.uniformData = mesh.cachedTaskUniformBuffer.data();
    info.object.uniformSize = mesh.cachedTaskUniformBuffer.size();
    info.mesh.uniformData = mesh.cachedMeshUniformBuffer.data();
    info.mesh.uniformSize = mesh.cachedMeshUniformBuffer.size();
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
    info.state = &tdi;
    info.pipelineStateCache = &mesh.pipelineStateCache;
    info.pipelineStateKeys = &mesh.pipelineStateKeys;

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
    // An image a stage writes takes its pending clear before the draw, and
    // its CPU copies are dropped, as before every translated draw.
    for (GLuint texName : writtenImageTextureNames) {
        impl_->prepareLazyFboCanonicalClearForTextureGpuWrite(
            texName, "mesh-tasks-draw-storage-image-write");
    }

    if (!impl_->frameGraph->encodeMetalMeshTasksDraw(info)) {
        return refuse(info.refusal != nullptr ? info.refusal : "pipeline-refused",
                      info.detail);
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
        setTextureLevelFramebufferYFlipped(*tex, resolved.level,
                                           tdi.clipOrigin == GL_LOWER_LEFT);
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
    const bool lowerLeftReadbackFlip =
        tdi.clipOrigin == GL_LOWER_LEFT && !fragmentSamplesColorAttachment;
    for (const auto& kv : fbo->attachments) {
        if (!isColorAttachment(kv.first)) {
            continue;
        }
        if (kv.second.kind == GLFramebufferAttachment::Kind::Renderbuffer) {
            if (lowerLeftReadbackFlip) {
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
            } else if (fragmentSamplesColorAttachment &&
                       tdi.clipOrigin == GL_LOWER_LEFT) {
                tex->wasFramebufferRenderedTo = false;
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
                        tdi.clipOrigin == GL_LOWER_LEFT &&
                        !fragmentSamplesColorAttachment;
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
            if (tdi.clipOrigin == GL_LOWER_LEFT) {
                tex->wasFramebufferRenderedTo = true;
                tex->wasViewportRenderedTo = true;
                tex->swizzleDirty = true;
            }
        }
    }
    return true;
}
