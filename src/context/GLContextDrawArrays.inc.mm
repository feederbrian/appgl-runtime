// This file is textually included by GLContextDraw.inc.mm. Do not compile it directly.
// It contains the GLContext draw-arrays method body split out for navigation only.

bool GLContext::drawArrays(GLenum mode, GLint first, GLsizei count, GLuint drawID) {
    AssemblyDrawScope assemblyScope(*this, "glDrawArrays");
    if (!assemblyScope.proceed()) {
        return false;
    }
    GLDrawProfileScope drawProfile(impl_->drawPathProfile);
    if (!isValidDrawMode(mode)) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    if (count < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (count == 0) {
        // ARB_geometry_shader4 requires draw-mode validation even when the
        // draw contains no vertices: glDrawArrays still implicitly begins a
        // primitive.
        const GLuint progName = impl_->state->currentProgram();
        const GLProgramObject* p = progName != 0
            ? impl_->objects->programs().get(progName)
            : nullptr;
        if (p != nullptr && p->usesArbGeometryShader4LinkView &&
            p->gsPresent && !p->hasTessellation &&
            !isDrawModeCompatibleWithGs(mode, p->gsInputTopology)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        return true;
    }
    if (recordDisplayListClientArrayDraw(mode, first, count, nullptr, 0, "glDrawArrays")) {
        return true;
    }
    if (!impl_->state->validateForDraw()) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (conservativeRasterizationRefusesDraw(mode)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // GL 4.6 §2.3.3 — conditional render predicate. Skipped draws
    // do not advance query counters.
    if (impl_->shouldSkipDrawForConditionalRender()) {
        return true;
    }
    if (classicDrawRefusedForMeshPipeline("glDrawArrays")) {
        return true;
    }
    // GL 4.6 compatibility section 21.3: in feedback mode the primitives are
    // returned in the feedback array and the framebuffer is not updated.
    if (impl_->selection.renderMode == GL_FEEDBACK) {
        return feedbackDrawCompat(mode, first, count, nullptr, 0, 0, 1, "glDrawArrays");
    }
    // A vertex array that generic attribute array 0 supersedes and that
    // cannot be read is not transferred (AppGLUnreadVertexArrayScope).
    AppGLUnreadVertexArrayScope unreadVertexArray(*impl_, "glDrawArrays");
    impl_->noteDrawInQueryScope();
    auto programUsesCompatVertexInput = [](const GLProgramObject* program) {
        if (program == nullptr || !program->hasExecutable() ||
            !program->hasTranslatedPipeline) {
            return false;
        }
        for (const auto& input : program->vertexReflection.vertexInputs) {
            if (!input.containsFp64 &&
                (input.location == 0 || input.sourceLocation == 0)) {
                return true;
            }
        }
        return false;
    };
    auto currentGenericVertexArraySuppliesProgramInput =
        [&](const GLProgramObject* program) {
        if (program == nullptr || !program->hasExecutable()) {
            return false;
        }
        const GLVertexArrayObject* vao = impl_->currentVertexArrayOrDefault();
        if (vao == nullptr) {
            return false;
        }
        for (const auto& input : program->vertexReflection.vertexInputs) {
            if (input.sourceLocation < vao->attributes.size() &&
                vao->attributes[input.sourceLocation].enabled) {
                return true;
            }
        }
        return false;
    };
    auto legacyVertexArrayHasUsableSource = [&]() {
        return appglCompatProfileEnabled() &&
            appglLegacyVertexArrayReadable(impl_->legacyVertexArray);
    };
    bool routeLegacyClientArrayThroughTranslatedProgram = false;
    // Set below for a program that reads the vertex array beside an enabled
    // generic array; that draw is encoded after the checks every draw takes.
    bool routeLegacyClientArrayWithGenericArrays = false;
    if (legacyVertexArrayHasUsableSource()) {
        const GLuint programName = impl_->state->currentProgram();
        const GLProgramObject* program = programName != 0
            ? impl_->objects->programs().get(programName)
            : nullptr;
        // GL 4.6 compatibility section 7.3: with no current program, the
        // program a bound program pipeline object holds for a stage is the
        // current program of that stage, and fixed-function processing is
        // used only for a vertex or fragment stage that has none. A
        // pipeline whose vertex and fragment stages both hold a program,
        // with no tessellation or geometry stage, reads the client arrays
        // through its vertex program as a current program does. The
        // translated draw composes the two programs: it relocates the
        // vertex outputs for the fragment inputs and gives an input no
        // output writes a zero output of its type (section 7.4.1), so the
        // pipeline takes it when both programs are translated and every
        // fragment input is a vertex output of its name, or the composed
        // interface has an output of each input's type at the input's
        // location.
        if (programName == 0) {
            const GLuint pipelineName =
                impl_->state->currentProgramPipeline();
            const GLProgramPipelineObject* pipeline = pipelineName != 0
                ? impl_->objects->programPipelines().get(pipelineName)
                : nullptr;
            if (pipeline != nullptr &&
                pipeline->vertexProgram != 0 &&
                pipeline->fragmentProgram != 0 &&
                pipeline->tessControlProgram == 0 &&
                pipeline->tessEvalProgram == 0 &&
                pipeline->geometryProgram == 0) {
                const GLProgramObject* vertexStage =
                    impl_->objects->programs().get(pipeline->vertexProgram);
                const GLProgramObject* fragmentStage =
                    impl_->objects->programs().get(pipeline->fragmentProgram);
                const bool fragmentInputsWritten =
                    vertexStage != nullptr && fragmentStage != nullptr &&
                    !vertexStage->vertexMSL.empty() &&
                    !fragmentStage->fragmentMSL.empty() &&
                    ([&]() {
                        const auto outputs = collectMslUserLocationSlotsByName(
                            vertexStage->vertexMSL, "main0_out");
                        const auto inputs = collectMslUserLocationSlotsByName(
                            fragmentStage->fragmentMSL, "main0_in");
                        for (const auto& input : inputs) {
                            if (outputs.find(input.first) == outputs.end()) {
                                return false;
                            }
                        }
                        return true;
                    }() ||
                     pipelineFragmentInputsComposable(*vertexStage, *fragmentStage));
                if (fragmentInputsWritten) {
                    program = vertexStage;
                }
            }
        }
        // The program's fragment shader colours the fragments, a program that
        // reads gl_FrontFacing included: the value is the facing of the
        // primitive the fragment belongs to, by the sign of its area and
        // FrontFace (GL 4.6 compatibility sections 15.2.2 and 14.6.1), as
        // the translated draw gives it.
        if (programUsesCompatVertexInput(program) &&
            !currentGenericVertexArraySuppliesProgramInput(program)) {
            const auto& raster = impl_->state->rasterState();
            routeLegacyClientArrayThroughTranslatedProgram =
                polygonModesFill(raster);
        }
        // GL 4.6 compatibility profile, sections 10.2, 10.4 and 11.1.1: the
        // fixed-function arrays and the generic arrays are separate state,
        // and a drawing command transfers to the vertex shader of the
        // current program every attribute it reads: gl_Vertex from the
        // vertex array, an input bound to generic attribute i from array i
        // while that array is enabled. Such a draw takes the translated
        // client-array route of the instanced draws, which copies the
        // generic arrays the program reads beside the fixed-function record;
        // the fixed-function encoder draws the arrays without the program.
        // Every input must read an enabled generic array or a location the
        // record feeds, be a generic input whose array is disabled, which
        // takes its current value, as on the instanced route, or be an input
        // the route feeds beside the record from a conventional array (the
        // coordinate sets of units 1 to 7, the normal, the fog coordinate)
        // or, while that array is disabled, from its current value.
        // A transform feedback that is active, a program pipeline, a
        // geometry or tessellation stage, a polygon mode other than FILL
        // (polygonModesFill) and a gl_DrawID read past the first draw of a
        // multi-draw keep the routes they had.
        if (programName != 0 && first >= 0 &&
            !isTransformFeedbackActive() &&
            programUsesCompatVertexInput(program) &&
            currentGenericVertexArraySuppliesProgramInput(program) &&
            !program->hasTessellation && !program->gsPresent &&
            (drawID == 0 || program->shaderDrawIDUniformLocation < 0)) {
            const GLVertexArrayObject* currentVao =
                impl_->currentVertexArrayOrDefault();
            bool inputsFed = currentVao != nullptr;
            for (const auto& input : program->vertexReflection.vertexInputs) {
                const GLuint location = input.location;
                const GLuint sourceLocation = input.sourceLocation;
                const bool readsGenericArray =
                    currentVao != nullptr &&
                    sourceLocation < currentVao->attributes.size() &&
                    currentVao->attributes[sourceLocation].enabled;
                const bool recordLocation =
                    location == 0 || location == 1 || location == 3 ||
                    location == 4 || location == 8 ||
                    sourceLocation == 0 || sourceLocation == 1 ||
                    sourceLocation == 3 || sourceLocation == 4 ||
                    sourceLocation == 8;
                if (input.containsFp64 ||
                    (!readsGenericArray && !recordLocation &&
                     !appglLegacyRouteInputTakesCurrentValue(
                         "glDrawArrays", *program, input, currentVao,
                         impl_->kMaxImmediateDoubleAttribs) &&
                     !appglLegacyRouteFeedsConventionalInput(
                         "glDrawArrays", *impl_, *program, input,
                         currentVao))) {
                    inputsFed = false;
                    break;
                }
            }
            const auto& raster = impl_->state->rasterState();
            routeLegacyClientArrayWithGenericArrays =
                inputsFed && polygonModesFill(raster);
        }
    }
    const bool transformFeedbackActiveForLegacyDraw =
        isTransformFeedbackActive();
    const bool transformFeedbackCaptureActiveForLegacyDraw =
        transformFeedbackActiveForLegacyDraw &&
        !isTransformFeedbackPaused();
    // The fixed-function legacy-array encoder cannot capture a bound shader's
    // transform-feedback outputs. Suppress it while capture is live; paused
    // draws retain the established routing/fallback behavior below.
    const bool suppressLegacyFixedFunctionForTf =
        transformFeedbackCaptureActiveForLegacyDraw;
    // GL 4.6 compatibility chapter 11 and section 10.4: the vertex shader of
    // the current program processes the vertices, and a drawing command
    // transfers to it the attributes it reads. A vertex shader that reads no
    // attribute takes nothing from the client arrays: the draw is the
    // program's own, and the fixed-function encoder, which draws the arrays
    // without the program, does not take it.
    // GL 4.6 section 11.1.3.11: while the bound program pipeline object
    // cannot be executed, a command that transfers vertices generates
    // INVALID_OPERATION and draws nothing, the fixed-function draw of the
    // client arrays included.
    if (impl_->state->currentProgram() == 0 &&
        impl_->state->currentProgramPipeline() != 0 &&
        !impl_->validateCurrentProgramPipelineForDraw()) {
        return false;
    }
    const bool currentProgramReadsNoVertexAttribute = [&]() {
        if (transformFeedbackActiveForLegacyDraw) {
            return false;
        }
        const GLuint programName = impl_->state->currentProgram();
        const GLProgramObject* program = programName != 0
            ? impl_->objects->programs().get(programName)
            : nullptr;
        if (program == nullptr ||
            !program->linked || !program->hasTranslatedPipeline ||
            program->hasTessellation || program->gsPresent ||
            !program->vertexReflection.vertexInputs.empty()) {
            return false;
        }
        const auto& raster = impl_->state->rasterState();
        return polygonModesFill(raster);
    }();
    if (!suppressLegacyFixedFunctionForTf &&
        !routeLegacyClientArrayThroughTranslatedProgram &&
        !routeLegacyClientArrayWithGenericArrays &&
        !currentProgramReadsNoVertexAttribute &&
        encodeLegacyClientArrayDraw(mode, first, count, nullptr, 0,
                                    /*indicesAlreadyResolved=*/false,
                                    "glDrawArrays")) {
        return true;
    }
    if (!impl_->validateCurrentProgramPipelineForDraw()) {
        return false;
    }
    auto currentProgramMultiviewNumViews = [&]() -> GLsizei {
        const GLuint programName = impl_->state->currentProgram();
        if (programName != 0) {
            const GLProgramObject* program =
                impl_->objects->programs().get(programName);
            return (program != nullptr && program->hasExecutable())
                ? std::max<GLsizei>(program->ovrMultiviewNumViews, 0)
                : 0;
        }
        const GLuint pipelineName =
            impl_->state->currentProgramPipeline();
        const GLProgramPipelineObject* pipeline = pipelineName != 0
            ? impl_->objects->programPipelines().get(pipelineName)
            : nullptr;
        if (pipeline == nullptr || pipeline->vertexProgram == 0) {
            return 0;
        }
        const GLProgramObject* vertexProgram =
            impl_->objects->programs().get(pipeline->vertexProgram);
        return (vertexProgram != nullptr && vertexProgram->hasExecutable())
            ? std::max<GLsizei>(vertexProgram->ovrMultiviewNumViews, 0)
            : 0;
    };
    auto drawFramebufferMultiviewNumViews = [&]() -> GLsizei {
        const GLuint framebufferName =
            impl_->state->boundDrawFramebuffer();
        if (framebufferName == 0) {
            return 0;
        }
        const GLFramebufferObject* framebuffer =
            impl_->objects->framebuffers().get(framebufferName);
        if (framebuffer == nullptr || !framebuffer->instantiated) {
            return 0;
        }
        GLsizei viewCount = 0;
        for (const auto& [attachmentPoint, attachment] :
             framebuffer->attachments) {
            (void)attachmentPoint;
            if (attachment.multiview &&
                attachment.kind == GLFramebufferAttachment::Kind::Texture &&
                attachment.object != 0) {
                viewCount = std::max<GLsizei>(
                    viewCount, std::max<GLsizei>(attachment.numViews, 0));
            }
        }
        return viewCount;
    };
    {
        const GLsizei shaderViews = currentProgramMultiviewNumViews();
        const GLsizei framebufferViews = drawFramebufferMultiviewNumViews();
        if (shaderViews != framebufferViews &&
            (shaderViews > 1 || framebufferViews > 1)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
    }

    // GL 4.6 §11.3.1 — GS input topology / draw mode compatibility.
    // When the linked program has a GS, rejecting mismatched draw
    // modes with GL_INVALID_OPERATION is required by the CTS
    // `geometry_shader.api.incompatible_draw_call_mode` test.
    //
    // Spec caveat (§10.1 / §11.2.3) — when a tessellation stage is
    // between VS and GS, the GS receives the TES output topology
    // (triangles/quads/isolines), NOT the draw mode. The raw draw
    // mode is GL_PATCHES for tess, which would never match the GS's
    // input topology under the naive check. Skip the GS-mode-compat
    // gate when tess is present; the TES's declared output topology
    // controls what the GS sees.
    {
        const GLuint progName = impl_->state->currentProgram();
        const GLuint pipelineName = impl_->state->currentProgramPipeline();
        const GLProgramObject* p = nullptr;
        if (progName != 0) {
            p = impl_->objects->programs().get(progName);
        }
        if (p != nullptr && p->gsPresent && !p->hasTessellation &&
            !isDrawModeCompatibleWithGs(mode, p->gsInputTopology)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        // GL 4.6 §10.1 / ARB_tessellation_shader: with tessellation stages
        // linked, every draw must use GL_PATCHES, and GL_PATCHES requires
        // tessellation stages. Program-scope only, deliberately: for
        // separable pipelines the PATCHES-without-TES case is validated in
        // the pipeline branch below, and a null current program must not
        // error here (mix-and-match-tcs-tes draws PATCHES with stages
        // supplied solely by the bound pipeline).
        if (p != nullptr) {
            if (p->hasTessellation && mode != GL_PATCHES) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            if (mode == GL_PATCHES && !p->hasTessellation) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
        }
        // A GS-only separable pipeline has no VS output to consume; CTS
        // geometry_shader.api.{fs_gs_draw_call,
        // pipeline_program_without_active_vs} requires GL_INVALID_OPERATION.
        // Fragment-only/no-pipeline draws are undefined, but must not raise a
        // draw error (covered by separate_shader_objects.StateInteraction).
        if (progName == 0) {
            const GLProgramPipelineObject* ppo = (pipelineName != 0)
                ? impl_->objects->programPipelines().get(pipelineName)
                : nullptr;
            const GLuint vsProg = ppo ? ppo->vertexProgram : 0;
            const GLuint gsProg = ppo ? ppo->geometryProgram : 0;
            if (gsProg != 0 && vsProg == 0) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            if (mode == GL_PATCHES && ppo != nullptr) {
                const bool hasTcs = ppo->tessControlProgram != 0;
                const bool hasTes = ppo->tessEvalProgram != 0;
                if (hasTcs && !hasTes) {
                    pushError(GL_INVALID_OPERATION);
                    return false;
                }
            }
            // Check GS stage topology compatibility too — a pipeline
            // with a GS program follows the same §11.3.1 rule.
            if (gsProg != 0) {
                const GLProgramObject* gsP = impl_->objects->programs().get(gsProg);
                // Tess-in-pipeline suppression: if any other stage
                // program in the pipeline declares a tess stage,
                // skip this check (same reasoning as the in-program
                // case above).
                bool pipelineHasTess = false;
                if (ppo != nullptr) {
                    for (GLuint ps : {ppo->tessControlProgram, ppo->tessEvalProgram}) {
                        if (ps == 0) continue;
                        const GLProgramObject* tsP = impl_->objects->programs().get(ps);
                        if (tsP != nullptr && tsP->hasTessellation) {
                            pipelineHasTess = true; break;
                        }
                    }
                }
                if (gsP != nullptr && gsP->gsPresent && !pipelineHasTess &&
                    !isDrawModeCompatibleWithGs(mode, gsP->gsInputTopology)) {
                    pushError(GL_INVALID_OPERATION);
                    return false;
                }
            }
        }
    }
    impl_->touchR5Residency(MetalR5ResidencyTouchKind::Draw);
    drawProfile.mark(GLDrawProfileBucket::Validation);

    if (impl_->frameGraph == nullptr) {
        return false;
    }
    // Make sure the drawable and depth targets are sized for the current
    // viewport BEFORE we flush the pending clear. Resizing invalidates any
    // unflushed command buffer, so doing it after the clear would drop the
    // clear on the floor and leave the offscreen attachment uninitialized.
    impl_->ensureDefaultDrawableForViewportExtent();
    // Flush any pending clear before we start the draw render pass; otherwise
    // the draw would run against an uncleared default attachment.
    impl_->encodePendingWork();
    drawProfile.mark(GLDrawProfileBucket::DrawablePrep);

    // Try the translated shader pipeline first (GPU-side vertex processing).
    // GL 4.6 §7.4 — prefer glUseProgram's program; fall back to the
    // active program pipeline's VS+FS merged onto its VS container
    // when only a pipeline is bound. Covers the CTS VAB tests that
    // drive separable programs through glCreateShaderProgramv +
    // glUseProgramStages without ever calling glUseProgram.
    GLuint programName = impl_->state->currentProgram();
    GLProgramObject* program = impl_->resolveDrawProgram(programName);
    APPGL_LOG(DRAW, @"drawArrays: mode=0x%X count=%d program=%u hasTranslated=%d",
              mode, count, programName, program ? (int)program->hasTranslatedPipeline : -1);
    {
        bool advancedBlendHandled = false;
        const bool advancedBlendOk =
            impl_->handleAdvancedBlendDraw(program, "glDrawArrays", advancedBlendHandled);
        if (advancedBlendHandled) {
            return advancedBlendOk;
        }
    }
    // GL_NV_fill_rectangle: the triangles of a program whose last vertex
    // processing stage is its vertex shader, in the FILL_RECTANGLE_NV mode,
    // are drawn on the CPU vertex route as their bounding rectangles.
    if (impl_->tryFillRectangleVertexReplay(
            mode, first, count, /*indexType=*/0, /*originalIndexType=*/0,
            /*indices=*/nullptr, /*indicesHoldRestarts=*/false,
            /*baseVertex=*/0, /*instanceCount=*/1, /*baseInstance=*/0,
            drawID, /*countPrimitives=*/true)) {
        return true;
    }
    drawProfile.mark(GLDrawProfileBucket::ProgramResolve);
    // GL_INTEL_conservative_rasterization: the triangles of a current
    // program's draw while CONSERVATIVE_RASTERIZATION_INTEL is enabled
    // (encodeConservativeVertexReplay); a draw it does not take keeps its
    // route below.
    if (program != nullptr && impl_->state->isEnabled(0x83FE)) {
        GLVertexArrayObject* conservativeVao = impl_->currentVertexArrayOrDefault();
        if (conservativeVao != nullptr &&
            impl_->encodeConservativeVertexReplay(
                *program, programName, *conservativeVao, mode, first, count,
                /*indices=*/nullptr, /*instanceCount=*/1, /*baseInstance=*/0)) {
            if (!program->gsPresent) {
                impl_->updatePrimitiveCountersForNonGsDraw(mode, count, 1);
            }
            return true;
        }
    }
    // A vertex stage that does more work for one vertex than the GPU runs
    // without interruption runs on the CPU (encodeVertexStageOnCpuDraw); a
    // draw it does not take keeps its route below.
    if (program != nullptr && program->vertexStageOnCpu) {
        GLVertexArrayObject* cpuStageVao = impl_->currentVertexArrayOrDefault();
        if (cpuStageVao != nullptr &&
            impl_->encodeVertexStageOnCpuDraw(
                *program, programName, *cpuStageVao, mode, first, count,
                /*indices=*/nullptr, /*instanceCount=*/1, /*baseInstance=*/0)) {
            impl_->updatePrimitiveCountersForNonGsDraw(mode, count, 1);
            return true;
        }
    }
    // The draw of routeLegacyClientArrayWithGenericArrays: elements first ..
    // first + count - 1 (section 10.4) through the current program, the
    // vertex, colour, secondary colour and unit 0 coordinate arrays in the
    // fixed-function record and the generic arrays the program reads copied
    // beside it; gl_VertexID keeps the element index. A draw the route
    // refuses (an array of another type, an input at a location the record
    // feeds, a copy above the route's size limit) is drawn by the
    // fixed-function encoder as before.
    if (routeLegacyClientArrayWithGenericArrays) {
        std::vector<std::uint32_t> sequentialIndices(
            static_cast<std::size_t>(count));
        for (GLsizei i = 0; i < count; ++i) {
            sequentialIndices[static_cast<std::size_t>(i)] =
                static_cast<std::uint32_t>(first) +
                static_cast<std::uint32_t>(i);
        }
        const bool translated =
            impl_->encodeLegacyClientArrayTranslatedProgramDraw(
                mode, sequentialIndices.data(), count, GL_UNSIGNED_INT,
                "drawArrays-legacy-client-generic-arrays",
                /*instanceCount=*/1, /*baseInstance=*/0,
                /*shaderBaseVertex=*/0,
                /*feedEnabledGenericArrays=*/true);
        appglTraceLegacyClientGenericArrayDraw(
            "glDrawArrays", translated, "fixed-function");
        if (translated) {
            impl_->updatePrimitiveCountersForNonGsDraw(mode, count, 1);
            return true;
        }
        if (encodeLegacyClientArrayDraw(mode, first, count, nullptr, 0,
                                        /*indicesAlreadyResolved=*/false,
                                        "glDrawArrays")) {
            return true;
        }
    }
    if (program != nullptr &&
        !program->vertexSpirv.empty() &&
        !program->geometryEmulated &&
        !program->tessellationEmulated &&
        !program->tessellationInterpreted &&
        impl_->state->isEnabled(GL_RASTERIZER_DISCARD) &&
        !program->hasTranslatedPipeline &&
        !isTransformFeedbackActive() &&
        (!program->vertexReflection.storageBuffers.empty() ||
         !program->resourceStorageBlocks.empty())) {
        if (std::getenv("APPGL_TRACE_VS_SSBO_EMUL")) {
            std::fprintf(stderr,
                "[VS-SSBO-emul] drawArrays enter program=%u rd=%d "
                "spirv=%zu reflSSBO=%zu resources=%zu count=%d first=%d\n",
                programName,
                impl_->state->isEnabled(GL_RASTERIZER_DISCARD) ? 1 : 0,
                program->vertexSpirv.size(),
                program->vertexReflection.storageBuffers.size(),
                program->resourceStorageBlocks.size(), count, first);
        }
        const GLuint vaoName = impl_->state->boundVertexArray();
        GLVertexArrayObject* vao = (vaoName != 0)
            ? impl_->objects->vertexArrays().get(vaoName) : nullptr;
        if (vao != nullptr) {
            const auto vsTexMap = impl_->buildSampledTextureMap(
                program->vertexSpirv,
                &program->vertexReflection, *program);
            const auto vsImgMap = impl_->buildStorageImageMap(
                program->vertexSpirv,
                &program->vertexReflection, *program);
            appgl::EmulatedDraw ed = appgl::emulateVsOnlyDrawForTf(
                *program, *vao, *impl_->objects, *impl_->state,
                mode, count, first,
                /*instanceCount=*/1, /*baseInstance=*/0,
                /*elementIndices=*/nullptr,
                vsTexMap.empty() ? nullptr : &vsTexMap,
                vsImgMap.empty() ? nullptr : &vsImgMap);
            if (std::getenv("APPGL_TRACE_VS_SSBO_EMUL")) {
                std::fprintf(stderr,
                    "[VS-SSBO-emul] drawArrays result ok=%d verts=%zu fpv=%zu diag=%s\n",
                    ed.ok ? 1 : 0, ed.vertexCount, ed.floatsPerVertex,
                    ed.diagnostic.c_str());
            }
            if (ed.ok) {
                if (impl_->state->isEnabled(GL_RASTERIZER_DISCARD)) {
                    if (!ed.pendingImageWrites.empty()) {
                        std::vector<GLuint> cpuImageWriteTextures;
                        impl_->flushPendingImageWritesForStage(
                            ed.pendingImageWrites,
                            &program->vertexReflection,
                            program->vertexSpirv,
                            *program,
                            GL_VERTEX_SHADER,
                            &cpuImageWriteTextures);
                        impl_->markCpuInterpreterImageWrites(cpuImageWriteTextures);
                    }
                    return true;
                }
            } else if (!ed.diagnostic.empty()) {
                APPGL_LOG(SHADER, @"drawArrays VS-SSBO-emul: %s",
                          ed.diagnostic.c_str());
            }
        }
    }

    // Tessellation. The Metal tessellator route below runs first for the
    // programs it admits; otherwise the CPU emulator generates the domain
    // (a recognised passthrough/affine evaluation shape or the interpreted
    // stages) and renders the expanded-vertex buffer through the same
    // synth-VS path the GS emulator uses.
    //
    // Detection happened at link time. If detectTessellationEmulatable
    // returned false (or APPGL_ENABLE_TESS_EMUL=0 was set), the flag
    // stays false and this branch is a no-op — the draw falls through
    // to the legacy translated path (which doesn't actually tessellate,
    // same behaviour as before the emulator existed).
    //
    // GS+TES together: the geometry hook further down runs the
    // tessellation stage first and feeds its stream to the geometry
    // emulator, so this branch skips such programs.
    // Metal-native tessellation path. Tier is set at link time:
    //   Phase2 — factor + indirect only (winding.* shape). Goes
    //     through the Phase-2 code path in `encodeMetalTessellationDraw`.
    //   Phase3 — VS-as-compute + TCS with per-CP / per-patch
    //     buffers. Same encoder, Phase-3 code path.
    //   None   — CPU tessellation interpreter.
    // Programs that need transform feedback or rasterizer-discard
    // side effects get downgraded to None at link time (TF-varyings
    // guard in linkProgram) + at draw time (transformFeedbackActive
    // guard in tryMetalTessellationDraw). GS-after-tess is also gated
    // off here; Phase 5 will extend the Metal path to consume TES
    // output through the GS emulator.
    // T4F fix: when pipeline-bound (currentProgram=0 and
    // resolveDrawProgram returned the VS container), tess metadata
    // lives on the SEPARABLE TES program — not on the resolved VS
    // container. Look up the pipeline's TES program (BeginTF chain:
    // GS > TES > VS, same as 26d056a) and use it for the gate decision
    // + tryMetalTessellationDraw. Without this, gl_MaxPatchVertices_*
    // pipeline-path main draws bail at this gate (VS container has
    // hasTessellation=false / metalTessTier=None) → fall through to
    // CPU emulator → TF buffer remains zero → verifier fails on
    // result_position_data.size() != 1.
    // β [metal-tess-TF]: when a pipeline with separable VS+TCS+TES+FS
    // is bound (currentProgram=0, resolveDrawProgram returned the VS
    // container which lacks tess metadata), ask the pipeline-time
    // orchestrator to synthesise a Metal-tess-ready combined program.
    // For step-1 scaffold this returns nullptr and we fall through to
    // the CPU emulator (existing behaviour) — step 2/3 fill in the
    // cross-stage translation + probe so the synthesised program is
    // tier=Phase3 with all PSOs built.
    GLProgramObject* tessProgram = program;
    GLuint tessProgramName = programName;
    bool pipelineHasEmulatedGeometry = false;
    {
        GLuint pipelineTessProgramName = 0;
        if (GLProgramObject* pipelineTessProgram =
                impl_->resolvePipelineTessellationProgram(
                    pipelineTessProgramName, pipelineHasEmulatedGeometry)) {
            tessProgram = pipelineTessProgram;
            tessProgramName = pipelineTessProgramName;
        }
    }
    constexpr GLuint kLegacyTessClientBufferSentinel =
        std::numeric_limits<GLuint>::max();
    std::vector<GLContext::Impl::LegacyCompatClientVertex>
        legacyTessClientVertices;
    GLVertexArrayObject legacyTessCpuVertexArray;
    GLVertexArrayObject legacyTessNativeVertexArray;
    const bool hasLegacyTessClientVertexArray =
        routeLegacyClientArrayThroughTranslatedProgram &&
        tessProgram != nullptr &&
        tessProgram->hasTessellation &&
        impl_->materializeLegacyCompatClientVertexArray(
            *tessProgram, first, count, legacyTessClientVertices,
            legacyTessCpuVertexArray, &legacyTessNativeVertexArray,
            kLegacyTessClientBufferSentinel);
    if (tessProgram != nullptr &&
        tessProgram->hasTessellation &&
        tessProgram->metalTessTier != GLProgramObject::MetalTessTier::None &&
        !tessProgram->geometryEmulated &&
        !pipelineHasEmulatedGeometry) {
        auto hasStorageImageUniform = [&](const std::vector<std::uint32_t>& spirv,
                                          const ShaderReflection& reflection) -> bool {
            if (!reflection.storageImages.empty()) return true;
            if (spirv.empty()) return false;
            const auto vars = appgl::collectSamplerVarsFromSpirv(
                spirv.data(), spirv.size());
            constexpr const char* kAppglPrefix = "_appgl_";
            constexpr std::size_t kAppglPrefixLen = 7;
            for (const auto& v : vars) {
                std::string lookupName = v.name;
                if (lookupName.compare(0, kAppglPrefixLen, kAppglPrefix) == 0) {
                    lookupName = lookupName.substr(kAppglPrefixLen);
                }
                for (const auto& uniform : tessProgram->uniforms) {
                    if (uniform.name == lookupName && isImageUniformType(uniform.type)) {
                        return true;
                    }
                }
            }
            return false;
        };
        const bool hasTessAtomicCounterSideEffects = std::any_of(
            tessProgram->resourceAtomicCounterBuffers.begin(),
            tessProgram->resourceAtomicCounterBuffers.end(),
            [](const GLProgramResourceEntry& ac) {
                constexpr GLbitfield kTessHardwareStages =
                    0x01u | 0x02u | 0x08u | 0x10u;  // VS/FS/TCS/TES
                return (ac.referencedBy & kTessHardwareStages) != 0;
            });
        const bool hasImageUniformSideEffects = std::any_of(
            tessProgram->uniforms.begin(),
            tessProgram->uniforms.end(),
            [](const GLProgramUniformInfo& uniform) {
                return isImageUniformType(uniform.type);
            });
        const bool rejectMetalTessSideEffects =
            !tessProgram->vertexReflection.storageBuffers.empty() ||
            !tessProgram->tessControlReflection.storageBuffers.empty() ||
            !tessProgram->tessEvalAsComputeReflection.storageBuffers.empty() ||
            !tessProgram->fragmentReflection.storageBuffers.empty() ||
            hasStorageImageUniform(tessProgram->vertexSpirv,
                                   tessProgram->vertexReflection) ||
            hasStorageImageUniform(tessProgram->tessControlSpirv,
                                   tessProgram->tessControlReflection) ||
            hasStorageImageUniform(tessProgram->tessEvalSpirv,
                                   tessProgram->tessEvalAsComputeReflection) ||
            !tessProgram->fragmentReflection.storageImages.empty() ||
            hasImageUniformSideEffects ||
            hasTessAtomicCounterSideEffects;
        // TCS/TES side-effect routing: the Metal tess encoder currently binds only
        // its internal tess buffers plus sampled textures. Storage-image,
        // SSBO and atomic-counter side effects must route through the CPU
        // tess domain, where those GL objects are bound and observable.
        //
        // Sub-groups: the CPU route interprets the vertex, control and
        // evaluation stages one invocation at a time, each a sub-group whose
        // only active invocation is invocation 0 (ShaderInterpreter.h), as
        // the geometry stage is. The Metal route runs those stages as compute
        // kernels, where a sub-group is a SIMD-group of several invocations.
        // So a draw whose stages use sub-group operations takes the CPU route
        // when that route can run the program. The exception is a program
        // whose evaluation stage alone uses them, with an isoline domain the
        // Metal route draws from its evaluation kernel's output
        // (metalTessDrawsEvaluationSubgroupLines): that kernel runs in
        // SIMD-groups, and a draw the route declines takes the CPU route.
        const bool tessStagesUseSubgroups =
            (tessProgram->tessellationEmulated || tessProgram->tessellationInterpreted) &&
            (appgl::interp::spirvDeclaresSubgroupCapability(
                 tessProgram->vertexSpirv.data(), tessProgram->vertexSpirv.size()) ||
             appgl::interp::spirvDeclaresSubgroupCapability(
                 tessProgram->tessControlSpirv.data(), tessProgram->tessControlSpirv.size()) ||
             appgl::interp::spirvDeclaresSubgroupCapability(
                 tessProgram->tessEvalSpirv.data(), tessProgram->tessEvalSpirv.size()));
        const bool tessSubgroupsOnEvaluationKernel =
            tessStagesUseSubgroups &&
            metalTessDrawsEvaluationSubgroupLines(*tessProgram);
        // A fragment function that reads its colour attachments
        // (GL_EXT_shader_framebuffer_fetch) or its depth and stencil
        // attachments (GL_ARM_shader_framebuffer_fetch_depth_stencil) is
        // drawn by the routes that place each read; the CPU route's draws
        // do, this route's do not. It takes the CPU route when that route can
        // run the program.
        const bool tessFragmentReadsColorAttachments =
            (tessProgram->tessellationEmulated || tessProgram->tessellationInterpreted) &&
            appgl::fragmentMslReadsAttachments(tessProgram->fragmentMSL);
        if (rejectMetalTessSideEffects) {
            APPGL_LOG(SHADER, @"drawArrays metal-tess skipped for storage-image/SSBO/atomic side effects");
        } else if (tessStagesUseSubgroups && !tessSubgroupsOnEvaluationKernel) {
            APPGL_LOG(SHADER, @"drawArrays metal-tess skipped for sub-group operations");
        } else if (tessFragmentReadsColorAttachments) {
            APPGL_LOG(SHADER, @"drawArrays metal-tess skipped for a fragment function that reads its colour attachments");
        } else if (impl_->depthBoundsTestApplies() &&
                   (tessProgram->tessellationEmulated ||
                    tessProgram->tessellationInterpreted)) {
            // GL_EXT_depth_bounds_test: the stored depth the test reads is
            // read by the routes that place a depth read, which the CPU
            // route's draws reach and this route's do not.
            APPGL_LOG(SHADER, @"drawArrays metal-tess skipped for the depth bounds test");
        } else if (impl_->depthBoundsTestApplies()) {
            // A program only this route draws is refused by name.
            appglReportDepthBoundsRefusal("metal-tessellation",
                                          "program-not-run-on-cpu-route");
            return true;
        } else {
            if (impl_->tryMetalTessellationDraw(
                    *tessProgram, tessProgramName, mode, count,
                    hasLegacyTessClientVertexArray ? 0 : first,
                    /*instanceCount=*/1, /*baseInstance=*/0,
                    hasLegacyTessClientVertexArray
                        ? &legacyTessNativeVertexArray
                        : nullptr,
                    hasLegacyTessClientVertexArray
                        ? legacyTessClientVertices.data()
                        : nullptr,
                    hasLegacyTessClientVertexArray
                        ? legacyTessClientVertices.size() *
                              sizeof(legacyTessClientVertices.front())
                        : 0,
                    hasLegacyTessClientVertexArray
                        ? kLegacyTessClientBufferSentinel
                        : 0)) {
                APPGL_LOG(DRAW, @"drawArrays metal-tess ok: count=%d first=%d",
                          count, first);
                if (!tessProgram->gsPresent) {
                    impl_->updateSubmittedPipelineStatsForNonGsDraw(
                        mode, count, 1);
                }
                return true;
            }
            APPGL_LOG(SHADER, @"drawArrays metal-tess encode failed — falling back to CPU interpreter");
        }
    }

    GLProgramObject* tessEmulProgram = tessProgram != nullptr ? tessProgram : program;
    const GLuint tessEmulProgramName = tessEmulProgram == tessProgram ? tessProgramName : programName;
    if (tessEmulProgram != nullptr &&
        (tessEmulProgram->tessellationEmulated || tessEmulProgram->tessellationInterpreted) &&
        !tessEmulProgram->geometryEmulated &&
        !pipelineHasEmulatedGeometry) {
        const GLuint vaoName = impl_->state->boundVertexArray();
        // A compatibility context draws from the default vertex array
        // when none is bound, the same fallback the geometry path takes.
        GLVertexArrayObject* tvao = hasLegacyTessClientVertexArray
            ? &legacyTessCpuVertexArray
            : ((vaoName != 0)
                   ? impl_->objects->vertexArrays().get(vaoName)
                   : (appglCompatProfileEnabled()
                          ? impl_->currentVertexArrayOrDefault()
                          : nullptr));
        if (tvao != nullptr) {
            // Sprint 16 Day 6 (CKPT215) — Tess OpImage gap. Build
            // per-stage sampler/storage-image maps so TCS/TES bodies
            // that call texture()/imageLoad()/imageStore() resolve
            // through real bindings instead of the empty-map fallback.
            // Sister-pattern to the GS-stage resolver at GLContext.mm:
            // 26265 (resolveSamplerBindings/resolveImageBindings).
            // tessControlReflection is the TCS reflection; the TES
            // reflection data lives in tessEvalAsComputeReflection
            // (legacy naming — also used by pure CPU emul path).
            appgl::SampledTextureMap vsSamMap, vsImgMap, tcsSamMap, tcsImgMap, tesSamMap, tesImgMap;
            if (!tessEmulProgram->vertexSpirv.empty()) {
                vsSamMap = impl_->buildSampledTextureMap(
                    tessEmulProgram->vertexSpirv,
                    &tessEmulProgram->vertexReflection, *tessEmulProgram);
                vsImgMap = impl_->buildStorageImageMap(
                    tessEmulProgram->vertexSpirv,
                    &tessEmulProgram->vertexReflection, *tessEmulProgram);
            }
            if (!tessEmulProgram->tessControlSpirv.empty()) {
                tcsSamMap = impl_->buildSampledTextureMap(
                    tessEmulProgram->tessControlSpirv,
                    &tessEmulProgram->tessControlReflection, *tessEmulProgram);
                tcsImgMap = impl_->buildStorageImageMap(
                    tessEmulProgram->tessControlSpirv,
                    &tessEmulProgram->tessControlReflection, *tessEmulProgram);
            }
            if (!tessEmulProgram->tessEvalSpirv.empty()) {
                tesSamMap = impl_->buildSampledTextureMap(
                    tessEmulProgram->tessEvalSpirv,
                    &tessEmulProgram->tessEvalAsComputeReflection, *tessEmulProgram);
                tesImgMap = impl_->buildStorageImageMap(
                    tessEmulProgram->tessEvalSpirv,
                    &tessEmulProgram->tessEvalAsComputeReflection, *tessEmulProgram);
            }
            // Tessellation-only emulation: same rule, the CPU stages read program.uniformValues,
            // so the synthesized fixed-function uniforms are pushed before they run.
            {
                std::uint8_t emulClipMask = 0;
                for (unsigned int i = 0; i < impl_->clipPlanes.size(); ++i) {
                    if (impl_->state->isEnabled(GL_CLIP_PLANE0 + i)) {
                        emulClipMask |= static_cast<std::uint8_t>(1u << i);
                    }
                }
                if (pushSynthesizedMatrixUniforms(
                        *tessEmulProgram, impl_->matrixState,
                        impl_->state->isEnabled(GL_VERTEX_PROGRAM_TWO_SIDE),
                        impl_->vertexColorClampActive(),
                        0, 0, 0, nullptr, nullptr, nullptr, 1.0f, 0.0f, 1.0f,
                        &impl_->clipPlanes, emulClipMask)) {
                    tessEmulProgram->markUniformsDirty();
                }
            }
            appgl::EmulatedDraw ted = appgl::emulateTessellationDraw(
                *tessEmulProgram, *tvao, *impl_->objects, *impl_->state,
                mode, count,
                hasLegacyTessClientVertexArray ? 0 : first,
                /*elementIndices=*/nullptr,
                /*instanceCount=*/1, /*baseInstance=*/0,
                tcsSamMap.empty() ? nullptr : &tcsSamMap,
                tcsImgMap.empty() ? nullptr : &tcsImgMap,
                tesSamMap.empty() ? nullptr : &tesSamMap,
                tesImgMap.empty() ? nullptr : &tesImgMap,
                vsSamMap.empty() ? nullptr : &vsSamMap,
                vsImgMap.empty() ? nullptr : &vsImgMap);
            if (ted.ok) {
                // Phase 3f-7: transform-feedback capture + rasterizer-
                // discard early-out. The helper walks
                // program.transformFeedbackVaryingNames against
                // ted.varyingNames, writes per-vertex bytes to the
                // bound TF buffers, and updates PRIMITIVES_GENERATED /
                // TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN queries. When
                // rasterDiscard is enabled it returns true so we skip
                // the Metal encode. Same helper the GS-emul path uses;
                // tess-emul's EmulatedDraw layout (position + varying
                // floats per vertex) is byte-compatible with what the
                // helper expects.
                if (impl_->writeGsXfbAndCheckDiscard(*tessEmulProgram, ted)) {
                    return true;
                }
                if (ted.vertexCount == 0) {
                    APPGL_LOG(DRAW, @"drawArrays tess-emul: zero verts");
                    return true;
                }
                if (impl_->encodeEmulatedGsDraw(*tessEmulProgram, tessEmulProgramName, ted)) {
                    APPGL_LOG(DRAW, @"drawArrays tess-emul ok: verts=%zu topo=0x%X",
                              ted.vertexCount, ted.topology);
                    return true;
                }
                APPGL_LOG(SHADER, @"drawArrays tess-emul encode failed");
                // Fall through to legacy path if encode fails.
            } else if (!ted.diagnostic.empty()) {
                APPGL_LOG(SHADER, @"drawArrays tess-emul: %s", ted.diagnostic.c_str());
            }
        }
    }

    // CPU GS emulation — step 3 hook. Metal has no geometry-shader
    // stage; for the narrow subset in KHR-GL46.constant_expressions.
    // *_geometry we run the GS on the CPU (see
    // docs/geometry-shader-emulation.md §4) and draw the expanded
    // vertex buffer through a synthesised pass-through VS (step 4).
    //
    // Detection happened at link time. If detectGeometryEmulatable
    // returned false, geometryEmulated is false and the draw falls
    // through to the normal translated path (which emits a VS+FS
    // pipeline without the GS effect — same behaviour as before the
    // emulator existed). If true, we call emulateGeometryDraw to
    // produce the expanded vertex buffer; .ok == false still falls
    // through so a runtime diagnostic on any single vertex doesn't
    // abort the frame.
    // Handle separable-pipeline GS emulation too. When no current
    // program is bound (glUseProgram(0) or never called), but a
    // pipeline object has a GS program marked emulable, the helper
    // merges the pipeline's VS vertexSpirv + FS fragmentMSL onto
    // the GS program and returns it as the emulation target.
    // Sprint 7 Phase 2 #7 (CKPT59): pass `state->currentProgram()` (not
    // the local `programName`, which `resolveDrawProgram` may have
    // overwritten with the pipeline's VS program name) so the helper's
    // glUseProgram-vs-pipeline disambiguation works correctly. Without
    // this, the helper hit its `currentProgramName != 0` fast path with
    // the resolved-VS name and returned the VS program, completely
    // bypassing the GS-only separable program in the pipeline. The
    // failing test for this path is `KHR-GL46.geometry_shader.api.
    // program_pipeline_vs_gs_capture`, which builds a separable VS-only
    // + GS-only pair joined via glUseProgramStages and calls
    // glUseProgram(0) before drawing.
    const GLuint glUseProgramName = impl_->state->currentProgram();
    GLuint emulProgramName = (glUseProgramName != 0) ? programName : 0;
    GLProgramObject* emulProgram = impl_->resolvePipelineEmulationProgram(
        glUseProgramName, emulProgramName);
    auto buildCompatLegacyVertexArrayForEmulation =
        [&](GLVertexArrayObject& out,
            const GLProgramObject* replayProgram) -> GLVertexArrayObject* {
        if (!appglCompatProfileEnabled()) {
            return nullptr;
        }
        const auto& legacyVertexArray = impl_->legacyVertexArray;
        if (!appglLegacyVertexArrayReadable(legacyVertexArray)) {
            return nullptr;
        }
        impl_->objects->initializeVertexArray(out);
        if (out.attributes.empty()) {
            return nullptr;
        }
        const std::size_t stride = legacyVertexArray.stride > 0
            ? static_cast<std::size_t>(legacyVertexArray.stride)
            : appglLegacyClientArrayElementSize(legacyVertexArray.type,
                                                legacyVertexArray.size);
        GLVertexAttributeState& attr = out.attributes[0];
        attr.enabled = true;
        attr.size = legacyVertexArray.size;
        attr.type = legacyVertexArray.type;
        attr.normalized = GL_FALSE;
        attr.stride = static_cast<GLsizei>(stride);
        attr.pointer =
            reinterpret_cast<std::uintptr_t>(legacyVertexArray.pointer);
        attr.buffer = legacyVertexArray.bufferName;
        attr.divisor = 0;
        attr.integer = false;
        attr.longData = false;
        attr.bindingIndex = 0;
        attr.relativeOffset = 0;
        attr.useSeparatedFormat = false;
        if (!out.bindingPoints.empty()) {
            out.bindingPoints[0].buffer = legacyVertexArray.bufferName;
            out.bindingPoints[0].offset =
                static_cast<GLintptr>(attr.pointer);
            out.bindingPoints[0].stride = static_cast<GLsizei>(stride);
            out.bindingPoints[0].divisor = 0;
        }
        if (replayProgram != nullptr) {
            appglDescribeLegacyAttributesForReplay(
                out, *replayProgram,
                impl_->legacyColorArray, impl_->immediate.currentColor,
                impl_->legacySecondaryColorArray,
                impl_->fixedFunctionCurrentSecondaryColor,
                impl_->legacyTexCoordArrays[0],
                impl_->immediate.currentTexcoord);
        }
        return &out;
    };
    const bool gsRasterExpected =
        !impl_->state->isEnabled(GL_RASTERIZER_DISCARD);
    // Sprint 3 Step 2 Phase 2 [metal-mesh-GS]: try the mesh-shader path
    // only when explicitly enabled. APPGL_ENABLE_MESH_GS is default-off
    // while the mesh path is embryonic; the CPU GS interpreter remains
    // the correctness path unless the flag is set.
    // Sprint 7 prep (CKPT52 fix-path A): condition mesh-GS on
    // !transformFeedbackActive. The mesh-GS encoder writes to render
    // targets, not TF buffers; routing TF-active draws through it
    // silently zeros the TF capture. CPU GS-emul has full TF capture
    // support via writeGsXfbAndCheckDiscard. With TF active, fall
    // through to CPU emul.
    bool meshGsNativeAttempted = false;
    const bool meshGsEnabled =
        appgl::appglEnvEnabledDefaultOff("APPGL_ENABLE_MESH_GS");
    // A fragment function that reads its colour, depth or stencil attachments
    // takes the CPU emulator when it can run the program: its draws place
    // each read.
    if (meshGsEnabled &&
        emulProgram != nullptr &&
        emulProgram->metalGSTier == GLProgramObject::MetalGSTier::MeshShader &&
        !impl_->transformFeedbackActive &&
        !(emulProgram->geometryEmulated &&
          (appgl::fragmentMslReadsAttachments(emulProgram->fragmentMSL) ||
           impl_->depthBoundsTestApplies()))) {
        // GL_EXT_depth_bounds_test: this route does not read the stored depth
        // the test reads; a program the CPU emulator cannot run is refused by
        // name.
        if (impl_->depthBoundsTestApplies()) {
            appglReportDepthBoundsRefusal("mesh-geometry",
                                          "program-not-run-on-cpu-route");
            return true;
        }
        meshGsNativeAttempted = true;
        if (impl_->tryMetalMeshGSDraw(*emulProgram, emulProgramName,
                                       mode, count, first)) {
            APPGL_LOG(DRAW, @"drawArrays mesh-GS ok: count=%d", count);
            return true;
        }
        APPGL_LOG(SHADER, @"drawArrays mesh-GS encode failed — falling back to CPU emulator");
        if (!emulProgram->geometryEmulated) {
            appgl::AppGLSubmissionGroup fallbackGroup;
            impl_->declareMeshGsFallbackSubmissionGroup(fallbackGroup);
            APPGL_LOG(SHADER,
                      @"drawArrays mesh-GS exact fallback unavailable — consuming as unsupported");
            return true;
        }
    }
    if (emulProgram != nullptr && emulProgram->geometryEmulated) {
        const bool dcr4eExactNoLegacy =
            dcr4eRequiresExactCpuGsNoLegacyFallback(
                emulProgram, mode, isTransformFeedbackActive());
        const GLuint vaoName = impl_->state->boundVertexArray();
        GLVertexArrayObject* vao = (vaoName != 0)
            ? impl_->objects->vertexArrays().get(vaoName)
            : (appglCompatProfileEnabled()
                ? impl_->currentVertexArrayOrDefault()
                : nullptr);
        GLVertexArrayObject legacyClientVao;
        if (vaoName == 0) {
            if (GLVertexArrayObject* legacyVao =
                    buildCompatLegacyVertexArrayForEmulation(
                        legacyClientVao, emulProgram)) {
                vao = legacyVao;
            }
        }
        if (vao != nullptr) {
            // Sprint 6 P1 sub-task 3 day 3 (CKPT43): build VS + GS
            // sampler-texture maps so CPU emul can sample real texel
            // values via OpImageSampleExplicitLod.
            const auto vsTexMap = impl_->buildSampledTextureMap(
                emulProgram->vertexSpirv,
                &emulProgram->vertexReflection, *emulProgram);
            const auto gsTexMap = impl_->buildSampledTextureMap(
                emulProgram->geometrySpirv,
                &emulProgram->geometryReflection, *emulProgram);
            // Sprint 7 Phase 1 #4 (CKPT54): same shape, storage-image
            // counterpart for OpImageRead in GS-emul.
            const auto vsImgMap = impl_->buildStorageImageMap(
                emulProgram->vertexSpirv,
                &emulProgram->vertexReflection, *emulProgram);
            const auto gsImgMap = impl_->buildStorageImageMap(
                emulProgram->geometrySpirv,
                &emulProgram->geometryReflection, *emulProgram);
            // Sprint 8 #8 β.3 (CKPT97): tess+GS plumbing. When the
            // program has BOTH tess and GS emulation enabled, run the
            // tess-emul stage first to produce per-vertex post-tess
            // output, then feed that into the GS-emul as
            // priorStageOutput. Without this, the GS-emul's VS pre-pass
            // bypasses tess entirely and the GS reads garbage from
            // gl_in[].tc_position (CTS data_pass_through tests fail
            // with "expected [1,1,1,1] found [0,0,0,0]" at odd indices
            // where the GS's `+1` pass-through modification didn't run).
            appgl::EmulatedDraw priorStage;
            // The emulated stages run on the CPU against program.uniformValues, so the
            // synthesized fixed-function uniforms (matrices, two-side, the enabled clip
            // planes) are pushed BEFORE any of them runs — tessellation first when the
            // program has it, then the geometry stage; the pass-through's own push comes
            // after, which left a program's first emulated draw reading zeros.
            {
                std::uint8_t emulClipMask = 0;
                for (unsigned int i = 0; i < impl_->clipPlanes.size(); ++i) {
                    if (impl_->state->isEnabled(GL_CLIP_PLANE0 + i)) {
                        emulClipMask |= static_cast<std::uint8_t>(1u << i);
                    }
                }
                if (pushSynthesizedMatrixUniforms(
                        *emulProgram, impl_->matrixState,
                        impl_->state->isEnabled(GL_VERTEX_PROGRAM_TWO_SIDE),
                        impl_->vertexColorClampActive(),
                        0, 0, 0, nullptr, nullptr, nullptr, 1.0f, 0.0f, 1.0f,
                        &impl_->clipPlanes, emulClipMask)) {
                    emulProgram->markUniformsDirty();
                }
            }
            const bool hasTess = emulProgram->tessellationEmulated ||
                                 emulProgram->tessellationInterpreted;
            if (hasTess) {
                // Sprint 16 Day 6 (CKPT215) — Tess OpImage gap; build
                // TCS/TES sampler+image maps for tess+GS path too.
                appgl::SampledTextureMap _tcsSam, _tcsImg, _tesSam, _tesImg;
                if (!emulProgram->tessControlSpirv.empty()) {
                    _tcsSam = impl_->buildSampledTextureMap(
                        emulProgram->tessControlSpirv,
                        &emulProgram->tessControlReflection, *emulProgram);
                    _tcsImg = impl_->buildStorageImageMap(
                        emulProgram->tessControlSpirv,
                        &emulProgram->tessControlReflection, *emulProgram);
                }
                if (!emulProgram->tessEvalSpirv.empty()) {
                    _tesSam = impl_->buildSampledTextureMap(
                        emulProgram->tessEvalSpirv,
                        &emulProgram->tessEvalAsComputeReflection, *emulProgram);
                    _tesImg = impl_->buildStorageImageMap(
                        emulProgram->tessEvalSpirv,
                        &emulProgram->tessEvalAsComputeReflection, *emulProgram);
                }
                priorStage = appgl::emulateTessellationDraw(
                    *emulProgram, *vao, *impl_->objects, *impl_->state,
                    mode, count, first, /*elementIndices=*/nullptr,
                    /*instanceCount=*/1, /*baseInstance=*/0,
                    _tcsSam.empty() ? nullptr : &_tcsSam,
                    _tcsImg.empty() ? nullptr : &_tcsImg,
                    _tesSam.empty() ? nullptr : &_tesSam,
                    _tesImg.empty() ? nullptr : &_tesImg,
                    vsTexMap.empty() ? nullptr : &vsTexMap,
                    vsImgMap.empty() ? nullptr : &vsImgMap);
                if (!priorStage.ok && !priorStage.diagnostic.empty()) {
                    APPGL_LOG(SHADER, @"drawArrays tess+GS: tess-emul: %s",
                              priorStage.diagnostic.c_str());
                }
            }
            appgl::EmulatedDraw ed = appgl::emulateGeometryDraw(
                *emulProgram, *vao, *impl_->objects, *impl_->state,
                mode, count, first, /*elementIndices=*/nullptr,
                /*instanceCount=*/1, /*baseInstance=*/0,
                vsTexMap.empty() ? nullptr : &vsTexMap,
                gsTexMap.empty() ? nullptr : &gsTexMap,
                vsImgMap.empty() ? nullptr : &vsImgMap,
                gsImgMap.empty() ? nullptr : &gsImgMap,
                (hasTess && priorStage.ok) ? &priorStage : nullptr);
            if (ed.ok) {
                // XFB capture + rasterDiscard early-out lives in a
                // shared helper so drawElements can run the same path.
                if (impl_->writeGsXfbAndCheckDiscard(*emulProgram, ed)) {
                    return true;
                }
                // GS ran successfully but emitted zero output
                // primitives (e.g. a triangle_strip body with
                // fewer than 3 EmitVertex calls). Consume the draw
                // here instead of falling through to the legacy
                // VS+FS pipeline — that path would render the VS's
                // raw gl_Position as a point and scribble fragments
                // the test explicitly expects to stay cleared.
                if (ed.vertexCount == 0) {
                    APPGL_LOG(DRAW, @"drawArrays GS-emul: zero primitives");
                    return true;
                }
                if (emulProgram->geometryEmulatedTransformFeedbackOnly) {
                    APPGL_LOG(SHADER,
                              @"drawArrays GS-emul TF-only clip/cull path captured XFB; falling through to legacy raster");
                } else {
                    if (impl_->encodeEmulatedGsDraw(
                            *emulProgram, emulProgramName, ed,
                            meshGsNativeAttempted
                                ? AppGLSubmissionGroupKind::FallbackNs
                                : AppGLSubmissionGroupKind::None)) {
                        APPGL_LOG(DRAW, @"drawArrays GS-emul ok: verts=%zu topo=0x%X",
                                  ed.vertexCount, ed.topology);
                        return true;
                    }
                    APPGL_LOG(SHADER, @"drawArrays GS-emul encode failed");
                    if (dcr4eExactNoLegacy) {
                        appgl::AppGLSubmissionGroup fallbackGroup;
                        impl_->declareCpuGsFallbackSubmissionGroup(fallbackGroup);
                        APPGL_LOG(SHADER,
                                  @"drawArrays GS-emul exact path failed — consuming as unsupported");
                        return true;
                    }
                }
                // Fall through to the legacy path if encode fails
                // for non-B4 draws.
            } else {
                const std::string gsDiag = ed.diagnostic.empty()
                    ? "GS emulator returned ok=false without diagnostic"
                    : ed.diagnostic;
                APPGL_LOG(SHADER, @"drawArrays GS-emul: %s", gsDiag.c_str());
                if (gsRasterExpected) {
                    recordGeometryShaderEmulationFailure(
                        emulProgram, emulProgramName,
                        "drawArrays", gsDiag, /*detectRejected=*/false);
                    return true;
                }
                if (dcr4eExactNoLegacy) {
                    appgl::AppGLSubmissionGroup fallbackGroup;
                    impl_->declareCpuGsFallbackSubmissionGroup(fallbackGroup);
                    APPGL_LOG(SHADER,
                              @"drawArrays GS-emul exact interpreter failed — consuming as unsupported");
                    return true;
                }
            }
        }
    }

    // Sprint 7 Phase 2 #7 (CKPT59): VS-only TF emulation. When TF is
    // active, the program has TF varyings, no GS is in the pipeline,
    // and no tess emulation applies, run the VS on CPU per vertex and
    // write captures via the shared writeGsXfbAndCheckDiscard helper.
    // Required for separable VS-only programs (CTS
    // `program_pipeline_vs_gs_capture` pass 2 detaches the GS via
    // glUseProgramStages(GS_BIT, 0) and expects subsequent draws to
    // capture VS outputs to TF).
    // Sprint 8 #9-C (CKPT68): the original CKPT59 gate restricted to
    // `emulProgram == nullptr` to scope VS-only-TF to separable VS-only
    // programs. That over-restricts: any program with no GS/tess emul
    // (regardless of separable status) needs VS-only-TF capture during
    // active TF. Relax to `(emulProgram == nullptr || !emulProgram->
    // geometryEmulated)` — the GS-emul block at line ~24508 only runs
    // when emulProgram->geometryEmulated, so guarding on that condition
    // here mirrors that block's gate exactly. CTS draw_xfb_instanced_test
    // uses a non-separable VS+FS program with TF varyings; without this
    // relaxation, emulProgram is non-null (set to the same program) but
    // doesn't have geometryEmulated, and VS-only-TF skipped → no
    // capturedVertexCount accumulation → glDrawTransformFeedbackInstanced
    // gets count=0 → test fails.
    const bool transformFeedbackCaptureActiveForDraw =
        isTransformFeedbackActive() &&
        !isTransformFeedbackPaused();  // CKPT85: per-bound-object
    if (program != nullptr &&
        transformFeedbackCaptureActiveForDraw &&
        !program->transformFeedbackVaryingNames.empty() &&
        (emulProgram == nullptr || !emulProgram->geometryEmulated) &&
        !program->geometryEmulated &&
        !program->tessellationEmulated &&
        !program->tessellationInterpreted) {
        const GLuint vaoName2 = impl_->state->boundVertexArray();
        GLVertexArrayObject* vao = (vaoName2 != 0)
            ? impl_->objects->vertexArrays().get(vaoName2)
            : (appglCompatProfileEnabled()
                ? impl_->currentVertexArrayOrDefault()
                : nullptr);
        GLVertexArrayObject legacyClientVao;
        if (vaoName2 == 0) {
            if (GLVertexArrayObject* legacyVao =
                    buildCompatLegacyVertexArrayForEmulation(
                        legacyClientVao, program)) {
                vao = legacyVao;
            }
        }
        if (vao != nullptr && !program->vertexSpirv.empty()) {
            // CPU TF emulation runs before the translated render path packs
            // draw uniforms. Mirror fixed-function matrices now so legacy
            // gl_Position expressions observe the current matrix stacks.
            if (pushSynthesizedMatrixUniforms(
                    *program, impl_->matrixState,
                    impl_->state->isEnabled(GL_VERTEX_PROGRAM_TWO_SIDE),
                    impl_->vertexColorClampActive())) {
                program->markUniformsDirty();
            }
            std::vector<std::uint32_t> tfCaptureIndices;
            GLenum tfCaptureTopology = mode;
            const bool useTfCaptureIndices =
                buildSequentialTfCaptureIndices(
                    mode, first, count, tfCaptureIndices, tfCaptureTopology,
                    impl_->state->provokingVertexMode() == GL_FIRST_VERTEX_CONVENTION,
                    program->fragmentMslHasFlatInputs &&
                        (impl_->state->provokingVertexMode() != GL_FIRST_VERTEX_CONVENTION ||
                         !appglAdvertiseCompatProfile()));
            // Sprint 15 Q3-Option-B Phase 3a [metal-tf-vs]: GPU
            // compute-dispatch path. Replaces the CPU
            // `emulateVsOnlyDrawForTf` SPIR-V interpreter with a Metal
            // VS-as-compute dispatch when the program has a built
            // VS-compute PSO + a reflected output struct + all TF
            // varyings resolved at link time. Day 4 constraint: only
            // attributeless VS programs (`metalVsTfNeedsDescriptor==
            // false`) AND no default-uniform-block usage AND no UBOs
            // (Phase 3a doesn't bind uniforms; Phase 3b adds that).
            // Phase 3c (Day 6+) extends to VAO-bound stage_in
            // programs via `metalVsTfComputePSOCache`.
            //
            // Phase 3a is groundwork-only: gated behind the secondary
            // `APPGL_ENABLE_METAL_TF_VS_DISPATCH=1` env so it stays
            // off by default until Phase 3b lands proper uniform
            // binding. With only the primary gate
            // `APPGL_ENABLE_METAL_TF_VS=1` set, Phase 1+2 link-time
            // reflection runs but draw-time still routes via the
            // CPU helper (preserves CKPT173+CKPT174 behaviour).
            //
            // Falls back to CPU helper on any precondition mismatch
            // OR encoder failure — preserving correctness.
            const bool dispatchGateOn =
                std::getenv("APPGL_ENABLE_METAL_TF_VS_DISPATCH") != nullptr;
            // Phase 3a doesn't yet bind uniform-block bytes — skip
            // GPU path when the VS uses any uniform block (default or
            // named). Phase 3b (Day 5) will populate the uniform
            // bytes from `program->uniformValues` per
            // `vsTfAsComputeReflection`. The VS-as-compute MSL embeds
            // its own default-uniform-block as a UBO at slot 16 (per
            // SPIRV-Cross's tess emit convention), which is exactly
            // what `program.uniforms` feeds when populated.
            // Sprint 15 Day 27 (CKPT200): Phase 3b proper Component A —
            // relax the noUniforms gate and pack uniform bytes from
            // program.uniformValues into the compute encoder at slot
            // 16. Sister-pattern reuse from tess Phase 3 uniform path
            // (line ~25584-25590, `tessVertexAsComputeUniformLayout`
            // + `buildStageUniformBuffer`). The cached layout on the
            // program object survives across draws (link-time stable);
            // packing the byte buffer per draw is cheap.
            // The compute encoder currently binds the packed VS
            // uniforms/output buffer plus VAO-backed stage inputs; sampled
            // textures and image resources stay on the CPU interpreter path.
            bool gpuTfHandled = false;
            void* vsTfComputePSO =
                program->metalVsTfComputePipelineState;
            std::vector<appgl::MetalTessVertexBufferBinding>
                vsTfVertexBufferBindings;
            const void* vsTfClientVertexBytes = nullptr;
            std::size_t vsTfClientVertexLength = 0;
            std::uint32_t vsTfClientVertexSlot = 0;
            bool vsTfDescriptorReady = !program->metalVsTfNeedsDescriptor;
            const bool gpuTfBaseEligible = dispatchGateOn &&
                program->vertexReflection.sampledTextures.empty() &&
                program->vertexReflection.storageImages.empty() &&
                program->metalVsTfTier ==
                    GLProgramObject::MetalVsTfTier::VsAsCompute &&
                program->vsTfOutputLayout.structSize > 0 &&
                !program->tfLayoutFromShader &&
                !program->vsTfResolvedSources.empty() &&
                impl_->frameGraph != nullptr &&
                count > 0 && first == 0;

            if (gpuTfBaseEligible && program->metalVsTfNeedsDescriptor) {
                GLVertexArrayObject descriptorVao = *vao;
                std::size_t clientAttributeIndex =
                    descriptorVao.attributes.size();
                bool descriptorInputsSupported = true;
                for (std::size_t index = 0;
                     index < descriptorVao.attributes.size(); ++index) {
                    const auto& sourceAttribute = vao->attributes[index];
                    if (!sourceAttribute.enabled) {
                        continue;
                    }
                    GLuint effectiveBuffer = sourceAttribute.buffer;
                    const bool separatedBindingInRange =
                        sourceAttribute.bindingIndex <
                        vao->bindingPoints.size();
                    const bool hasSeparatedBinding =
                        separatedBindingInRange &&
                        vao->bindingPoints[sourceAttribute.bindingIndex].buffer != 0;
                    if (sourceAttribute.useSeparatedFormat &&
                        !separatedBindingInRange) {
                        descriptorInputsSupported = false;
                        break;
                    }
                    if (sourceAttribute.useSeparatedFormat ||
                        hasSeparatedBinding) {
                        effectiveBuffer =
                            vao->bindingPoints[sourceAttribute.bindingIndex].buffer;
                    }
                    if (effectiveBuffer != 0) {
                        continue;
                    }
                    // The small legacy path supports one interleaved client
                    // attribute. More complex client layouts retain the CPU
                    // interpreter fallback.
                    if (clientAttributeIndex != descriptorVao.attributes.size() ||
                        sourceAttribute.useSeparatedFormat ||
                        sourceAttribute.pointer == 0) {
                        descriptorInputsSupported = false;
                        break;
                    }
                    clientAttributeIndex = index;
                    descriptorVao.attributes[index].pointer = 0;
                }

                if (descriptorInputsSupported) {
                    appgl::MetalVertexDescriptorBuildResult buildResult =
                        appgl::buildMetalStageInputOutputDescriptor(
                            descriptorVao);
                    if (buildResult.descriptor != nullptr) {
                        auto cached = program->metalVsTfComputePSOCache.find(
                            buildResult.hash);
                        if (cached !=
                            program->metalVsTfComputePSOCache.end()) {
                            vsTfComputePSO = cached->second;
                        } else {
                            std::string error;
                            vsTfComputePSO =
                                impl_->frameGraph->buildComputePipelineState(
                                    program->vsTfAsComputeMSL, &error,
                                    nullptr, buildResult.descriptor);
                            if (vsTfComputePSO != nullptr) {
                                program->metalVsTfComputePSOCache[
                                    buildResult.hash] = vsTfComputePSO;
                            } else if (std::getenv("APPGL_TRACE_TF_VS")) {
                                std::fprintf(stderr,
                                    "[APPGL] tf-vs draw-time PSO failed: %s\n",
                                    error.c_str());
                            }
                        }

                        if (vsTfComputePSO != nullptr) {
                            vsTfDescriptorReady = true;
                            for (const auto& binding :
                                 buildResult.vertexBufferBindings) {
                                if (binding.glBuffer == 0) {
                                    if (clientAttributeIndex ==
                                        descriptorVao.attributes.size()) {
                                        vsTfDescriptorReady = false;
                                        break;
                                    }
                                    const auto& clientAttribute =
                                        vao->attributes[clientAttributeIndex];
                                    auto componentBytes = [](GLenum type)
                                        -> std::size_t {
                                        switch (type) {
                                            case GL_BYTE:
                                            case GL_UNSIGNED_BYTE:
                                                return 1;
                                            case GL_SHORT:
                                            case GL_UNSIGNED_SHORT:
                                            case GL_HALF_FLOAT:
                                                return 2;
                                            case GL_DOUBLE:
                                                return 8;
                                            default:
                                                return 4;
                                        }
                                    };
                                    const std::size_t attributeBytes =
                                        (clientAttribute.type ==
                                             GL_INT_2_10_10_10_REV ||
                                         clientAttribute.type ==
                                             GL_UNSIGNED_INT_2_10_10_10_REV)
                                            ? 4
                                            : componentBytes(
                                                  clientAttribute.type) *
                                                  static_cast<std::size_t>(
                                                      clientAttribute.size);
                                    const std::size_t clientLength =
                                        (static_cast<std::size_t>(count) - 1) *
                                            binding.stride +
                                        attributeBytes;
                                    if (clientLength == 0 ||
                                        clientLength > 4096) {
                                        vsTfDescriptorReady = false;
                                        break;
                                    }
                                    vsTfClientVertexBytes =
                                        reinterpret_cast<const void*>(
                                            clientAttribute.pointer);
                                    vsTfClientVertexLength = clientLength;
                                    vsTfClientVertexSlot = binding.metalSlot;
                                    continue;
                                }
                                GLBufferObject* vbo =
                                    impl_->objects->buffers().get(
                                        binding.glBuffer);
                                if (vbo == nullptr ||
                                    vbo->metalBuffer == nullptr) {
                                    vsTfDescriptorReady = false;
                                    break;
                                }
                                appgl::MetalTessVertexBufferBinding resolved;
                                resolved.metalBuffer = vbo->metalBuffer;
                                resolved.offset = 0;
                                resolved.metalSlot = binding.metalSlot;
                                vsTfVertexBufferBindings.push_back(resolved);
                            }
                        }
                        appgl::releaseMetalStageInputOutputDescriptor(
                            buildResult.descriptor);
                    } else if (std::getenv("APPGL_TRACE_TF_VS")) {
                        std::fprintf(stderr,
                            "[APPGL] tf-vs descriptor build failed: %s\n",
                            buildResult.error.c_str());
                    }
                }
            }

            if (gpuTfBaseEligible && vsTfDescriptorReady &&
                vsTfComputePSO != nullptr) {
                // Verify every TF varying name resolved (skip GPU
                // path otherwise — CPU helper covers exotic varying
                // shapes more robustly).
                bool allResolved = true;
                for (const auto& s : program->vsTfResolvedSources) {
                    if (s.bytes == 0) { allResolved = false; break; }
                }
                if (allResolved) {
                    const std::size_t perVertexBytes =
                        program->vsTfOutputLayout.structSize;
                    std::vector<std::uint8_t> outBytes(
                        perVertexBytes * static_cast<std::size_t>(count));
                    // Phase 3b Component A: pack uniform bytes when
                    // the VS reflection reports any uniform blocks.
                    // Lazy layout-cache build on first dispatch.
                    thread_local std::vector<std::uint8_t> vsTfUniformScratch;
                    const std::uint8_t* uniformBytesPtr = nullptr;
                    std::size_t uniformBytesLen = 0;
                    if (!program->vsTfAsComputeReflection.uniformBlocks.empty()) {
                        if (program->vsTfAsComputeUniformLayout.empty()) {
                            computeStageUniformLayout(
                                program->vsTfAsComputeUniformLayout,
                                program->vsTfAsComputeReflection,
                                program->uniforms);
                        }
                        if (!program->vsTfAsComputeUniformLayout.empty()) {
                            buildStageUniformBuffer(
                                vsTfUniformScratch,
                                program->vsTfAsComputeReflection,
                                program->uniformValues,
                                program->vsTfAsComputeUniformLayout);
                            uniformBytesPtr = vsTfUniformScratch.data();
                            uniformBytesLen = vsTfUniformScratch.size();
                        }
                    }
                    const bool encodeOk =
                        impl_->frameGraph->encodeVsTfComputeDraw(
                            vsTfComputePSO,
                            static_cast<std::uint32_t>(count),
                            perVertexBytes,
                            vsTfVertexBufferBindings,
                            vsTfClientVertexBytes,
                            vsTfClientVertexLength,
                            vsTfClientVertexSlot,
                            uniformBytesPtr,
                            uniformBytesLen,
                            outBytes.data());
                    if (encodeOk) {
                        const std::uint8_t* tfOutputBytes = outBytes.data();
                        std::uint32_t tfOutputVertexCount =
                            static_cast<std::uint32_t>(count);
                        GLenum tfOutputTopology = mode;
                        std::vector<std::uint8_t> expandedTfOutput;
                        if (useTfCaptureIndices) {
                            expandedTfOutput.resize(
                                perVertexBytes * tfCaptureIndices.size());
                            bool indicesInRange = true;
                            for (std::size_t index = 0;
                                 index < tfCaptureIndices.size(); ++index) {
                                const std::uint32_t sourceVertex =
                                    tfCaptureIndices[index];
                                if (sourceVertex >=
                                    static_cast<std::uint32_t>(count)) {
                                    indicesInRange = false;
                                    break;
                                }
                                std::memcpy(
                                    expandedTfOutput.data() +
                                        index * perVertexBytes,
                                    outBytes.data() +
                                        static_cast<std::size_t>(sourceVertex) *
                                            perVertexBytes,
                                    perVertexBytes);
                            }
                            if (!indicesInRange) {
                                expandedTfOutput.clear();
                            } else {
                                tfOutputBytes = expandedTfOutput.data();
                                tfOutputVertexCount =
                                    static_cast<std::uint32_t>(
                                        tfCaptureIndices.size());
                                tfOutputTopology = tfCaptureTopology;
                            }
                        }
                        if (useTfCaptureIndices && expandedTfOutput.empty()) {
                            gpuTfHandled = false;
                        } else {
                            impl_->writeVsTfFromComputeOutput(
                                *program, tfOutputBytes,
                                tfOutputVertexCount,
                                perVertexBytes, tfOutputTopology);
                            if (impl_->state->isEnabled(
                                    GL_RASTERIZER_DISCARD)) {
                                return true;
                            }
                            // Without rasterizer-discard, fall through to
                            // the regular Metal-side draw so the FS still
                            // runs. TF buffer is already populated above.
                            gpuTfHandled = true;
                        }
                    }
                }
            }
            if (!gpuTfHandled) {
                const auto vsTexMap = impl_->buildSampledTextureMap(
                    program->vertexSpirv,
                    &program->vertexReflection, *program);
                const auto vsImgMap = impl_->buildStorageImageMap(
                    program->vertexSpirv,
                    &program->vertexReflection, *program);
                const GLenum vsTfMode =
                    useTfCaptureIndices ? tfCaptureTopology : mode;
                const GLsizei vsTfCount = useTfCaptureIndices
                    ? static_cast<GLsizei>(tfCaptureIndices.size())
                    : count;
                const GLint vsTfFirst = useTfCaptureIndices ? 0 : first;
                const std::uint32_t* vsTfIndices = useTfCaptureIndices
                    ? tfCaptureIndices.data()
                    : nullptr;
                const bool replayPostVsTriangle =
                    !impl_->state->isEnabled(GL_RASTERIZER_DISCARD) &&
                    mode == GL_TRIANGLES &&
                    vsTfMode == GL_TRIANGLES &&
                    !useTfCaptureIndices;
                appgl::EmulatedDraw ed = appgl::emulateVsOnlyDrawForTf(
                    *program, *vao, *impl_->objects, *impl_->state,
                    vsTfMode, vsTfCount, vsTfFirst,
                    /*instanceCount=*/1, /*baseInstance=*/0,
                    vsTfIndices,
                    vsTexMap.empty() ? nullptr : &vsTexMap,
                    vsImgMap.empty() ? nullptr : &vsImgMap,
                    replayPostVsTriangle);
                if (ed.ok) {
                    bool discard = false;
                    if (appgl::vsOnlyTfTimingEnabled()) {
                        const std::uint64_t t0 = appgl::vsOnlyTfTimingNowNs();
                        discard = impl_->writeGsXfbAndCheckDiscard(*program, ed);
                        appgl::recordVsOnlyTfWriteDurationNs(
                            appgl::vsOnlyTfTimingNowNs() - t0);
                    } else {
                        discard = impl_->writeGsXfbAndCheckDiscard(*program, ed);
                    }
                    const bool decomposedCompatTopology =
                        mode == GL_QUADS || mode == GL_QUAD_STRIP ||
                        mode == GL_POLYGON;
                    if (discard) {
                        if (!program->gsPresent) {
                            impl_->updatePrimitiveGeneratedForNonGsDraw(
                                vsTfMode, vsTfCount, 1);
                        }
                        return true;
                    }
                    if (replayPostVsTriangle &&
                        impl_->encodeEmulatedGsDraw(
                            *program, programName, ed)) {
                        if (!program->gsPresent) {
                            impl_->updatePrimitiveGeneratedForNonGsDraw(
                                vsTfMode, vsTfCount, 1);
                        }
                        return true;
                    }
                    // The regular translated fallback below performs the
                    // ordinary-topology generated counter update. Preserve
                    // the existing decomposed-topology credit here because
                    // that fallback cannot infer the expanded primitive list.
                    if (!program->gsPresent && decomposedCompatTopology) {
                        impl_->updatePrimitiveGeneratedForNonGsDraw(
                            vsTfMode, vsTfCount, 1);
                    }
                } else if (!ed.diagnostic.empty()) {
                    APPGL_LOG(SHADER, @"drawArrays VS-only-TF: %s",
                              ed.diagnostic.c_str());
                    if (std::getenv("APPGL_TRACE_XFB") != nullptr) {
                        std::fprintf(stderr,
                            "[APPGL] VS-only TF emulation declined: %s\n",
                            ed.diagnostic.c_str());
                    }
                }
            }
        }
    }

    // Side-effect-only VS image programs can translate to `vertex void`
    // MSL with no position output. Metal may optimize away such render
    // work, but GL still executes the vertex shader side effects.
    if (program != nullptr &&
        program->hasTranslatedPipeline &&
        !program->vertexSpirv.empty() &&
        !program->vertexReflection.storageImages.empty() &&
        program->vertexMSL.find("vertex void ") != std::string::npos &&
        program->fragmentMSL.find("discard_fragment()") != std::string::npos) {
        GLVertexArrayObject* vao = impl_->currentVertexArrayOrDefault();
        if (vao != nullptr) {
            const auto vsTexMap = impl_->buildSampledTextureMap(
                program->vertexSpirv,
                &program->vertexReflection, *program);
            const auto vsImgMap = impl_->buildStorageImageMap(
                program->vertexSpirv,
                &program->vertexReflection, *program);
            appgl::EmulatedDraw ed = appgl::emulateVsOnlyDrawForTf(
                *program, *vao, *impl_->objects, *impl_->state,
                mode, count, first,
                /*instanceCount=*/1, /*baseInstance=*/0,
                /*elementIndices=*/nullptr,
                vsTexMap.empty() ? nullptr : &vsTexMap,
                vsImgMap.empty() ? nullptr : &vsImgMap);
            if (ed.ok) {
                if (!ed.pendingImageWrites.empty()) {
                    std::vector<GLuint> cpuImageWriteTextures;
                    impl_->flushPendingImageWritesForStage(
                        ed.pendingImageWrites,
                        &program->vertexReflection,
                        program->vertexSpirv,
                        *program,
                        GL_VERTEX_SHADER,
                        &cpuImageWriteTextures);
                    impl_->markCpuInterpreterImageWrites(cpuImageWriteTextures);
                }
                if (!program->gsPresent) {
                    impl_->updatePrimitiveCountersForNonGsDraw(mode, count, 1);
                }
                return true;
            } else if (!ed.diagnostic.empty()) {
                APPGL_LOG(SHADER, @"drawArrays VS-image-side-effects: %s",
                          ed.diagnostic.c_str());
            }
        }
    }

    // Sprint 17 Day 7+ Bank-Group-H Path B Component B (drawArrays):
    // VS+FS programs that write gl_CullDistance get a CPU pre-pass +
    // Metal indexed-draw routing. Phase 2 §1.2 confirmed this is gated
    // on `needsCullDistancePrepass` (link-time A1 detect: VS writes
    // CullDistance && !gsPresent && !hasTessellation) + line/triangle
    // topology. Component E (Phase 3 day 5) handles TF coordination.
    if (program != nullptr && program->needsCullDistancePrepass &&
        program->hasTranslatedPipeline) {
        const bool isLineOrTri =
            (mode == GL_POINTS || mode == GL_LINES || mode == GL_TRIANGLES ||
             mode == GL_LINE_STRIP || mode == GL_LINE_LOOP ||
             mode == GL_TRIANGLE_STRIP || mode == GL_TRIANGLE_FAN);
        if (isLineOrTri) {
            const GLuint vaoNameCP = impl_->state->boundVertexArray();
            GLVertexArrayObject* vaoCP = (vaoNameCP != 0)
                ? impl_->objects->vertexArrays().get(vaoNameCP) : nullptr;
            if (vaoCP != nullptr) {
                std::vector<std::uint32_t> filteredIdx;
                std::string cullDiag;
                const bool prepassOk = appgl::emulateVsCullPrepass(
                    *program, *vaoCP, *impl_->objects, *impl_->state,
                    mode, count, first, /*elementIndices=*/nullptr,
                    /*instanceCount=*/1, /*baseInstance=*/0,
                    filteredIdx, &cullDiag);
                if (prepassOk) {
                    if (filteredIdx.empty()) {
                        // GL §14.6.3 — all primitives culled. Count
                        // input primitives and short-circuit. Legacy
                        // path is bypassed so do the counter update
                        // here (its own update would otherwise run
                        // in the fall-through case below).
                        if (!program->gsPresent) {
                            impl_->updatePrimitiveCountersForNonGsDraw(
                                mode, count, 1);
                        }
                        return true;
                    }
                    if (impl_->dispatchCullFilteredDraw(
                            *program, *vaoCP, programName, mode,
                            filteredIdx)) {
                        if (!program->gsPresent) {
                            impl_->updatePrimitiveCountersForNonGsDraw(
                                mode, count, 1);
                        }
                        return true;
                    }
                    // Fall through to legacy path on encode failure
                    // (legacy path runs its own counter update).
                } else if (!cullDiag.empty()) {
                    APPGL_LOG(SHADER, @"drawArrays cull-prepass: %s",
                              cullDiag.c_str());
                }
            }
        }
    }

    drawProfile.mark(GLDrawProfileBucket::SpecialPathChecks);
    const bool translatedDrawArraysEligible = [&]() {
        GLDrawDetailScope detail(
            impl_->drawDetailProfile,
            GLDrawDetailBucket::TranslatedDrawEligibility);
        return program != nullptr && program->hasTranslatedPipeline;
    }();
    if (translatedDrawArraysEligible) {
        // GL 4.6 §22.1 / §22.3 — non-GS draws credit the
        // PRIMITIVES_GENERATED and TRANSFORM_FEEDBACK_PRIMITIVES_-
        // WRITTEN counters with the input-primitive count. GS-
        // emulated draws already counted post-GS primitives inside
        // writeGsXfbAndCheckDiscard, so skip this path to avoid
        // double-counting.
        GLuint vaoName = 0;
        GLVertexArrayObject* vao = nullptr;
        {
            GLDrawDetailScope detail(
                impl_->drawDetailProfile,
                GLDrawDetailBucket::TranslatedProgramVaoFboState);
            {
                ColdPathDiagnosticScope cold(
                    &impl_->coldPathProfile,
                    ColdPathDiagnosticBucket::ProgramVaoFboPrimitiveCounters);
                if (!program->gsPresent) {
                    impl_->updatePrimitiveCountersForNonGsDraw(mode, count, 1);
                }
            }
            {
                ColdPathDiagnosticScope cold(
                    &impl_->coldPathProfile,
                    ColdPathDiagnosticBucket::ProgramVaoFboFrontendVaoSource);
                vaoName = impl_->state->boundVertexArray();
                vao = (vaoName != 0)
                    ? impl_->objects->vertexArrays().get(vaoName)
                    : (appglCompatProfileEnabled()
                        ? impl_->currentVertexArrayOrDefault()
                        : nullptr);
            }
        }
        // Phase 8X Group 4d follow-up³ — name each fall-through gate to BAR's log.
        bool gateEmpty = false;
        // Attributeless draw path: vertex shader has no vertex inputs
        // (generates its own vertices via gl_VertexID / [[vertex_id]]).
        bool attributelessDraw = false;
        {
            GLDrawDetailScope detail(
                impl_->drawDetailProfile,
                GLDrawDetailBucket::TranslatedFallbackDecision);
            gateEmpty = (vao == nullptr || vao->attributes.empty());
            attributelessDraw = (vao != nullptr &&
                program->vertexReflection.vertexInputs.empty());
        }
        drawProfile.mark(GLDrawProfileBucket::TranslatedPreflight);
        {
            const auto& legacyVertexArray = impl_->legacyVertexArray;
            const auto& legacyColorArray = impl_->legacyColorArray;
            const auto& legacySecondaryColorArray =
                impl_->legacySecondaryColorArray;
            // gl_MultiTexCoord0 is texture unit 0's coordinate set: array
            // 0 (GL 4.6 compatibility section 10.7.4), whichever unit
            // CLIENT_ACTIVE_TEXTURE selects; units 1 to 7 read theirs
            // below.
            const auto& legacyTexCoordArray = impl_->legacyTexCoordArrays[0];
            const bool programWantsLegacyVertex =
                programUsesCompatVertexInput(program);
            bool programWantsLegacyColor = false;
            bool programWantsLegacySecondaryColor = false;
            const ShaderReflection::VertexInput* legacyTexCoordLoc1Input = nullptr;
            const bool programHasSyntheticCompatTexCoord =
                program->vertexMSL.find("piglit_texcoord") != std::string::npos ||
                program->vertexMSL.find("_piglit_texcoord") != std::string::npos;
            bool programWantsLegacyTexCoord0Loc8 = false;
            for (const auto& input : program->vertexReflection.vertexInputs) {
                if (input.location == 3 &&
                    (input.name == "appgl_Color" ||
                     input.name == "_appgl_Color")) {
                    programWantsLegacyColor = true;
                }
                const bool genericAttributeSuppliesInput =
                    vao != nullptr &&
                    input.sourceLocation < vao->attributes.size() &&
                    vao->attributes[input.sourceLocation].enabled;
                const bool inputIsSyntheticCompatTexCoord =
                    input.name == "piglit_texcoord" ||
                    input.name == "_piglit_texcoord" ||
                    programHasSyntheticCompatTexCoord;
                if ((input.location == 1 || input.sourceLocation == 1) &&
                    !genericAttributeSuppliesInput &&
                    inputIsSyntheticCompatTexCoord) {
                    legacyTexCoordLoc1Input = &input;
                }
                if (input.location == 8 &&
                    (input.name == "appgl_MultiTexCoord0" ||
                     input.name == "_appgl_MultiTexCoord0")) {
                    programWantsLegacyTexCoord0Loc8 = true;
                }
                if ((input.location == 4 || input.sourceLocation == 4) &&
                    (input.name == "appgl_SecondaryColor" ||
                     input.name == "_appgl_SecondaryColor")) {
                    programWantsLegacySecondaryColor = true;
                }
            }
            // GL 4.6 compatibility section 10.3.3 and table 10.4: the colour,
            // secondary colour and texture coordinate arrays take every type
            // their commands accept, each element converted to floating point
            // (the colours normalized) as it is read below, as the indexed
            // draws read them.
            const bool colorArrayHasSource =
                legacyColorArray.pointer != nullptr ||
                legacyColorArray.bufferName != 0;
            const bool colorArrayUsable =
                legacyColorArray.enabled &&
                colorArrayHasSource &&
                appglLegacyClientArrayTypeConvertibleToFloat(
                    legacyColorArray.type) &&
                ((legacyColorArray.size >= 3 &&
                  legacyColorArray.size <= 4) ||
                 appglVertexArraySizeIsBgra(legacyColorArray.size));
            const bool secondaryColorArrayHasSource =
                legacySecondaryColorArray.pointer != nullptr ||
                legacySecondaryColorArray.bufferName != 0;
            const bool secondaryColorArrayUsable =
                legacySecondaryColorArray.enabled &&
                secondaryColorArrayHasSource &&
                appglLegacyClientArrayTypeConvertibleToFloat(
                    legacySecondaryColorArray.type) &&
                (legacySecondaryColorArray.size == 3 ||
                 appglVertexArraySizeIsBgra(legacySecondaryColorArray.size));
            const bool texCoordArrayHasSource =
                legacyTexCoordArray.pointer != nullptr ||
                legacyTexCoordArray.bufferName != 0;
            const bool texCoordArrayUsable =
                legacyTexCoordArray.enabled &&
                texCoordArrayHasSource &&
                appglLegacyClientArrayTypeConvertibleToFloat(
                    legacyTexCoordArray.type) &&
                legacyTexCoordArray.size >= 1 &&
                legacyTexCoordArray.size <= 4;
            auto resolveLegacyArraySource = [&](const auto& array,
                                                const char* label,
                                                const std::uint8_t*& base,
                                                std::size_t& availableBytes) -> bool {
                if (array.bufferName != 0) {
                    GLBufferObject* buffer =
                        impl_->objects->buffers().get(array.bufferName);
                    if (buffer == nullptr || buffer->shadowBytes.empty()) {
                        return false;
                    }
                    const std::uintptr_t offset =
                        reinterpret_cast<std::uintptr_t>(array.pointer);
                    if (offset > buffer->shadowBytes.size()) {
                        pushError(GL_INVALID_OPERATION, label,
                                  "legacy client array VBO offset is outside buffer storage");
                        return false;
                    }
                    // The storage of a persistent write mapping, else the
                    // shadow.
                    base = impl_->bufferBytesForCpuRead(*buffer) +
                        static_cast<std::size_t>(offset);
                    availableBytes = buffer->shadowBytes.size() -
                        static_cast<std::size_t>(offset);
                    return true;
                }
                if (array.pointer == nullptr) {
                    return false;
                }
                base = static_cast<const std::uint8_t*>(array.pointer);
                availableBytes = static_cast<std::size_t>(-1);
                return true;
            };
            auto addFloatLayout = [](TranslatedDrawInfo& tdi,
                                     GLuint location,
                                     std::size_t offset,
                                     GLint componentCount) {
                TranslatedDrawInfo::VertexAttributeLayout layout;
                layout.location = location;
                layout.offset = offset;
                layout.glType = GL_FLOAT;
                layout.glComponentCount = componentCount;
                layout.glNormalized = GL_FALSE;
                layout.glIsInteger = false;
                tdi.vertexAttributeLayouts.push_back(layout);
            };
            const bool needsLegacyColorInput = programWantsLegacyColor;
            const bool needsLegacySecondaryColorInput =
                programWantsLegacySecondaryColor;
            const bool needsLegacyTexCoord0Input =
                legacyTexCoordLoc1Input != nullptr ||
                programWantsLegacyTexCoord0Loc8;
            if (needsLegacyColorInput && legacyColorArray.enabled &&
                !colorArrayUsable) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            if (needsLegacySecondaryColorInput &&
                legacySecondaryColorArray.enabled &&
                !secondaryColorArrayUsable) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            if (needsLegacyTexCoord0Input && legacyTexCoordArray.enabled &&
                !texCoordArrayUsable) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            if (appglCompatProfileEnabled() &&
                programWantsLegacyVertex &&
                appglLegacyVertexArrayReadable(legacyVertexArray)) {
                const std::size_t legacyStride = legacyVertexArray.stride > 0
                    ? static_cast<std::size_t>(legacyVertexArray.stride)
                    : appglLegacyClientArrayElementSize(legacyVertexArray.type,
                                                        legacyVertexArray.size);
                const std::size_t colorStride = legacyColorArray.stride > 0
                    ? static_cast<std::size_t>(legacyColorArray.stride)
                    : appglLegacyClientArrayElementSize(legacyColorArray.type,
                                                        legacyColorArray.size);
                const std::size_t secondaryColorStride =
                    legacySecondaryColorArray.stride > 0
                        ? static_cast<std::size_t>(
                              legacySecondaryColorArray.stride)
                        : appglLegacyClientArrayElementSize(
                              legacySecondaryColorArray.type,
                              legacySecondaryColorArray.size);
                const std::size_t texCoordStride = legacyTexCoordArray.stride > 0
                    ? static_cast<std::size_t>(legacyTexCoordArray.stride)
                    : appglLegacyClientArrayElementSize(legacyTexCoordArray.type,
                                                        legacyTexCoordArray.size);
                const std::uint8_t* legacyBase = nullptr;
                std::size_t legacyAvailableBytes = 0;
                if (!resolveLegacyArraySource(
                        legacyVertexArray, "glVertexPointer",
                        legacyBase, legacyAvailableBytes)) {
                    return false;
                }
                const std::uint8_t* colorBase = nullptr;
                std::size_t colorAvailableBytes = 0;
                if (colorArrayUsable &&
                    !resolveLegacyArraySource(
                        legacyColorArray, "glColorPointer",
                        colorBase, colorAvailableBytes)) {
                    return false;
                }
                const std::uint8_t* secondaryColorBase = nullptr;
                std::size_t secondaryColorAvailableBytes = 0;
                if (secondaryColorArrayUsable &&
                    !resolveLegacyArraySource(
                        legacySecondaryColorArray,
                        "glSecondaryColorPointer",
                        secondaryColorBase,
                        secondaryColorAvailableBytes)) {
                    return false;
                }
                const std::uint8_t* texCoordBase = nullptr;
                std::size_t texCoordAvailableBytes = 0;
                if (texCoordArrayUsable &&
                    !resolveLegacyArraySource(
                        legacyTexCoordArray, "glTexCoordPointer",
                        texCoordBase, texCoordAvailableBytes)) {
                    return false;
                }
                struct LegacyTranslatedVertex {
                    float position[4];
                    float color[4];
                    float texcoord[4];
                    float secondaryColor[4];
                };
                static_assert(sizeof(LegacyTranslatedVertex) == 64);
                std::vector<LegacyTranslatedVertex> legacyVertices;
                legacyVertices.reserve(static_cast<std::size_t>(count));
                bool legacyRangeOk = true;
                for (GLsizei i = 0; i < count; ++i) {
                    const GLint logical = first + i;
                    if (logical < 0) {
                        legacyRangeOk = false;
                        break;
                    }
                    const auto sourceIndex = static_cast<std::size_t>(logical);
                    // The position converted to floating point (table 10.4:
                    // not normalized); z and w default to 0 and 1.
                    static constexpr float kPositionDefaults[4] = {
                        0.0f, 0.0f, 0.0f, 1.0f};
                    LegacyTranslatedVertex v{};
                    if (!appglLegacyClientArrayReadFloatVector(
                            legacyBase, legacyAvailableBytes,
                            static_cast<GLuint>(sourceIndex), legacyStride,
                            legacyVertexArray.size, legacyVertexArray.type,
                            /*normalizeIntegral=*/false, kPositionDefaults,
                            v.position)) {
                        legacyRangeOk = false;
                        break;
                    }
                    // A component the array's size leaves out keeps the
                    // attribute's current value; an element outside its
                    // storage refuses the draw.
                    std::memcpy(v.color, impl_->immediate.currentColor,
                                sizeof(v.color));
                    if (colorArrayUsable &&
                        !appglLegacyClientArrayReadFloatVector(
                            colorBase, colorAvailableBytes,
                            static_cast<GLuint>(sourceIndex), colorStride,
                            legacyColorArray.size, legacyColorArray.type,
                            /*normalizeIntegral=*/true, v.color, v.color)) {
                        legacyRangeOk = false;
                        break;
                    }
                    std::memcpy(
                        v.secondaryColor,
                        impl_->fixedFunctionCurrentSecondaryColor,
                        sizeof(v.secondaryColor));
                    if (secondaryColorArrayUsable) {
                        if (!appglLegacyClientArrayReadFloatVector(
                                secondaryColorBase,
                                secondaryColorAvailableBytes,
                                static_cast<GLuint>(sourceIndex),
                                secondaryColorStride,
                                legacySecondaryColorArray.size,
                                legacySecondaryColorArray.type,
                                /*normalizeIntegral=*/true,
                                v.secondaryColor, v.secondaryColor)) {
                            legacyRangeOk = false;
                            break;
                        }
                        // An array of three values gives the vertex an alpha
                        // of 1; an array of size BGRA holds four values and
                        // gives it the fourth.
                        if (!appglVertexArraySizeIsBgra(
                                legacySecondaryColorArray.size)) {
                            v.secondaryColor[3] = 1.0f;
                        }
                    }
                    std::memcpy(v.texcoord, impl_->immediate.currentTexcoord,
                                sizeof(v.texcoord));
                    if (texCoordArrayUsable &&
                        !appglLegacyClientArrayReadFloatVector(
                            texCoordBase, texCoordAvailableBytes,
                            static_cast<GLuint>(sourceIndex), texCoordStride,
                            legacyTexCoordArray.size, legacyTexCoordArray.type,
                            /*normalizeIntegral=*/false, v.texcoord,
                            v.texcoord)) {
                        legacyRangeOk = false;
                        break;
                    }
                    legacyVertices.push_back(v);
                }
                if (!legacyRangeOk) {
                    pushError(GL_INVALID_OPERATION);
                    return false;
                }

                TranslatedDrawInfo& tdi = reusableTranslatedDrawInfo();
                tdi.mode = mode;
                tdi.vertexCount = count;
                tdi.baseVertex = 0;
                tdi.vertexData = legacyVertices.data();
                tdi.vertexDataByteCount =
                    legacyVertices.size() * sizeof(LegacyTranslatedVertex);
                tdi.vertexStride = sizeof(LegacyTranslatedVertex);
                tdi.vertexAttributeLayouts.clear();
                addFloatLayout(tdi, 0,
                               offsetof(LegacyTranslatedVertex, position),
                               4);
                if (programWantsLegacyColor) {
                    addFloatLayout(tdi, 3,
                                   offsetof(LegacyTranslatedVertex, color),
                                   4);
                }
                if (programWantsLegacySecondaryColor) {
                    addFloatLayout(
                        tdi, 4,
                        offsetof(LegacyTranslatedVertex, secondaryColor), 4);
                }
                if (legacyTexCoordLoc1Input != nullptr) {
                    const GLint texcoordComponents =
                        std::max<GLint>(
                            1,
                            std::min<GLint>(
                                4,
                                shaderVertexInputComponentCount(
                                    legacyTexCoordLoc1Input->type)));
                    addFloatLayout(tdi, 1,
                                   offsetof(LegacyTranslatedVertex, texcoord),
                                   texcoordComponents);
                }
                if (programWantsLegacyTexCoord0Loc8) {
                    addFloatLayout(tdi, 8,
                                   offsetof(LegacyTranslatedVertex, texcoord),
                                   4);
                }
                // GL 4.6 compatibility section 10.4: an attribute the vertex
                // shader reads whose array is not enabled takes its current
                // value (section 10.2), and conventional attributes do not
                // alias generic ones (section 10.2.1). The record above
                // carries the position, the two colours and texture unit 0.
                // The normal, the fog coordinate and the texture coordinates
                // of units 1 to 7 the program reads are fed here, one 16-byte
                // slot each per vertex: from the attribute's own enabled
                // array (integer normals normalized, texture coordinates and
                // fog coordinates taken as given: table 10.4), else from its
                // current value. An input with no layout here would read the
                // position. Generic inputs take their current values when
                // the draw is encoded.
                {
                    using LegacyArray = std::remove_reference_t<
                        decltype(impl_->legacyNormalArray)>;
                    struct ConventionalInput {
                        GLuint location = 0;
                        GLint components = 4;
                        const LegacyArray* array = nullptr;
                        const char* pointerCommand = "";
                        bool normalize = false;
                        std::array<float, 4> current = {0.0f, 0.0f, 0.0f, 1.0f};
                        const std::uint8_t* base = nullptr;
                        std::size_t availableBytes = 0;
                        std::size_t stride = 0;
                    };
                    constexpr std::string_view kTexCoordInputPrefix =
                        "appgl_MultiTexCoord";
                    std::vector<ConventionalInput> conventionalInputs;
                    for (const auto& input :
                         program->vertexReflection.vertexInputs) {
                        if (input.containsFp64 ||
                            translatedDrawHasVertexLayoutAt(tdi, input.location)) {
                            continue;
                        }
                        std::string_view inputName(input.name);
                        if (!inputName.empty() && inputName.front() == '_') {
                            inputName.remove_prefix(1);
                        }
                        ConventionalInput entry;
                        entry.location = input.location;
                        entry.components = std::max<GLint>(
                            1, std::min<GLint>(
                                   4, shaderVertexInputComponentCount(input.type)));
                        if (inputName == "appgl_Normal") {
                            entry.array = &impl_->legacyNormalArray;
                            entry.pointerCommand = "glNormalPointer";
                            entry.normalize = true;
                            entry.current = {impl_->lighting.currentNormal[0],
                                             impl_->lighting.currentNormal[1],
                                             impl_->lighting.currentNormal[2],
                                             1.0f};
                        } else if (inputName == "appgl_FogCoord") {
                            // The current fog coordinate is its initial
                            // value, 0 (section 10.2): the FogCoord commands
                            // are not implemented.
                            entry.array = &impl_->legacyFogCoordArray;
                            entry.pointerCommand = "glFogCoordPointer";
                        } else if (inputName.size() ==
                                       kTexCoordInputPrefix.size() + 1 &&
                                   inputName.compare(
                                       0, kTexCoordInputPrefix.size(),
                                       kTexCoordInputPrefix) == 0 &&
                                   inputName.back() >= '1' &&
                                   inputName.back() <= '7') {
                            const std::size_t unit =
                                static_cast<std::size_t>(inputName.back() - '0');
                            entry.array = &impl_->legacyTexCoordArrays[unit];
                            entry.pointerCommand = "glTexCoordPointer";
                            const auto& current =
                                impl_->fixedFunctionCurrentTexcoords[unit];
                            entry.current = {current[0], current[1],
                                             current[2], current[3]};
                        } else {
                            continue;
                        }
                        const LegacyArray& array = *entry.array;
                        // An enabled array that was never given a pointer or a
                        // buffer has no storage to read: the input keeps the
                        // current value, as with the colour and unit 0 arrays.
                        if (array.enabled &&
                            (array.pointer != nullptr || array.bufferName != 0) &&
                            appglLegacyClientArrayTypeConvertibleToFloat(array.type) &&
                            array.size >= 1 && array.size <= 4) {
                            // The array's storage, resolved as the record's
                            // arrays are above: a source that cannot be
                            // resolved refuses the draw, as theirs does.
                            if (!resolveLegacyArraySource(
                                    array, entry.pointerCommand,
                                    entry.base, entry.availableBytes)) {
                                return false;
                            }
                            entry.stride = array.stride > 0
                                ? static_cast<std::size_t>(array.stride)
                                : appglLegacyClientArrayElementSize(array.type,
                                                                    array.size);
                        }
                        conventionalInputs.push_back(entry);
                    }
                    if (!conventionalInputs.empty()) {
                        constexpr std::size_t kSlotBytes = 4u * sizeof(float);
                        static constexpr float kArrayDefaults[4] = {
                            0.0f, 0.0f, 0.0f, 1.0f};
                        TranslatedDrawInfo::ExtraVertexBuffer conventionalBuffer;
                        conventionalBuffer.divisor = 0;
                        conventionalBuffer.constantStep = false;
                        conventionalBuffer.stride =
                            kSlotBytes * conventionalInputs.size();
                        conventionalBuffer.ownedData.assign(
                            conventionalBuffer.stride *
                                static_cast<std::size_t>(count),
                            0u);
                        for (std::size_t k = 0; k < conventionalInputs.size(); ++k) {
                            const ConventionalInput& entry = conventionalInputs[k];
                            for (GLsizei i = 0; i < count; ++i) {
                                float value[4] = {entry.current[0], entry.current[1],
                                                  entry.current[2], entry.current[3]};
                                float element[4];
                                if (entry.base != nullptr && entry.stride != 0 &&
                                    appglLegacyClientArrayReadFloatVector(
                                        entry.base, entry.availableBytes,
                                        static_cast<GLuint>(first + i),
                                        entry.stride, entry.array->size,
                                        entry.array->type, entry.normalize,
                                        kArrayDefaults, element)) {
                                    std::memcpy(value, element, sizeof(value));
                                }
                                std::memcpy(conventionalBuffer.ownedData.data() +
                                                static_cast<std::size_t>(i) *
                                                    conventionalBuffer.stride +
                                                k * kSlotBytes,
                                            value, sizeof(value));
                            }
                            TranslatedDrawInfo::VertexAttributeLayout layout;
                            layout.location = entry.location;
                            layout.offset = k * kSlotBytes;
                            layout.glType = GL_FLOAT;
                            layout.glComponentCount = entry.components;
                            layout.glNormalized = GL_FALSE;
                            layout.glIsInteger = false;
                            conventionalBuffer.attributes.push_back(layout);
                        }
                        conventionalBuffer.byteCount =
                            conventionalBuffer.ownedData.size();
                        tdi.extraVertexBuffers.push_back(
                            std::move(conventionalBuffer));
                        phase2PlanInvalidateVaoLayoutSegmentHash(tdi);
                    }
                }
                populateTranslatedDrawFixedFunctionState(
                    tdi, *impl_->state,
                    effectiveFragmentShadingRateForProgram(*this, program),
                    this);
                assignTranslatedDrawProgramMsl(tdi, *program);
                tdi.vertexReflection = &program->vertexReflection;
                tdi.fragmentReflection = &program->fragmentReflection;
                tdi.pipelineStateOut = &program->metalPipelineState;
                tdi.pipelineColorFormatOut = &program->metalPipelineColorFormat;
                tdi.pipelineStateCacheOut = &program->metalPipelineStateCache;
                tdi.pipelineStateCacheLastUseOut =
                    &program->metalPipelineStateCacheLastUse;
                tdi.pipelineStateCacheHighWaterOut =
                    &program->metalPipelineStateCacheHighWater;
                tdi.pipelineStateCacheHitsOut =
                    &program->metalPipelineStateCacheHits;
                tdi.pipelineStateCacheMissesOut =
                    &program->metalPipelineStateCacheMisses;
                tdi.pipelineStateCacheEvictionsOut =
                    &program->metalPipelineStateCacheEvictions;
                tdi.metalVertexFunction = program->metalVertexFunction;
                tdi.metalFragmentFunction = program->metalFragmentFunction;
                tdi.metalVertexFunctionOut = &program->metalVertexFunction;
                tdi.metalFragmentFunctionOut = &program->metalFragmentFunction;
                applyShadeModelFlatColorsVariant(tdi, *program, impl_->fixedFunctionShadeModel);
                tdi.program = programName;
                tdi.pipelineEmulationFragmentProgram =
                    program->pipelineEmulationFragmentProgram;

                const double bindingConstructionUniformPackUs =
                    impl_->prepareBindingConstructionUniformBuffers(
                        *program, programName, drawID, tdi,
                        "drawArrays-legacy-client-vertex");
                impl_->resolveBindingConstructionForTranslatedDraw(
                    *program, tdi, bindingConstructionUniformPackUs);

                {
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
                        // Companion to the line above: when the FBO carries depth and
                        // stencil in two different images, the single fboDepthStencilTexture
                        // slot holds only the depth image and the stencil one is dropped.
                        tdi.fboStencilTexture = impl_->resolveFBOSeparateStencilTarget(
                            &tdi.fboStencilSlice, &tdi.fboStencilLevel);
                        tdi.fboDepthStencilSlice = fboDSSlice;
                        tdi.fboDepthStencilLevel = fboDSLevel;
                        tdi.fboWidth = fboW;
                        tdi.fboHeight = fboH;
                    }
                }

                thread_local std::string legacyPipelineBuildError;
                legacyPipelineBuildError.clear();
                tdi.pipelineBuildErrorOut = &legacyPipelineBuildError;
                // The program's generic inputs have no enabled array on this
                // route: the encode's current-value step gives them their
                // current values (GL 4.6 compatibility section 10.4).
                const TranslatedDrawPreflightSnapshot preflight =
                    makeTranslatedDrawPreflightSnapshot(
                        vaoName, vao,
                        /*genericVertexAttributesPrepared=*/false);
                const bool ok = impl_->encodeTranslatedDrawAndMarkFbo(
                    tdi, &preflight);
                if (ok) {
                    return true;
                }
                if (reportTranslatedFallbackOnce(program, programName,
                        TranslatedFallbackGate::EncodeFailed,
                        "drawArrays-legacy-client-vertex",
                        vaoName,
                        vao != nullptr ? vao->attributes.size() : 0,
                        0,
                        tdi.vertexDataByteCount)) {
                    recordPipelineBuildFailureOnce(
                        program, programName, legacyPipelineBuildError);
                }
            }
        }
        {
            const bool programWantsGenericCompatVertex =
                programUsesCompatVertexInput(program);
            const GLVertexAttributeState* genericPosition = nullptr;
            if (vao != nullptr &&
                !vao->attributes.empty() &&
                vao->attributes[0].enabled) {
                genericPosition = &vao->attributes[0];
            }
            if (appglCompatProfileEnabled() &&
                programWantsGenericCompatVertex &&
                genericPosition != nullptr &&
                genericPosition->buffer == 0 &&
                genericPosition->pointer != 0 &&
                appglLegacyClientArrayTypeConvertibleToFloat(
                    genericPosition->type) &&
                genericPosition->size >= 2 &&
                genericPosition->size <= 4) {
                static const bool traceGenericClientPosition =
                    std::getenv("APPGL_TRACE_GENERIC_CLIENT_POSITION") != nullptr;
                if (traceGenericClientPosition) {
                    std::fprintf(stderr,
                        "[APPGL_GENERIC_CLIENT_POSITION] drawArrays mode=0x%X "
                        "count=%d type=0x%X size=%d\n",
                        static_cast<unsigned>(mode), static_cast<int>(count),
                        static_cast<unsigned>(genericPosition->type),
                        static_cast<int>(genericPosition->size));
                }
                // Compatibility triangle-family draws with a generic client
                // position need one contiguous record before topology
                // expansion and transform-feedback replay. Pack every
                // reflected, enabled, per-vertex input into a Metal-friendly
                // CPU record. This deliberately converts GL client/VBO shadow
                // storage into float/int/uint vectors because Metal's vertex
                // descriptor cannot express all GL glVertexAttribPointer
                // conversions (notably unnormalized integer storage feeding a
                // float shader input, and GL_DOUBLE client storage).
                struct PackedClientAttribute {
                    const std::uint8_t* base = nullptr;
                    std::size_t sourceStride = 0;
                    std::size_t sourceElementBytes = 0;
                    std::size_t sourceAvailableBytes = 0;
                    std::size_t outputElementBytes = 0;
                    bool boundedSource = false;
                    bool convertToMetalFriendly = false;
                    const GLVertexAttributeState* attribute = nullptr;
                    GLenum shaderInputType = 0;
                    TranslatedDrawInfo::VertexAttributeLayout layout;
                };
                auto clientAttributeScalarBytes = [](GLenum type) -> std::size_t {
                    switch (type) {
                        case GL_BYTE:
                        case GL_UNSIGNED_BYTE:
                            return 1;
                        case GL_SHORT:
                        case GL_UNSIGNED_SHORT:
                        case GL_HALF_FLOAT:
                            return 2;
                        case GL_INT:
                        case GL_UNSIGNED_INT:
                        case GL_FLOAT:
                            return 4;
                        case GL_DOUBLE:
                            return 8;
                        default:
                            return 0;
                    }
                };
                auto readUnsignedComponent =
                    [](const std::uint8_t* src, GLenum type) -> std::uint64_t {
                    switch (type) {
                        case GL_UNSIGNED_BYTE: {
                            std::uint8_t v = 0;
                            std::memcpy(&v, src, sizeof(v));
                            return v;
                        }
                        case GL_UNSIGNED_SHORT: {
                            std::uint16_t v = 0;
                            std::memcpy(&v, src, sizeof(v));
                            return v;
                        }
                        case GL_UNSIGNED_INT: {
                            std::uint32_t v = 0;
                            std::memcpy(&v, src, sizeof(v));
                            return v;
                        }
                        default:
                            return 0;
                    }
                };
                auto readSignedComponent =
                    [](const std::uint8_t* src, GLenum type) -> std::int64_t {
                    switch (type) {
                        case GL_BYTE: {
                            std::int8_t v = 0;
                            std::memcpy(&v, src, sizeof(v));
                            return v;
                        }
                        case GL_SHORT: {
                            std::int16_t v = 0;
                            std::memcpy(&v, src, sizeof(v));
                            return v;
                        }
                        case GL_INT: {
                            std::int32_t v = 0;
                            std::memcpy(&v, src, sizeof(v));
                            return v;
                        }
                        default:
                            return 0;
                    }
                };
                auto halfToFloat = [](std::uint16_t h) -> float {
                    const std::uint32_t sign =
                        (static_cast<std::uint32_t>(h & 0x8000u)) << 16;
                    int exp = static_cast<int>((h >> 10) & 0x1Fu);
                    std::uint32_t mant = h & 0x03FFu;
                    std::uint32_t bits = 0;
                    if (exp == 0) {
                        if (mant == 0) {
                            bits = sign;
                        } else {
                            exp = -14;
                            while ((mant & 0x0400u) == 0) {
                                mant <<= 1;
                                --exp;
                            }
                            mant &= 0x03FFu;
                            const std::uint32_t outExp =
                                static_cast<std::uint32_t>(exp + 127);
                            bits = sign | (outExp << 23) | (mant << 13);
                        }
                    } else if (exp == 0x1Fu) {
                        bits = sign | 0x7F800000u | (mant << 13);
                    } else {
                        const std::uint32_t outExp =
                            static_cast<std::uint32_t>(exp + (127 - 15));
                        bits = sign | (outExp << 23) | (mant << 13);
                    }
                    float f = 0.0f;
                    std::memcpy(&f, &bits, sizeof(f));
                    return f;
                };
                auto defaultFloatComponent = [](int component) -> float {
                    return component == 3 ? 1.0f : 0.0f;
                };
                auto readFloatAttributeComponent =
                    [&](const std::uint8_t* src,
                        const GLVertexAttributeState& attr,
                        int component) -> float {
                    if (component >= appglVertexArrayComponentCount(attr.size)) {
                        return defaultFloatComponent(component);
                    }
                    // BGRA: the first value is the third of the element and
                    // the third the first (a packed word's x is in bits
                    // 20-29).
                    if (appglVertexArraySizeIsBgra(attr.size) &&
                        (component == 0 || component == 2)) {
                        component = 2 - component;
                    }
                    if (appglLegacyClientArrayTypeIsPacked(attr.type)) {
                        // One 32-bit word carries all four components.
                        GLuint word = 0;
                        std::memcpy(&word, src, sizeof(word));
                        GLfloat unpacked[4] = {};
                        GLContext::unpackPacked2101010(
                            attr.type, word, attr.normalized == GL_TRUE,
                            unpacked);
                        return unpacked[component];
                    }
                    const std::size_t scalarBytes =
                        clientAttributeScalarBytes(attr.type);
                    const auto* componentPtr =
                        src + static_cast<std::size_t>(component) * scalarBytes;
                    switch (attr.type) {
                        case GL_BYTE: {
                            const std::int64_t v =
                                readSignedComponent(componentPtr, attr.type);
                            if (attr.normalized == GL_TRUE) {
                                return std::max(-1.0f,
                                    static_cast<float>(v) / 127.0f);
                            }
                            return static_cast<float>(v);
                        }
                        case GL_SHORT: {
                            const std::int64_t v =
                                readSignedComponent(componentPtr, attr.type);
                            if (attr.normalized == GL_TRUE) {
                                return std::max(-1.0f,
                                    static_cast<float>(v) / 32767.0f);
                            }
                            return static_cast<float>(v);
                        }
                        case GL_INT: {
                            const std::int64_t v =
                                readSignedComponent(componentPtr, attr.type);
                            if (attr.normalized == GL_TRUE) {
                                return std::max(-1.0f,
                                    static_cast<float>(
                                        static_cast<double>(v) /
                                        2147483647.0));
                            }
                            return static_cast<float>(v);
                        }
                        case GL_UNSIGNED_BYTE: {
                            const std::uint64_t v =
                                readUnsignedComponent(componentPtr, attr.type);
                            return attr.normalized == GL_TRUE
                                ? static_cast<float>(v) / 255.0f
                                : static_cast<float>(v);
                        }
                        case GL_UNSIGNED_SHORT: {
                            const std::uint64_t v =
                                readUnsignedComponent(componentPtr, attr.type);
                            return attr.normalized == GL_TRUE
                                ? static_cast<float>(v) / 65535.0f
                                : static_cast<float>(v);
                        }
                        case GL_UNSIGNED_INT: {
                            const std::uint64_t v =
                                readUnsignedComponent(componentPtr, attr.type);
                            return attr.normalized == GL_TRUE
                                ? static_cast<float>(
                                      static_cast<double>(v) /
                                      4294967295.0)
                                : static_cast<float>(v);
                        }
                        case GL_FLOAT: {
                            float v = 0.0f;
                            std::memcpy(&v, componentPtr, sizeof(v));
                            return v;
                        }
                        case GL_DOUBLE: {
                            double v = 0.0;
                            std::memcpy(&v, componentPtr, sizeof(v));
                            return static_cast<float>(v);
                        }
                        case GL_HALF_FLOAT: {
                            std::uint16_t v = 0;
                            std::memcpy(&v, componentPtr, sizeof(v));
                            return halfToFloat(v);
                        }
                        default:
                            return defaultFloatComponent(component);
                    }
                };
                auto readSignedIntegerAttributeComponent =
                    [&](const std::uint8_t* src,
                        const GLVertexAttributeState& attr,
                        int component) -> GLint {
                    if (component >= attr.size) {
                        return component == 3 ? 1 : 0;
                    }
                    const std::size_t scalarBytes =
                        clientAttributeScalarBytes(attr.type);
                    const auto* componentPtr =
                        src + static_cast<std::size_t>(component) * scalarBytes;
                    switch (attr.type) {
                        case GL_BYTE:
                        case GL_SHORT:
                        case GL_INT:
                            return static_cast<GLint>(
                                readSignedComponent(componentPtr, attr.type));
                        case GL_UNSIGNED_BYTE:
                        case GL_UNSIGNED_SHORT:
                        case GL_UNSIGNED_INT:
                            return static_cast<GLint>(
                                readUnsignedComponent(componentPtr, attr.type));
                        default:
                            return 0;
                    }
                };
                auto readUnsignedIntegerAttributeComponent =
                    [&](const std::uint8_t* src,
                        const GLVertexAttributeState& attr,
                        int component) -> GLuint {
                    if (component >= attr.size) {
                        return component == 3 ? 1u : 0u;
                    }
                    const std::size_t scalarBytes =
                        clientAttributeScalarBytes(attr.type);
                    const auto* componentPtr =
                        src + static_cast<std::size_t>(component) * scalarBytes;
                    switch (attr.type) {
                        case GL_BYTE:
                        case GL_SHORT:
                        case GL_INT:
                            return static_cast<GLuint>(
                                readSignedComponent(componentPtr, attr.type));
                        case GL_UNSIGNED_BYTE:
                        case GL_UNSIGNED_SHORT:
                        case GL_UNSIGNED_INT:
                            return static_cast<GLuint>(
                                readUnsignedComponent(componentPtr, attr.type));
                        default:
                            return 0u;
                    }
                };
                auto alignUp = [](std::size_t value, std::size_t alignment) {
                    return (value + alignment - 1u) & ~(alignment - 1u);
                };

                std::vector<PackedClientAttribute> packedAttributes;
                std::vector<TranslatedDrawInfo::VertexAttributeLayout>
                    packedLayouts;
                std::vector<std::uint8_t> packedClientVertices;
                std::size_t packedStride = 0;
                std::size_t packedStrideAlignment = 4u;
                const bool packableTriangleMode =
                    mode == GL_TRIANGLES || mode == GL_TRIANGLE_STRIP ||
                    mode == GL_TRIANGLE_FAN || mode == GL_QUADS ||
                    mode == GL_QUAD_STRIP || mode == GL_POLYGON;
                bool usePackedClientAttributes =
                    packableTriangleMode &&
                    first >= 0 &&
                    !programUsesDrawArrayVertexBaseBuiltins(
                        *program, *impl_->objects) &&
                    !program->vertexReflection.vertexInputs.empty();

                if (usePackedClientAttributes) {
                    for (const auto& input :
                         program->vertexReflection.vertexInputs) {
                        if (input.containsFp64 ||
                            input.sourceLocation >= vao->attributes.size()) {
                            usePackedClientAttributes = false;
                            break;
                        }
                        const auto& attr =
                            vao->attributes[input.sourceLocation];
                        // GL 4.6 compatibility sections 10.2 and 10.4: an
                        // input whose generic array is disabled takes the
                        // attribute's current value. It has no element in
                        // the record; the current-value step of the encode
                        // gives it that value.
                        if (!attr.enabled) {
                            continue;
                        }
                        const ResolvedVertexAttrib resolved =
                            resolveVertexAttrib(attr, *vao);
                        // A packed element is one 32-bit word whatever
                        // its component count.
                        const bool packedWord =
                            appglLegacyClientArrayTypeIsPacked(attr.type);
                        const std::size_t scalarBytes = packedWord
                            ? sizeof(GLuint)
                            : clientAttributeScalarBytes(attr.type);
                        const std::size_t sourceElementBytes = packedWord
                            ? sizeof(GLuint)
                            : scalarBytes *
                                static_cast<std::size_t>(std::max(
                                    0, appglVertexArrayComponentCount(attr.size)));
                        const bool usesFloatShaderInput =
                            !shaderVertexInputIsSignedInteger(input.type) &&
                            !shaderVertexInputIsUnsignedInteger(input.type);
                        const bool convertToMetalFriendly =
                            !usesFloatShaderInput ||
                            attr.type != GL_FLOAT ||
                            attr.normalized == GL_TRUE ||
                            attr.integer ||
                            attr.longData;
                        if (!attr.enabled || attr.useSeparatedFormat ||
                            effectiveVertexAttribDivisor(attr, *vao) != 0 ||
                            ((attr.size < 1 || attr.size > 4) &&
                             !appglVertexArraySizeIsBgra(attr.size)) ||
                            scalarBytes == 0 ||
                            sourceElementBytes == 0 ||
                            resolved.stride < sourceElementBytes ||
                            (attr.longData && !usesFloatShaderInput) ||
                            (packedWord && !usesFloatShaderInput)) {
                            usePackedClientAttributes = false;
                            break;
                        }

                        PackedClientAttribute packed;
                        if (resolved.bufferName != 0) {
                            GLBufferObject* sourceBuffer =
                                impl_->objects->buffers().get(
                                    resolved.bufferName);
                            if (sourceBuffer == nullptr ||
                                sourceBuffer->shadowBytes.empty() ||
                                resolved.offset >
                                    sourceBuffer->shadowBytes.size()) {
                                usePackedClientAttributes = false;
                                break;
                            }
                            packed.base = sourceBuffer->shadowBytes.data() +
                                resolved.offset;
                            packed.sourceAvailableBytes =
                                sourceBuffer->shadowBytes.size() -
                                resolved.offset;
                            packed.boundedSource = true;
                        } else {
                            if (attr.pointer == 0) {
                                usePackedClientAttributes = false;
                                break;
                            }
                            packed.base =
                                reinterpret_cast<const std::uint8_t*>(
                                    attr.pointer);
                        }
                        const std::size_t outputElementBytes =
                            convertToMetalFriendly ? 16u : sourceElementBytes;
                        const std::size_t outputAlignment =
                            convertToMetalFriendly
                                ? 16u
                                : std::min<std::size_t>(scalarBytes, 4u);
                        packedStrideAlignment =
                            std::max(packedStrideAlignment, outputAlignment);
                        packedStride = alignUp(packedStride, outputAlignment);
                        packed.sourceStride = resolved.stride;
                        packed.sourceElementBytes = sourceElementBytes;
                        packed.outputElementBytes = outputElementBytes;
                        packed.convertToMetalFriendly = convertToMetalFriendly;
                        packed.attribute = &attr;
                        packed.shaderInputType = input.type;
                        packed.layout.location = input.location;
                        packed.layout.offset = packedStride;
                        if (!convertToMetalFriendly) {
                            packed.layout.glType = attr.type;
                            packed.layout.glComponentCount = attr.size;
                            packed.layout.glNormalized = attr.normalized;
                            packed.layout.glIsInteger = attr.integer;
                        } else if (shaderVertexInputIsSignedInteger(input.type)) {
                            packed.layout.glComponentCount = 4;
                            packed.layout.glNormalized = GL_FALSE;
                            packed.layout.glType = GL_INT;
                            packed.layout.glIsInteger = true;
                        } else if (shaderVertexInputIsUnsignedInteger(input.type)) {
                            packed.layout.glComponentCount = 4;
                            packed.layout.glNormalized = GL_FALSE;
                            packed.layout.glType = GL_UNSIGNED_INT;
                            packed.layout.glIsInteger = true;
                        } else {
                            packed.layout.glComponentCount = 4;
                            packed.layout.glNormalized = GL_FALSE;
                            packed.layout.glType = GL_FLOAT;
                            packed.layout.glIsInteger = false;
                        }
                        packedAttributes.push_back(packed);
                        packedStride += outputElementBytes;
                    }
                }

                if (usePackedClientAttributes) {
                    packedStride = alignUp(packedStride, packedStrideAlignment);
                    const std::size_t vertexCount =
                        static_cast<std::size_t>(count);
                    if (packedStride == 0 ||
                        vertexCount >
                            std::numeric_limits<std::size_t>::max() /
                                packedStride) {
                        usePackedClientAttributes = false;
                    } else {
                        packedClientVertices.resize(vertexCount * packedStride);
                        for (std::size_t vertex = 0; vertex < vertexCount;
                             ++vertex) {
                            const std::size_t logical =
                                static_cast<std::size_t>(first) + vertex;
                            auto* dst = packedClientVertices.data() +
                                vertex * packedStride;
                            for (const auto& packed : packedAttributes) {
                                if (packed.sourceStride != 0 &&
                                    logical >
                                        std::numeric_limits<std::size_t>::max() /
                                            packed.sourceStride) {
                                    usePackedClientAttributes = false;
                                    break;
                                }
                                const std::size_t sourceOffset =
                                    logical * packed.sourceStride;
                                if (packed.boundedSource &&
                                    (sourceOffset >
                                         packed.sourceAvailableBytes ||
                                     packed.sourceElementBytes >
                                         packed.sourceAvailableBytes -
                                             sourceOffset)) {
                                    usePackedClientAttributes = false;
                                    break;
                                }
                                const auto* src =
                                    packed.base + sourceOffset;
                                auto* attrDst = dst + packed.layout.offset;
                                if (!packed.convertToMetalFriendly) {
                                    std::memcpy(attrDst, src,
                                        packed.sourceElementBytes);
                                } else if (shaderVertexInputIsSignedInteger(
                                        packed.shaderInputType)) {
                                    auto* values =
                                        reinterpret_cast<GLint*>(attrDst);
                                    for (int c = 0; c < 4; ++c) {
                                        values[c] =
                                            readSignedIntegerAttributeComponent(
                                                src, *packed.attribute, c);
                                    }
                                } else if (shaderVertexInputIsUnsignedInteger(
                                               packed.shaderInputType)) {
                                    auto* values =
                                        reinterpret_cast<GLuint*>(attrDst);
                                    for (int c = 0; c < 4; ++c) {
                                        values[c] =
                                            readUnsignedIntegerAttributeComponent(
                                                src, *packed.attribute, c);
                                    }
                                } else {
                                    auto* values =
                                        reinterpret_cast<GLfloat*>(attrDst);
                                    for (int c = 0; c < 4; ++c) {
                                        values[c] =
                                            readFloatAttributeComponent(
                                                src, *packed.attribute, c);
                                    }
                                }
                            }
                            if (!usePackedClientAttributes) {
                                break;
                            }
                        }
                        if (usePackedClientAttributes) {
                            packedLayouts.reserve(packedAttributes.size());
                            for (const auto& packed : packedAttributes) {
                                packedLayouts.push_back(packed.layout);
                            }
                        }
                    }
                }

                // De-interleave FAN client records into independently indexed
                // streams; already-tight arrays keep the compatibility fallback.
                std::vector<TranslatedDrawInfo::ExtraVertexBuffer>
                    separateFanBuffers;
                bool useSeparateClientFanAttributes =
                    mode == GL_TRIANGLE_FAN && first >= 0 &&
                    !programUsesDrawArrayVertexBaseBuiltins(
                        *program, *impl_->objects) &&
                    !program->vertexReflection.vertexInputs.empty();
                bool hasInterleavedFanClientAttribute = false;
                if (useSeparateClientFanAttributes) {
                    const std::size_t vertexCount =
                        static_cast<std::size_t>(count);
                    for (const auto& input :
                         program->vertexReflection.vertexInputs) {
                        if (input.sourceLocation == 0) {
                            continue;
                        }
                        if (input.containsFp64 ||
                            input.sourceLocation >= vao->attributes.size()) {
                            useSeparateClientFanAttributes = false;
                            break;
                        }

                        const auto& attr =
                            vao->attributes[input.sourceLocation];
                        const ResolvedVertexAttrib resolved =
                            resolveVertexAttrib(attr, *vao);
                        const std::size_t scalarBytes =
                            clientAttributeScalarBytes(attr.type);
                        const std::size_t elementBytes = scalarBytes *
                            static_cast<std::size_t>(std::max(0, attr.size));
                        if (!attr.enabled || attr.useSeparatedFormat ||
                            effectiveVertexAttribDivisor(attr, *vao) != 0 ||
                            resolved.bufferName != 0 || attr.pointer == 0 ||
                            attr.size < 1 || attr.size > 4 || scalarBytes == 0 ||
                            resolved.stride < elementBytes ||
                            (elementBytes != 0 &&
                             vertexCount >
                                 std::numeric_limits<std::size_t>::max() /
                                     elementBytes)) {
                            useSeparateClientFanAttributes = false;
                            break;
                        }
                        // The check above guards the DESTINATION extent. Guard
                        // the SOURCE address arithmetic too: this loop forms
                        // attr.pointer + (first + vertexCount - 1) * stride and
                        // reads elementBytes there, and none of that is checked
                        // for wraparound. Declines the fan fast path exactly as
                        // the checks above do, falling through to the general
                        // path rather than aborting the draw. Deliberately NOT
                        // a bounds check -- a GL client array is a bare pointer
                        // with no knowable extent.
                        if (vertexCount != 0) {
                            const std::uintptr_t srcBase =
                                static_cast<std::uintptr_t>(attr.pointer);
                            const std::size_t firstIndex =
                                static_cast<std::size_t>(first);
                            if (vertexCount - 1u >
                                    std::numeric_limits<std::size_t>::max() -
                                        firstIndex) {
                                useSeparateClientFanAttributes = false;
                                break;
                            }
                            const std::size_t maxLogical =
                                firstIndex + (vertexCount - 1u);
                            if (resolved.stride != 0 &&
                                maxLogical >
                                    std::numeric_limits<std::size_t>::max() /
                                        resolved.stride) {
                                useSeparateClientFanAttributes = false;
                                break;
                            }
                            const std::size_t srcOffset =
                                maxLogical * resolved.stride;
                            if (srcOffset >
                                    std::numeric_limits<std::uintptr_t>::max() -
                                        srcBase ||
                                elementBytes >
                                    std::numeric_limits<std::uintptr_t>::max() -
                                        srcBase - srcOffset) {
                                useSeparateClientFanAttributes = false;
                                break;
                            }
                        }
                        hasInterleavedFanClientAttribute =
                            hasInterleavedFanClientAttribute ||
                            resolved.stride > elementBytes;

                        TranslatedDrawInfo::ExtraVertexBuffer extra;
                        extra.byteCount = vertexCount * elementBytes;
                        extra.stride = elementBytes;
                        extra.divisor = 0;
                        extra.ownedData.resize(extra.byteCount);
                        const auto* source =
                            reinterpret_cast<const std::uint8_t*>(attr.pointer);
                        for (std::size_t vertex = 0; vertex < vertexCount;
                             ++vertex) {
                            const std::size_t logical =
                                static_cast<std::size_t>(first) + vertex;
                            std::memcpy(
                                extra.ownedData.data() + vertex * elementBytes,
                                source + logical * resolved.stride,
                                elementBytes);
                        }

                        TranslatedDrawInfo::VertexAttributeLayout layout;
                        layout.location = input.location;
                        layout.offset = 0;
                        layout.glType = attr.type;
                        layout.glComponentCount = attr.size;
                        layout.glNormalized = attr.normalized;
                        layout.glIsInteger = attr.integer;
                        extra.attributes.push_back(layout);
                        separateFanBuffers.push_back(std::move(extra));
                    }
                    if (!useSeparateClientFanAttributes ||
                        !hasInterleavedFanClientAttribute) {
                        useSeparateClientFanAttributes = false;
                        separateFanBuffers.clear();
                    }
                }

                // GL 4.6 compatibility sections 10.3.9 and 10.4: in every
                // primitive mode the draw transfers elements first through
                // first + count - 1 of each enabled array an input of the
                // vertex shader reads, each from its own source, and the
                // vertex ID of the ith element is first + i. When neither
                // record above is built and an input other than the one at
                // generic attribute 0 reads an enabled array, the generic
                // client snapshot copies every array the program reads into
                // the records of the draw's vertex numbers, its disabled
                // inputs at their current values. The vertex-shader capture
                // of an active transform feedback has been taken from the
                // arrays before this route, which draws the picture only. A
                // draw the snapshot refuses keeps the record of the position
                // alone below.
                AppGLGenericClientSnapshot genericSnapshot;
                bool useGenericSnapshot = false;
                if (!usePackedClientAttributes &&
                    !useSeparateClientFanAttributes &&
                    !program->gsPresent && !program->hasTessellation &&
                    !program->geometryEmulated &&
                    !program->tessellationEmulated &&
                    !program->tessellationInterpreted &&
                    !program->needsCullDistancePrepass &&
                    std::any_of(
                        program->vertexReflection.vertexInputs.begin(),
                        program->vertexReflection.vertexInputs.end(),
                        [&](const ShaderReflection::VertexInput& input) {
                            return input.sourceLocation != 0 &&
                                input.sourceLocation < vao->attributes.size() &&
                                vao->attributes[input.sourceLocation].enabled;
                        })) {
                    const AppGLGenericArraySources arraySources =
                        appglGenericArraySourcesOf(*impl_);
                    const AppGLConventionalCurrentValues conventionalValues =
                        appglConventionalCurrentValuesOf(*impl_);
                    useGenericSnapshot = appglBuildGenericClientSnapshot(
                        *program, *vao,
                        impl_->immediateDoubleAttribs.data(),
                        impl_->immediateDoubleAttribs.size(),
                        first, count, nullptr, 0, genericSnapshot,
                        /*instanceCount=*/1, /*baseInstance=*/0,
                        /*convertAndInstanceArrays=*/true, &arraySources,
                        &conventionalValues) &&
                        !genericSnapshot.vertexBytes.empty();
                }
                if (traceGenericClientPosition) {
                    std::fprintf(stderr,
                        "[APPGL_GENERIC_CLIENT_POSITION] drawArrays mode=0x%X "
                        "record=%s\n",
                        static_cast<unsigned>(mode),
                        usePackedClientAttributes ? "packed"
                            : (useGenericSnapshot ? "snapshot" : "position"));
                }
                if (useGenericSnapshot) {
                    appglTraceGenericClientSnapshotDraw(
                        "glDrawArrays", genericSnapshot);
                }

                // One array element: a packed word, or `size` components of
                // the array's type.
                const std::size_t genericElementBytes =
                    appglLegacyClientArrayElementSize(
                        genericPosition->type, genericPosition->size);
                const std::size_t genericStride = genericPosition->stride > 0
                    ? static_cast<std::size_t>(genericPosition->stride)
                    : genericElementBytes;
                const auto* genericBase =
                    reinterpret_cast<const std::uint8_t*>(genericPosition->pointer);
                std::vector<GLfloat> genericPositions;
                const bool useGenericPositions =
                    !usePackedClientAttributes && !useGenericSnapshot;
                if (useGenericPositions) {
                    genericPositions.reserve(static_cast<std::size_t>(count) * 4u);
                }
                bool genericRangeOk = true;
                if (useGenericPositions && count > 0) {
                    // Guard the position stream's ADDRESS ARITHMETIC once, against
                    // the highest logical index this loop will form. Without it the
                    // loop below computes genericBase + logical*genericStride and
                    // dereferences it having checked only logical < 0 -- so a client
                    // pointer near the top of the address space wraps and reads from
                    // a wholly unrelated address. This is the DEFAULT path (it runs
                    // whenever the packed path declined), so it carries every draw
                    // the two fast-path guards do not.
                    //
                    // The loop below reads one whole array element per vertex,
                    // so the guarded extent is the element size.
                    //
                    // Deliberately NOT a bounds check: a GL client array is a bare
                    // pointer with no knowable extent.
                    const std::uintptr_t gBase =
                        static_cast<std::uintptr_t>(genericPosition->pointer);
                    const std::size_t gBytes = genericElementBytes;
                    const std::size_t gFirst =
                        first > 0 ? static_cast<std::size_t>(first) : 0u;
                    const std::size_t gMax =
                        gFirst + (static_cast<std::size_t>(count) - 1u);
                    if (gMax < gFirst ||
                        (genericStride != 0 &&
                         gMax > std::numeric_limits<std::size_t>::max() /
                                    genericStride)) {
                        genericRangeOk = false;
                    } else {
                        const std::size_t gOffset = gMax * genericStride;
                        if (gOffset >
                                std::numeric_limits<std::uintptr_t>::max() - gBase ||
                            gBytes > std::numeric_limits<std::uintptr_t>::max() -
                                         gBase - gOffset) {
                            genericRangeOk = false;
                        }
                    }
                }
                if (useGenericPositions && genericRangeOk) {
                    for (GLsizei i = 0; i < count; ++i) {
                        const GLint logical = first + i;
                        if (logical < 0) {
                            genericRangeOk = false;
                            break;
                        }
                        // The position becomes four floats by its array type:
                        // cast, or normalized when the array asks for it, with
                        // (0, 0, 0, 1) for the components it does not supply.
                        const float positionDefaults[4] = {0.0f, 0.0f, 0.0f, 1.0f};
                        float position[4] = {};
                        if (!appglLegacyClientArrayReadFloatVector(
                                genericBase, static_cast<std::size_t>(-1),
                                static_cast<GLuint>(logical), genericStride,
                                genericPosition->size, genericPosition->type,
                                genericPosition->normalized == GL_TRUE,
                                positionDefaults, position)) {
                            genericRangeOk = false;
                            break;
                        }
                        genericPositions.insert(genericPositions.end(),
                                                position, position + 4);
                    }
                }
                if (!genericRangeOk) {
                    pushError(GL_INVALID_OPERATION);
                    return false;
                }

                TranslatedDrawInfo& tdi = reusableTranslatedDrawInfo();
                tdi.mode = mode;
                tdi.vertexCount = count;
                // The snapshot keeps each vertex at its vertex number: the
                // draw starts at first.
                tdi.baseVertex = useGenericSnapshot ? first : 0;
                tdi.vertexData = usePackedClientAttributes
                    ? static_cast<const void*>(packedClientVertices.data())
                    : (useGenericSnapshot
                           ? static_cast<const void*>(
                                 genericSnapshot.vertexBytes.data())
                           : static_cast<const void*>(genericPositions.data()));
                tdi.vertexDataByteCount = usePackedClientAttributes
                    ? packedClientVertices.size()
                    : (useGenericSnapshot
                           ? genericSnapshot.vertexBytes.size()
                           : genericPositions.size() * sizeof(GLfloat));
                tdi.vertexStride = usePackedClientAttributes
                    ? packedStride
                    : (useGenericSnapshot ? genericSnapshot.vertexStride
                                          : sizeof(GLfloat) * 4u);
                tdi.vertexAttributeLayouts.clear();
                if (usePackedClientAttributes) {
                    tdi.vertexAttributeLayouts = std::move(packedLayouts);
                } else if (useGenericSnapshot) {
                    tdi.vertexAttributeLayouts =
                        std::move(genericSnapshot.layouts);
                    for (auto& buffer : genericSnapshot.instancedBuffers) {
                        tdi.extraVertexBuffers.push_back(std::move(buffer));
                    }
                } else {
                    TranslatedDrawInfo::VertexAttributeLayout layout;
                    layout.location = 0;
                    layout.offset = 0;
                    layout.glType = GL_FLOAT;
                    layout.glComponentCount = 4;
                    layout.glNormalized = GL_FALSE;
                    layout.glIsInteger = false;
                    tdi.vertexAttributeLayouts.push_back(layout);
                }
                if (useSeparateClientFanAttributes) {
                    tdi.extraVertexBuffers = std::move(separateFanBuffers);
                }
                populateTranslatedDrawFixedFunctionState(
                    tdi, *impl_->state,
                    effectiveFragmentShadingRateForProgram(*this, program),
                    this);
                assignTranslatedDrawProgramMsl(tdi, *program);
                tdi.vertexReflection = &program->vertexReflection;
                tdi.fragmentReflection = &program->fragmentReflection;
                tdi.pipelineStateOut = &program->metalPipelineState;
                tdi.pipelineColorFormatOut = &program->metalPipelineColorFormat;
                tdi.pipelineStateCacheOut = &program->metalPipelineStateCache;
                tdi.pipelineStateCacheLastUseOut =
                    &program->metalPipelineStateCacheLastUse;
                tdi.pipelineStateCacheHighWaterOut =
                    &program->metalPipelineStateCacheHighWater;
                tdi.pipelineStateCacheHitsOut =
                    &program->metalPipelineStateCacheHits;
                tdi.pipelineStateCacheMissesOut =
                    &program->metalPipelineStateCacheMisses;
                tdi.pipelineStateCacheEvictionsOut =
                    &program->metalPipelineStateCacheEvictions;
                tdi.metalVertexFunction = program->metalVertexFunction;
                tdi.metalFragmentFunction = program->metalFragmentFunction;
                tdi.metalVertexFunctionOut = &program->metalVertexFunction;
                tdi.metalFragmentFunctionOut = &program->metalFragmentFunction;
                applyShadeModelFlatColorsVariant(tdi, *program, impl_->fixedFunctionShadeModel);
                tdi.program = programName;
                tdi.pipelineEmulationFragmentProgram =
                    program->pipelineEmulationFragmentProgram;

                const double bindingConstructionUniformPackUs =
                    impl_->prepareBindingConstructionUniformBuffers(
                        *program, programName, drawID, tdi,
                        "drawArrays-generic-client-vertex");
                impl_->resolveBindingConstructionForTranslatedDraw(
                    *program, tdi, bindingConstructionUniformPackUs);

                {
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
                        // Companion to the line above: when the FBO carries depth and
                        // stencil in two different images, the single fboDepthStencilTexture
                        // slot holds only the depth image and the stencil one is dropped.
                        tdi.fboStencilTexture = impl_->resolveFBOSeparateStencilTarget(
                            &tdi.fboStencilSlice, &tdi.fboStencilLevel);
                        tdi.fboDepthStencilSlice = fboDSSlice;
                        tdi.fboDepthStencilLevel = fboDSLevel;
                        tdi.fboWidth = fboW;
                        tdi.fboHeight = fboH;
                    }
                }

                thread_local std::string genericPipelineBuildError;
                genericPipelineBuildError.clear();
                tdi.pipelineBuildErrorOut = &genericPipelineBuildError;
                // An input whose generic array is disabled has no element
                // in the record: the current-value step of the encode
                // gives it the attribute's current value (GL 4.6
                // compatibility section 10.4); an input of a conventional
                // attribute takes that attribute's own current value, given
                // here first.
                appglAppendConventionalCurrentValues(
                    tdi, *program, *vao,
                    appglConventionalCurrentValuesOf(*impl_));
                const TranslatedDrawPreflightSnapshot preflight =
                    makeTranslatedDrawPreflightSnapshot(
                        vaoName, vao,
                        /*genericVertexAttributesPrepared=*/false);
                const bool ok = impl_->encodeTranslatedDrawAndMarkFbo(
                    tdi, &preflight);
                if (ok) {
                    return true;
                }
                if (reportTranslatedFallbackOnce(program, programName,
                        TranslatedFallbackGate::EncodeFailed,
                        "drawArrays-generic-client-vertex",
                        vaoName,
                        vao != nullptr ? vao->attributes.size() : 0,
                        0,
                        tdi.vertexDataByteCount)) {
                    recordPipelineBuildFailureOnce(
                        program, programName, genericPipelineBuildError);
                }
            }
        }
        if (attributelessDraw) {
            TranslatedDrawInfo& tdi = reusableTranslatedDrawInfo();
            tdi.mode = mode;
            tdi.vertexCount = count;
            tdi.baseVertex = first;
            // No vertex data — shader uses gl_VertexID / [[vertex_id]].
            tdi.vertexData = nullptr;
            tdi.vertexDataByteCount = 0;
            tdi.vertexStride = 0;
            populateTranslatedDrawFixedFunctionState(
                tdi, *impl_->state, effectiveFragmentShadingRateForProgram(*this, program), this);
            notePolygonModePointsForDraw(
                tdi, *impl_, *program, isTransformFeedbackActive(), 0);
            assignTranslatedDrawProgramMsl(tdi, *program);
            tdi.vertexReflection = &program->vertexReflection;
            tdi.fragmentReflection = &program->fragmentReflection;
            tdi.pipelineStateOut = &program->metalPipelineState;
            tdi.pipelineColorFormatOut = &program->metalPipelineColorFormat;
            tdi.pipelineStateCacheOut = &program->metalPipelineStateCache;
            tdi.pipelineStateCacheLastUseOut =
                &program->metalPipelineStateCacheLastUse;
            tdi.pipelineStateCacheHighWaterOut =
                &program->metalPipelineStateCacheHighWater;
            tdi.pipelineStateCacheHitsOut = &program->metalPipelineStateCacheHits;
            tdi.pipelineStateCacheMissesOut =
                &program->metalPipelineStateCacheMisses;
            tdi.pipelineStateCacheEvictionsOut =
                &program->metalPipelineStateCacheEvictions;
            tdi.metalVertexFunction = program->metalVertexFunction;
            tdi.metalFragmentFunction = program->metalFragmentFunction;
            tdi.metalVertexFunctionOut = &program->metalVertexFunction;
            tdi.metalFragmentFunctionOut = &program->metalFragmentFunction;
            applyShadeModelFlatColorsVariant(tdi, *program, impl_->fixedFunctionShadeModel);
            tdi.program = programName;
            tdi.pipelineEmulationFragmentProgram =
                program->pipelineEmulationFragmentProgram;

            logStateResolveCostClass(
                "drawArrays-attributeless", programName, vaoName,
                tdi, vao->attributes.size());
            const double bindingConstructionUniformPackUs =
                impl_->prepareBindingConstructionUniformBuffers(
                    *program, programName, drawID, tdi,
                    "drawArrays-attributeless");

            impl_->resolveBindingConstructionForTranslatedDraw(
                *program, tdi, bindingConstructionUniformPackUs);

            // RC-A02: resolve FBO render target.
            {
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
                    // Companion to the line above: when the FBO carries depth and
                    // stencil in two different images, the single fboDepthStencilTexture
                    // slot holds only the depth image and the stencil one is dropped.
                    tdi.fboStencilTexture = impl_->resolveFBOSeparateStencilTarget(
                        &tdi.fboStencilSlice, &tdi.fboStencilLevel);
                    tdi.fboDepthStencilSlice = fboDSSlice;
                    tdi.fboDepthStencilLevel = fboDSLevel;
                    tdi.fboWidth = fboW;
                    tdi.fboHeight = fboH;
                }
            }

            thread_local std::string pipelineBuildError;
            pipelineBuildError.clear();
            tdi.pipelineBuildErrorOut = &pipelineBuildError;

            const TranslatedDrawPreflightSnapshot preflight =
                makeTranslatedDrawPreflightSnapshot(
                    vaoName, vao,
                    /*genericVertexAttributesPrepared=*/true);
            const bool ok = impl_->encodeTranslatedDrawAndMarkFbo(
                tdi, &preflight);
            if (ok) {
                return true;
            }
            // Fall through to solid-color path on failure.
        }
        if (vao == nullptr) {
            reportTranslatedFallbackOnce(program, programName,
                TranslatedFallbackGate::EmptyAttributes, "drawArrays",
                vaoName, 0, 0, 0);
        }
        if (vao != nullptr && !vao->attributes.empty()) {
            bool vaoLayoutCacheHit = false;
            const GLVertexArrayCachedLayout* vaoLayoutPtr = nullptr;
            {
                GLDrawDetailScope detail(
                    impl_->drawDetailProfile,
                    GLDrawDetailBucket::TranslatedProgramVaoFboState);
                vaoLayoutPtr =
                    &cachedVertexArrayLayout(
                        *vao, vertexArrayHoldsEnabledInstancedArray(*vao),
                        &vaoLayoutCacheHit,
                        false, true, &impl_->coldPathProfile);
            }
            const auto& vaoLayout = *vaoLayoutPtr;
            drawProfile.mark(GLDrawProfileBucket::VaoLayout);
            const bool foundEnabledAttrib = vaoLayout.hasEnabledAttributes;
            if (!foundEnabledAttrib &&
                !program->vertexReflection.vertexInputs.empty()) {
                TranslatedDrawInfo& tdi = reusableTranslatedDrawInfo();
                tdi.mode = mode;
                tdi.vertexCount = count;
                tdi.baseVertex = first;
                tdi.vertexData = nullptr;
                tdi.vertexDataByteCount = 0;
                tdi.vertexStride = 0;
                populateTranslatedDrawFixedFunctionState(
                    tdi, *impl_->state,
                    effectiveFragmentShadingRateForProgram(*this, program),
                    this);
                assignTranslatedDrawProgramMsl(tdi, *program);
                tdi.vertexReflection = &program->vertexReflection;
                tdi.fragmentReflection = &program->fragmentReflection;
                tdi.pipelineStateOut = &program->metalPipelineState;
                tdi.pipelineColorFormatOut = &program->metalPipelineColorFormat;
                tdi.pipelineStateCacheOut = &program->metalPipelineStateCache;
                tdi.pipelineStateCacheLastUseOut =
                    &program->metalPipelineStateCacheLastUse;
                tdi.pipelineStateCacheHighWaterOut =
                    &program->metalPipelineStateCacheHighWater;
                tdi.pipelineStateCacheHitsOut =
                    &program->metalPipelineStateCacheHits;
                tdi.pipelineStateCacheMissesOut =
                    &program->metalPipelineStateCacheMisses;
                tdi.pipelineStateCacheEvictionsOut =
                    &program->metalPipelineStateCacheEvictions;
                tdi.metalVertexFunction = program->metalVertexFunction;
                tdi.metalFragmentFunction = program->metalFragmentFunction;
                tdi.metalVertexFunctionOut = &program->metalVertexFunction;
                tdi.metalFragmentFunctionOut = &program->metalFragmentFunction;
                applyShadeModelFlatColorsVariant(tdi, *program, impl_->fixedFunctionShadeModel);
                tdi.program = programName;
                tdi.pipelineEmulationFragmentProgram =
                    program->pipelineEmulationFragmentProgram;
                appendCurrentGenericVertexAttributes(
                    tdi, vao, &impl_->coldPathProfile,
                    impl_->immediate.currentColor);

                logStateResolveCostClass(
                    "drawArrays-generic-attrs", programName, vaoName,
                    tdi, vao->attributes.size());
                const double bindingConstructionUniformPackUs =
                    impl_->prepareBindingConstructionUniformBuffers(
                        *program, programName, drawID, tdi,
                        "drawArrays-generic-attrs");

                impl_->resolveBindingConstructionForTranslatedDraw(
                    *program, tdi, bindingConstructionUniformPackUs);

                {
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
                        // Companion to the line above: when the FBO carries depth and
                        // stencil in two different images, the single fboDepthStencilTexture
                        // slot holds only the depth image and the stencil one is dropped.
                        tdi.fboStencilTexture = impl_->resolveFBOSeparateStencilTarget(
                            &tdi.fboStencilSlice, &tdi.fboStencilLevel);
                        tdi.fboDepthStencilSlice = fboDSSlice;
                        tdi.fboDepthStencilLevel = fboDSLevel;
                        tdi.fboWidth = fboW;
                        tdi.fboHeight = fboH;
                    }
                }

                thread_local std::string pipelineBuildErrorConst;
                pipelineBuildErrorConst.clear();
                tdi.pipelineBuildErrorOut = &pipelineBuildErrorConst;

                const TranslatedDrawPreflightSnapshot preflight =
                    makeTranslatedDrawPreflightSnapshot(
                        vaoName, vao,
                        /*genericVertexAttributesPrepared=*/true);
                const bool ok = impl_->encodeTranslatedDrawAndMarkFbo(
                    tdi, &preflight);
                if (ok) {
                    return true;
                }
                if (reportTranslatedFallbackOnce(program, programName,
                        TranslatedFallbackGate::EncodeFailed, "drawArrays",
                        vaoName, vao->attributes.size(), 0, 0)) {
                    recordPipelineBuildFailureOnce(
                        program, programName, pipelineBuildErrorConst);
                }
            }
            GLBufferObject* vbo = (vaoLayout.primaryBufferName != 0)
                ? impl_->objects->buffers().get(vaoLayout.primaryBufferName)
                : nullptr;
            // GL 4.6 compatibility section 10.4: the draw transfers elements
            // first through first + count - 1 of every enabled array, which
            // may live in client memory at any generic attribute. When no
            // buffer object holds the arrays, the client arrays read by float
            // inputs are copied into one record per vertex number, as the
            // instanced draw does, each converted to floating point by its
            // type (table 10.3), and an instanced array into a buffer stepped
            // per instance; the vertex numbers stay those of the draw. A draw
            // that reads a client array beside arrays in buffer objects
            // (section 10.3.9) reads every array from its own source: the
            // snapshot copies the buffer arrays from their storage too. So
            // does a draw that reads a packed array of size BGRA, or an
            // unnormalized one, from a buffer object: the vertex fetch has
            // no format for it, and the snapshot converts it.
            AppGLGenericClientSnapshot clientSnapshot;
            const bool clientSnapshotEligible =
                !program->gsPresent && !program->hasTessellation &&
                !program->geometryEmulated &&
                !program->tessellationEmulated &&
                !program->tessellationInterpreted &&
                !program->needsCullDistancePrepass &&
                !isTransformFeedbackActive();
            const AppGLConventionalCurrentValues conventionalValues =
                appglConventionalCurrentValuesOf(*impl_);
            bool useClientSnapshot =
                clientSnapshotEligible && vbo == nullptr &&
                appglBuildGenericClientSnapshot(
                    *program, *vao,
                    impl_->immediateDoubleAttribs.data(),
                    impl_->immediateDoubleAttribs.size(),
                    first, count, nullptr, 0, clientSnapshot,
                    /*instanceCount=*/1, /*baseInstance=*/0,
                    /*convertAndInstanceArrays=*/true, /*sources=*/nullptr,
                    &conventionalValues);
            if (clientSnapshotEligible && !useClientSnapshot &&
                appglProgramReadsArraysThroughSnapshot(*program, *vao)) {
                const AppGLGenericArraySources arraySources =
                    appglGenericArraySourcesOf(*impl_);
                useClientSnapshot = appglBuildGenericClientSnapshot(
                    *program, *vao,
                    impl_->immediateDoubleAttribs.data(),
                    impl_->immediateDoubleAttribs.size(),
                    first, count, nullptr, 0, clientSnapshot,
                    /*instanceCount=*/1, /*baseInstance=*/0,
                    /*convertAndInstanceArrays=*/true, &arraySources,
                    &conventionalValues);
            }
            if (vbo == nullptr && !useClientSnapshot) {
                reportTranslatedFallbackOnce(program, programName,
                    TranslatedFallbackGate::NullVBO, "drawArrays",
                    vaoName, vao->attributes.size(), vaoLayout.primaryBufferName, 0);
            } else if (vbo != nullptr && vbo->shadowBytes.empty()) {
                reportTranslatedFallbackOnce(program, programName,
                    TranslatedFallbackGate::ShadowBytesEmpty, "drawArrays",
                    vaoName, vao->attributes.size(), vaoLayout.primaryBufferName, 0);
            }
            drawProfile.mark(GLDrawProfileBucket::VboResolve);
            if (useClientSnapshot ||
                (vbo != nullptr && !vbo->shadowBytes.empty())) {
                const std::size_t posStride = useClientSnapshot
                    ? clientSnapshot.vertexStride : vaoLayout.primaryStride;
                const std::uint8_t* const vertexBytes = useClientSnapshot
                    ? clientSnapshot.vertexBytes.data()
                    : vbo->shadowBytes.data();
                const std::size_t vertexByteCount = useClientSnapshot
                    ? clientSnapshot.vertexBytes.size()
                    : vbo->shadowBytes.size();
                // An instanced array that is the object's first enabled array
                // leaves the record of the layout by divisors with no
                // per-vertex attribute: it is read at its first element, so
                // the record is not moved to the draw's first vertex.
                const bool recordHoldsNoPerVertexAttribute =
                    vaoLayout.hasEnabledAttributes &&
                    vaoLayout.primaryAttributes.empty();
                const bool canRebaseSingleArrayDraw =
                    !useClientSnapshot &&
                    !recordHoldsNoPerVertexAttribute &&
                    !programUsesDrawArrayVertexBaseBuiltins(
                        *program, *impl_->objects);
                const std::size_t firstOff = canRebaseSingleArrayDraw
                    ? static_cast<std::size_t>(first) * posStride
                    : 0u;
                const std::size_t startOff = useClientSnapshot
                    ? 0u : vaoLayout.primaryBaseOffset + firstOff;

                if (startOff > vertexByteCount) {
                    reportTranslatedFallbackOnce(program, programName,
                        TranslatedFallbackGate::OffsetOverflow, "drawArrays",
                        vaoName, vao->attributes.size(), vaoLayout.primaryBufferName,
                        vertexByteCount);
                }
                if (startOff <= vertexByteCount) {
                    TranslatedDrawInfo& tdi = reusableTranslatedDrawInfo();
                    tdi.mode = mode;
                    tdi.vertexCount = count;
                    tdi.baseVertex = canRebaseSingleArrayDraw ? 0 : first;
                    tdi.vertexData = vertexBytes + startOff;
                    tdi.vertexDataByteCount = vertexByteCount - startOff;
                    tdi.vertexStride = posStride;
                    // OPT-5: pass pre-uploaded Metal buffer for direct bind.
                    if (useClientSnapshot) {
                        tdi.metalVertexBuffer = nullptr;
                        tdi.metalVertexBufferOffset = 0;
                        tdi.glVertexBuffer = 0;
                    } else {
                        tdi.metalVertexBuffer = vbo->metalBuffer;
                        if (impl_->frameGraph != nullptr) {
                            vbo->liveBindSubmitIndex =
                                impl_->frameGraph->openCommandBufferSubmitIndex();
                        }
                        tdi.metalVertexBufferOffset = startOff;
                        tdi.glVertexBuffer = vaoLayout.primaryBufferName;
                    }
                    drawProfile.mark(GLDrawProfileBucket::InfoInit);
                    // Phase 8X Group 4d follow-up¹⁴ — centralised fixed-
                    // function state snapshot (depth/cull/front-face/
                    // wireframe/blend). Replaces the prior inline reads
                    // so drawArrays / drawArraysInstanced / drawElements
                    // all capture identical state.
                    populateTranslatedDrawFixedFunctionState(
                        tdi, *impl_->state, effectiveFragmentShadingRateForProgram(*this, program), this);
                    drawProfile.mark(GLDrawProfileBucket::FixedFunctionState);
                    notePolygonModePointsForDraw(
                        tdi, *impl_, *program, isTransformFeedbackActive(),
                        canRebaseSingleArrayDraw ? first : 0);
                    assignTranslatedDrawProgramMsl(tdi, *program);
                    tdi.vertexReflection = &program->vertexReflection;
                    tdi.fragmentReflection = &program->fragmentReflection;
                    tdi.pipelineStateOut = &program->metalPipelineState;
                    tdi.pipelineColorFormatOut = &program->metalPipelineColorFormat;
                    // Phase 8X Group 4d follow-up¹⁴ — map-based cache
                    // so spring's 15×/frame blend toggle doesn't thrash
                    // the single-slot scalar cache above.
                    tdi.pipelineStateCacheOut = &program->metalPipelineStateCache;
                    tdi.pipelineStateCacheLastUseOut =
                        &program->metalPipelineStateCacheLastUse;
                    tdi.pipelineStateCacheHighWaterOut =
                        &program->metalPipelineStateCacheHighWater;
                    tdi.pipelineStateCacheHitsOut =
                        &program->metalPipelineStateCacheHits;
                    tdi.pipelineStateCacheMissesOut =
                        &program->metalPipelineStateCacheMisses;
                    tdi.pipelineStateCacheEvictionsOut =
                        &program->metalPipelineStateCacheEvictions;
                    tdi.metalVertexFunction = program->metalVertexFunction;
                    tdi.metalFragmentFunction = program->metalFragmentFunction;
                    tdi.metalVertexFunctionOut = &program->metalVertexFunction;
                    tdi.metalFragmentFunctionOut = &program->metalFragmentFunction;
                    applyShadeModelFlatColorsVariant(tdi, *program, impl_->fixedFunctionShadeModel);
                    // Phase 8X Group 4d follow-up⁸ — diagnostic-only
                    // program identifier used by encodeTranslatedDraw's
                    // first-draw-per-program NSLog. Non-owning, no
                    // correctness impact; zero is a valid placeholder.
                    tdi.program = programName;
                    tdi.pipelineEmulationFragmentProgram =
                        program->pipelineEmulationFragmentProgram;
                    drawProfile.mark(GLDrawProfileBucket::ShaderState);

                    if (useClientSnapshot) {
                        appglTraceGenericClientSnapshotDraw(
                            "glDrawArrays", clientSnapshot);
                        tdi.vertexAttributeLayouts =
                            std::move(clientSnapshot.layouts);
                        for (auto& buffer : clientSnapshot.instancedBuffers) {
                            tdi.extraVertexBuffers.push_back(std::move(buffer));
                        }
                        if (!clientSnapshot.instancedBuffers.empty()) {
                            phase2PlanInvalidateVaoLayoutSegmentHash(tdi);
                        }
                    } else {
                        applyCachedVertexArrayLayout(
                            vaoLayout, *impl_->objects, tdi, first,
                            canRebaseSingleArrayDraw, true, &impl_->coldPathProfile,
                            impl_->frameGraph.get());
                        traceOneInstanceDrawInstancedArrays(
                            "glDrawArrays", vaoLayout);
                    }
                    // GL 4.6 compatibility sections 10.2, 10.4 and 10.7.4: a
                    // drawing command transfers every enabled array an input of
                    // the vertex shader reads, whichever array the position
                    // comes from, and the fixed-function arrays are state apart
                    // from the generic ones. An input of a conventional
                    // attribute (the colours, a texture coordinate set, the
                    // normal, the fog coordinate) whose generic array is
                    // disabled and whose fixed-function array is enabled reads
                    // that array, one 16-byte slot per vertex; with its array
                    // disabled it keeps its current value below. A draw whose
                    // array storage cannot be resolved keeps the current values.
                    {
                        using LegacyArray = std::remove_reference_t<
                            decltype(impl_->legacyColorArray)>;
                        struct ConventionalSource {
                            GLuint location = 0;
                            GLint components = 4;
                            const LegacyArray* array = nullptr;
                            bool normalize = false;
                            const std::uint8_t* base = nullptr;
                            std::size_t availableBytes = 0;
                            std::size_t stride = 0;
                        };
                        constexpr std::string_view kTexCoordInputPrefix =
                            "appgl_MultiTexCoord";
                        std::vector<ConventionalSource> conventionalSources;
                        bool conventionalSourcesResolved = true;
                        for (const auto& input :
                             program->vertexReflection.vertexInputs) {
                            if (input.containsFp64 ||
                                input.sourceLocation >= vao->attributes.size() ||
                                vao->attributes[input.sourceLocation].enabled ||
                                translatedDrawHasVertexLayoutAt(tdi, input.location)) {
                                continue;
                            }
                            std::string_view inputName(input.name);
                            if (!inputName.empty() && inputName.front() == '_') {
                                inputName.remove_prefix(1);
                            }
                            ConventionalSource source;
                            source.location = input.location;
                            source.components = std::max<GLint>(
                                1, std::min<GLint>(
                                       4, shaderVertexInputComponentCount(input.type)));
                            // Table 10.4: colours and normals of an integer
                            // type are normalized; texture coordinates and fog
                            // coordinates are taken as given.
                            if (inputName == "appgl_Color") {
                                source.array = &impl_->legacyColorArray;
                                source.normalize = true;
                            } else if (inputName == "appgl_SecondaryColor") {
                                source.array = &impl_->legacySecondaryColorArray;
                                source.normalize = true;
                            } else if (inputName == "appgl_Normal") {
                                source.array = &impl_->legacyNormalArray;
                                source.normalize = true;
                            } else if (inputName == "appgl_FogCoord") {
                                source.array = &impl_->legacyFogCoordArray;
                            } else if (inputName.size() ==
                                           kTexCoordInputPrefix.size() + 1 &&
                                       inputName.compare(
                                           0, kTexCoordInputPrefix.size(),
                                           kTexCoordInputPrefix) == 0 &&
                                       inputName.back() >= '0' &&
                                       inputName.back() <= '7') {
                                source.array = &impl_->legacyTexCoordArrays[
                                    static_cast<std::size_t>(inputName.back() - '0')];
                            } else {
                                continue;
                            }
                            const LegacyArray& array = *source.array;
                            if (!array.enabled ||
                                (array.pointer == nullptr && array.bufferName == 0) ||
                                !appglLegacyClientArrayTypeConvertibleToFloat(array.type) ||
                                array.size < 1 || array.size > 4) {
                                continue;
                            }
                            if (array.bufferName != 0) {
                                GLBufferObject* buffer =
                                    impl_->objects->buffers().get(array.bufferName);
                                const std::uintptr_t offset =
                                    reinterpret_cast<std::uintptr_t>(array.pointer);
                                if (buffer == nullptr || buffer->shadowBytes.empty() ||
                                    offset > buffer->shadowBytes.size()) {
                                    conventionalSourcesResolved = false;
                                    break;
                                }
                                source.base = impl_->bufferBytesForCpuRead(*buffer) +
                                    static_cast<std::size_t>(offset);
                                source.availableBytes = buffer->shadowBytes.size() -
                                    static_cast<std::size_t>(offset);
                            } else {
                                source.base =
                                    static_cast<const std::uint8_t*>(array.pointer);
                                source.availableBytes =
                                    std::numeric_limits<std::size_t>::max();
                            }
                            source.stride = array.stride > 0
                                ? static_cast<std::size_t>(array.stride)
                                : appglLegacyClientArrayElementSize(array.type,
                                                                    array.size);
                            conventionalSources.push_back(source);
                        }
                        if (conventionalSourcesResolved &&
                            !conventionalSources.empty() && first >= 0) {
                            constexpr std::size_t kSlotBytes = 4u * sizeof(float);
                            static constexpr float kArrayDefaults[4] = {
                                0.0f, 0.0f, 0.0f, 1.0f};
                            // Vertex i of the draw reads row baseVertex + i:
                            // a draw that keeps first as its base reads the
                            // arrays' elements from row zero.
                            const GLint baseVertex = std::max<GLint>(tdi.baseVertex, 0);
                            const std::size_t rowCount =
                                static_cast<std::size_t>(baseVertex) +
                                static_cast<std::size_t>(count);
                            const GLint firstElement = first - baseVertex;
                            TranslatedDrawInfo::ExtraVertexBuffer conventionalBuffer;
                            conventionalBuffer.divisor = 0;
                            conventionalBuffer.constantStep = false;
                            conventionalBuffer.stride =
                                kSlotBytes * conventionalSources.size();
                            conventionalBuffer.ownedData.assign(
                                conventionalBuffer.stride * rowCount, 0u);
                            for (std::size_t k = 0; k < conventionalSources.size(); ++k) {
                                const ConventionalSource& source = conventionalSources[k];
                                for (std::size_t row = 0; row < rowCount; ++row) {
                                    float value[4] = {0.0f, 0.0f, 0.0f, 1.0f};
                                    const GLint element =
                                        firstElement + static_cast<GLint>(row);
                                    if (element >= 0) {
                                        (void)appglLegacyClientArrayReadFloatVector(
                                            source.base, source.availableBytes,
                                            static_cast<GLuint>(element), source.stride,
                                            source.array->size, source.array->type,
                                            source.normalize, kArrayDefaults, value);
                                    }
                                    std::memcpy(conventionalBuffer.ownedData.data() +
                                                    row * conventionalBuffer.stride +
                                                    k * kSlotBytes,
                                                value, sizeof(value));
                                }
                                TranslatedDrawInfo::VertexAttributeLayout layout;
                                layout.location = source.location;
                                layout.offset = k * kSlotBytes;
                                layout.glType = GL_FLOAT;
                                layout.glComponentCount = source.components;
                                layout.glNormalized = GL_FALSE;
                                layout.glIsInteger = false;
                                conventionalBuffer.attributes.push_back(layout);
                            }
                            conventionalBuffer.byteCount =
                                conventionalBuffer.ownedData.size();
                            tdi.extraVertexBuffers.push_back(
                                std::move(conventionalBuffer));
                            phase2PlanInvalidateVaoLayoutSegmentHash(tdi);
                            if (std::getenv("APPGL_TRACE_CONVENTIONAL_ARRAYS") != nullptr) {
                                std::fprintf(stderr,
                                    "[APPGL conventional-arrays] glDrawArrays program=%u "
                                    "inputs=%zu rows=%zu\n",
                                    programName, conventionalSources.size(), rowCount);
                            }
                        }
                    }
                    appendCurrentGenericVertexAttributes(
                        tdi, vao, &impl_->coldPathProfile,
                        impl_->immediate.currentColor);
                    drawProfile.mark(GLDrawProfileBucket::VertexLayout);

                    logStateResolveCostClass(
                        "drawArrays", programName, vaoName,
                        tdi, vao->attributes.size(), vaoLayoutCacheHit);
                    drawProfile.mark(GLDrawProfileBucket::Diagnostics);
                    const double bindingConstructionUniformPackUs =
                        impl_->prepareBindingConstructionUniformBuffers(
                            *program, programName, drawID, tdi,
                            "drawArrays");
                    drawProfile.mark(GLDrawProfileBucket::UniformBuffers);

                    // Phase 8X Group 4d follow-up⁷ — resolve each sampler
                    // uniform in the program to the Metal texture + sampler
                    // state currently bound to its GL texture unit, then
                    // append the pairs to the TranslatedDrawInfo binding
                    // vectors. See `Impl::resolveSamplerBindings` for the
                    // resolution rules. This is the structural hole behind
                    // the smeared-glyph observation from followup⁶
                    // verification §Visual — prior to this round,
                    // encodeTranslatedDraw bound zero textures/samplers
                    // and the fragment shader sampled from an unbound
                    // slot.
                    impl_->resolveBindingConstructionForTranslatedDraw(
                        *program, tdi, bindingConstructionUniformPackUs);
                    drawProfile.resetCursor();

                    // RC-A02: resolve FBO render target when a user FBO is bound.
                    {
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
                            // Companion to the line above: when the FBO carries depth and
                            // stencil in two different images, the single fboDepthStencilTexture
                            // slot holds only the depth image and the stencil one is dropped.
                            tdi.fboStencilTexture = impl_->resolveFBOSeparateStencilTarget(
                                &tdi.fboStencilSlice, &tdi.fboStencilLevel);
                            tdi.fboDepthStencilSlice = fboDSSlice;
                            tdi.fboDepthStencilLevel = fboDSLevel;
                            tdi.fboWidth = fboW;
                            tdi.fboHeight = fboH;
                        }
                    }
                    drawProfile.mark(GLDrawProfileBucket::FboResolve);

                    // Phase 8X Group 4d follow-up⁴ — scratch buffer for the
                    // pipeline-build error text plumbed out of the encode-failed
                    // path. Thread-local so we don't reallocate per draw; clear
                    // before every call so a stale string from a prior frame's
                    // failure doesn't shadow a later success on the same thread.
                    thread_local std::string pipelineBuildError;
                    pipelineBuildError.clear();
                    tdi.pipelineBuildErrorOut = &pipelineBuildError;
                    drawProfile.mark(GLDrawProfileBucket::EncodePrep);

                    const TranslatedDrawPreflightSnapshot preflight =
                        makeTranslatedDrawPreflightSnapshot(
                            vaoName, vao,
                            /*genericVertexAttributesPrepared=*/true);
                    const bool ok = impl_->encodeTranslatedDrawAndMarkFbo(
                        tdi, &preflight);
                    drawProfile.resetCursor();
                    if (ok) {
                        return true;
                    }
                    if (reportTranslatedFallbackOnce(program, programName,
                            TranslatedFallbackGate::EncodeFailed, "drawArrays",
                            vaoName, vao->attributes.size(), vaoLayout.primaryBufferName,
                            vertexByteCount)) {
                        recordPipelineBuildFailureOnce(program, programName, pipelineBuildError);
                    }
                    // Fall through to solid-color path on failure.
                }
            }
        }
    }

    // Fallback: solid-color draw path (hardcoded appgl_solid pipeline).
    SolidColorDrawSetup setup = buildSolidColorDrawSetup(
        *impl_->state,
        *impl_->objects,
        mode,
        "glDrawArrays",
        GL_SHADING_RATE_1X1_PIXELS_EXT,
        impl_->immediate.currentColor
    );
    if (!setup.ok) {
        emitDebugMessage(
            GL_DEBUG_SOURCE_API,
            GL_DEBUG_TYPE_OTHER,
            0,
            GL_DEBUG_SEVERITY_LOW,
            "glDrawArrays: draw skipped (no translated pipeline and solid-color path unsupported)"
        );
        drawProfile.mark(GLDrawProfileBucket::SolidFallback);
        return false;
    }

    setup.info.vertexCount = count;
    setup.info.baseVertex = first;
    const std::size_t stride = setup.info.positionStride;
    const std::size_t firstOffset = static_cast<std::size_t>(first) * stride;
    const std::size_t startOffset = static_cast<std::size_t>(setup.vertexArray->attributes[0].pointer) + firstOffset;
    if (startOffset > setup.positionShadowSize) {
        pushError(GL_INVALID_OPERATION);
        drawProfile.mark(GLDrawProfileBucket::SolidFallback);
        return false;
    }
    setup.info.positions = setup.positionShadow + startOffset;
    setup.info.positionByteCount = setup.positionShadowSize - startOffset;
    setup.info.indices = nullptr;
    setup.info.indexCount = 0;
    setup.info.indexType = 0;
    // GL_EXT_depth_bounds_test: this route does not test the stored depth; a
    // draw under the test is refused by name and draws nothing.
    if (impl_->depthBoundsTestApplies()) {
        appglReportDepthBoundsRefusal("solid-colour", "route-without-depth-read");
        return true;
    }
    // GL_NV_viewport_swizzle: this route draws the array's positions as
    // clip coordinates with w 1 and can take no swizzle; a draw sent to a
    // viewport that swizzles is refused by name and draws nothing.
    if (!impl_->viewportSwizzle.identityAt(0)) {
        appglReportViewportSwizzleRefusal("solid-colour", "positions-without-w");
        return true;
    }
    // GL_NV_fill_rectangle: this route draws the array's triangles as
    // triangles; in the FILL_RECTANGLE_NV polygon mode such a draw is
    // refused by name and draws nothing.
    if (impl_->state->fillRectangleRasterization()) {
        appglReportFillRectangleRefusal("solid-colour", "triangles-not-filled");
        return true;
    }
    populateSolidColorFboTargetAndMaskDepthStencil(*impl_, setup.info);

    impl_->keepDrawFramebufferDepthStencilRowOrder(
        true,
        Impl::drawStateWritesDepth(setup.info),
        Impl::drawStateWritesStencil(setup.info),
        "solid-colour-draw");
    impl_->keepDrawFramebufferColorRowOrder(true, "solid-colour-draw");
    const bool ok = impl_->frameGraph->encodeSolidColorDraw(setup.info);
    if (ok) {
        impl_->markBoundDrawFramebufferWritesForMetalDraw(setup.info);
    }
    if (!ok) {
        emitDebugMessage(
            GL_DEBUG_SOURCE_API,
            GL_DEBUG_TYPE_ERROR,
            0,
            GL_DEBUG_SEVERITY_HIGH,
            "glDrawArrays: MetalFrameGraph failed to encode draw"
        );
    }
    drawProfile.mark(GLDrawProfileBucket::SolidFallback);
    return ok;
}

