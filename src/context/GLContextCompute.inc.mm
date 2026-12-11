// This file is textually included by GLContext.mm. Do not compile it directly.
// It contains GLContext compute-dispatch and barrier method definitions split out for navigation only.

#if defined(APPGL_GLCONTEXT_COMPUTE_MEMORY_BARRIER)
bool GLContext::memoryBarrier(GLbitfield barriers) {
    // All valid GL 4.2/4.3/4.4 barrier bits. 4.4 added
    // `GL_CLIENT_MAPPED_BUFFER_BARRIER_BIT` (ARB_buffer_storage) —
    // without it here, `buffer_storage.map_persistent_read_pixels`
    // raises INVALID_VALUE on its post-readback barrier.
    constexpr GLbitfield kValidBarrierBits =
        GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT |
        GL_ELEMENT_ARRAY_BARRIER_BIT |
        GL_UNIFORM_BARRIER_BIT |
        GL_TEXTURE_FETCH_BARRIER_BIT |
        GL_SHADER_IMAGE_ACCESS_BARRIER_BIT |
        GL_COMMAND_BARRIER_BIT |
        GL_PIXEL_BUFFER_BARRIER_BIT |
        GL_TEXTURE_UPDATE_BARRIER_BIT |
        GL_BUFFER_UPDATE_BARRIER_BIT |
        GL_FRAMEBUFFER_BARRIER_BIT |
        GL_TRANSFORM_FEEDBACK_BARRIER_BIT |
        GL_ATOMIC_COUNTER_BARRIER_BIT |
        GL_SHADER_STORAGE_BARRIER_BIT |
        GL_CLIENT_MAPPED_BUFFER_BARRIER_BIT;

    if (barriers != GL_ALL_BARRIER_BITS && (barriers & ~kValidBarrierBits) != 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (impl_->frameGraph != nullptr) {
        impl_->frameGraph->flushParallelEncodeBoundary();
    }

    // For CPU-visible barrier bits (BUFFER_UPDATE | TEXTURE_UPDATE |
    // PIXEL_BUFFER | CLIENT_MAPPED_BUFFER) we need to commit + wait so
    // subsequent glMapBuffer* / glGetTexImage / glReadPixels calls see
    // the GPU writes. Image/texture barriers also need a wait when image
    // atomics are emulated through sidecar buffers, because the sidecar
    // contents must be copied back into the texture before later image,
    // texture, or CPU reads observe them. Metal handles ordinary GPU-to-GPU
    // ordering implicitly, but there's no implicit sync to CPU, and SSBO
    // writes via a VS under GL_RASTERIZER_DISCARD (CTS
    // shader_storage_buffer_object.*-vs) are only readable after the draw's
    // command buffer completes. Transform-feedback capture is written into
    // the feedback buffer by the CPU, so TRANSFORM_FEEDBACK_BARRIER_BIT
    // (shader writes issued before the barrier are reflected by feedback
    // writes issued after it, GL 4.6 section 7.13.2) needs the same wait.
    constexpr GLbitfield kCpuVisibleBarriers =
        GL_BUFFER_UPDATE_BARRIER_BIT |
        GL_TRANSFORM_FEEDBACK_BARRIER_BIT |
        GL_TEXTURE_UPDATE_BARRIER_BIT |
        GL_PIXEL_BUFFER_BARRIER_BIT |
        GL_CLIENT_MAPPED_BUFFER_BARRIER_BIT;
    constexpr GLbitfield kImageAtomicSidecarBarriers =
        GL_SHADER_IMAGE_ACCESS_BARRIER_BIT |
        GL_TEXTURE_FETCH_BARRIER_BIT |
        GL_TEXTURE_UPDATE_BARRIER_BIT |
        GL_FRAMEBUFFER_BARRIER_BIT;
    const bool requiresCpuSync =
        (barriers == GL_ALL_BARRIER_BITS) ||
        (barriers & (kCpuVisibleBarriers | kImageAtomicSidecarBarriers)) != 0;
    if (requiresCpuSync && impl_->frameGraph != nullptr) {
        impl_->frameGraph->flushForReadback();
        impl_->flushTextureImageAtomicSidecars();
        impl_->flushImageBinding3DLayerSidecars();
    }
    // GPU-to-GPU barriers (UNIFORM / TEXTURE_FETCH / SHADER_STORAGE / etc.)
    // are implicit on Metal's command queue — same-queue ordering is
    // preserved so the next pipeline's reads see the previous pipeline's
    // writes without an explicit fence.
    return true;
}

#elif defined(APPGL_GLCONTEXT_COMPUTE_DISPATCH_DIRECT)
bool GLContext::dispatchCompute(GLuint num_groups_x, GLuint num_groups_y, GLuint num_groups_z) {
    // DispatchCompute is placed in a display list under construction: the
    // compatibility profile's section 21.4.1 does not name it among the
    // commands a list executes at once. The list keeps the three group
    // counts. GL_COMPILE dispatches nothing now; GL_COMPILE_AND_EXECUTE
    // falls through and dispatches as well. The replay runs this method,
    // which checks the counts and the program in use then.
    if (recordDisplayListCallback(
            [num_groups_x, num_groups_y, num_groups_z](GLContext& replayContext) {
                (void)replayContext.dispatchCompute(
                    num_groups_x, num_groups_y, num_groups_z);
            })) {
        return true;
    }
    return dispatchComputeWorkGroups(num_groups_x, num_groups_y, num_groups_z, nullptr);
}

// GL_ARB_compute_variable_group_size: DispatchComputeGroupSizeARB is placed in
// a display list under construction as DispatchCompute is, keeping the counts
// and the sizes; the replay checks them and the program in use then.
bool GLContext::dispatchComputeGroupSize(GLuint num_groups_x, GLuint num_groups_y, GLuint num_groups_z,
                                         GLuint group_size_x, GLuint group_size_y, GLuint group_size_z) {
    if (recordDisplayListCallback(
            [num_groups_x, num_groups_y, num_groups_z,
             group_size_x, group_size_y, group_size_z](GLContext& replayContext) {
                (void)replayContext.dispatchComputeGroupSize(
                    num_groups_x, num_groups_y, num_groups_z,
                    group_size_x, group_size_y, group_size_z);
            })) {
        return true;
    }
    const GLuint groupSize[3] = {group_size_x, group_size_y, group_size_z};
    return dispatchComputeWorkGroups(num_groups_x, num_groups_y, num_groups_z, groupSize);
}

bool GLContext::dispatchComputeWorkGroups(GLuint num_groups_x, GLuint num_groups_y, GLuint num_groups_z,
                                          const GLuint* variableGroupSize) {
    constexpr GLuint kMaxWorkGroups = 65535;

    if (num_groups_x == 0 || num_groups_y == 0 || num_groups_z == 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (num_groups_x > kMaxWorkGroups || num_groups_y > kMaxWorkGroups || num_groups_z > kMaxWorkGroups) {
        pushError(GL_INVALID_VALUE);
        return false;
    }

    // Resolve the currently-bound program. GL 4.6 §17.1 requires
    // GL_INVALID_OPERATION when there's no active program OR when
    // the active program doesn't contain a compute shader. We detect
    // both by checking whether `metalComputePipelineState` is non-null
    // — linkProgram only populates it for programs with ProgramKind
    // ::Compute. This surfaces the compute-shader.api-no-active-program
    // / api-program negative tests as spec-correct failures.
    //
    // CKPT119: when the current program is 0 but a program pipeline is
    // bound with a compute stage (glUseProgramStages(...,
    // GL_COMPUTE_SHADER_BIT, prog)), use the pipeline's compute slot.
    // CTS shader_image_size.basic-nonMS-cs-* relies on this path.
    // A dispatch runs the program UseProgram made current, or the compute
    // program of the bound program pipeline object, whatever the stage
    // bindings of GL_EXT_separate_shader_objects make the draws use.
    GLuint progName = impl_->state->programBoundByUseProgram();
    GLProgramObject* programObject = progName == 0 ? nullptr
        : impl_->objects->programs().get(progName);
    if (programObject == nullptr || !programObject->linked
        || programObject->metalComputePipelineState == nullptr) {
        const GLuint pipelineName = impl_->state->programPipelineBinding();
        if (pipelineName != 0) {
            GLProgramPipelineObject* ppo =
                impl_->objects->programPipelines().get(pipelineName);
            if (ppo != nullptr && ppo->computeProgram != 0) {
                GLProgramObject* csProg =
                    impl_->objects->programs().get(ppo->computeProgram);
                if (csProg != nullptr && csProg->linked &&
                    csProg->metalComputePipelineState != nullptr) {
                    programObject = csProg;
                    progName = ppo->computeProgram;
                }
            }
        }
        const bool hasComputePipeline =
            programObject != nullptr && programObject->linked &&
            programObject->metalComputePipelineState != nullptr;
        if (!hasComputePipeline) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
    }
    // GL_ARB_compute_variable_group_size: DispatchCompute refuses a program
    // whose workgroup size is variable and DispatchComputeGroupSizeARB one
    // whose size is fixed (INVALID_OPERATION). Each size the command gives
    // lies in [1, MAX_COMPUTE_VARIABLE_GROUP_SIZE_ARB] for its dimension and
    // their product does not exceed MAX_COMPUTE_VARIABLE_GROUP_INVOCATIONS_ARB
    // (INVALID_VALUE).
    if (programObject->computeLocalSizeVariable != (variableGroupSize != nullptr)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (variableGroupSize != nullptr) {
        std::uint64_t invocations = 1;
        for (int i = 0; i < 3; ++i) {
            if (variableGroupSize[i] == 0 ||
                variableGroupSize[i] > kAppglMaxComputeVariableGroupSize[i]) {
                pushError(GL_INVALID_VALUE);
                return false;
            }
            invocations *= variableGroupSize[i];
        }
        if (invocations > kAppglMaxComputeVariableGroupInvocations) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
        // GL_NV_compute_shader_derivatives with
        // GL_ARB_compute_variable_group_size: INVALID_VALUE when the program
        // uses derivative_group_quadsNV and group_size_x or group_size_y is
        // not a multiple of two, or derivative_group_linearNV and the product
        // of the three sizes is not a multiple of four.
        if (extensions::nvComputeShaderDerivativesRequested() &&
            ((programObject->computeDerivativeGroup == 1 &&
              ((variableGroupSize[0] & 1u) != 0 || (variableGroupSize[1] & 1u) != 0)) ||
             (programObject->computeDerivativeGroup == 2 && invocations % 4 != 0))) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
    }
    // GL 4.6 §2.3.3 — conditional render predicate. Skipped dispatches
    // do not advance query counters or update shader-visible storage.
    if (impl_->shouldSkipDrawForConditionalRender()) {
        return true;
    }
    impl_->touchR5Residency(MetalR5ResidencyTouchKind::Dispatch);

    // GL 4.6 §22.4 — credit COMPUTE_SHADER_INVOCATIONS for every
    // active query by the total workgroup-invocation count
    // (groups × local-size). Done before dispatch so the counter
    // advances even if pipeline encode fails.
    impl_->objects->queries().forEach([&](GLuint /*id*/, GLQueryObject& q) {
        if (!q.active || q.target != GL_COMPUTE_SHADER_INVOCATIONS) return;
        const GLuint64 local = variableGroupSize != nullptr
            ? static_cast<GLuint64>(variableGroupSize[0]) *
                  static_cast<GLuint64>(variableGroupSize[1]) *
                  static_cast<GLuint64>(variableGroupSize[2])
            : static_cast<GLuint64>(programObject->computeLocalSizeX) *
                  static_cast<GLuint64>(programObject->computeLocalSizeY) *
                  static_cast<GLuint64>(programObject->computeLocalSizeZ);
        const GLuint64 groups = static_cast<GLuint64>(num_groups_x) *
                                static_cast<GLuint64>(num_groups_y) *
                                static_cast<GLuint64>(num_groups_z);
        q.result += groups * (local == 0 ? 1 : local);
    });

    if (impl_->frameGraph == nullptr) {
        // Pipeline was built but the frame graph is torn down — no
        // dispatch is possible. Treat as a silent no-op to avoid
        // spurious errors during teardown paths.
        return true;
    }

    ComputeDispatchInfo info;
    info.metalComputePipelineState = programObject->metalComputePipelineState;
    info.computeMSL = &programObject->computeMSL;
    info.metalComputeFunction = programObject->metalComputeFunction;
    info.needsSSBOSizeBuffer =
        programObject->computeMSL.find("spvBufferSizeConstants") != std::string::npos;
    info.atomic64LockTableSlot = atomic64LockTableBufferSlot(programObject->computeMSL);
    info.groupsX = num_groups_x;
    info.groupsY = num_groups_y;
    info.groupsZ = num_groups_z;
    info.localX = programObject->computeLocalSizeX;
    info.localY = programObject->computeLocalSizeY;
    info.localZ = programObject->computeLocalSizeZ;
    if (variableGroupSize != nullptr) {
        // Metal takes the threadgroup size at dispatch; the kernel reads it as
        // [[threads_per_threadgroup]] (gl_LocalGroupSizeARB).
        info.localX = variableGroupSize[0];
        info.localY = variableGroupSize[1];
        info.localZ = variableGroupSize[2];
    }
    {
        id<MTLComputePipelineState> computePipeline =
            (__bridge id<MTLComputePipelineState>)programObject->metalComputePipelineState;
        const NSUInteger threadsPerGroup = static_cast<NSUInteger>(info.localX) *
            static_cast<NSUInteger>(info.localY) * static_cast<NSUInteger>(info.localZ);
        const NSUInteger pipelineLimit =
            computePipeline != nil ? computePipeline.maxTotalThreadsPerThreadgroup : 0;
        if (std::getenv("APPGL_TRACE_COMPUTE_GROUP_SIZE") != nullptr) {
            std::fprintf(stderr,
                "[APPGL_COMPUTE_GROUP_SIZE] program=%u groups=%ux%ux%u size=%ux%ux%u "
                "variable=%d pipelineMaxThreads=%lu\n",
                progName, num_groups_x, num_groups_y, num_groups_z,
                info.localX, info.localY, info.localZ,
                variableGroupSize != nullptr ? 1 : 0,
                static_cast<unsigned long>(pipelineLimit));
        }
        // A size the pipeline cannot run (its kernel uses more resources per
        // thread than that many threads have) is not dispatched: Metal
        // refuses such a threadgroup.
        if (variableGroupSize != nullptr && pipelineLimit != 0 &&
            threadsPerGroup > pipelineLimit) {
            return true;
        }
    }

    struct Fp64ComputeSidecarSync {
        GLBufferObject* buffer = nullptr;
        const ShaderReflection::ResourceBinding* binding = nullptr;
        GLBufferObject::Fp64TransportSidecar* sidecar = nullptr;
    };
    std::vector<Fp64ComputeSidecarSync> fp64SsboSidecars;
    GLContext::Impl::GpuResourceReadSet computeReads;
    GLContext::Impl::GpuResourceWriteSet computeWrites;

    // Pack default uniforms (bare GL uniforms in the _DefaultUniforms
    // block) for the compute stage. Mirrors the graphics-stage path:
    // lazy layout compute + per-dispatch rebuild of the byte buffer
    // from uniformValues. Without this, location-based glUniform*
    // updates for a compute program never reach the MSL kernel.
    // KHR-GL46.explicit_uniform_location.* with a compute variant
    // specifically relies on this.
    thread_local std::vector<std::uint8_t> computeUniformScratch;
    if (!programObject->uniformLayoutComputed
        || programObject->computeUniformLayout.empty()) {
        // Only (re)build the layout vector when we haven't seen this
        // program before OR the compute-side layout is still empty on
        // a program that previously had graphics stages computed.
        computeStageUniformLayout(programObject->computeUniformLayout,
            programObject->computeReflection, programObject->uniforms);
        programObject->uniformLayoutComputed = true;
    }
    if (pushSynthesizedMatrixUniforms(
            *programObject, impl_->matrixState, false, false)) {
        programObject->markUniformsDirty();
    }
    buildStageUniformBuffer(computeUniformScratch,
        programObject->computeReflection, programObject->uniformValues,
        programObject->computeUniformLayout);
    if (!computeUniformScratch.empty()) {
        info.computeUniformData = computeUniformScratch.data();
        info.computeUniformSize = computeUniformScratch.size();
        if (reflectionNeedsFp64BindingShim(programObject->computeReflection) &&
            defaultUniformBlockContainsFp64(programObject->computeReflection)) {
            ExtensionContext extensionContext(*this);
            extensions::fp64::recordDoubleUniformBacking(
                extensionContext, info.computeUniformSize);
        }
    }

    // Resolve shader-storage buffer bindings. For each SSBO the shader
    // declares, look up whatever buffer the app has bound to
    // GL_SHADER_STORAGE_BUFFER at its layout(binding=N) slot via
    // glBindBufferBase / glBindBufferRange, and forward the Metal
    // buffer + offset into the dispatch info. SSBOs with no binding
    // are simply omitted — Metal's unbound-slot behaviour is undefined
    // but won't crash, and the test will fail verification cleanly.
    // Sprint 17 Day 4+ BONUS-2 Phase 2-r [gpu_shader5 ssbo_array_indexing]:
    // SSBO array element iteration. SPIRV-Cross emits a GLSL SSBO array
    // (`buffer B { ... } b[N]`) as N separate `[[buffer(M)]] / [[buffer(
    // M+1)]] ... [[buffer(M+N-1)]]` slots — same shape as the UBO array
    // emit. Each element binds independently at GL slot
    // (effectiveBinding+inst) and Metal slot (ssbo.metalBinding+inst).
    // Sister to the UBO array iteration loop further below (line 29871+,
    // CKPT143 lineage) and the graphics-path resolveUBOBindings array
    // iteration (line 5111+).
    for (const auto& ssbo : programObject->computeReflection.storageBuffers) {
        // Effective binding may be remapped by glShaderStorageBlockBinding;
        // consult resourceStorageBlocks (same pattern as the graphics
        // path's resolveSSBOBindings).
        GLuint effectiveBinding = ssbo.glBinding;
        for (const auto& rb : programObject->resourceStorageBlocks) {
            if (rb.name == ssbo.name && rb.location >= 0) {
                effectiveBinding = static_cast<GLuint>(rb.location);
                break;
            }
        }
        const int numInstances = (ssbo.blockArraySize > 0)
            ? static_cast<int>(ssbo.blockArraySize) : 1;
        const bool isArray = (ssbo.blockArraySize > 0);
        for (int inst = 0; inst < numInstances; ++inst) {
            // Build the lookup name: "B" or "B[0]"/"B[1]"… so
            // glShaderStorageBlockBinding-driven binding overrides on a
            // specific element honor the resourceStorageBlocks map.
            std::string lookupName = ssbo.name;
            if (isArray) {
                lookupName = appgl::blockArrayInstanceName(
                    ssbo.name, ssbo.blockArrayDimensions,
                    static_cast<std::uint32_t>(inst));
            }
            // Default per-element binding is effectiveBinding+inst
            // (consecutive slots, GL 4.6 §7.8). Override with
            // resourceStorageBlocks location if remapped.
            GLuint glBindingPoint = effectiveBinding + static_cast<GLuint>(inst);
            for (const auto& rb : programObject->resourceStorageBlocks) {
                if (rb.name == lookupName && rb.location >= 0) {
                    glBindingPoint = static_cast<GLuint>(rb.location);
                    break;
                }
            }
            const GLIndexedBufferBinding binding = impl_->state->indexedBufferBinding(
                GL_SHADER_STORAGE_BUFFER, glBindingPoint);
            if (binding.buffer == 0) continue;
            GLBufferObject* bufObj = impl_->objects->buffers().get(binding.buffer);
            if (bufObj == nullptr || bufObj->metalBuffer == nullptr) continue;
            computeReads.push_back({Impl::GpuResourceAccess::Kind::Buffer,
                                    binding.buffer, kProducerAll});
            computeWrites.push_back({Impl::GpuResourceAccess::Kind::Buffer,
                                     binding.buffer,
                                     kProducerComputeWrite |
                                         kProducerShaderStorageWrite});

            ComputeDispatchInfo::BufferBinding bb;
            bb.metalBuffer = bufObj->metalBuffer;
            bb.offset = static_cast<std::size_t>(binding.offset);
            if (binding.size > 0) {
                bb.size = static_cast<std::size_t>(binding.size);
            } else if (binding.offset >= 0 && bufObj->size > binding.offset) {
                bb.size = static_cast<std::size_t>(bufObj->size - binding.offset);
            }
            bb.metalSlot = ssbo.metalBinding + static_cast<std::uint32_t>(inst);
            if (resourceNeedsFp64BindingShim(programObject->computeReflection, ssbo)) {
                auto* sidecar = impl_->ensureFp64TransportSidecar(
                    *bufObj, programObject->computeReflection, ssbo,
                    static_cast<GLintptr>(binding.offset),
                    static_cast<GLsizeiptr>(bb.size));
                if (sidecar != nullptr && sidecar->metalBuffer != nullptr) {
                    bb.metalBuffer = sidecar->metalBuffer;
                    bb.offset = 0;
                    fp64SsboSidecars.push_back({bufObj, &ssbo, sidecar});
                    ExtensionContext extensionContext(*this);
                    extensions::fp64::recordDoubleSsboBacking(
                        extensionContext, bb.size);
                }
            }
            info.buffers.push_back(bb);
        }
    }

    // Resolve uniform-block bindings for the compute stage. Compute
    // shaders rarely use UBOs (the CTS compute tests almost always go
    // through SSBOs exclusively) but the path is symmetric with the
    // graphics uboBindings resolver — walk each reflected block,
    // look up the bound buffer via glBindBufferBase, forward it.
    //
    // CKPT143 (Sprint 13 Day 7): UBO array support. SPIRV-Cross emits a
    // UBO array (`uniform B { ... } b[N]`) as N separate `[[buffer(M)]]`
    // / `[[buffer(M+1)]]` … `[[buffer(M+N-1)]]` slots. CTS
    // shading_language_420pack.binding_uniform_block_array binds 14
    // separate UBOs to GL slots 2..15 and expects each shader element
    // `goku[i]` to read from the bound buffer at GL slot 2+i. Pre-fix
    // only the first element resolved; the other 13 stayed unbound and
    // returned zero, failing the per-element verification. Mirrors the
    // graphics-path resolveUBOBindings array iteration at line 5111+.
    for (const auto& ubo : programObject->computeReflection.uniformBlocks) {
        if (ubo.name == "_DefaultUniforms") continue;
        const int numInstances = (ubo.blockArraySize > 0)
            ? static_cast<int>(ubo.blockArraySize) : 1;
        const bool isArray = (ubo.blockArraySize > 0);
        for (int inst = 0; inst < numInstances; ++inst) {
            // Build the lookup name: "B" or "B[0]", "B[1]" … so
            // glUniformBlockBinding-driven binding overrides on a
            // specific element honor the resourceUniformBlocks map.
            std::string lookupName = ubo.name;
            if (isArray) {
                lookupName = appgl::blockArrayInstanceName(
                    ubo.name, ubo.blockArrayDimensions,
                    static_cast<std::uint32_t>(inst));
            }
            // Default per-element binding is glBinding+inst (consecutive
            // slots, GL 4.6 §7.6.2). Override with resourceUniformBlocks
            // location if the app has called glUniformBlockBinding.
            GLuint glBindingPoint = ubo.glBinding + static_cast<GLuint>(inst);
            for (std::size_t bi = 0; bi < programObject->resourceUniformBlocks.size(); ++bi) {
                if (programObject->resourceUniformBlocks[bi].name == lookupName) {
                    GLint bp = programObject->resourceUniformBlocks[bi].location;
                    if (bp >= 0) {
                        glBindingPoint = static_cast<GLuint>(bp);
                    }
                    break;
                }
            }
            const GLIndexedBufferBinding binding = impl_->state->indexedBufferBinding(
                GL_UNIFORM_BUFFER, glBindingPoint);
            if (binding.buffer == 0) continue;
            GLBufferObject* bufObj = impl_->objects->buffers().get(binding.buffer);
            if (bufObj == nullptr || bufObj->metalBuffer == nullptr) continue;
            computeReads.push_back({Impl::GpuResourceAccess::Kind::Buffer,
                                    binding.buffer, kProducerAll});

            ComputeDispatchInfo::BufferBinding bb;
            bb.metalBuffer = bufObj->metalBuffer;
            bb.offset = static_cast<std::size_t>(binding.offset);
            bb.metalSlot = ubo.metalBinding + static_cast<std::uint32_t>(inst);
            bb.descriptorSet = 1;
            if (resourceNeedsFp64BindingShim(programObject->computeReflection, ubo)) {
                GLsizeiptr rangeSize = binding.size;
                if (rangeSize <= 0 && binding.offset >= 0 && bufObj->size > binding.offset) {
                    rangeSize = bufObj->size - binding.offset;
                }
                auto* sidecar = impl_->ensureFp64TransportSidecar(
                    *bufObj, programObject->computeReflection, ubo,
                    static_cast<GLintptr>(binding.offset), rangeSize);
                if (sidecar != nullptr && sidecar->metalBuffer != nullptr) {
                    bb.metalBuffer = sidecar->metalBuffer;
                    bb.offset = 0;
                    ExtensionContext extensionContext(*this);
                    extensions::fp64::recordDoubleUniformBacking(
                        extensionContext, static_cast<std::size_t>(rangeSize));
                }
            }
            info.buffers.push_back(bb);
        }
    }

    // Sprint 17 Day 4+ BONUS-2 Phase 3-r [gpu_shader5 atomic_counters_array_indexing]:
    // atomic counter buffer binding for compute. SPIRV-Cross emits AC
    // into a dedicated direct-buffer slot range. Walk the program's
    // atomic-counter buffer resource list and bind each
    // GL_ATOMIC_COUNTER_BUFFER-backed buffer at the matching Metal slot.
    // Without this binding, atomicCounter* operations execute against an
    // unbound MTLBuffer and produce undefined (typically zero) reads.
    for (const auto& ac : programObject->resourceAtomicCounterBuffers) {
        if (ac.binding < 0) continue;
        const GLuint glBinding = static_cast<GLuint>(ac.binding);
        const GLIndexedBufferBinding binding = impl_->state->indexedBufferBinding(
            GL_ATOMIC_COUNTER_BUFFER, glBinding);
        if (binding.buffer == 0) continue;
        const GLBufferObject* bufObj = impl_->objects->buffers().get(binding.buffer);
        if (bufObj == nullptr || bufObj->metalBuffer == nullptr) continue;
        computeReads.push_back({Impl::GpuResourceAccess::Kind::Buffer,
                                binding.buffer, kProducerAll});
        computeWrites.push_back({Impl::GpuResourceAccess::Kind::Buffer,
                                 binding.buffer,
                                 kProducerComputeWrite |
                                     kProducerAtomicCounterWrite});

        ComputeDispatchInfo::BufferBinding bb;
        bb.metalBuffer = bufObj->metalBuffer;
        bb.offset = static_cast<std::size_t>(binding.offset);
        // Atomic counters are emitted after the compute SSBO spec-floor
        // range so they cannot alias SSBOs or the high UBO slots.
        bb.metalSlot = computeAtomicCounterMetalSlot(glBinding);
        info.buffers.push_back(bb);
    }

    // Texture/sampler bindings for compute stage. Less common than
    // SSBOs but real — image-processing compute shaders sample from
    // textures. Walk each reflected sampler uniform, resolve the
    // texture unit via the shader's sampler uniform value, and bind
    // the resulting (texture, sampler) pair at the reflected slot.
    // The logic mirrors resolveSamplerBindings but targets the
    // compute slot space.
    // CKPT144 (Sprint 13 Day 8): sampler-type-aware texture target lookup
    // for compute. The pre-fix code probed GL_TEXTURE_2D first then fell
    // back to boundTextureOnUnitAny — which iterates targets in
    // {2D, 2D_ARRAY, CUBE_MAP, …, 1D, 1D_ARRAY, …} order and returns the
    // first non-zero binding. CTS shading_language_420pack.binding_samplers_
    // texture_type_{1D,1D_array,2D_array,2D_rect,3D,cube} declares the
    // sampler with a non-2D type. gluStateReset binds a default texture
    // (name 0) to every (unit, target) pair before each test, so the
    // unit always has a 2D entry. Pre-fix: a `sampler1D` lookup hit the
    // GL_TEXTURE_2D probe first and returned the default-2D texture
    // (which Metal then refused to bind to a `texture1d` slot, or
    // sampling returned zeros). Mirrors the graphics-path resolveSamplerBindings
    // sampler-type → preferredTarget mapping at line 4607+.
    auto preferredTargetForSamplerType = [](GLenum samplerGLType) -> GLenum {
        switch (samplerGLType) {
            case GL_SAMPLER_1D:
            case GL_INT_SAMPLER_1D:
            case GL_UNSIGNED_INT_SAMPLER_1D:
            case GL_SAMPLER_1D_SHADOW:
                return GL_TEXTURE_1D;
            case GL_SAMPLER_2D:
            case GL_INT_SAMPLER_2D:
            case GL_UNSIGNED_INT_SAMPLER_2D:
            case GL_SAMPLER_2D_SHADOW:
                return GL_TEXTURE_2D;
            case GL_SAMPLER_3D:
            case GL_INT_SAMPLER_3D:
            case GL_UNSIGNED_INT_SAMPLER_3D:
                return GL_TEXTURE_3D;
            case GL_SAMPLER_CUBE:
            case GL_INT_SAMPLER_CUBE:
            case GL_UNSIGNED_INT_SAMPLER_CUBE:
            case GL_SAMPLER_CUBE_SHADOW:
                return GL_TEXTURE_CUBE_MAP;
            case GL_SAMPLER_1D_ARRAY:
            case GL_INT_SAMPLER_1D_ARRAY:
            case GL_UNSIGNED_INT_SAMPLER_1D_ARRAY:
            case GL_SAMPLER_1D_ARRAY_SHADOW:
                return GL_TEXTURE_1D_ARRAY;
            case GL_SAMPLER_2D_ARRAY:
            case GL_INT_SAMPLER_2D_ARRAY:
            case GL_UNSIGNED_INT_SAMPLER_2D_ARRAY:
            case GL_SAMPLER_2D_ARRAY_SHADOW:
                return GL_TEXTURE_2D_ARRAY;
            case GL_SAMPLER_2D_RECT:
            case GL_INT_SAMPLER_2D_RECT:
            case GL_UNSIGNED_INT_SAMPLER_2D_RECT:
            case GL_SAMPLER_2D_RECT_SHADOW:
                return GL_TEXTURE_RECTANGLE;
            case GL_SAMPLER_BUFFER:
            case GL_INT_SAMPLER_BUFFER:
            case GL_UNSIGNED_INT_SAMPLER_BUFFER:
                return GL_TEXTURE_BUFFER;
            case GL_SAMPLER_CUBE_MAP_ARRAY:
            case GL_INT_SAMPLER_CUBE_MAP_ARRAY:
            case GL_UNSIGNED_INT_SAMPLER_CUBE_MAP_ARRAY:
            case GL_SAMPLER_CUBE_MAP_ARRAY_SHADOW:
                return GL_TEXTURE_CUBE_MAP_ARRAY;
            case GL_SAMPLER_2D_MULTISAMPLE:
            case GL_INT_SAMPLER_2D_MULTISAMPLE:
            case GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE:
                return GL_TEXTURE_2D_MULTISAMPLE;
            case GL_SAMPLER_2D_MULTISAMPLE_ARRAY:
            case GL_INT_SAMPLER_2D_MULTISAMPLE_ARRAY:
            case GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE_ARRAY:
                return GL_TEXTURE_2D_MULTISAMPLE_ARRAY;
            default:
                return 0;
        }
    };

    thread_local std::vector<std::uint32_t> msImageSampleCounts;
    msImageSampleCounts.assign(128, 1u);
    bool hasMSImageSampleCounts = false;
    ExtensionContext extensionContext(*this);
    // A kernel that reads the sample count published for a sampled
    // multisample texture (its texel fetches, its textureSamples and
    // textureSize queries) has every such binding write its count.
    const bool usesMSSampledSidecars =
        programObject->computeMSL.find("appgl_ms_sampled_sidecar_") != std::string::npos ||
        programObject->computeMSL.find("appgl_ms_storage_image_samples") != std::string::npos;
    const bool usesSparseSampledSidecars =
        programObject->computeMSL.find("appgl_sparse_sampled_sidecar_") != std::string::npos;
    const bool usesMSStorageSparseResidency =
        programObject->computeMSL.find("appgl_ms_storage_sparse_") != std::string::npos;

    const bool traceCompSamp = std::getenv("APPGL_TRACE_COMP_SAMP") != nullptr;
    for (const auto& samp : programObject->computeReflection.sampledTextures) {
        // Find the matching uniform to read its texture-unit value AND
        // its sampler GL type (drives preferredTarget below).
        GLint uniformLoc = -1;
        GLenum samplerGLType = 0;
        GLint samplerArraySize = 1;
        auto matchComputeSamplerUniform = [&](const std::string& name) -> bool {
            for (const auto& u : programObject->uniforms) {
                if (u.name != name) {
                    continue;
                }
                uniformLoc = u.location;
                samplerGLType = u.type;
                samplerArraySize = std::max<GLint>(u.arraySize, 1);
                return true;
            }
            return false;
        };
        if (!matchComputeSamplerUniform(samp.name)) {
            constexpr const char* kAppglPrefix = "_appgl_";
            constexpr std::size_t kAppglPrefixLen = 7;
            if (samp.name.compare(0, kAppglPrefixLen, kAppglPrefix) == 0) {
                matchComputeSamplerUniform(samp.name.substr(kAppglPrefixLen));
            }
        }
        if (uniformLoc < 0) {
            if (traceCompSamp) std::fprintf(stderr, "[CMP-SAMP] name=%s SKIP=no_uniform\n", samp.name.c_str());
            continue;
        }
        auto uvIt = programObject->uniformValues.find(uniformLoc);
        const GLProgramUniformValue* samplerValue =
            (uvIt != programObject->uniformValues.end()) ? &uvIt->second : nullptr;

        GLenum preferredTarget = preferredTargetForSamplerType(samplerGLType);

        // CKPT145 (Sprint 13 Day 9): sampler array iteration. SPIRV-Cross
        // emits a sampler array (`uniform sampler2D goku[7]`) as N
        // separate `[[texture(M+i)]]` slots. CTS shading_language_420pack.
        // binding_sampler_array binds 7 distinct textures at GL units 1..7
        // and expects each shader element `goku[i]` to read from the bound
        // texture at GL unit 1+i. Pre-fix: only goku[0] resolved (compute
        // path read `ints[0]` once); goku[1..6] unbound → wrong values.
        // Mirrors the graphics-path resolveSamplerBindings array iteration
        // at GLContext.mm:4683+.
        for (GLint arrayElement = 0; arrayElement < samplerArraySize; ++arrayElement) {
            GLuint unit = 0;
            if (samplerValue != nullptr &&
                static_cast<std::size_t>(arrayElement) < samplerValue->ints.size()) {
                unit = static_cast<GLuint>(samplerValue->ints[arrayElement]);
            }

            // Probe the sampler-type-derived target FIRST. Falls back to
            // GL_TEXTURE_2D probe + any-target if the preferred target has
            // no binding.
            GLenum discoveredTarget = preferredTarget != 0 ? preferredTarget : GL_TEXTURE_2D;
            GLuint texName = preferredTarget != 0
                ? impl_->state->boundTextureOnUnit(unit, preferredTarget) : 0;
            if (texName == 0) {
                texName = impl_->state->boundTextureOnUnit(unit, GL_TEXTURE_2D);
                if (texName != 0) discoveredTarget = GL_TEXTURE_2D;
            }
            if (texName == 0) {
                texName = impl_->state->boundTextureOnUnitAny(unit, &discoveredTarget);
            }
            if (traceCompSamp) {
                std::fprintf(stderr, "[CMP-SAMP] name=%s[%d] loc=%d type=0x%X unit=%u prefTgt=0x%X tex=%u tgt=0x%X metalSlot=%u",
                    samp.name.c_str(), arrayElement, uniformLoc, samplerGLType, unit, preferredTarget,
                    texName, discoveredTarget, samp.metalBinding + arrayElement);
            }
            if (texName == 0) {
                if (traceCompSamp) std::fprintf(stderr, " SKIP=no_texture\n");
                continue;
            }

            GLTextureObject* texObj = impl_->objects->textures().get(texName);
            if (texObj != nullptr &&
                texObj->target == GL_TEXTURE_BUFFER &&
                texObj->desc.sourceBuffer != 0) {
                (void)impl_->refreshBufferTextureView(*texObj);
            }
            // A texture or view whose Metal texture a copy released is
            // rebuilt from its CPU copies before it is bound (GL 4.6
            // sections 2.1 and 18.3.2).
            if (texObj != nullptr) {
                (void)impl_->rebuildReleasedTextureStorage(*texObj, texName);
            }
            if (texObj == nullptr || texObj->metalTexture == nullptr) {
                if (traceCompSamp) std::fprintf(stderr, " SKIP=null_metalTexture\n");
                continue;
            }
            computeReads.push_back({Impl::GpuResourceAccess::Kind::Texture,
                                    texName, kProducerAll});
            if (texObj->target == GL_TEXTURE_BUFFER &&
                texObj->desc.sourceBuffer != 0) {
                computeReads.push_back(
                    {Impl::GpuResourceAccess::Kind::Buffer,
                     texObj->desc.sourceBuffer, kProducerAll});
            }
            void* metalSamplerState = nullptr;
            const GLuint samplerName = impl_->state->boundSampler(unit);
            if (samplerName != 0) {
                GLSamplerObject* samplerObj =
                    impl_->objects->samplers().get(samplerName);
                if (samplerObj != nullptr) {
                    metalSamplerState = impl_->samplerStateForTarget(
                        *samplerObj, texObj->target);
                }
            }
            if (metalSamplerState == nullptr) {
                if (texObj->samplerDirty || texObj->metalSampler == nullptr) {
                    (void)impl_->rebuildTextureSamplerState(texName, *texObj);
                }
                metalSamplerState = texObj->metalSampler;
            }

            // Resolve the Metal texture the way the draw path does
            // (resolveSamplerBindings). Binding texObj->metalTexture
            // directly skips every GL sampling rule the draw path
            // applies on the texture object:
            //  - an incomplete colour texture samples (0,0,0,1)
            //    (resolveIncompleteSampledColorFallbackTexture);
            //  - GL_TEXTURE_BASE_LEVEL / MAX_LEVEL become a mip-range view,
            //    the swizzle becomes a swizzled view, and
            //    GL_DEPTH_STENCIL_TEXTURE_MODE = GL_STENCIL_INDEX becomes the
            //    R8Uint stencil proxy (resolveSwizzledTexture); a depth texture
            //    under GL_COMPARE_REF_TO_TEXTURE binds the compare view.
            // The sampler object's parameters, when one is bound to the
            // unit, are the ones GL completeness is judged against.
            const GLTextureParameters* completenessParams = &texObj->params;
            if (samplerName != 0) {
                if (const GLSamplerObject* completenessSampler =
                        impl_->objects->samplers().get(samplerName)) {
                    completenessParams = &completenessSampler->params;
                }
            }
            void* resolvedMetalTexture = nullptr;
            {
                const GLenum resolvedSamplerTarget =
                    preferredTarget != 0 ? preferredTarget : discoveredTarget;
                const bool sampledComplete =
                    impl_->sampledTextureCompleteForSampler(*texObj,
                                                            *completenessParams);
                const bool kernelQueriesLevels =
                    programObject->computeMSL.find("get_num_mip_levels(") !=
                        std::string::npos;
                const bool sparseSampled =
                    extensions::sparse_texture::textureSparse(
                        extensionContext, texObj) == GL_TRUE;
                if (!sampledComplete && !kernelQueriesLevels && !sparseSampled &&
                    Impl::supportsIncompleteSampledColorFallback(
                        samplerGLType, resolvedSamplerTarget, *texObj)) {
                    resolvedMetalTexture =
                        impl_->resolveIncompleteSampledColorFallbackTexture(
                            resolvedSamplerTarget);
                }
            }
            if (resolvedMetalTexture == nullptr) {
                const bool depthCompareSampling =
                    completenessParams->compareMode == GL_COMPARE_REF_TO_TEXTURE &&
                    isDepthFormat(texObj->desc.internalFormat);
                resolvedMetalTexture =
                    (depthCompareSampling && texObj->viewSourceTexture == 0)
                        ? impl_->resolveDepthCompareTexture(*texObj)
                        : impl_->srgbDecodeSamplingTexture(
                              *texObj, impl_->resolveSwizzledTexture(*texObj),
                              *completenessParams);
            }
            if (resolvedMetalTexture == nullptr) {
                resolvedMetalTexture = texObj->metalTexture;
            }

            ComputeDispatchInfo::TextureBinding tb;
            tb.metalTexture = resolvedMetalTexture;
            tb.metalSamplerState = metalSamplerState;
            // GL 4.6 core section 8.14.2: the binding's part in a lookup with
            // a border colour that a Metal sampler cannot hold.
            {
                void* borderBlack = texObj->metalSamplerBorderBlack;
                void* borderWhite = texObj->metalSamplerBorderWhite;
                if (samplerName != 0) {
                    if (GLSamplerObject* borderSampler =
                            impl_->objects->samplers().get(samplerName)) {
                        borderBlack = borderSampler->metalSamplerBorderBlack;
                        borderWhite = borderSampler->metalSamplerBorderWhite;
                    }
                }
                const char* borderDeclined = twoSampleBorderDeclined(
                    samplerGLType, texObj->desc.internalFormat, *completenessParams,
                    completenessParams->reductionMode, borderBlack, borderWhite);
                if (borderDeclined == nullptr) {
                    GLTextureParameters sampledBorder = *completenessParams;
                    sampledBorder.swizzle = texObj->params.swizzle;
                    const std::array<GLfloat, 4> colour =
                        appglImmediateResolvedBorderColor(
                            texObj->desc.internalFormat, sampledBorder);
                    tb.borderSamplerBlack = borderBlack;
                    tb.borderSamplerWhite = borderWhite;
                    tb.twoSampleBorderColor = {colour[0], colour[1], colour[2], colour[3]};
                    tb.hasTwoSampleBorderColor = true;
                    if (!borderColorHeldByMetalSampler(*completenessParams)) {
                        tb.borderClampMask |=
                            TranslatedDrawInfo::TextureBinding::kBorderTwoSampleBit;
                    }
                }
                traceTwoSampleBorderBinding(
                    "compute", samp.metalBinding + static_cast<std::uint32_t>(arrayElement),
                    texName, *completenessParams, borderDeclined,
                    (tb.borderClampMask &
                     TranslatedDrawInfo::TextureBinding::kBorderTwoSampleBit) != 0u,
                    tb.twoSampleBorderColor);
            }
            if (texObj->target == GL_TEXTURE_BUFFER &&
                texObj->desc.sourceBuffer != 0) {
                tb.textureBufferLogicalSize =
                    impl_->textureBufferLogicalTexelCount(*texObj);
                if (texObj->textureBufferExpandedMetalBuffer != nullptr) {
                    tb.textureBufferBackingMetalBuffer =
                        texObj->textureBufferExpandedMetalBuffer;
                } else {
                    GLBufferObject* backingBuffer =
                        impl_->objects->buffers().get(texObj->desc.sourceBuffer);
                    if (backingBuffer != nullptr) {
                        tb.textureBufferBackingMetalBuffer =
                            backingBuffer->metalBuffer;
                    }
                }
            }
            tb.metalSlot = samp.metalBinding + static_cast<std::uint32_t>(arrayElement);
            // A multisample texture whose samples are kept as slices of a
            // multisample array (SampleCountEmulation.h) is read, by a kernel
            // that reads the published counts, through its sample planes,
            // published as the companion of the slot, with a texture of the
            // declared type at the slot.
            sample_emulation::SampledImageBinding emulatedRead;
            const bool emulatedImage =
                usesMSSampledSidecars &&
                sample_emulation::anyEmulatedImage() &&
                impl_->frameGraph != nullptr &&
                extensions::sparse_texture::isMultisampleStorageImageTarget(preferredTarget) &&
                sample_emulation::bindSampledImage(
                    *impl_->frameGraph, texObj->metalTexture, tb.metalTexture,
                    preferredTarget == GL_TEXTURE_2D_MULTISAMPLE_ARRAY,
                    texObj->params.depthStencilTextureMode == GL_STENCIL_INDEX,
                    &emulatedRead);
            if (emulatedImage && emulatedRead.standIn != nullptr) {
                tb.metalTexture = emulatedRead.standIn;
            }
            info.textures.push_back(tb);
            if (usesMSSampledSidecars &&
                extensions::sparse_texture::isMultisampleStorageImageTarget(preferredTarget)) {
                extensions::sparse_texture::MultisampleStorageImageSidecarInfo sidecarInfo;
                const std::uint32_t slot =
                    samp.metalBinding + static_cast<std::uint32_t>(arrayElement);
                if (slot >= msImageSampleCounts.size()) {
                    msImageSampleCounts.resize(static_cast<std::size_t>(slot) + 1u, 0u);
                }
                hasMSImageSampleCounts = true;
                msImageSampleCounts[slot] = 0u;
                // An emulated image's companion is its sample planes.
                // Otherwise the sampled read addresses a companion by slice:
                // one laid out by columns is not taken (as before it had one).
                if (emulatedImage) {
                    if (emulatedRead.planes != nullptr) {
                        ComputeDispatchInfo::TextureBinding planesBinding;
                        planesBinding.metalTexture = emulatedRead.planes;
                        planesBinding.metalSamplerState = nullptr;
                        planesBinding.metalSlot =
                            slot + kMultisampleSampledSidecarTextureSlotOffset;
                        info.textures.push_back(planesBinding);
                        msImageSampleCounts[slot] = emulatedRead.samples;
                    }
                } else if (extensions::sparse_texture::getMultisampleStorageImageSidecar(
                        extensionContext, *texObj, sidecarInfo) &&
                    sidecarInfo.columns <= 1) {
                    ComputeDispatchInfo::TextureBinding sidecarBinding;
                    sidecarBinding.metalTexture = sidecarInfo.metalTexture;
                    sidecarBinding.metalSamplerState = nullptr;
                    sidecarBinding.metalSlot =
                        slot + kMultisampleSampledSidecarTextureSlotOffset;
                    info.textures.push_back(sidecarBinding);
                    msImageSampleCounts[slot] =
                        static_cast<std::uint32_t>(std::max<GLsizei>(sidecarInfo.samples, 1));
                }
            }
            const GLenum sparseSidecarTarget =
                preferredTarget != 0 ? preferredTarget : discoveredTarget;
            if (usesSparseSampledSidecars &&
                extensions::sparse_texture::isSparseStorageImageSidecarTarget(
                    sparseSidecarTarget)) {
                extensions::sparse_texture::SparseStorageImageSidecarInfo sidecarInfo;
                const auto sparseRoute =
                    extensions::sparse_texture::resolveSparseStorageImageSidecarBinding(
                        extensionContext, *texObj, sparseSidecarTarget, &sidecarInfo);
                const std::uint32_t slot =
                    samp.metalBinding + static_cast<std::uint32_t>(arrayElement);
                ComputeDispatchInfo::TextureBinding sidecarBinding;
                sidecarBinding.metalSamplerState = nullptr;
                sidecarBinding.metalSlot =
                    slot + kMultisampleSampledSidecarTextureSlotOffset;
                sidecarBinding.metalTexture =
                    sparseRoute ==
                            extensions::sparse_texture::SparseStorageImageBindingRoute::SidecarTexture
                        ? sidecarInfo.metalTexture
                        : texObj->metalTexture;
                if (sidecarBinding.metalTexture != nullptr) {
                    info.textures.push_back(sidecarBinding);
                }
            }
            if (traceCompSamp) std::fprintf(stderr, " BOUND\n");
        }
    }

    // Storage images (imageLoad/imageStore). Bound via
    // glBindImageTexture(unit, …) rather than a sampler uniform. The
    // shader's `layout(binding=N)` is the DEFAULT image unit; GL 4.6
    // §7.6 allows glUniform1i(loc, K) to change the effective image
    // unit to K at runtime (same mechanism as sampler uniforms). CTS
    // shading_language_420pack.binding_images_* relies on this — only
    // one of the three images has an explicit layout binding, and the
    // others rely on glUniform1i to set the unit.
    // The kernel's images that another of its images may alias
    // (Impl::groupStorageImageAliases).
    std::vector<Impl::StorageImageAliasCandidate> aliasCandidates;
    for (const auto& img : programObject->computeReflection.storageImages) {
        // CKPT145 (Sprint 13 Day 9): storage image array iteration. SPIRV-
        // Cross emits an image array (`uniform image2D goku[7]`) as N
        // separate `[[texture(M+i)]]` slots. Pre-fix: only goku[0] resolved;
        // goku[1..N-1] unbound → wrong values. CTS shading_language_420pack.
        // binding_image_array exercises this with 7 elements.
        // Look up the matching uniform to read array size + per-element
        // uniform-value (glUniform1i overrides).
        GLint imageArraySize = 1;
        const GLProgramUniformValue* imageValue = nullptr;
        for (const auto& u : programObject->uniforms) {
            if (u.name == img.name) {
                imageArraySize = std::max<GLint>(u.arraySize, 1);
                auto uvIt = programObject->uniformValues.find(u.location);
                if (uvIt != programObject->uniformValues.end()) {
                    imageValue = &uvIt->second;
                }
                break;
            }
        }
        for (GLint arrayElement = 0; arrayElement < imageArraySize; ++arrayElement) {
            // GL 4.6 §7.6: per-element effective unit. Default is
            // glBinding+arrayElement (consecutive layout). Override per
            // element via glUniform1i(loc[i], K).
            GLuint effectiveUnit = img.glBinding + static_cast<GLuint>(arrayElement);
            if (imageValue != nullptr &&
                static_cast<std::size_t>(arrayElement) < imageValue->ints.size()) {
                effectiveUnit = static_cast<GLuint>(imageValue->ints[arrayElement]);
            }
            if (effectiveUnit >= Impl::kMaxImageUnits) continue;
            auto& ib = impl_->imageBindings[effectiveUnit];
            if (ib.texture == 0) continue;
            GLTextureObject* texObj = impl_->objects->textures().get(ib.texture);
            // A texture or view whose Metal texture a copy released is
            // rebuilt from its CPU copies before it is bound (GL 4.6
            // sections 2.1 and 18.3.2).
            if (texObj != nullptr) {
                (void)impl_->rebuildReleasedTextureStorage(*texObj, ib.texture);
            }
            if (texObj != nullptr &&
                texObj->target == GL_TEXTURE_BUFFER &&
                texObj->desc.sourceBuffer != 0) {
                (void)impl_->refreshBufferTextureView(*texObj);
            }
            if (texObj == nullptr || texObj->metalTexture == nullptr) continue;
            // An invalid unit (GL 4.6 section 8.26) binds no texture of the
            // context: its slot takes a stand-in of zero texels
            // (invalidImageUnitStandIn), and the dispatch neither reads nor
            // writes the unit's texture.
            if (!impl_->imageBindingAccessValid(ib, texObj)) {
                const std::uint32_t standInSlot =
                    img.metalBinding + static_cast<std::uint32_t>(arrayElement);
                const bool standInWritable =
                    ib.access != GL_READ_ONLY && !img.storageImageNonWritable;
                const bool standInAtomicBuffer =
                    img.metalAtomicBufferBinding != 0xFFFFFFFFu &&
                    (programObject->computeMSL.find(img.name + "_atomic") != std::string::npos ||
                     programObject->computeMSL.find("_appgl_" + img.name + "_atomic") !=
                         std::string::npos);
                Impl::InvalidImageUnitStandIn standIn;
                std::string standInText = "STANDIN=none";
                const bool standInBound =
                    !img.multisampleStorageImage &&
                    !extensions::sparse_texture::isMultisampleStorageImageTarget(
                        img.storageImageTarget) &&
                    impl_->invalidImageUnitStandIn(ib, texObj, programObject->computeMSL,
                                                   standInSlot, standInWritable,
                                                   standInAtomicBuffer, standIn, standInText);
                if (std::getenv("APPGL_TRACE_IMG_BIND") != nullptr) {
                    std::fprintf(stderr,
                        "[IMG-BIND] compute name=%s[%d] slot=%u SKIP=invalid_access tex=%u level=%d fmt=0x%X %s\n",
                        img.name.c_str(), arrayElement, standInSlot, ib.texture, ib.level,
                        ib.format, standInText.c_str());
                }
                if (standInBound) {
                    ComputeDispatchInfo::TextureBinding standInBinding;
                    standInBinding.metalTexture = standIn.texture;
                    standInBinding.metalSamplerState = nullptr;
                    standInBinding.metalSlot = standInSlot;
                    if (standIn.atomicBuffer != nullptr) {
                        standInBinding.imageAtomicMetalBuffer = standIn.atomicBuffer;
                        standInBinding.imageAtomicBufferOffset = 0;
                        standInBinding.imageAtomicBufferSlot =
                            img.metalAtomicBufferBinding +
                            static_cast<std::uint32_t>(arrayElement);
                    }
                    info.textures.push_back(standInBinding);
                }
                continue;
            }
            const bool textureBufferImage =
                texObj->target == GL_TEXTURE_BUFFER &&
                texObj->desc.sourceBuffer != 0;
            if (ib.access != GL_WRITE_ONLY) {
                computeReads.push_back({Impl::GpuResourceAccess::Kind::Texture,
                                        ib.texture, kProducerAll});
                if (textureBufferImage) {
                    computeReads.push_back({Impl::GpuResourceAccess::Kind::Buffer,
                                            texObj->desc.sourceBuffer,
                                            kProducerAll});
                }
            }
            if (ib.access != GL_READ_ONLY) {
                computeWrites.push_back(
                    {Impl::GpuResourceAccess::Kind::Texture,
                     ib.texture,
                     kProducerComputeWrite | kProducerStorageImageWrite});
                if (textureBufferImage) {
                    computeWrites.push_back(
                        {Impl::GpuResourceAccess::Kind::Buffer,
                         texObj->desc.sourceBuffer,
                         kProducerComputeWrite | kProducerStorageImageWrite});
                }
            }
            ComputeDispatchInfo::TextureBinding tb;
            bool aliasCandidate = false;
            if (img.multisampleStorageImage) {
                extensions::sparse_texture::MultisampleStorageImageSidecarInfo sidecarInfo;
                if (!extensions::sparse_texture::ensureMultisampleStorageImageSidecar(
                        extensionContext, *texObj, &sidecarInfo)) {
                    continue;
                }
                // A companion laid out by columns (above 2048 slices) is
                // addressed by column only in the runtime's text (the size
                // query). A kernel that loads, stores or makes an atomic
                // operation on the image addresses it by slice in the
                // cross-compiler's text, which marks the access with the
                // image's slot: such a kernel is refused the binding, as it
                // was before such a texture had a companion.
                if (sidecarInfo.columns > 1 &&
                    programObject->computeMSL.find(
                        "APPGL_MS_STORAGE_SPARSE_RESIDENCY_SLOT_" +
                        std::to_string(img.metalBinding) + "_") !=
                        std::string::npos) {
                    if (std::getenv("APPGL_TRACE_IMG_BIND") != nullptr) {
                        std::fprintf(stderr,
                            "[IMG-BIND] compute tex=%u slot=%u columns=%d "
                            "SKIP=ms_storage_columns_kernel_slices\n",
                            ib.texture, img.metalBinding, sidecarInfo.columns);
                    }
                    continue;
                }
                tb.metalTexture = sidecarInfo.metalTexture;
                // A layer of a multisample array texture bound without
                // layering is a two-dimensional multisample image (8.26):
                // bind the companion slices of that layer's samples.
                if (texObj->target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY &&
                    ib.layered == GL_FALSE) {
                    tb.metalTexture = extensions::sparse_texture::
                        multisampleStorageImageSidecarLayerView(
                            extensionContext, *texObj, ib.layer);
                    if (tb.metalTexture == nullptr) {
                        continue;
                    }
                }
                const std::uint32_t slot =
                    img.metalBinding + static_cast<std::uint32_t>(arrayElement);
                if (slot >= msImageSampleCounts.size()) {
                    msImageSampleCounts.resize(static_cast<std::size_t>(slot) + 1u, 1u);
                }
                msImageSampleCounts[slot] =
                    static_cast<std::uint32_t>(std::max<GLsizei>(sidecarInfo.samples, 1));
                {
                    // The column count, kMultisampleStorageImageColumnsOffset
                    // entries after the sample count.
                    const std::size_t columnsAt = static_cast<std::size_t>(slot) +
                        kMultisampleStorageImageColumnsOffset;
                    if (columnsAt >= msImageSampleCounts.size()) {
                        msImageSampleCounts.resize(columnsAt + 1u, 1u);
                    }
                    msImageSampleCounts[columnsAt] = static_cast<std::uint32_t>(
                        std::max<GLsizei>(sidecarInfo.columns, 1));
                    if (sidecarInfo.columns > 1 &&
                        std::getenv("APPGL_TRACE_IMG_BIND") != nullptr) {
                        std::fprintf(stderr,
                            "[IMG-BIND] compute tex=%u slot=%u MS-SIDECAR "
                            "samples=%d columns=%d\n",
                            ib.texture, slot, sidecarInfo.samples,
                            sidecarInfo.columns);
                    }
                }
                hasMSImageSampleCounts = true;
                if (usesMSStorageSparseResidency && texObj->metalTexture != nullptr) {
                    ComputeDispatchInfo::TextureBinding sparseResidencyBinding;
                    sparseResidencyBinding.metalTexture = texObj->metalTexture;
                    sparseResidencyBinding.metalSamplerState = nullptr;
                    sparseResidencyBinding.metalSlot =
                        slot + kMultisampleStorageSparseResidencyTextureSlotOffset;
                    info.textures.push_back(sparseResidencyBinding);
                }
            } else {
                extensions::sparse_texture::SparseStorageImageSidecarInfo sidecarInfo;
                const bool sparseWritableBound =
                    extensions::sparse_texture::textureSparse(extensionContext, texObj) == GL_TRUE &&
                    extensions::sparse_texture::isSparseStorageImageSidecarTarget(img.storageImageTarget) &&
                    texObj->target == img.storageImageTarget &&
                    ib.access != GL_READ_ONLY;
                const bool sparseSidecarAccess =
                    img.sparseStorageImageWrite || sparseWritableBound;
                const auto sparseRoute = sparseSidecarAccess
                    ? extensions::sparse_texture::resolveSparseStorageImageSidecarBinding(
                          extensionContext, *texObj, img.storageImageTarget, &sidecarInfo)
                    : extensions::sparse_texture::SparseStorageImageBindingRoute::NativeTexture;
                if (sparseRoute ==
                    extensions::sparse_texture::SparseStorageImageBindingRoute::SidecarTexture) {
                    tb.metalTexture =
                        impl_->resolveSparseSidecarImageMetalTexture(
                            ib, texObj, sidecarInfo);
                } else if (sparseRoute ==
                           extensions::sparse_texture::SparseStorageImageBindingRoute::SparseSidecarUnavailable) {
                    continue;
                } else {
                    if (ib.access != GL_READ_ONLY) {
                        (void)extensions::sparse_texture::ensureSparseStorageImageSidecar(
                            extensionContext, *texObj);
                    }
                    // CKPT119: level-restricted view when ib.level > 0.
                    tb.metalTexture = impl_->resolveImageMetalTexture(
                        ib, texObj, img.storageImageTarget);
                    aliasCandidate = imageArraySize == 1 &&
                        !img.storageImageRestrict && !textureBufferImage &&
                        tb.metalTexture != nullptr;
                }
            }
            tb.metalSamplerState = nullptr;  // no sampler for storage images
            tb.metalSlot = img.metalBinding + static_cast<std::uint32_t>(arrayElement);
            if (textureBufferImage) {
                tb.textureBufferLogicalSize =
                    impl_->textureBufferLogicalTexelCount(*texObj);
                if (texObj->textureBufferExpandedMetalBuffer != nullptr) {
                    tb.textureBufferBackingMetalBuffer =
                        texObj->textureBufferExpandedMetalBuffer;
                } else {
                    GLBufferObject* backingBuffer =
                        impl_->objects->buffers().get(texObj->desc.sourceBuffer);
                    if (backingBuffer != nullptr) {
                        tb.textureBufferBackingMetalBuffer =
                            backingBuffer->metalBuffer;
                    }
                }
            }
            if (img.metalAtomicBufferBinding != 0xFFFFFFFFu) {
                const std::string atomicNeedle = img.name + "_atomic";
                const bool usesImageAtomic =
                    programObject->computeMSL.find(atomicNeedle) != std::string::npos ||
                    programObject->computeMSL.find("_appgl_" + atomicNeedle) !=
                        std::string::npos;
                if (usesImageAtomic) {
                    tb.imageAtomicBufferSlot =
                        img.metalAtomicBufferBinding +
                        static_cast<std::uint32_t>(arrayElement);
                    if (texObj->target == GL_TEXTURE_BUFFER &&
                        texObj->desc.sourceBuffer != 0) {
                        GLBufferObject* backingBuffer =
                            impl_->objects->buffers().get(texObj->desc.sourceBuffer);
                        if (backingBuffer != nullptr &&
                            backingBuffer->metalBuffer != nullptr) {
                            tb.imageAtomicMetalBuffer =
                                backingBuffer->metalBuffer;
                            tb.imageAtomicBufferOffset =
                                static_cast<std::size_t>(
                                    std::max<GLintptr>(
                                        texObj->desc.bufferOffset, 0));
                        }
                    } else {
                        tb.imageAtomicMetalBuffer =
                            impl_->ensureTextureImageAtomicBuffer(*texObj);
                        tb.imageAtomicBufferOffset = 0;
                        if (tb.imageAtomicMetalBuffer != nullptr &&
                            ib.access != GL_READ_ONLY) {
                            texObj->imageAtomicBufferDirtyToTexture = true;
                        }
                    }
                }
            }
            if (aliasCandidate) {
                Impl::StorageImageAliasCandidate candidate;
                candidate.slot = tb.metalSlot;
                candidate.texture = ib.texture;
                candidate.level = ib.level;
                candidate.layered = ib.layered;
                candidate.layer = ib.layered ? 0 : ib.layer;
                candidate.format = ib.format;
                candidate.metalTexture = tb.metalTexture;
                aliasCandidates.push_back(candidate);
            }
            info.textures.push_back(tb);
        }
    }
    Impl::groupStorageImageAliases(
        aliasCandidates, info.storageImageAliasSlots, "compute",
        std::getenv("APPGL_TRACE_IMG_BIND") != nullptr);
    if (hasMSImageSampleCounts) {
        info.multisampleStorageImageSampleCounts = msImageSampleCounts.data();
        info.multisampleStorageImageSampleCountBytes =
            msImageSampleCounts.size() * sizeof(std::uint32_t);
        info.multisampleStorageImageSampleCountSlot =
            multisampleStorageImageSampleCountSlotForMSL(programObject->computeMSL);
    }

    impl_->resolveBindlessComputeTables(*programObject, info, computeReads, computeWrites);
    impl_->declareComputeDispatchSubmissionGroup(info, computeReads, computeWrites);
    impl_->drainPendingGpuProducers(computeReads);
    impl_->prepareLazyFboCanonicalClearForTextureGpuWrites(
        computeWrites, "compute-storage-image-write");
    const bool encoded = impl_->frameGraph->encodeComputeDispatch(info);
    impl_->returnBindlessAtomicTwins();
    if (encoded) {
        impl_->markGpuResourceWrites(computeWrites);
        for (const auto& sync : fp64SsboSidecars) {
            if (sync.buffer != nullptr && sync.binding != nullptr &&
                sync.sidecar != nullptr) {
                impl_->syncFp64TransportSidecarBack(
                    *sync.buffer, *sync.binding, *sync.sidecar);
            }
        }
    }
    return true;
}

#elif defined(APPGL_GLCONTEXT_COMPUTE_DISPATCH_INDIRECT)
bool GLContext::dispatchComputeIndirect(GLintptr indirect) {
    // The compatibility profile's section 21.4.1: DispatchComputeIndirect
    // called while a display list is compiled, in either list mode, is an
    // INVALID_OPERATION error. The command is not placed in the list and
    // does not dispatch.
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        pushError(GL_INVALID_OPERATION, "glDispatchComputeIndirect",
                  "indirect dispatch is invalid during display list compilation");
        return false;
    }
    if (indirect < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if ((indirect % 4) != 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }

    // GL 4.6 §17.2: GL_INVALID_OPERATION when no active compute program
    // (matches dispatchCompute's spec-correct check below). Without
    // this, the compute_shader.api-indirect / api-no-active-program
    // negative tests see GL_NO_ERROR and fail.
    const GLuint progName = impl_->state->programBoundByUseProgram();
    GLProgramObject* programObject = progName == 0 ? nullptr
        : impl_->objects->programs().get(progName);
    if (programObject == nullptr || !programObject->linked
        || programObject->metalComputePipelineState == nullptr) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // GL_ARB_compute_variable_group_size: no indirect dispatch of a program
    // whose workgroup size is variable (INVALID_OPERATION).
    if (programObject->computeLocalSizeVariable) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }

    // GL 4.6 §17.2: also INVALID_OPERATION when no buffer is bound
    // to the GL_DISPATCH_INDIRECT_BUFFER target, or when the command
    // would read past the end of the bound buffer.
    const GLuint dispatchBufName = impl_->state->boundBuffer(GL_DISPATCH_INDIRECT_BUFFER);
    if (dispatchBufName == 0) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const GLBufferObject* dispatchBuf = impl_->objects->buffers().get(dispatchBufName);
    if (dispatchBuf == nullptr) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // Three GLuints (x, y, z work-group counts) at `indirect`.
    constexpr GLsizeiptr kIndirectDispatchSize = 3 * sizeof(GLuint);
    if (indirect > dispatchBuf->size
        || kIndirectDispatchSize > dispatchBuf->size - indirect) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }

    // GL 4.6 §2.3.3 — conditional render predicate. Skipped dispatches
    // do not advance query counters or update shader-visible storage.
    if (impl_->shouldSkipDrawForConditionalRender()) {
        return true;
    }
    impl_->touchR5Residency(MetalR5ResidencyTouchKind::Dispatch);

    // GL 4.6 section 19.2: a compute shader invocations query counts every
    // invocation of the dispatch, the work groups of its record times the
    // work group size. The record is the one the GPU reads: it is read
    // through the buffer's producer drain, so GPU work queued before the
    // dispatch that writes the buffer completes first, and a record that
    // holds no work group adds nothing. Read only while such a query is
    // active.
    bool computeInvocationQueryActive = false;
    impl_->objects->queries().forEach([&](GLuint /*id*/, GLQueryObject& q) {
        if (q.active && q.target == GL_COMPUTE_SHADER_INVOCATIONS) {
            computeInvocationQueryActive = true;
        }
    });
    if (computeInvocationQueryActive) {
        GLuint record[3] = {0, 0, 0};
        GLBufferObject* recordBuffer =
            impl_->objects->buffers().get(dispatchBufName);
        const bool recordRead = recordBuffer != nullptr &&
            impl_->readBufferRange(*recordBuffer, indirect,
                                   static_cast<GLsizeiptr>(sizeof(record)),
                                   record);
        const GLuint64 groups = recordRead
            ? static_cast<GLuint64>(record[0]) *
                  static_cast<GLuint64>(record[1]) *
                  static_cast<GLuint64>(record[2])
            : 0;
        const GLuint64 local = static_cast<GLuint64>(programObject->computeLocalSizeX) *
                               static_cast<GLuint64>(programObject->computeLocalSizeY) *
                               static_cast<GLuint64>(programObject->computeLocalSizeZ);
        const GLuint64 invocations = groups * (local == 0 ? 1 : local);
        if (std::getenv("APPGL_TRACE_PIPELINE_STATS") != nullptr) {
            std::fprintf(stderr,
                "[appgl-pipeline-stats] indirect dispatch: read=%d groups=%u,%u,%u "
                "local=%llu invocations=%llu\n",
                recordRead ? 1 : 0, record[0], record[1], record[2],
                static_cast<unsigned long long>(local),
                static_cast<unsigned long long>(invocations));
        }
        impl_->objects->queries().forEach([&](GLuint /*id*/, GLQueryObject& q) {
            if (!q.active || q.target != GL_COMPUTE_SHADER_INVOCATIONS) return;
            q.result += invocations;
        });
    }

    // Route the indirect dispatch through the same encoder as the
    // direct path. Metal reads the (groupsX, groupsY, groupsZ) triple
    // out of the buffer at dispatch time via
    // dispatchThreadgroupsWithIndirectBuffer — we just hand it the
    // MTLBuffer + offset.
    if (impl_->frameGraph == nullptr) {
        return true;  // teardown — silently no-op, same as direct path
    }
    ComputeDispatchInfo info;
    info.metalComputePipelineState = programObject->metalComputePipelineState;
    info.computeMSL = &programObject->computeMSL;
    info.metalComputeFunction = programObject->metalComputeFunction;
    info.needsSSBOSizeBuffer =
        programObject->computeMSL.find("spvBufferSizeConstants") != std::string::npos;
    info.atomic64LockTableSlot = atomic64LockTableBufferSlot(programObject->computeMSL);
    info.localX = programObject->computeLocalSizeX;
    info.localY = programObject->computeLocalSizeY;
    info.localZ = programObject->computeLocalSizeZ;
    info.indirectBuffer = dispatchBuf->metalBuffer;
    info.indirectOffset = static_cast<std::size_t>(indirect);
    struct Fp64IndirectSidecarSync {
        GLBufferObject* buffer = nullptr;
        const ShaderReflection::ResourceBinding* binding = nullptr;
        GLBufferObject::Fp64TransportSidecar* sidecar = nullptr;
    };
    std::vector<Fp64IndirectSidecarSync> fp64SsboSidecars;
    GLContext::Impl::GpuResourceReadSet computeReads;
    GLContext::Impl::GpuResourceWriteSet computeWrites;
    computeReads.push_back({Impl::GpuResourceAccess::Kind::Buffer,
                            dispatchBufName, kProducerAll});

    // Same resource plumbing as the direct dispatch path: SSBOs, UBOs,
    // default-uniform push constants, sampled textures. Keep in sync
    // with GLContext::dispatchCompute.
    for (const auto& ssbo : programObject->computeReflection.storageBuffers) {
        GLuint effectiveBinding = ssbo.glBinding;
        for (const auto& rb : programObject->resourceStorageBlocks) {
            if (rb.name == ssbo.name && rb.location >= 0) {
                effectiveBinding = static_cast<GLuint>(rb.location);
                break;
            }
        }
        const int numInstances = (ssbo.blockArraySize > 0)
            ? static_cast<int>(ssbo.blockArraySize) : 1;
        const bool isArray = (ssbo.blockArraySize > 0);
        for (int inst = 0; inst < numInstances; ++inst) {
            std::string lookupName = ssbo.name;
            if (isArray) {
                lookupName = appgl::blockArrayInstanceName(
                    ssbo.name, ssbo.blockArrayDimensions,
                    static_cast<std::uint32_t>(inst));
            }
            GLuint glBindingPoint = effectiveBinding + static_cast<GLuint>(inst);
            for (const auto& rb : programObject->resourceStorageBlocks) {
                if (rb.name == lookupName && rb.location >= 0) {
                    glBindingPoint = static_cast<GLuint>(rb.location);
                    break;
                }
            }
            const GLIndexedBufferBinding binding = impl_->state->indexedBufferBinding(
                GL_SHADER_STORAGE_BUFFER, glBindingPoint);
            if (binding.buffer == 0) continue;
            GLBufferObject* bufObj = impl_->objects->buffers().get(binding.buffer);
            if (bufObj == nullptr || bufObj->metalBuffer == nullptr) continue;
            computeReads.push_back({Impl::GpuResourceAccess::Kind::Buffer,
                                    binding.buffer, kProducerAll});
            computeWrites.push_back({Impl::GpuResourceAccess::Kind::Buffer,
                                     binding.buffer,
                                     kProducerComputeWrite |
                                         kProducerShaderStorageWrite});
            ComputeDispatchInfo::BufferBinding bb;
            bb.metalBuffer = bufObj->metalBuffer;
            bb.offset = static_cast<std::size_t>(binding.offset);
            if (binding.size > 0) {
                bb.size = static_cast<std::size_t>(binding.size);
            } else if (binding.offset >= 0 && bufObj->size > binding.offset) {
                bb.size = static_cast<std::size_t>(bufObj->size - binding.offset);
            }
            bb.metalSlot = ssbo.metalBinding + static_cast<std::uint32_t>(inst);
            if (resourceNeedsFp64BindingShim(programObject->computeReflection, ssbo)) {
                auto* sidecar = impl_->ensureFp64TransportSidecar(
                    *bufObj, programObject->computeReflection, ssbo,
                    static_cast<GLintptr>(binding.offset),
                    static_cast<GLsizeiptr>(bb.size));
                if (sidecar != nullptr && sidecar->metalBuffer != nullptr) {
                    bb.metalBuffer = sidecar->metalBuffer;
                    bb.offset = 0;
                    fp64SsboSidecars.push_back({bufObj, &ssbo, sidecar});
                    ExtensionContext extensionContext(*this);
                    extensions::fp64::recordDoubleSsboBacking(
                        extensionContext, bb.size);
                }
            }
            info.buffers.push_back(bb);
        }
    }
    // CKPT143 (Sprint 13 Day 7): UBO array support — see direct-dispatch
    // path above for full rationale. Mirror here for dispatchComputeIndirect.
    for (const auto& ubo : programObject->computeReflection.uniformBlocks) {
        if (ubo.name == "_DefaultUniforms") continue;
        const int numInstances = (ubo.blockArraySize > 0)
            ? static_cast<int>(ubo.blockArraySize) : 1;
        const bool isArray = (ubo.blockArraySize > 0);
        for (int inst = 0; inst < numInstances; ++inst) {
            std::string lookupName = ubo.name;
            if (isArray) {
                lookupName = appgl::blockArrayInstanceName(
                    ubo.name, ubo.blockArrayDimensions,
                    static_cast<std::uint32_t>(inst));
            }
            GLuint glBindingPoint = ubo.glBinding + static_cast<GLuint>(inst);
            for (std::size_t bi = 0; bi < programObject->resourceUniformBlocks.size(); ++bi) {
                if (programObject->resourceUniformBlocks[bi].name == lookupName) {
                    GLint bp = programObject->resourceUniformBlocks[bi].location;
                    if (bp >= 0) {
                        glBindingPoint = static_cast<GLuint>(bp);
                    }
                    break;
                }
            }
            const GLIndexedBufferBinding binding = impl_->state->indexedBufferBinding(
                GL_UNIFORM_BUFFER, glBindingPoint);
            if (binding.buffer == 0) continue;
            GLBufferObject* bufObj = impl_->objects->buffers().get(binding.buffer);
            if (bufObj == nullptr || bufObj->metalBuffer == nullptr) continue;
            computeReads.push_back({Impl::GpuResourceAccess::Kind::Buffer,
                                    binding.buffer, kProducerAll});
            ComputeDispatchInfo::BufferBinding bb;
            bb.metalBuffer = bufObj->metalBuffer;
            bb.offset = static_cast<std::size_t>(binding.offset);
            bb.metalSlot = ubo.metalBinding + static_cast<std::uint32_t>(inst);
            bb.descriptorSet = 1;
            if (resourceNeedsFp64BindingShim(programObject->computeReflection, ubo)) {
                GLsizeiptr rangeSize = binding.size;
                if (rangeSize <= 0 && binding.offset >= 0 && bufObj->size > binding.offset) {
                    rangeSize = bufObj->size - binding.offset;
                }
                auto* sidecar = impl_->ensureFp64TransportSidecar(
                    *bufObj, programObject->computeReflection, ubo,
                    static_cast<GLintptr>(binding.offset), rangeSize);
                if (sidecar != nullptr && sidecar->metalBuffer != nullptr) {
                    bb.metalBuffer = sidecar->metalBuffer;
                    bb.offset = 0;
                    ExtensionContext extensionContext(*this);
                    extensions::fp64::recordDoubleUniformBacking(
                        extensionContext, static_cast<std::size_t>(rangeSize));
                }
            }
            info.buffers.push_back(bb);
        }
    }
    for (const auto& ac : programObject->resourceAtomicCounterBuffers) {
        if (ac.binding < 0) continue;
        const GLuint glBinding = static_cast<GLuint>(ac.binding);
        const GLIndexedBufferBinding binding = impl_->state->indexedBufferBinding(
            GL_ATOMIC_COUNTER_BUFFER, glBinding);
        if (binding.buffer == 0) continue;
        const GLBufferObject* bufObj = impl_->objects->buffers().get(binding.buffer);
        if (bufObj == nullptr || bufObj->metalBuffer == nullptr) continue;
        computeReads.push_back({Impl::GpuResourceAccess::Kind::Buffer,
                                binding.buffer, kProducerAll});
        computeWrites.push_back({Impl::GpuResourceAccess::Kind::Buffer,
                                 binding.buffer,
                                 kProducerComputeWrite |
                                     kProducerAtomicCounterWrite});

        ComputeDispatchInfo::BufferBinding bb;
        bb.metalBuffer = bufObj->metalBuffer;
        bb.offset = static_cast<std::size_t>(binding.offset);
        bb.metalSlot = computeAtomicCounterMetalSlot(glBinding);
        info.buffers.push_back(bb);
    }
    thread_local std::vector<std::uint8_t> computeUniformScratchIndirect;
    if (!programObject->uniformLayoutComputed
        || programObject->computeUniformLayout.empty()) {
        computeStageUniformLayout(programObject->computeUniformLayout,
            programObject->computeReflection, programObject->uniforms);
        programObject->uniformLayoutComputed = true;
    }
    if (pushSynthesizedMatrixUniforms(
            *programObject, impl_->matrixState, false, false)) {
        programObject->markUniformsDirty();
    }
    buildStageUniformBuffer(computeUniformScratchIndirect,
        programObject->computeReflection, programObject->uniformValues,
        programObject->computeUniformLayout);
    if (!computeUniformScratchIndirect.empty()) {
        info.computeUniformData = computeUniformScratchIndirect.data();
        info.computeUniformSize = computeUniformScratchIndirect.size();
        if (reflectionNeedsFp64BindingShim(programObject->computeReflection) &&
            defaultUniformBlockContainsFp64(programObject->computeReflection)) {
            ExtensionContext extensionContext(*this);
            extensions::fp64::recordDoubleUniformBacking(
                extensionContext, info.computeUniformSize);
        }
    }
    // CKPT144 (Sprint 13 Day 8): sampler-type-aware target lookup —
    // see direct-dispatch path above for full rationale. Indirect mirror.
    auto preferredTargetForSamplerType2 = [](GLenum samplerGLType) -> GLenum {
        switch (samplerGLType) {
            case GL_SAMPLER_1D: case GL_INT_SAMPLER_1D: case GL_UNSIGNED_INT_SAMPLER_1D:
            case GL_SAMPLER_1D_SHADOW: return GL_TEXTURE_1D;
            case GL_SAMPLER_2D: case GL_INT_SAMPLER_2D: case GL_UNSIGNED_INT_SAMPLER_2D:
            case GL_SAMPLER_2D_SHADOW: return GL_TEXTURE_2D;
            case GL_SAMPLER_3D: case GL_INT_SAMPLER_3D: case GL_UNSIGNED_INT_SAMPLER_3D:
                return GL_TEXTURE_3D;
            case GL_SAMPLER_CUBE: case GL_INT_SAMPLER_CUBE: case GL_UNSIGNED_INT_SAMPLER_CUBE:
            case GL_SAMPLER_CUBE_SHADOW: return GL_TEXTURE_CUBE_MAP;
            case GL_SAMPLER_1D_ARRAY: case GL_INT_SAMPLER_1D_ARRAY:
            case GL_UNSIGNED_INT_SAMPLER_1D_ARRAY: case GL_SAMPLER_1D_ARRAY_SHADOW:
                return GL_TEXTURE_1D_ARRAY;
            case GL_SAMPLER_2D_ARRAY: case GL_INT_SAMPLER_2D_ARRAY:
            case GL_UNSIGNED_INT_SAMPLER_2D_ARRAY: case GL_SAMPLER_2D_ARRAY_SHADOW:
                return GL_TEXTURE_2D_ARRAY;
            case GL_SAMPLER_2D_RECT: case GL_INT_SAMPLER_2D_RECT:
            case GL_UNSIGNED_INT_SAMPLER_2D_RECT: case GL_SAMPLER_2D_RECT_SHADOW:
                return GL_TEXTURE_RECTANGLE;
            case GL_SAMPLER_BUFFER: case GL_INT_SAMPLER_BUFFER:
            case GL_UNSIGNED_INT_SAMPLER_BUFFER: return GL_TEXTURE_BUFFER;
            case GL_SAMPLER_CUBE_MAP_ARRAY: case GL_INT_SAMPLER_CUBE_MAP_ARRAY:
            case GL_UNSIGNED_INT_SAMPLER_CUBE_MAP_ARRAY: case GL_SAMPLER_CUBE_MAP_ARRAY_SHADOW:
                return GL_TEXTURE_CUBE_MAP_ARRAY;
            case GL_SAMPLER_2D_MULTISAMPLE: case GL_INT_SAMPLER_2D_MULTISAMPLE:
            case GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE: return GL_TEXTURE_2D_MULTISAMPLE;
            case GL_SAMPLER_2D_MULTISAMPLE_ARRAY: case GL_INT_SAMPLER_2D_MULTISAMPLE_ARRAY:
            case GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE_ARRAY:
                return GL_TEXTURE_2D_MULTISAMPLE_ARRAY;
            default: return 0;
        }
    };
    thread_local std::vector<std::uint32_t> msImageSampleCountsIndirect;
    msImageSampleCountsIndirect.assign(128, 1u);
    bool hasMSImageSampleCountsIndirect = false;
    ExtensionContext extensionContext(*this);
    const bool usesMSSampledSidecarsIndirect =
        programObject->computeMSL.find("appgl_ms_sampled_sidecar_") != std::string::npos ||
        programObject->computeMSL.find("appgl_ms_storage_image_samples") != std::string::npos;
    const bool usesSparseSampledSidecarsIndirect =
        programObject->computeMSL.find("appgl_sparse_sampled_sidecar_") != std::string::npos;
    const bool usesMSStorageSparseResidencyIndirect =
        programObject->computeMSL.find("appgl_ms_storage_sparse_") != std::string::npos;

    // CKPT145 (Sprint 13 Day 9): sampler array iteration — see direct
    // dispatch path for full rationale. Indirect mirror.
    for (const auto& samp : programObject->computeReflection.sampledTextures) {
        GLint uniformLoc = -1;
        GLenum samplerGLType = 0;
        GLint samplerArraySize = 1;
        for (const auto& u : programObject->uniforms) {
            if (u.name == samp.name) {
                uniformLoc = u.location;
                samplerGLType = u.type;
                samplerArraySize = std::max<GLint>(u.arraySize, 1);
                break;
            }
        }
        if (uniformLoc < 0) continue;
        auto uvIt = programObject->uniformValues.find(uniformLoc);
        const GLProgramUniformValue* samplerValue =
            (uvIt != programObject->uniformValues.end()) ? &uvIt->second : nullptr;
        GLenum preferredTarget = preferredTargetForSamplerType2(samplerGLType);
        for (GLint arrayElement = 0; arrayElement < samplerArraySize; ++arrayElement) {
            GLuint unit = 0;
            if (samplerValue != nullptr &&
                static_cast<std::size_t>(arrayElement) < samplerValue->ints.size()) {
                unit = static_cast<GLuint>(samplerValue->ints[arrayElement]);
            }
            GLenum discoveredTarget = preferredTarget != 0 ? preferredTarget : GL_TEXTURE_2D;
            GLuint texName = preferredTarget != 0
                ? impl_->state->boundTextureOnUnit(unit, preferredTarget) : 0;
            if (texName == 0) {
                texName = impl_->state->boundTextureOnUnit(unit, GL_TEXTURE_2D);
                if (texName != 0) discoveredTarget = GL_TEXTURE_2D;
            }
            if (texName == 0) {
                texName = impl_->state->boundTextureOnUnitAny(unit, &discoveredTarget);
            }
            if (texName == 0) continue;
            GLTextureObject* texObj = impl_->objects->textures().get(texName);
            if (texObj != nullptr &&
                texObj->target == GL_TEXTURE_BUFFER &&
                texObj->desc.sourceBuffer != 0) {
                (void)impl_->refreshBufferTextureView(*texObj);
            }
            // A texture or view whose Metal texture a copy released is
            // rebuilt from its CPU copies before it is bound (GL 4.6
            // sections 2.1 and 18.3.2).
            if (texObj != nullptr) {
                (void)impl_->rebuildReleasedTextureStorage(*texObj, texName);
            }
            if (texObj == nullptr || texObj->metalTexture == nullptr) continue;
            computeReads.push_back({Impl::GpuResourceAccess::Kind::Texture,
                                    texName, kProducerAll});
            if (texObj->target == GL_TEXTURE_BUFFER &&
                texObj->desc.sourceBuffer != 0) {
                computeReads.push_back(
                    {Impl::GpuResourceAccess::Kind::Buffer,
                     texObj->desc.sourceBuffer, kProducerAll});
            }
            void* metalSamplerState = nullptr;
            const GLuint samplerName = impl_->state->boundSampler(unit);
            if (samplerName != 0) {
                GLSamplerObject* samplerObj =
                    impl_->objects->samplers().get(samplerName);
                if (samplerObj != nullptr) {
                    metalSamplerState = impl_->samplerStateForTarget(
                        *samplerObj, texObj->target);
                }
            }
            if (metalSamplerState == nullptr) {
                if (texObj->samplerDirty || texObj->metalSampler == nullptr) {
                    (void)impl_->rebuildTextureSamplerState(texName, *texObj);
                }
                metalSamplerState = texObj->metalSampler;
            }
            // Resolve the Metal texture the way the draw path does
            // (resolveSamplerBindings). Binding texObj->metalTexture
            // directly skips every GL sampling rule the draw path
            // applies on the texture object:
            //  - an incomplete colour texture samples (0,0,0,1)
            //    (resolveIncompleteSampledColorFallbackTexture);
            //  - GL_TEXTURE_BASE_LEVEL / MAX_LEVEL become a mip-range view,
            //    the swizzle becomes a swizzled view, and
            //    GL_DEPTH_STENCIL_TEXTURE_MODE = GL_STENCIL_INDEX becomes the
            //    R8Uint stencil proxy (resolveSwizzledTexture); a depth texture
            //    under GL_COMPARE_REF_TO_TEXTURE binds the compare view.
            // The sampler object's parameters, when one is bound to the
            // unit, are the ones GL completeness is judged against.
            const GLTextureParameters* completenessParams = &texObj->params;
            if (samplerName != 0) {
                if (const GLSamplerObject* completenessSampler =
                        impl_->objects->samplers().get(samplerName)) {
                    completenessParams = &completenessSampler->params;
                }
            }
            void* resolvedMetalTexture = nullptr;
            {
                const GLenum resolvedSamplerTarget =
                    preferredTarget != 0 ? preferredTarget : discoveredTarget;
                const bool sampledComplete =
                    impl_->sampledTextureCompleteForSampler(*texObj,
                                                            *completenessParams);
                const bool kernelQueriesLevels =
                    programObject->computeMSL.find("get_num_mip_levels(") !=
                        std::string::npos;
                const bool sparseSampled =
                    extensions::sparse_texture::textureSparse(
                        extensionContext, texObj) == GL_TRUE;
                if (!sampledComplete && !kernelQueriesLevels && !sparseSampled &&
                    Impl::supportsIncompleteSampledColorFallback(
                        samplerGLType, resolvedSamplerTarget, *texObj)) {
                    resolvedMetalTexture =
                        impl_->resolveIncompleteSampledColorFallbackTexture(
                            resolvedSamplerTarget);
                }
            }
            if (resolvedMetalTexture == nullptr) {
                const bool depthCompareSampling =
                    completenessParams->compareMode == GL_COMPARE_REF_TO_TEXTURE &&
                    isDepthFormat(texObj->desc.internalFormat);
                resolvedMetalTexture =
                    (depthCompareSampling && texObj->viewSourceTexture == 0)
                        ? impl_->resolveDepthCompareTexture(*texObj)
                        : impl_->srgbDecodeSamplingTexture(
                              *texObj, impl_->resolveSwizzledTexture(*texObj),
                              *completenessParams);
            }
            if (resolvedMetalTexture == nullptr) {
                resolvedMetalTexture = texObj->metalTexture;
            }

            ComputeDispatchInfo::TextureBinding tb;
            tb.metalTexture = resolvedMetalTexture;
            tb.metalSamplerState = metalSamplerState;
            // GL 4.6 core section 8.14.2: the binding's part in a lookup with
            // a border colour that a Metal sampler cannot hold.
            {
                void* borderBlack = texObj->metalSamplerBorderBlack;
                void* borderWhite = texObj->metalSamplerBorderWhite;
                if (samplerName != 0) {
                    if (GLSamplerObject* borderSampler =
                            impl_->objects->samplers().get(samplerName)) {
                        borderBlack = borderSampler->metalSamplerBorderBlack;
                        borderWhite = borderSampler->metalSamplerBorderWhite;
                    }
                }
                const char* borderDeclined = twoSampleBorderDeclined(
                    samplerGLType, texObj->desc.internalFormat, *completenessParams,
                    completenessParams->reductionMode, borderBlack, borderWhite);
                if (borderDeclined == nullptr) {
                    GLTextureParameters sampledBorder = *completenessParams;
                    sampledBorder.swizzle = texObj->params.swizzle;
                    const std::array<GLfloat, 4> colour =
                        appglImmediateResolvedBorderColor(
                            texObj->desc.internalFormat, sampledBorder);
                    tb.borderSamplerBlack = borderBlack;
                    tb.borderSamplerWhite = borderWhite;
                    tb.twoSampleBorderColor = {colour[0], colour[1], colour[2], colour[3]};
                    tb.hasTwoSampleBorderColor = true;
                    if (!borderColorHeldByMetalSampler(*completenessParams)) {
                        tb.borderClampMask |=
                            TranslatedDrawInfo::TextureBinding::kBorderTwoSampleBit;
                    }
                }
                traceTwoSampleBorderBinding(
                    "compute", samp.metalBinding + static_cast<std::uint32_t>(arrayElement),
                    texName, *completenessParams, borderDeclined,
                    (tb.borderClampMask &
                     TranslatedDrawInfo::TextureBinding::kBorderTwoSampleBit) != 0u,
                    tb.twoSampleBorderColor);
            }
            if (texObj->target == GL_TEXTURE_BUFFER &&
                texObj->desc.sourceBuffer != 0) {
                tb.textureBufferLogicalSize =
                    impl_->textureBufferLogicalTexelCount(*texObj);
                if (texObj->textureBufferExpandedMetalBuffer != nullptr) {
                    tb.textureBufferBackingMetalBuffer =
                        texObj->textureBufferExpandedMetalBuffer;
                } else {
                    GLBufferObject* backingBuffer =
                        impl_->objects->buffers().get(texObj->desc.sourceBuffer);
                    if (backingBuffer != nullptr) {
                        tb.textureBufferBackingMetalBuffer =
                            backingBuffer->metalBuffer;
                    }
                }
            }
            tb.metalSlot = samp.metalBinding + static_cast<std::uint32_t>(arrayElement);
            // A multisample texture whose samples are kept as slices of a
            // multisample array (SampleCountEmulation.h) is read, by a kernel
            // that reads the published counts, through its sample planes,
            // published as the companion of the slot, with a texture of the
            // declared type at the slot.
            sample_emulation::SampledImageBinding emulatedRead;
            const bool emulatedImage =
                usesMSSampledSidecarsIndirect &&
                sample_emulation::anyEmulatedImage() &&
                impl_->frameGraph != nullptr &&
                extensions::sparse_texture::isMultisampleStorageImageTarget(preferredTarget) &&
                sample_emulation::bindSampledImage(
                    *impl_->frameGraph, texObj->metalTexture, tb.metalTexture,
                    preferredTarget == GL_TEXTURE_2D_MULTISAMPLE_ARRAY,
                    texObj->params.depthStencilTextureMode == GL_STENCIL_INDEX,
                    &emulatedRead);
            if (emulatedImage && emulatedRead.standIn != nullptr) {
                tb.metalTexture = emulatedRead.standIn;
            }
            info.textures.push_back(tb);
            if (usesMSSampledSidecarsIndirect &&
                extensions::sparse_texture::isMultisampleStorageImageTarget(preferredTarget)) {
                extensions::sparse_texture::MultisampleStorageImageSidecarInfo sidecarInfo;
                const std::uint32_t slot =
                    samp.metalBinding + static_cast<std::uint32_t>(arrayElement);
                if (slot >= msImageSampleCountsIndirect.size()) {
                    msImageSampleCountsIndirect.resize(
                        static_cast<std::size_t>(slot) + 1u, 0u);
                }
                hasMSImageSampleCountsIndirect = true;
                msImageSampleCountsIndirect[slot] = 0u;
                // An emulated image's companion is its sample planes.
                // Otherwise the sampled read addresses a companion by slice:
                // one laid out by columns is not taken (as before it had one).
                if (emulatedImage) {
                    if (emulatedRead.planes != nullptr) {
                        ComputeDispatchInfo::TextureBinding planesBinding;
                        planesBinding.metalTexture = emulatedRead.planes;
                        planesBinding.metalSamplerState = nullptr;
                        planesBinding.metalSlot =
                            slot + kMultisampleSampledSidecarTextureSlotOffset;
                        info.textures.push_back(planesBinding);
                        msImageSampleCountsIndirect[slot] = emulatedRead.samples;
                    }
                } else if (extensions::sparse_texture::getMultisampleStorageImageSidecar(
                        extensionContext, *texObj, sidecarInfo) &&
                    sidecarInfo.columns <= 1) {
                    ComputeDispatchInfo::TextureBinding sidecarBinding;
                    sidecarBinding.metalTexture = sidecarInfo.metalTexture;
                    sidecarBinding.metalSamplerState = nullptr;
                    sidecarBinding.metalSlot =
                        slot + kMultisampleSampledSidecarTextureSlotOffset;
                    info.textures.push_back(sidecarBinding);
                    msImageSampleCountsIndirect[slot] =
                        static_cast<std::uint32_t>(std::max<GLsizei>(sidecarInfo.samples, 1));
                }
            }
            const GLenum sparseSidecarTarget =
                preferredTarget != 0 ? preferredTarget : discoveredTarget;
            if (usesSparseSampledSidecarsIndirect &&
                extensions::sparse_texture::isSparseStorageImageSidecarTarget(
                    sparseSidecarTarget)) {
                extensions::sparse_texture::SparseStorageImageSidecarInfo sidecarInfo;
                const auto sparseRoute =
                    extensions::sparse_texture::resolveSparseStorageImageSidecarBinding(
                        extensionContext, *texObj, sparseSidecarTarget, &sidecarInfo);
                const std::uint32_t slot =
                    samp.metalBinding + static_cast<std::uint32_t>(arrayElement);
                ComputeDispatchInfo::TextureBinding sidecarBinding;
                sidecarBinding.metalSamplerState = nullptr;
                sidecarBinding.metalSlot =
                    slot + kMultisampleSampledSidecarTextureSlotOffset;
                sidecarBinding.metalTexture =
                    sparseRoute ==
                            extensions::sparse_texture::SparseStorageImageBindingRoute::SidecarTexture
                        ? sidecarInfo.metalTexture
                        : texObj->metalTexture;
                if (sidecarBinding.metalTexture != nullptr) {
                    info.textures.push_back(sidecarBinding);
                }
            }
        }
    }
    // Storage images for the indirect path — mirror the direct path.
    // The kernel's images that another of its images may alias
    // (Impl::groupStorageImageAliases).
    std::vector<Impl::StorageImageAliasCandidate> aliasCandidates;
    for (const auto& img : programObject->computeReflection.storageImages) {
        GLint imageArraySize = 1;
        const GLProgramUniformValue* imageValue = nullptr;
        for (const auto& u : programObject->uniforms) {
            if (u.name == img.name) {
                imageArraySize = std::max<GLint>(u.arraySize, 1);
                auto uvIt = programObject->uniformValues.find(u.location);
                if (uvIt != programObject->uniformValues.end()) {
                    imageValue = &uvIt->second;
                }
                break;
            }
        }
        for (GLint arrayElement = 0; arrayElement < imageArraySize; ++arrayElement) {
            GLuint effectiveUnit = img.glBinding + static_cast<GLuint>(arrayElement);
            if (imageValue != nullptr &&
                static_cast<std::size_t>(arrayElement) < imageValue->ints.size()) {
                effectiveUnit = static_cast<GLuint>(imageValue->ints[arrayElement]);
            }
            if (effectiveUnit >= Impl::kMaxImageUnits) continue;
            auto& ib = impl_->imageBindings[effectiveUnit];
            if (ib.texture == 0) continue;
            GLTextureObject* texObj = impl_->objects->textures().get(ib.texture);
            // A texture or view whose Metal texture a copy released is
            // rebuilt from its CPU copies before it is bound (GL 4.6
            // sections 2.1 and 18.3.2).
            if (texObj != nullptr) {
                (void)impl_->rebuildReleasedTextureStorage(*texObj, ib.texture);
            }
            if (texObj == nullptr || texObj->metalTexture == nullptr) continue;
            // An invalid unit (GL 4.6 section 8.26) binds no texture of the
            // context: its slot takes a stand-in of zero texels
            // (invalidImageUnitStandIn), and the dispatch neither reads nor
            // writes the unit's texture, as in the direct dispatch.
            if (!impl_->imageBindingAccessValid(ib, texObj)) {
                const std::uint32_t standInSlot =
                    img.metalBinding + static_cast<std::uint32_t>(arrayElement);
                const bool standInWritable =
                    ib.access != GL_READ_ONLY && !img.storageImageNonWritable;
                const bool standInAtomicBuffer =
                    img.metalAtomicBufferBinding != 0xFFFFFFFFu &&
                    (programObject->computeMSL.find(img.name + "_atomic") != std::string::npos ||
                     programObject->computeMSL.find("_appgl_" + img.name + "_atomic") !=
                         std::string::npos);
                Impl::InvalidImageUnitStandIn standIn;
                std::string standInText = "STANDIN=none";
                const bool standInBound =
                    !img.multisampleStorageImage &&
                    !extensions::sparse_texture::isMultisampleStorageImageTarget(
                        img.storageImageTarget) &&
                    impl_->invalidImageUnitStandIn(ib, texObj, programObject->computeMSL,
                                                   standInSlot, standInWritable,
                                                   standInAtomicBuffer, standIn, standInText);
                if (std::getenv("APPGL_TRACE_IMG_BIND") != nullptr) {
                    std::fprintf(stderr,
                        "[IMG-BIND] compute name=%s[%d] slot=%u SKIP=invalid_access tex=%u level=%d fmt=0x%X %s\n",
                        img.name.c_str(), arrayElement, standInSlot, ib.texture, ib.level,
                        ib.format, standInText.c_str());
                }
                if (standInBound) {
                    ComputeDispatchInfo::TextureBinding standInBinding;
                    standInBinding.metalTexture = standIn.texture;
                    standInBinding.metalSamplerState = nullptr;
                    standInBinding.metalSlot = standInSlot;
                    if (standIn.atomicBuffer != nullptr) {
                        standInBinding.imageAtomicMetalBuffer = standIn.atomicBuffer;
                        standInBinding.imageAtomicBufferOffset = 0;
                        standInBinding.imageAtomicBufferSlot =
                            img.metalAtomicBufferBinding +
                            static_cast<std::uint32_t>(arrayElement);
                    }
                    info.textures.push_back(standInBinding);
                }
                continue;
            }
            const bool textureBufferImage =
                texObj->target == GL_TEXTURE_BUFFER &&
                texObj->desc.sourceBuffer != 0;
            if (ib.access != GL_WRITE_ONLY) {
                computeReads.push_back({Impl::GpuResourceAccess::Kind::Texture,
                                        ib.texture, kProducerAll});
                if (textureBufferImage) {
                    computeReads.push_back({Impl::GpuResourceAccess::Kind::Buffer,
                                            texObj->desc.sourceBuffer,
                                            kProducerAll});
                }
            }
            if (ib.access != GL_READ_ONLY) {
                computeWrites.push_back(
                    {Impl::GpuResourceAccess::Kind::Texture,
                     ib.texture,
                     kProducerComputeWrite | kProducerStorageImageWrite});
                if (textureBufferImage) {
                    computeWrites.push_back(
                        {Impl::GpuResourceAccess::Kind::Buffer,
                         texObj->desc.sourceBuffer,
                         kProducerComputeWrite | kProducerStorageImageWrite});
                }
            }
            ComputeDispatchInfo::TextureBinding tb;
            bool aliasCandidate = false;
            if (img.multisampleStorageImage) {
                extensions::sparse_texture::MultisampleStorageImageSidecarInfo sidecarInfo;
                if (!extensions::sparse_texture::ensureMultisampleStorageImageSidecar(
                        extensionContext, *texObj, &sidecarInfo)) {
                    continue;
                }
                // A companion laid out by columns (above 2048 slices) is
                // addressed by column only in the runtime's text (the size
                // query). A kernel that loads, stores or makes an atomic
                // operation on the image addresses it by slice in the
                // cross-compiler's text, which marks the access with the
                // image's slot: such a kernel is refused the binding, as it
                // was before such a texture had a companion.
                if (sidecarInfo.columns > 1 &&
                    programObject->computeMSL.find(
                        "APPGL_MS_STORAGE_SPARSE_RESIDENCY_SLOT_" +
                        std::to_string(img.metalBinding) + "_") !=
                        std::string::npos) {
                    if (std::getenv("APPGL_TRACE_IMG_BIND") != nullptr) {
                        std::fprintf(stderr,
                            "[IMG-BIND] compute tex=%u slot=%u columns=%d "
                            "SKIP=ms_storage_columns_kernel_slices\n",
                            ib.texture, img.metalBinding, sidecarInfo.columns);
                    }
                    continue;
                }
                tb.metalTexture = sidecarInfo.metalTexture;
                // A layer of a multisample array texture bound without
                // layering is a two-dimensional multisample image (8.26):
                // bind the companion slices of that layer's samples.
                if (texObj->target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY &&
                    ib.layered == GL_FALSE) {
                    tb.metalTexture = extensions::sparse_texture::
                        multisampleStorageImageSidecarLayerView(
                            extensionContext, *texObj, ib.layer);
                    if (tb.metalTexture == nullptr) {
                        continue;
                    }
                }
                const std::uint32_t slot =
                    img.metalBinding + static_cast<std::uint32_t>(arrayElement);
                if (slot >= msImageSampleCountsIndirect.size()) {
                    msImageSampleCountsIndirect.resize(
                        static_cast<std::size_t>(slot) + 1u, 1u);
                }
                msImageSampleCountsIndirect[slot] =
                    static_cast<std::uint32_t>(std::max<GLsizei>(sidecarInfo.samples, 1));
                {
                    // The column count, kMultisampleStorageImageColumnsOffset
                    // entries after the sample count.
                    const std::size_t columnsAt = static_cast<std::size_t>(slot) +
                        kMultisampleStorageImageColumnsOffset;
                    if (columnsAt >= msImageSampleCountsIndirect.size()) {
                        msImageSampleCountsIndirect.resize(columnsAt + 1u, 1u);
                    }
                    msImageSampleCountsIndirect[columnsAt] = static_cast<std::uint32_t>(
                        std::max<GLsizei>(sidecarInfo.columns, 1));
                    if (sidecarInfo.columns > 1 &&
                        std::getenv("APPGL_TRACE_IMG_BIND") != nullptr) {
                        std::fprintf(stderr,
                            "[IMG-BIND] compute tex=%u slot=%u MS-SIDECAR "
                            "samples=%d columns=%d\n",
                            ib.texture, slot, sidecarInfo.samples,
                            sidecarInfo.columns);
                    }
                }
                hasMSImageSampleCountsIndirect = true;
                if (usesMSStorageSparseResidencyIndirect && texObj->metalTexture != nullptr) {
                    ComputeDispatchInfo::TextureBinding sparseResidencyBinding;
                    sparseResidencyBinding.metalTexture = texObj->metalTexture;
                    sparseResidencyBinding.metalSamplerState = nullptr;
                    sparseResidencyBinding.metalSlot =
                        slot + kMultisampleStorageSparseResidencyTextureSlotOffset;
                    info.textures.push_back(sparseResidencyBinding);
                }
            } else {
                extensions::sparse_texture::SparseStorageImageSidecarInfo sidecarInfo;
                const bool sparseWritableBound =
                    extensions::sparse_texture::textureSparse(extensionContext, texObj) == GL_TRUE &&
                    extensions::sparse_texture::isSparseStorageImageSidecarTarget(img.storageImageTarget) &&
                    texObj->target == img.storageImageTarget &&
                    ib.access != GL_READ_ONLY;
                const bool sparseSidecarAccess =
                    img.sparseStorageImageWrite || sparseWritableBound;
                const auto sparseRoute = sparseSidecarAccess
                    ? extensions::sparse_texture::resolveSparseStorageImageSidecarBinding(
                          extensionContext, *texObj, img.storageImageTarget, &sidecarInfo)
                    : extensions::sparse_texture::SparseStorageImageBindingRoute::NativeTexture;
                if (sparseRoute ==
                    extensions::sparse_texture::SparseStorageImageBindingRoute::SidecarTexture) {
                    tb.metalTexture =
                        impl_->resolveSparseSidecarImageMetalTexture(
                            ib, texObj, sidecarInfo);
                } else if (sparseRoute ==
                           extensions::sparse_texture::SparseStorageImageBindingRoute::SparseSidecarUnavailable) {
                    continue;
                } else {
                    if (ib.access != GL_READ_ONLY) {
                        (void)extensions::sparse_texture::ensureSparseStorageImageSidecar(
                            extensionContext, *texObj);
                    }
                    // CKPT119: level-restricted view when ib.level > 0.
                    tb.metalTexture = impl_->resolveImageMetalTexture(
                        ib, texObj, img.storageImageTarget);
                    aliasCandidate = imageArraySize == 1 &&
                        !img.storageImageRestrict && !textureBufferImage &&
                        tb.metalTexture != nullptr;
                }
            }
            tb.metalSamplerState = nullptr;
            tb.metalSlot = img.metalBinding + static_cast<std::uint32_t>(arrayElement);
            if (img.metalAtomicBufferBinding != 0xFFFFFFFFu) {
                const std::string atomicNeedle = img.name + "_atomic";
                const bool usesImageAtomic =
                    programObject->computeMSL.find(atomicNeedle) != std::string::npos ||
                    programObject->computeMSL.find("_appgl_" + atomicNeedle) !=
                        std::string::npos;
                if (usesImageAtomic) {
                    tb.imageAtomicBufferSlot =
                        img.metalAtomicBufferBinding +
                        static_cast<std::uint32_t>(arrayElement);
                    if (texObj->target == GL_TEXTURE_BUFFER &&
                        texObj->desc.sourceBuffer != 0) {
                        GLBufferObject* backingBuffer =
                            impl_->objects->buffers().get(texObj->desc.sourceBuffer);
                        if (backingBuffer != nullptr &&
                            backingBuffer->metalBuffer != nullptr) {
                            tb.imageAtomicMetalBuffer =
                                backingBuffer->metalBuffer;
                            tb.imageAtomicBufferOffset =
                                static_cast<std::size_t>(
                                    std::max<GLintptr>(
                                        texObj->desc.bufferOffset, 0));
                        }
                    } else {
                        tb.imageAtomicMetalBuffer =
                            impl_->ensureTextureImageAtomicBuffer(*texObj);
                        tb.imageAtomicBufferOffset = 0;
                        if (tb.imageAtomicMetalBuffer != nullptr &&
                            ib.access != GL_READ_ONLY) {
                            texObj->imageAtomicBufferDirtyToTexture = true;
                        }
                    }
                }
            }
            if (aliasCandidate) {
                Impl::StorageImageAliasCandidate candidate;
                candidate.slot = tb.metalSlot;
                candidate.texture = ib.texture;
                candidate.level = ib.level;
                candidate.layered = ib.layered;
                candidate.layer = ib.layered ? 0 : ib.layer;
                candidate.format = ib.format;
                candidate.metalTexture = tb.metalTexture;
                aliasCandidates.push_back(candidate);
            }
            info.textures.push_back(tb);
        }
    }
    Impl::groupStorageImageAliases(
        aliasCandidates, info.storageImageAliasSlots, "compute",
        std::getenv("APPGL_TRACE_IMG_BIND") != nullptr);
    if (hasMSImageSampleCountsIndirect) {
        info.multisampleStorageImageSampleCounts = msImageSampleCountsIndirect.data();
        info.multisampleStorageImageSampleCountBytes =
            msImageSampleCountsIndirect.size() * sizeof(std::uint32_t);
        info.multisampleStorageImageSampleCountSlot =
            multisampleStorageImageSampleCountSlotForMSL(programObject->computeMSL);
    }

    impl_->resolveBindlessComputeTables(*programObject, info, computeReads, computeWrites);
    impl_->declareComputeDispatchSubmissionGroup(info, computeReads, computeWrites);
    impl_->drainPendingGpuProducers(computeReads);
    const bool encoded = impl_->frameGraph->encodeComputeDispatch(info);
    impl_->returnBindlessAtomicTwins();
    if (encoded) {
        impl_->markGpuResourceWrites(computeWrites);
        for (const auto& sync : fp64SsboSidecars) {
            if (sync.buffer != nullptr && sync.binding != nullptr &&
                sync.sidecar != nullptr) {
                impl_->syncFp64TransportSidecarBack(
                    *sync.buffer, *sync.binding, *sync.sidecar);
            }
        }
    }
    return true;
}

#elif defined(APPGL_GLCONTEXT_COMPUTE_REGION_TEXTURE_BARRIERS)
bool GLContext::memoryBarrierByRegion(GLbitfield barriers) {
    (void)barriers;
    if (impl_->frameGraph != nullptr) {
        impl_->frameGraph->flushParallelEncodeBoundary();
    }
    return true;
}

bool GLContext::textureBarrier() {
    if (impl_->frameGraph != nullptr) {
        impl_->frameGraph->flushParallelEncodeBoundary();
        // S24 C50 fix (texture_barrier 8-case P->F): glTextureBarrier
        // requires ALL prior writes to a texture -- including clears --
        // visible to subsequent reads in the same rendering pass
        // sequence. The lazy-shadow texture axis routes full-surface
        // clears through the C48 registry, which defers them into a
        // LATER pass's load action; a barrier between the clear and the
        // feedback read must land them now (the old eager
        // replaceMetalTexture push made them immediately visible).
        impl_->frameGraph->materializeAllPendingFboClears();
    }
    return true;
}

#else
#error "GLContextCompute.inc.mm included without a compute section selector"
#endif