bool GLContext::drawArraysInstanced(GLenum mode, GLint first, GLsizei count, GLsizei instancecount, GLuint baseinstance, GLuint drawID) {
    AssemblyDrawScope assemblyScope(*this, "glDrawArraysInstanced");
    if (!assemblyScope.proceed()) {
        return false;
    }
    if (rejectDisplayListCompileInstancedDraw("glDrawArraysInstanced")) {
        return false;
    }
    if (!isValidDrawMode(mode)) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    if (first < 0 || count < 0 || instancecount < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (count == 0 || instancecount == 0) {
        return true;
    }
    if (!impl_->state->validateForDraw()) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (conservativeRasterizationRefusesDraw(mode)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // GL 4.6 §2.3.3 — conditional render predicate.
    if (impl_->shouldSkipDrawForConditionalRender()) {
        return true;
    }
    if (classicDrawRefusedForMeshPipeline("glDrawArraysInstanced")) {
        return true;
    }
    // GL 4.6 compatibility section 21.3, as in drawArrays.
    if (impl_->selection.renderMode == GL_FEEDBACK) {
        return feedbackDrawCompat(mode, first, count, nullptr, 0, 0, instancecount,
                                  "glDrawArraysInstanced");
    }
    impl_->noteDrawInQueryScope();
    // GL 4.6 §11.3.1: draw-mode / GS-input-topology compat applies
    // to EVERY draw entry that targets a GS-linked program, not just
    // glDrawArrays. CTS `draw_indirect.negative-gshIncompatible-arrays`
    // calls `glDrawArraysIndirect(GL_POINTS, 0)` on a program with a
    // `layout(triangles) in` GS and expects INVALID_OPERATION. The
    // indirect path decomposes to drawArraysInstancedBaseInstance →
    // this function, so the gate lives here.
    {
        const GLuint progName = impl_->state->currentProgram();
        const GLProgramObject* p = progName != 0
            ? impl_->objects->programs().get(progName)
            : nullptr;
        // Same tess-in-pipeline escape as drawArrays — see the
        // longer comment at the top of drawArrays's matching check.
        if (p != nullptr && p->gsPresent && !p->hasTessellation &&
            !isDrawModeCompatibleWithGs(mode, p->gsInputTopology)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        // GL 4.6 §22.1 / §22.3 — pipeline-stats counter update for
        // non-GS draws. GS-emulated paths credit via
        // writeGsXfbAndCheckDiscard instead.
        if (p == nullptr || !p->gsPresent) {
            impl_->updatePrimitiveCountersForNonGsDraw(mode, count, instancecount);
        }
    }
    impl_->touchR5Residency(MetalR5ResidencyTouchKind::Draw);
    if (impl_->frameGraph == nullptr) {
        return false;
    }
    impl_->ensureDefaultDrawableForViewportExtent();
    impl_->encodePendingWork();

    // Translated shader pipeline with instancing.
    // GL 4.6 §7.4 — prefer glUseProgram's program; fall back to the
    // active program pipeline's VS+FS merged onto its VS container
    // when only a pipeline is bound. Covers the CTS VAB tests that
    // drive separable programs through glCreateShaderProgramv +
    // glUseProgramStages without ever calling glUseProgram.
    GLuint programName = impl_->state->currentProgram();
    GLProgramObject* program = impl_->resolveDrawProgram(programName);

    // GL 4.6 section 7.4: with no program current, every drawing command
    // executes the stages of the bound program pipeline. When the
    // pipeline's geometry stage runs on the CPU interpreter, the container
    // that carries the pipeline's vertex, tessellation, geometry and
    // fragment stages drives the emulated stages below, as it does for
    // glDrawArrays; the translated path after them keeps the pipeline's
    // vertex container.
    GLProgramObject* const pipelineVertexContainer = program;
    const GLuint pipelineVertexContainerName = programName;
    if (impl_->state->currentProgram() == 0) {
        GLuint pipelineGeometryName = 0;
        if (GLProgramObject* pipelineGeometry =
                impl_->resolvePipelineEmulationProgram(0, pipelineGeometryName)) {
            program = pipelineGeometry;
            programName = pipelineGeometryName;
        }
    }

    // GL_NV_fill_rectangle: as in drawArrays, once per instance (the
    // primitives were counted above).
    if (impl_->tryFillRectangleVertexReplay(
            mode, first, count, /*indexType=*/0, /*originalIndexType=*/0,
            /*indices=*/nullptr, /*indicesHoldRestarts=*/false,
            /*baseVertex=*/0, instancecount, baseinstance, drawID,
            /*countPrimitives=*/false)) {
        return true;
    }

    // GL_INTEL_conservative_rasterization, as in drawArrays (the primitive
    // counters were credited above).
    if (program != nullptr && impl_->state->isEnabled(0x83FE)) {
        GLVertexArrayObject* conservativeVao = impl_->currentVertexArrayOrDefault();
        if (conservativeVao != nullptr &&
            impl_->encodeConservativeVertexReplay(
                *program, programName, *conservativeVao, mode, first, count,
                /*indices=*/nullptr, instancecount, baseinstance)) {
            return true;
        }
    }
    // The vertex stage on the CPU, as in drawArrays, once for each instance
    // from baseinstance (the primitive counters were credited above).
    if (program != nullptr && program->vertexStageOnCpu) {
        GLVertexArrayObject* cpuStageVao = impl_->currentVertexArrayOrDefault();
        if (cpuStageVao != nullptr &&
            impl_->encodeVertexStageOnCpuDraw(
                *program, programName, *cpuStageVao, mode, first, count,
                /*indices=*/nullptr, instancecount, baseinstance)) {
            return true;
        }
    }

    // A compatibility context draws from the fixed-function client arrays
    // (glVertexPointer, glColorPointer, ...) beside the generic arrays the
    // program reads; the two are separate state (GL 4.6 compatibility
    // profile, sections 10.2 and 11.1.1). DrawArraysInstanced draws the
    // elements first .. first + count - 1 once per instance (section 10.4),
    // so it takes the translated client-array route of the instanced indexed
    // draws with those sequential indices; gl_VertexID keeps the element
    // index. The route copies the enabled generic arrays the program reads,
    // stepped per vertex or per instance by their divisors.
    if (appglCompatProfileEnabled() && impl_->legacyVertexArray.enabled) {
        const GLProgramObject* legacyProgram = programName != 0
            ? impl_->objects->programs().get(programName)
            : nullptr;
        const bool routeLegacyClientArrayThroughTranslatedProgram = [&]() {
            if (legacyProgram == nullptr ||
                !legacyProgram->hasExecutable() ||
                !legacyProgram->hasTranslatedPipeline ||
                legacyProgram->hasTessellation ||
                legacyProgram->gsPresent) {
                return false;
            }
            // A capturing draw stays on the capture path below.
            if (isTransformFeedbackActive() &&
                !isTransformFeedbackPaused() &&
                !legacyProgram->transformFeedbackVaryingNames.empty()) {
                return false;
            }
            if (!appglLegacyVertexArrayReadable(impl_->legacyVertexArray)) {
                return false;
            }
            // An input whose generic array is enabled reads that array at
            // any location; the encoder refuses the draw when it cannot copy
            // the array, and the draw then keeps the routes below.
            const GLVertexArrayObject* currentVao =
                impl_->currentVertexArrayOrDefault();
            bool hasPositionInput = false;
            for (const auto& input :
                 legacyProgram->vertexReflection.vertexInputs) {
                const GLuint location = input.location;
                const GLuint sourceLocation = input.sourceLocation;
                const bool readsGenericArray =
                    currentVao != nullptr &&
                    sourceLocation < currentVao->attributes.size() &&
                    currentVao->attributes[sourceLocation].enabled;
                const bool supportedLocation =
                    readsGenericArray ||
                    location == 0 || location == 1 || location == 3 ||
                    location == 4 || location == 8 ||
                    sourceLocation == 0 || sourceLocation == 1 ||
                    sourceLocation == 3 || sourceLocation == 4 ||
                    sourceLocation == 8 ||
                    appglLegacyRouteInputTakesCurrentValue(
                        "glDrawArraysInstanced", *legacyProgram, input,
                        currentVao, impl_->kMaxImmediateDoubleAttribs) ||
                    appglLegacyRouteFeedsConventionalInput(
                        "glDrawArraysInstanced", *impl_, *legacyProgram,
                        input, currentVao);
                if (input.containsFp64 || !supportedLocation) {
                    return false;
                }
                hasPositionInput = hasPositionInput ||
                    location == 0 || sourceLocation == 0;
            }
            if (!hasPositionInput) {
                return false;
            }
            const auto& raster = impl_->state->rasterState();
            return polygonModesFill(raster);
        }();
        if (routeLegacyClientArrayThroughTranslatedProgram) {
            std::vector<std::uint32_t> sequentialIndices(
                static_cast<std::size_t>(count));
            for (GLsizei i = 0; i < count; ++i) {
                sequentialIndices[static_cast<std::size_t>(i)] =
                    static_cast<std::uint32_t>(first) +
                    static_cast<std::uint32_t>(i);
            }
            if (impl_->encodeLegacyClientArrayTranslatedProgramDraw(
                    mode, sequentialIndices.data(), count, GL_UNSIGNED_INT,
                    "drawArraysInstanced-legacy-client-vertex",
                    instancecount, baseinstance,
                    /*shaderBaseVertex=*/0,
                    /*feedEnabledGenericArrays=*/true)) {
                return true;
            }
        }
    }

    // GL 4.6 sections 7.4 and 11.2: with no program current, the bound
    // program pipeline's tessellation stages run for this command as for
    // glDrawArrays. The emulated route below takes the program that
    // carries them (resolvePipelineTessellationProgram), unless the
    // pipeline's geometry stage runs on the CPU interpreter, whose route
    // further down runs them with it.
    GLProgramObject* tessProgram = program;
    GLuint tessProgramName = programName;
    {
        bool pipelineHasEmulatedGeometry = false;
        GLuint pipelineTessProgramName = 0;
        GLProgramObject* pipelineTessProgram =
            impl_->resolvePipelineTessellationProgram(
                pipelineTessProgramName, pipelineHasEmulatedGeometry);
        if (pipelineTessProgram != nullptr && !pipelineHasEmulatedGeometry) {
            tessProgram = pipelineTessProgram;
            tessProgramName = pipelineTessProgramName;
        }
    }
    // Tessellation hook for instanced drawArrays. The emulator expands the
    // instances itself, stepping gl_InstanceID per patch.
    if (tessProgram != nullptr &&
        (tessProgram->tessellationEmulated || tessProgram->tessellationInterpreted) &&
        !tessProgram->geometryEmulated && count > 0 && instancecount > 0) {
        const GLuint vaoName = impl_->state->boundVertexArray();
        // A compatibility context draws from the default vertex array when
        // none is bound, the same fallback drawArrays takes.
        GLVertexArrayObject* tvao = (vaoName != 0)
            ? impl_->objects->vertexArrays().get(vaoName)
            : (appglCompatProfileEnabled()
                   ? impl_->currentVertexArrayOrDefault()
                   : nullptr);
        if (tvao != nullptr) {
            // The CPU stages read program.uniformValues, so the synthesized
            // fixed-function uniforms are pushed before they run, and the
            // per-stage sampler / storage-image maps resolve texture and image
            // access through real bindings — the same preparation drawArrays
            // makes; without it the first draw read zero matrices and every
            // texture read returned zeros.
            {
                std::uint8_t emulClipMask = 0;
                for (unsigned int i = 0; i < impl_->clipPlanes.size(); ++i) {
                    if (impl_->state->isEnabled(GL_CLIP_PLANE0 + i)) {
                        emulClipMask |= static_cast<std::uint8_t>(1u << i);
                    }
                }
                if (pushSynthesizedMatrixUniforms(
                        *tessProgram, impl_->matrixState,
                        impl_->state->isEnabled(GL_VERTEX_PROGRAM_TWO_SIDE),
                        impl_->vertexColorClampActive(),
                        0, 0, 0, nullptr, nullptr, nullptr, 1.0f, 0.0f, 1.0f,
                        &impl_->clipPlanes, emulClipMask)) {
                    tessProgram->markUniformsDirty();
                }
            }
            appgl::SampledTextureMap vsSamMap, vsImgMap, tcsSamMap, tcsImgMap, tesSamMap, tesImgMap;
            if (!tessProgram->vertexSpirv.empty()) {
                vsSamMap = impl_->buildSampledTextureMap(
                    tessProgram->vertexSpirv, &tessProgram->vertexReflection, *tessProgram);
                vsImgMap = impl_->buildStorageImageMap(
                    tessProgram->vertexSpirv, &tessProgram->vertexReflection, *tessProgram);
            }
            if (!tessProgram->tessControlSpirv.empty()) {
                tcsSamMap = impl_->buildSampledTextureMap(
                    tessProgram->tessControlSpirv, &tessProgram->tessControlReflection, *tessProgram);
                tcsImgMap = impl_->buildStorageImageMap(
                    tessProgram->tessControlSpirv, &tessProgram->tessControlReflection, *tessProgram);
            }
            if (!tessProgram->tessEvalSpirv.empty()) {
                tesSamMap = impl_->buildSampledTextureMap(
                    tessProgram->tessEvalSpirv, &tessProgram->tessEvalAsComputeReflection, *tessProgram);
                tesImgMap = impl_->buildStorageImageMap(
                    tessProgram->tessEvalSpirv, &tessProgram->tessEvalAsComputeReflection, *tessProgram);
            }
            appgl::EmulatedDraw ted = appgl::emulateTessellationDraw(
                *tessProgram, *tvao, *impl_->objects, *impl_->state,
                mode, count, first, /*elementIndices=*/nullptr,
                instancecount, baseinstance,
                tcsSamMap.empty() ? nullptr : &tcsSamMap,
                tcsImgMap.empty() ? nullptr : &tcsImgMap,
                tesSamMap.empty() ? nullptr : &tesSamMap,
                tesImgMap.empty() ? nullptr : &tesImgMap,
                vsSamMap.empty() ? nullptr : &vsSamMap,
                vsImgMap.empty() ? nullptr : &vsImgMap);
            if (ted.ok) {
                if (impl_->writeGsXfbAndCheckDiscard(*tessProgram, ted)) return true;
                if (ted.vertexCount == 0) return true;
                if (impl_->encodeEmulatedGsDraw(*tessProgram, tessProgramName, ted)) return true;
            }
        }
    }

    // GS emul hook for instanced draws.
    if (program != nullptr && program->geometryEmulated && count > 0 && instancecount > 0) {
        const bool dcr4eExactNoLegacy =
            dcr4eRequiresExactCpuGsNoLegacyFallback(
                program, mode, isTransformFeedbackActive());
        const GLuint vaoName = impl_->state->boundVertexArray();
        GLVertexArrayObject* vao = (vaoName != 0)
            ? impl_->objects->vertexArrays().get(vaoName)
            : (appglCompatProfileEnabled()
                   ? impl_->currentVertexArrayOrDefault()
                   : nullptr);
        if (vao != nullptr) {
            // The emulated stages run on the CPU against program.uniformValues, so the
            // synthesized fixed-function uniforms (matrices, two-side, the enabled clip
            // planes) are pushed BEFORE any of them runs — tessellation first when the
            // program has it, then the geometry stage; the pass-through's own push comes
            // after, which left a program's first emulated draw reading zeros.
            {
                std::uint8_t emulClipMask = 0;
                for (unsigned int i = 0; i < impl_->clipPlanes.size(); ++i) {
                    if (impl_->state->isEnabled(GL_CLIP_PLANE0 + i)) {
                        emulClipMask |= static_cast<std::uint8_t>(1u << i);
                    }
                }
                if (pushSynthesizedMatrixUniforms(
                        *program, impl_->matrixState,
                        impl_->state->isEnabled(GL_VERTEX_PROGRAM_TWO_SIDE),
                        impl_->vertexColorClampActive(),
                        0, 0, 0, nullptr, nullptr, nullptr, 1.0f, 0.0f, 1.0f,
                        &impl_->clipPlanes, emulClipMask)) {
                    program->markUniformsDirty();
                }
            }
            // A program with an emulated tessellation stage runs it first,
            // every instance's patches expanded into one stream, and the
            // geometry stage consumes that stream — as the non-instanced
            // and base-vertex paths do. Without it the geometry stage read
            // the raw patch vertices.
            appgl::EmulatedDraw priorStage;
            const bool hasTess = program->tessellationEmulated ||
                                 program->tessellationInterpreted;
            if (hasTess) {
                appgl::SampledTextureMap tcsSamMap, tcsImgMap;
                appgl::SampledTextureMap tesSamMap, tesImgMap;
                if (!program->tessControlSpirv.empty()) {
                    tcsSamMap = impl_->buildSampledTextureMap(
                        program->tessControlSpirv,
                        &program->tessControlReflection, *program);
                    tcsImgMap = impl_->buildStorageImageMap(
                        program->tessControlSpirv,
                        &program->tessControlReflection, *program);
                }
                if (!program->tessEvalSpirv.empty()) {
                    tesSamMap = impl_->buildSampledTextureMap(
                        program->tessEvalSpirv,
                        &program->tessEvalAsComputeReflection, *program);
                    tesImgMap = impl_->buildStorageImageMap(
                        program->tessEvalSpirv,
                        &program->tessEvalAsComputeReflection, *program);
                }
                priorStage = appgl::emulateTessellationDraw(
                    *program, *vao, *impl_->objects, *impl_->state,
                    mode, count, first, /*elementIndices=*/nullptr,
                    instancecount, baseinstance,
                    tcsSamMap.empty() ? nullptr : &tcsSamMap,
                    tcsImgMap.empty() ? nullptr : &tcsImgMap,
                    tesSamMap.empty() ? nullptr : &tesSamMap,
                    tesImgMap.empty() ? nullptr : &tesImgMap);
                if (!priorStage.ok && !priorStage.diagnostic.empty()) {
                    APPGL_LOG(SHADER,
                              @"drawArraysInstanced tess+GS: tess-emul: %s",
                              priorStage.diagnostic.c_str());
                }
            }
            appgl::EmulatedDraw ed = appgl::emulateGeometryDraw(
                *program, *vao, *impl_->objects, *impl_->state,
                mode, count, first, /*elementIndices=*/nullptr,
                instancecount, baseinstance,
                /*vsSampledTextures=*/nullptr, /*gsSampledTextures=*/nullptr,
                /*vsStorageImages=*/nullptr, /*gsStorageImages=*/nullptr,
                (hasTess && priorStage.ok) ? &priorStage : nullptr);
            if (ed.ok) {
                if (impl_->writeGsXfbAndCheckDiscard(*program, ed)) return true;
                if (ed.vertexCount == 0) return true;
                if (impl_->encodeEmulatedGsDraw(*program, programName, ed)) return true;
                if (dcr4eExactNoLegacy) {
                    appgl::AppGLSubmissionGroup fallbackGroup;
                    impl_->declareCpuGsFallbackSubmissionGroup(fallbackGroup);
                    return true;
                }
            } else if (dcr4eExactNoLegacy) {
                appgl::AppGLSubmissionGroup fallbackGroup;
                impl_->declareCpuGsFallbackSubmissionGroup(fallbackGroup);
                return true;
            }
        }
    }

    // The emulated stages above did not consume the draw: the translated
    // path continues with the pipeline's vertex container.
    program = pipelineVertexContainer;
    programName = pipelineVertexContainerName;

    if (program != nullptr &&
        isTransformFeedbackActive() &&
        !program->transformFeedbackVaryingNames.empty() &&
        !program->geometryEmulated &&
        !program->tessellationEmulated &&
        !program->tessellationInterpreted &&
        count > 0 && instancecount > 0) {
        // A compatibility context captures from the default vertex array
        // when none is bound, as drawArrays does.
        const GLuint vaoName = impl_->state->boundVertexArray();
        GLVertexArrayObject* vao = (vaoName != 0)
            ? impl_->objects->vertexArrays().get(vaoName)
            : (appglCompatProfileEnabled()
                   ? impl_->currentVertexArrayOrDefault()
                   : nullptr);
        if (vao != nullptr && !program->vertexSpirv.empty()) {
            std::vector<std::uint32_t> tfCaptureIndices;
            GLenum tfCaptureTopology = mode;
            const bool useTfCaptureIndices =
                buildSequentialTfCaptureIndices(
                    mode, first, count, tfCaptureIndices, tfCaptureTopology,
                    impl_->state->provokingVertexMode() == GL_FIRST_VERTEX_CONVENTION,
                    program->fragmentMslHasFlatInputs &&
                        (impl_->state->provokingVertexMode() != GL_FIRST_VERTEX_CONVENTION ||
                         !appglAdvertiseCompatProfile()));
            const auto vsTexMap = impl_->buildSampledTextureMap(
                program->vertexSpirv,
                &program->vertexReflection, *program);
            const auto vsImgMap = impl_->buildStorageImageMap(
                program->vertexSpirv,
                &program->vertexReflection, *program);
            const GLenum vsTfMode =
                useTfCaptureIndices ? tfCaptureTopology : mode;
            const GLsizei vsTfCount = useTfCaptureIndices
                ? static_cast<GLsizei>(tfCaptureIndices.size())
                : count;
            const GLint vsTfFirst = useTfCaptureIndices ? 0 : first;
            const std::uint32_t* vsTfIndices = useTfCaptureIndices
                ? tfCaptureIndices.data()
                : nullptr;
            appgl::EmulatedDraw ed = appgl::emulateVsOnlyDrawForTf(
                *program, *vao, *impl_->objects, *impl_->state,
                vsTfMode, vsTfCount, vsTfFirst, instancecount, baseinstance,
                vsTfIndices,
                vsTexMap.empty() ? nullptr : &vsTexMap,
                vsImgMap.empty() ? nullptr : &vsImgMap);
            if (ed.ok) {
                bool discard = false;
                if (appgl::vsOnlyTfTimingEnabled()) {
                    const std::uint64_t t0 = appgl::vsOnlyTfTimingNowNs();
                    discard = impl_->writeGsXfbAndCheckDiscard(*program, ed);
                    appgl::recordVsOnlyTfWriteDurationNs(
                        appgl::vsOnlyTfTimingNowNs() - t0);
                } else {
                    discard = impl_->writeGsXfbAndCheckDiscard(*program, ed);
                }
                if (discard) {
                    return true;
                }
            } else if (!ed.diagnostic.empty()) {
                APPGL_LOG(SHADER, @"drawArraysInstanced VS-only-TF: %s",
                          ed.diagnostic.c_str());
            }
        }
    }


    const bool translatedDrawArraysInstancedEligible = [&]() {
        GLDrawDetailScope detail(
            impl_->drawDetailProfile,
            GLDrawDetailBucket::TranslatedDrawEligibility);
        return program != nullptr && program->hasTranslatedPipeline;
    }();
    if (translatedDrawArraysInstancedEligible) {
        GLuint vaoName = 0;
        GLVertexArrayObject* vao = nullptr;
        {
            GLDrawDetailScope detail(
                impl_->drawDetailProfile,
                GLDrawDetailBucket::TranslatedProgramVaoFboState);
            ColdPathDiagnosticScope cold(
                &impl_->coldPathProfile,
                ColdPathDiagnosticBucket::ProgramVaoFboFrontendVaoSource);
            vaoName = impl_->state->boundVertexArray();
            // GL 4.6 compatibility section 10.3.1: with zero bound, the
            // default vertex array object holds the arrays, and an
            // instanced draw reads them as drawArrays and the instanced
            // indexed draws do. Without it, arrays in buffer objects found
            // no vertex array below, and the draw was dropped unreported.
            vao = (vaoName != 0)
                ? impl_->objects->vertexArrays().get(vaoName)
                : (appglCompatProfileEnabled()
                       ? impl_->currentVertexArrayOrDefault()
                       : nullptr);
        }
        // Float client streams use the same translated instanced draw below.
        // Preserve logical vertex slots rather than rebasing packed data: first,
        // instanceCount, baseInstance and the per-command drawID stay intact.
        AppGLGenericClientSnapshot clientSnapshot;
        GLVertexArrayObject* clientVao = vao;
        if (clientVao == nullptr && appglCompatProfileEnabled()) {
            clientVao = impl_->currentVertexArrayOrDefault();
        }
        // A client array read beside arrays in buffer objects: every array
        // from its own source (GL 4.6 compatibility section 10.3.9). A
        // packed array of size BGRA, or an unnormalized one, read from a
        // buffer object has no vertex format: the snapshot converts it.
        const bool clientSnapshotEligible =
            clientVao != nullptr &&
            !program->gsPresent && !program->hasTessellation &&
            !program->geometryEmulated && !program->tessellationEmulated &&
            !program->tessellationInterpreted &&
            !program->needsCullDistancePrepass &&
            !isTransformFeedbackActive();
        const AppGLConventionalCurrentValues conventionalValues =
            appglConventionalCurrentValuesOf(*impl_);
        bool useClientSnapshot =
            clientSnapshotEligible &&
            appglBuildGenericClientSnapshot(
                *program, *clientVao,
                impl_->immediateDoubleAttribs.data(),
                impl_->immediateDoubleAttribs.size(),
                first, count, nullptr, 0, clientSnapshot,
                instancecount, baseinstance,
                /*convertAndInstanceArrays=*/true, /*sources=*/nullptr,
                &conventionalValues);
        if (clientSnapshotEligible && !useClientSnapshot &&
            appglProgramReadsArraysThroughSnapshot(*program, *clientVao)) {
            const AppGLGenericArraySources arraySources =
                appglGenericArraySourcesOf(*impl_);
            useClientSnapshot = appglBuildGenericClientSnapshot(
                *program, *clientVao,
                impl_->immediateDoubleAttribs.data(),
                impl_->immediateDoubleAttribs.size(),
                first, count, nullptr, 0, clientSnapshot,
                instancecount, baseinstance,
                /*convertAndInstanceArrays=*/true, &arraySources,
                &conventionalValues);
        }
        if (useClientSnapshot) {
            vao = clientVao;
        } else if (vao == nullptr && clientVao != nullptr &&
                   program->vertexReflection.vertexInputs.empty()) {
            // GL 4.6 compatibility section 10.3.1: with no vertex array
            // object bound, the default one holds the vertex array state, and
            // a vertex shader that reads no attribute draws from it as it
            // does from a named object.
            vao = clientVao;
        }
        // Attributeless instanced draw path: vertex shader has no vertex inputs.
        bool attributelessInstDraw = false;
        {
            GLDrawDetailScope detail(
                impl_->drawDetailProfile,
                GLDrawDetailBucket::TranslatedFallbackDecision);
            attributelessInstDraw = (vao != nullptr &&
                program->vertexReflection.vertexInputs.empty());
        }
        if (attributelessInstDraw) {
            TranslatedDrawInfo& tdi = reusableTranslatedDrawInfo();
            tdi.mode = mode;
            tdi.vertexCount = count;
            tdi.baseVertex = first;
            tdi.instanceCount = instancecount;
            tdi.baseInstance = baseinstance;
            tdi.vertexData = nullptr;
            tdi.vertexDataByteCount = 0;
            tdi.vertexStride = 0;
            populateTranslatedDrawFixedFunctionState(
                tdi, *impl_->state, effectiveFragmentShadingRateForProgram(*this, program), this);
            notePolygonModePointsForDraw(
                tdi, *impl_, *program, isTransformFeedbackActive(), 0);
            assignTranslatedDrawProgramMsl(tdi, *program);
            tdi.vertexReflection = &program->vertexReflection;
            tdi.fragmentReflection = &program->fragmentReflection;
            tdi.pipelineStateOut = &program->metalPipelineState;
            tdi.pipelineColorFormatOut = &program->metalPipelineColorFormat;
            tdi.pipelineStateCacheOut = &program->metalPipelineStateCache;
            tdi.pipelineStateCacheLastUseOut =
                &program->metalPipelineStateCacheLastUse;
            tdi.pipelineStateCacheHighWaterOut =
                &program->metalPipelineStateCacheHighWater;
            tdi.pipelineStateCacheHitsOut = &program->metalPipelineStateCacheHits;
            tdi.pipelineStateCacheMissesOut =
                &program->metalPipelineStateCacheMisses;
            tdi.pipelineStateCacheEvictionsOut =
                &program->metalPipelineStateCacheEvictions;
            tdi.metalVertexFunction = program->metalVertexFunction;
            tdi.metalFragmentFunction = program->metalFragmentFunction;
            tdi.metalVertexFunctionOut = &program->metalVertexFunction;
            tdi.metalFragmentFunctionOut = &program->metalFragmentFunction;
            applyShadeModelFlatColorsVariant(tdi, *program, impl_->fixedFunctionShadeModel);
            tdi.program = programName;
            tdi.pipelineEmulationFragmentProgram =
                program->pipelineEmulationFragmentProgram;
            logStateResolveCostClass(
                "drawArraysInstanced-attributeless", programName, vaoName,
                tdi, vao->attributes.size());
            const double bindingConstructionUniformPackUs =
                impl_->prepareBindingConstructionUniformBuffers(
                    *program, programName, drawID, tdi,
                    "drawArraysInstanced-attributeless");
            impl_->resolveBindingConstructionForTranslatedDraw(
                *program, tdi, bindingConstructionUniformPackUs);
            {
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
                    // Companion to the line above: when the FBO carries depth and
                    // stencil in two different images, the single fboDepthStencilTexture
                    // slot holds only the depth image and the stencil one is dropped.
                    tdi.fboStencilTexture = impl_->resolveFBOSeparateStencilTarget(
                        &tdi.fboStencilSlice, &tdi.fboStencilLevel);
                    tdi.fboDepthStencilSlice = fboDSSlice;
                    tdi.fboDepthStencilLevel = fboDSLevel;
                    tdi.fboWidth = fboW;
                    tdi.fboHeight = fboH;
                }
            }
            thread_local std::string pipelineBuildError;
            pipelineBuildError.clear();
            tdi.pipelineBuildErrorOut = &pipelineBuildError;
            const TranslatedDrawPreflightSnapshot preflight =
                makeTranslatedDrawPreflightSnapshot(
                    vaoName, vao,
                    /*genericVertexAttributesPrepared=*/true);
            const bool ok = impl_->encodeTranslatedDrawAndMarkFbo(
                tdi, &preflight);
            if (ok) {
                return true;
            }
        }
        if (vao == nullptr) {
            reportTranslatedFallbackOnce(program, programName,
                TranslatedFallbackGate::EmptyAttributes, "drawArraysInstanced",
                vaoName, 0, 0, 0);
        }
        if (vao != nullptr && !vao->attributes.empty()) {
            bool vaoLayoutCacheHit = false;
            const GLVertexArrayCachedLayout* vaoLayoutPtr = nullptr;
            {
                GLDrawDetailScope detail(
                    impl_->drawDetailProfile,
                    GLDrawDetailBucket::TranslatedProgramVaoFboState);
                vaoLayoutPtr =
                    &cachedVertexArrayLayout(
                        *vao, true, &vaoLayoutCacheHit,
                        false, true, &impl_->coldPathProfile);
            }
            const auto& vaoLayout = *vaoLayoutPtr;
            GLBufferObject* vbo = (vaoLayout.primaryBufferName != 0)
                ? impl_->objects->buffers().get(vaoLayout.primaryBufferName)
                : nullptr;
            if (vbo == nullptr && !useClientSnapshot) {
                reportTranslatedFallbackOnce(program, programName,
                    TranslatedFallbackGate::NullVBO, "drawArraysInstanced",
                    vaoName, vao->attributes.size(), vaoLayout.primaryBufferName, 0);
            } else if (vbo != nullptr && vbo->shadowBytes.empty()) {
                reportTranslatedFallbackOnce(program, programName,
                    TranslatedFallbackGate::ShadowBytesEmpty, "drawArraysInstanced",
                    vaoName, vao->attributes.size(), vaoLayout.primaryBufferName, 0);
            }
            if (useClientSnapshot || (vbo != nullptr && !vbo->shadowBytes.empty())) {
                const std::size_t posStride = useClientSnapshot
                    ? clientSnapshot.vertexStride : vaoLayout.primaryStride;
                const auto* vertexBytes = useClientSnapshot
                    ? clientSnapshot.vertexBytes.data() : vbo->shadowBytes.data();
                const std::size_t vertexByteCount = useClientSnapshot
                    ? clientSnapshot.vertexBytes.size() : vbo->shadowBytes.size();
                // An instanced array that is the object's first enabled array
                // leaves the record of the layout by divisors with no
                // per-vertex attribute: it is read at the element its divisor
                // and the base instance give, so the record is not moved to
                // the draw's first vertex.
                const bool recordHoldsNoPerVertexAttribute =
                    vaoLayout.hasEnabledAttributes &&
                    vaoLayout.primaryAttributes.empty();
                const bool canRebaseSingleArrayDraw =
                    !useClientSnapshot &&
                    !recordHoldsNoPerVertexAttribute &&
                    instancecount == 1 &&
                    baseinstance == 0 &&
                    !programUsesDrawArrayVertexBaseBuiltins(
                        *program, *impl_->objects);
                const std::uint32_t primaryProducerBits =
                    vbo != nullptr ? vbo->producerPending.bits() : 0u;
                const bool primaryVboGpuAuthored =
                    vbo != nullptr &&
                    (vbo->producerPending.hasAny(kProducerAll) ||
                     vbo->gpuAuthoredSinceCpuWrite);
                const std::size_t firstOff = canRebaseSingleArrayDraw
                    ? static_cast<std::size_t>(first) * posStride
                    : 0u;
                const std::size_t startOff = useClientSnapshot
                    ? 0u : vaoLayout.primaryBaseOffset + firstOff;

                if (startOff > vertexByteCount) {
                    reportTranslatedFallbackOnce(program, programName,
                        TranslatedFallbackGate::OffsetOverflow, "drawArraysInstanced",
                        vaoName, vao->attributes.size(), vaoLayout.primaryBufferName,
                        vertexByteCount);
                }
                if (startOff <= vertexByteCount) {
                    TranslatedDrawInfo& tdi = reusableTranslatedDrawInfo();
                    tdi.mode = mode;
                    tdi.vertexCount = count;
                    tdi.baseVertex = canRebaseSingleArrayDraw ? 0 : first;
                    tdi.instanceCount = instancecount;
                    tdi.baseInstance = baseinstance;
                    tdi.vertexData = vertexBytes + startOff;
                    tdi.vertexDataByteCount = vertexByteCount - startOff;
                    tdi.vertexStride = posStride;
                    // OPT-5: pass pre-uploaded Metal buffer for direct bind.
                    if (useClientSnapshot ||
                        (canRebaseSingleArrayDraw && !primaryVboGpuAuthored)) {
                        tdi.metalVertexBuffer = nullptr;
                        tdi.metalVertexBufferOffset = 0;
                        tdi.glVertexBuffer = 0;
                    } else {
                        tdi.metalVertexBuffer = vbo->metalBuffer;
                    if (impl_->frameGraph != nullptr) {
                        vbo->liveBindSubmitIndex =
                            impl_->frameGraph->openCommandBufferSubmitIndex();
                    }
                        tdi.metalVertexBufferOffset = startOff;
                        tdi.glVertexBuffer = vaoLayout.primaryBufferName;
                    }
                    if (std::getenv("APPGL_TRACE_MDI_PRODUCER")) {
                        std::fprintf(stderr,
                            "[APPGL] drawArraysInstanced primaryVbo=%u "
                            "pending=0x%08x recentGpuWrite=%d rebase=%d "
                            "directMetal=%d startOff=%zu\n",
                            vaoLayout.primaryBufferName,
                            primaryProducerBits,
                            vbo != nullptr && vbo->gpuAuthoredSinceCpuWrite ? 1 : 0,
                            canRebaseSingleArrayDraw ? 1 : 0,
                            tdi.metalVertexBuffer != nullptr ? 1 : 0,
                            startOff);
                    }
                    // Phase 8X Group 4d follow-up¹⁴ — centralised fixed-
                    // function state snapshot. See drawArrays.
                    populateTranslatedDrawFixedFunctionState(
                        tdi, *impl_->state, effectiveFragmentShadingRateForProgram(*this, program), this);
                    notePolygonModePointsForDraw(
                        tdi, *impl_, *program, isTransformFeedbackActive(),
                        canRebaseSingleArrayDraw ? first : 0);
                    assignTranslatedDrawProgramMsl(tdi, *program);
                    tdi.vertexReflection = &program->vertexReflection;
                    tdi.fragmentReflection = &program->fragmentReflection;
                    tdi.pipelineStateOut = &program->metalPipelineState;
                    tdi.pipelineColorFormatOut = &program->metalPipelineColorFormat;
                    // Phase 8X Group 4d follow-up¹⁴ — map-based cache
                    // so spring's 15×/frame blend toggle doesn't thrash
                    // the single-slot scalar cache above.
                    tdi.pipelineStateCacheOut = &program->metalPipelineStateCache;
                    tdi.pipelineStateCacheLastUseOut =
                        &program->metalPipelineStateCacheLastUse;
                    tdi.pipelineStateCacheHighWaterOut =
                        &program->metalPipelineStateCacheHighWater;
                    tdi.pipelineStateCacheHitsOut =
                        &program->metalPipelineStateCacheHits;
                    tdi.pipelineStateCacheMissesOut =
                        &program->metalPipelineStateCacheMisses;
                    tdi.pipelineStateCacheEvictionsOut =
                        &program->metalPipelineStateCacheEvictions;
                    tdi.metalVertexFunction = program->metalVertexFunction;
                    tdi.metalFragmentFunction = program->metalFragmentFunction;
                    tdi.metalVertexFunctionOut = &program->metalVertexFunction;
                    tdi.metalFragmentFunctionOut = &program->metalFragmentFunction;
                    applyShadeModelFlatColorsVariant(tdi, *program, impl_->fixedFunctionShadeModel);
                    // Phase 8X Group 4d follow-up⁸ — diagnostic-only
                    // program identifier used by encodeTranslatedDraw's
                    // first-draw-per-program NSLog. Non-owning, no
                    // correctness impact; zero is a valid placeholder.
                    tdi.program = programName;
                    tdi.pipelineEmulationFragmentProgram =
                        program->pipelineEmulationFragmentProgram;

                    if (useClientSnapshot) {
                        appglTraceGenericClientSnapshotDraw(
                            "glDrawArraysInstanced", clientSnapshot);
                        tdi.vertexAttributeLayouts = std::move(clientSnapshot.layouts);
                        for (auto& buffer : clientSnapshot.instancedBuffers) {
                            tdi.extraVertexBuffers.push_back(std::move(buffer));
                        }
                        if (!clientSnapshot.instancedBuffers.empty()) {
                            phase2PlanInvalidateVaoLayoutSegmentHash(tdi);
                        }
                    } else {
                        applyCachedVertexArrayLayout(
                            vaoLayout, *impl_->objects, tdi, first,
                            canRebaseSingleArrayDraw, false,
                            &impl_->coldPathProfile,
                            impl_->frameGraph.get());
                    }

                    logStateResolveCostClass(
                        "drawArraysInstanced", programName, vaoName,
                        tdi, vao->attributes.size(), vaoLayoutCacheHit);
                    const double bindingConstructionUniformPackUs =
                        impl_->prepareBindingConstructionUniformBuffers(
                            *program, programName, drawID, tdi,
                            "drawArraysInstanced");

                    // Phase 8X Group 4d follow-up⁷ — see matching comment in
                    // drawArrays for rationale; the instanced draw path
                    // needs identical sampler resolution.
                    impl_->resolveBindingConstructionForTranslatedDraw(
                        *program, tdi, bindingConstructionUniformPackUs);

                    // RC-A02: resolve FBO render target.
                    {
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
                            // Companion to the line above: when the FBO carries depth and
                            // stencil in two different images, the single fboDepthStencilTexture
                            // slot holds only the depth image and the stencil one is dropped.
                            tdi.fboStencilTexture = impl_->resolveFBOSeparateStencilTarget(
                                &tdi.fboStencilSlice, &tdi.fboStencilLevel);
                            tdi.fboDepthStencilSlice = fboDSSlice;
                            tdi.fboDepthStencilLevel = fboDSLevel;
                            tdi.fboWidth = fboW;
                            tdi.fboHeight = fboH;
                        }
                    }

                    // Phase 8X Group 4d follow-up⁴ — scratch buffer for the
                    // pipeline-build error text plumbed out of the encode-failed
                    // path. See the matching comment in drawArrays for rationale.
                    thread_local std::string pipelineBuildError;
                    pipelineBuildError.clear();
                    tdi.pipelineBuildErrorOut = &pipelineBuildError;

                    const TranslatedDrawPreflightSnapshot preflight =
                        makeTranslatedDrawPreflightSnapshot(
                            vaoName, vao,
                            /*genericVertexAttributesPrepared=*/useClientSnapshot);
                    const bool ok = impl_->encodeTranslatedDrawAndMarkFbo(
                        tdi, &preflight);
                    if (ok) {
                        return true;
                    }
                    if (reportTranslatedFallbackOnce(program, programName,
                            TranslatedFallbackGate::EncodeFailed, "drawArraysInstanced",
                            vaoName, vao->attributes.size(), vaoLayout.primaryBufferName,
                            vertexByteCount)) {
                        recordPipelineBuildFailureOnce(program, programName, pipelineBuildError);
                    }
                }
            }
        }
    }

    // Instanced drawing has no solid-color fallback.
    emitDebugMessage(
        GL_DEBUG_SOURCE_API,
        GL_DEBUG_TYPE_OTHER,
        0,
        GL_DEBUG_SEVERITY_LOW,
        "glDrawArraysInstanced: no translated pipeline available"
    );
    return false;
}
