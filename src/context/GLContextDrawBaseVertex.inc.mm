// This file is textually included by GLContextDraw.inc.mm. Do not compile it directly.
// It contains the GLContext draw base-vertex method definitions split out for navigation only.

static bool appglReadBaseVertexIndexValue(
    const void* indices,
    GLenum indexType,
    GLsizei index,
    GLuint& value)
{
    if (indices == nullptr || index < 0) {
        return false;
    }
    switch (indexType) {
        case GL_UNSIGNED_BYTE:
            value = static_cast<GLuint>(
                static_cast<const GLubyte*>(indices)[index]);
            return true;
        case GL_UNSIGNED_SHORT:
            value = static_cast<GLuint>(
                static_cast<const GLushort*>(indices)[index]);
            return true;
        case GL_UNSIGNED_INT:
            value = static_cast<const GLuint*>(indices)[index];
            return true;
        default:
            return false;
    }
}

static bool appglBuildBaseVertexRebasedIndices(
    const void* indices,
    GLenum indexType,
    GLsizei count,
    GLint basevertex,
    std::vector<std::uint32_t>& out)
{
    out.clear();
    if (indices == nullptr || count <= 0) {
        return false;
    }
    out.resize(static_cast<std::size_t>(count));
    for (GLsizei i = 0; i < count; ++i) {
        GLuint raw = 0;
        if (!appglReadBaseVertexIndexValue(indices, indexType, i, raw)) {
            out.clear();
            return false;
        }
        const std::int64_t rebased =
            static_cast<std::int64_t>(raw) +
            static_cast<std::int64_t>(basevertex);
        if (rebased < 0 ||
            rebased > static_cast<std::int64_t>(
                std::numeric_limits<std::uint32_t>::max())) {
            out.clear();
            return false;
        }
        out[static_cast<std::size_t>(i)] =
            static_cast<std::uint32_t>(rebased);
    }
    return true;
}

struct AppGLBaseVertexClientAttribute {
    const GLVertexAttributeState* attr = nullptr;
    std::size_t sourceStride = 0;
    std::size_t packedOffset = 0;
};

struct AppGLBaseVertexPackedClientDraw {
    std::vector<std::uint8_t> vertexBytes;
    std::vector<TranslatedDrawInfo::VertexAttributeLayout> layouts;
    std::size_t vertexStride = 0;
};

static std::size_t appglAlignBaseVertexClientOffset(
    std::size_t value,
    std::size_t alignment)
{
    return (value + alignment - 1u) & ~(alignment - 1u);
}

static bool appglBuildBaseVertexGenericClientDraw(
    const GLProgramObject& program,
    const GLVertexArrayObject& vao,
    GLObjectStore& objects,
    const void* indices,
    GLenum indexType,
    GLsizei count,
    GLint basevertex,
    AppGLBaseVertexPackedClientDraw& out)
{
    out.vertexBytes.clear();
    out.layouts.clear();
    out.vertexStride = 0;
    if (!appglCompatProfileEnabled() ||
        indices == nullptr || count <= 0 ||
        program.hasTessellation ||
        program.gsPresent ||
        program.shaderBaseVertexUniformLocation >= 0 ||
        program.shaderDrawIDUniformLocation >= 0 ||
        programUsesDrawArrayVertexBaseBuiltins(program, objects) ||
        programUsesDrawOrPrimitiveIDDependency(program, objects)) {
        return false;
    }

    std::vector<AppGLBaseVertexClientAttribute> attributes;
    for (const auto& input : program.vertexReflection.vertexInputs) {
        if (input.containsFp64 ||
            input.sourceLocation >= vao.attributes.size()) {
            return false;
        }
        const GLVertexAttributeState& attr =
            vao.attributes[input.sourceLocation];
        if (!attr.enabled) {
            continue;
        }
        if (attr.useSeparatedFormat ||
            effectiveVertexAttribDivisor(attr, vao) != 0 ||
            attr.buffer != 0 ||
            attr.pointer == 0 ||
            attr.type != GL_FLOAT ||
            attr.integer ||
            attr.longData ||
            attr.normalized != GL_FALSE ||
            attr.size < 1 ||
            attr.size > 4) {
            return false;
        }

        AppGLBaseVertexClientAttribute packed;
        packed.attr = &attr;
        packed.sourceStride = attr.stride > 0
            ? static_cast<std::size_t>(attr.stride)
            : static_cast<std::size_t>(attr.size) * sizeof(GLfloat);
        packed.packedOffset =
            appglAlignBaseVertexClientOffset(out.vertexStride, 16u);
        out.vertexStride = packed.packedOffset + sizeof(GLfloat) * 4u;
        attributes.push_back(packed);

        TranslatedDrawInfo::VertexAttributeLayout layout;
        layout.location = input.location;
        layout.offset = packed.packedOffset;
        layout.glType = GL_FLOAT;
        layout.glComponentCount = attr.size;
        layout.glNormalized = GL_FALSE;
        layout.glIsInteger = false;
        out.layouts.push_back(layout);
    }

    if (attributes.empty()) {
        return false;
    }
    out.vertexStride =
        appglAlignBaseVertexClientOffset(out.vertexStride, 16u);
    if (out.vertexStride == 0 ||
        static_cast<std::size_t>(count) >
            std::numeric_limits<std::size_t>::max() / out.vertexStride) {
        out.vertexBytes.clear();
        out.layouts.clear();
        out.vertexStride = 0;
        return false;
    }
    out.vertexBytes.assign(
        static_cast<std::size_t>(count) * out.vertexStride, 0u);

    for (GLsizei i = 0; i < count; ++i) {
        GLuint raw = 0;
        if (!appglReadBaseVertexIndexValue(indices, indexType, i, raw)) {
            out.vertexBytes.clear();
            out.layouts.clear();
            out.vertexStride = 0;
            return false;
        }
        const std::int64_t rebased =
            static_cast<std::int64_t>(raw) +
            static_cast<std::int64_t>(basevertex);
        if (rebased < 0 ||
            rebased > static_cast<std::int64_t>(
                std::numeric_limits<std::uint32_t>::max())) {
            out.vertexBytes.clear();
            out.layouts.clear();
            out.vertexStride = 0;
            return false;
        }
        for (const auto& packed : attributes) {
            // Guard the ADDRESS ARITHMETIC before forming the pointer:
            // base + rebased*stride + readBytes must not wrap. The sibling
            // snapshot path guards this once against a precomputed maxIndex;
            // this path rebases lazily per index, so the same check is made per
            // iteration with the actual rebased value -- precise, and it
            // rejects no legitimate draw. Deliberately NOT a bounds check: a GL
            // client array is a bare pointer with no knowable extent, so no
            // check here can make an over-long draw safe.
            //
            // ⚠ REJECTING HERE DROPS THE DRAW. Unlike the snapshot template,
            // whose caller falls back to another path, this caller's vbo ==
            // nullptr branch has no alternative: a false return lands on the
            // solid-colour fallback, so a false positive costs a wrong-looking
            // frame, not a slower one. The control flow deliberately matches the
            // two adjacent rejects above rather than inventing a third shape --
            // but do not widen this into anything resembling a bounds check.
            //
            // Only the base+offset carry checks below can ever fire on LP64: the
            // multiply and sum arms are unreachable given the UINT32_MAX index
            // clamp above and a GLsizei stride ceiling (max product 2^63 <
            // SIZE_MAX). They are kept because they are what makes the multiply
            // well-defined, not because they are load-bearing -- do not claim
            // branch coverage on them.
            const std::uintptr_t guardBase =
                static_cast<std::uintptr_t>(packed.attr->pointer);
            const std::size_t guardIndex = static_cast<std::size_t>(rebased);
            const std::size_t guardBytes =
                static_cast<std::size_t>(packed.attr->size) * sizeof(GLfloat);
            if (packed.sourceStride != 0 &&
                guardIndex >
                    std::numeric_limits<std::size_t>::max() / packed.sourceStride) {
                out.vertexBytes.clear();
                out.layouts.clear();
                out.vertexStride = 0;
                return false;
            }
            const std::size_t guardOffset = guardIndex * packed.sourceStride;
            if (guardOffset >
                    std::numeric_limits<std::uintptr_t>::max() - guardBase ||
                guardBytes > std::numeric_limits<std::uintptr_t>::max() -
                                 guardBase - guardOffset) {
                out.vertexBytes.clear();
                out.layouts.clear();
                out.vertexStride = 0;
                return false;
            }
            const auto* sourceBase =
                reinterpret_cast<const std::uint8_t*>(packed.attr->pointer);
            const auto* source =
                reinterpret_cast<const GLfloat*>(
                    sourceBase +
                    static_cast<std::size_t>(rebased) *
                        packed.sourceStride);
            auto* dest = reinterpret_cast<GLfloat*>(
                out.vertexBytes.data() +
                static_cast<std::size_t>(i) * out.vertexStride +
                packed.packedOffset);
            dest[0] = source[0];
            dest[1] = packed.attr->size >= 2 ? source[1] : 0.0f;
            dest[2] = packed.attr->size >= 3 ? source[2] : 0.0f;
            dest[3] = packed.attr->size >= 4 ? source[3] : 1.0f;
        }
    }
    return true;
}

// GL 4.6 compatibility sections 10.3.9, 10.3.10 and 10.4: the base-vertex
// element draws (DrawElementsBaseVertex, DrawRangeElements and its base-vertex
// form, MultiDrawElementsBaseVertex and the instanced element draws) source
// the generic arrays of a compatibility context from client memory, or from
// any combination of client memory and buffer objects, as DrawElements does.
// When the program reads a client array, every array it reads is copied, each
// from its own source, into a snapshot of the vertex records the draw's
// elements name: element plus basevertex, the vertex number gl_VertexID reads.
// An element is compared with the primitive restart index before basevertex
// is added (section 10.3.6): the elements of each segment are drawn as
// glDrawElements draws them. The draw is encoded from the snapshot; a draw
// the snapshot refuses keeps the routes it had (false). True when the draw is
// encoded or has no primitive to draw. A draw whose arrays are all in buffer
// objects, one of them a packed array the vertex fetch has no format for
// (size BGRA, or unnormalized), is drawn from the snapshot too, in either
// profile, unless its elements come from an element buffer whose storage the
// CPU cannot read as the GPU would: one the GPU has written since the CPU
// did, or one that is mapped.
template <typename ContextT, typename ImplT>
static bool appglDrawBaseVertexElementsFromClientSnapshot(
    ContextT& context,
    ImplT& impl,
    GLProgramObject& program,
    GLuint programName,
    GLuint drawID,
    GLenum mode,
    GLenum type,
    GLenum effectiveType,
    const void* effectivePtr,
    GLsizei count,
    GLint basevertex,
    GLsizei instanceCount,
    GLuint baseInstance,
    GLuint vaoName,
    GLVertexArrayObject& vao,
    const char* label)
{
    if (effectivePtr == nullptr || count <= 0 ||
        program.gsPresent || program.hasTessellation ||
        program.geometryEmulated || program.tessellationEmulated ||
        program.tessellationInterpreted || program.needsCullDistancePrepass ||
        context.isTransformFeedbackActive()) {
        return false;
    }
    if (!appglProgramReadsEnabledClientArray(program, vao)) {
        const GLBufferObject* elementBuffer = vao.elementArrayBuffer != 0
            ? impl.objects->buffers().get(vao.elementArrayBuffer)
            : nullptr;
        if (!appglProgramReadsBufferArrayWithoutVertexFormat(program, vao) ||
            (elementBuffer != nullptr &&
             (elementBuffer->producerPending.hasAny(kProducerAll) ||
              elementBuffer->gpuAuthoredSinceCpuWrite ||
              elementBuffer->mapped))) {
            return false;
        }
    }
    std::vector<std::uint32_t> restartExpanded;
    GLenum drawMode = mode;
    const bool useRestartExpansion = buildPrimitiveRestartExpandedElements(
        mode, type, effectiveType, effectivePtr, count, *impl.state,
        restartExpanded, drawMode);
    if (useRestartExpansion && restartExpanded.empty()) {
        return true;
    }
    std::uint32_t restartValue = 0;
    const bool restartEnabled = !useRestartExpansion &&
        primitiveRestartValueForIndexedDraw(*impl.state, type, restartValue);
    const GLsizei elementCount = useRestartExpansion
        ? static_cast<GLsizei>(restartExpanded.size()) : count;
    std::vector<std::uint32_t> vertexNumbers(
        static_cast<std::size_t>(elementCount));
    for (GLsizei i = 0; i < elementCount; ++i) {
        const std::uint32_t element = useRestartExpansion
            ? restartExpanded[static_cast<std::size_t>(i)]
            : readElementIndexU32(effectivePtr, effectiveType, i);
        // A restart index the expansion left (a topology it does not
        // segment) is never fetched as a vertex.
        if (restartEnabled && element == restartValue) {
            return false;
        }
        const std::int64_t vertexNumber = static_cast<std::int64_t>(element) +
            static_cast<std::int64_t>(basevertex);
        if (vertexNumber < 0 ||
            vertexNumber > static_cast<std::int64_t>(
                std::numeric_limits<std::uint32_t>::max())) {
            return false;
        }
        vertexNumbers[static_cast<std::size_t>(i)] =
            static_cast<std::uint32_t>(vertexNumber);
    }
    const AppGLGenericArraySources arraySources =
        appglGenericArraySourcesOf(impl);
    const AppGLConventionalCurrentValues conventionalValues =
        appglConventionalCurrentValuesOf(impl);
    AppGLGenericClientSnapshot snapshot;
    if (!appglBuildGenericClientSnapshot(
            program, vao, impl.immediateDoubleAttribs.data(),
            impl.immediateDoubleAttribs.size(), 0, elementCount,
            vertexNumbers.data(), GL_UNSIGNED_INT, snapshot,
            instanceCount, baseInstance,
            /*convertAndInstanceArrays=*/true, &arraySources,
            &conventionalValues)) {
        return false;
    }
    appglTraceGenericClientSnapshotDraw(label, snapshot);

    // The draw overwrites the reusable draw record the draw-preparation memo
    // keeps.
    impl.drawPrepMemo.valid = false;
    TranslatedDrawInfo& tdi = reusableTranslatedDrawInfo();
    tdi.mode = drawMode;
    tdi.vertexCount = elementCount;
    tdi.baseVertex = 0;
    tdi.shaderBaseVertex = basevertex;
    tdi.instanceCount = instanceCount;
    tdi.baseInstance = baseInstance;
    tdi.vertexData = snapshot.vertexBytes.empty()
        ? nullptr : snapshot.vertexBytes.data();
    tdi.vertexDataByteCount = snapshot.vertexBytes.size();
    tdi.vertexStride = snapshot.vertexStride;
    tdi.metalVertexBuffer = nullptr;
    tdi.metalVertexBufferOffset = 0;
    tdi.glVertexBuffer = 0;
    tdi.indices = vertexNumbers.data();
    tdi.indexCount = elementCount;
    tdi.indexType = GL_UNSIGNED_INT;
    tdi.glIndexBuffer = 0;
    tdi.metalIndexBuffer = nullptr;
    tdi.metalIndexBufferOffset = 0;
    tdi.vertexAttributeLayouts = std::move(snapshot.layouts);
    for (auto& buffer : snapshot.instancedBuffers) {
        tdi.extraVertexBuffers.push_back(std::move(buffer));
    }
    phase2PlanInvalidateVaoLayoutSegmentHash(tdi);

    populateTranslatedDrawFixedFunctionState(
        tdi, *impl.state,
        effectiveFragmentShadingRateForProgram(context, &program),
        &context);
    assignTranslatedDrawProgramMsl(tdi, program);
    tdi.vertexReflection = &program.vertexReflection;
    tdi.fragmentReflection = &program.fragmentReflection;
    tdi.pipelineStateOut = &program.metalPipelineState;
    tdi.pipelineColorFormatOut = &program.metalPipelineColorFormat;
    tdi.pipelineStateCacheOut = &program.metalPipelineStateCache;
    tdi.pipelineStateCacheLastUseOut = &program.metalPipelineStateCacheLastUse;
    tdi.pipelineStateCacheHighWaterOut =
        &program.metalPipelineStateCacheHighWater;
    tdi.pipelineStateCacheHitsOut = &program.metalPipelineStateCacheHits;
    tdi.pipelineStateCacheMissesOut = &program.metalPipelineStateCacheMisses;
    tdi.pipelineStateCacheEvictionsOut =
        &program.metalPipelineStateCacheEvictions;
    tdi.metalVertexFunction = program.metalVertexFunction;
    tdi.metalFragmentFunction = program.metalFragmentFunction;
    tdi.metalVertexFunctionOut = &program.metalVertexFunction;
    tdi.metalFragmentFunctionOut = &program.metalFragmentFunction;
    applyShadeModelFlatColorsVariant(tdi, program, impl.fixedFunctionShadeModel);
    tdi.program = programName;
    tdi.pipelineEmulationFragmentProgram =
        program.pipelineEmulationFragmentProgram;

    logStateResolveCostClass(label, programName, vaoName, tdi,
                             vao.attributes.size());
    const double bindingConstructionUniformPackUs =
        impl.prepareBindingConstructionUniformBuffers(
            program, programName, drawID, tdi, label);
    impl.resolveBindingConstructionForTranslatedDraw(
        program, tdi, bindingConstructionUniformPackUs);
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
        void* fboColTex = impl.resolveFBOColorTarget(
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
            tdi.fboStencilTexture = impl.resolveFBOSeparateStencilTarget(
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
    // The snapshot holds every input the program reads, its disabled ones at
    // their current values.
    const TranslatedDrawPreflightSnapshot preflight =
        makeTranslatedDrawPreflightSnapshot(
            vaoName, &vao, /*genericVertexAttributesPrepared=*/true);
    if (impl.encodeTranslatedDrawAndMarkFbo(tdi, &preflight)) {
        return true;
    }
    if (reportTranslatedFallbackOnce(&program, programName,
            TranslatedFallbackGate::EncodeFailed, label, vaoName,
            vao.attributes.size(), 0, snapshot.vertexBytes.size())) {
        recordPipelineBuildFailureOnce(&program, programName,
                                       pipelineBuildError);
    }
    return false;
}

bool GLContext::drawElementsBaseVertex(GLenum mode, GLsizei count, GLenum type, const void* indices, GLint basevertex, GLuint drawID, bool forceDrawPrepReset) {
    AssemblyDrawScope assemblyScope(*this, "glDrawElementsBaseVertex");
    if (!assemblyScope.proceed()) {
        return false;
    }
    // GL 4.6 §10.5: mode must be a valid primitive-assembly enum.
    if (!isValidDrawMode(mode)) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    if (count < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (count == 0) {
        return true;
    }
    if (!isSupportedElementIndexType(type)) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    // GL 4.6 compatibility section 21.4: while a display list is compiled
    // the command is placed in it, the elements it transfers read now, as
    // DrawElements is (DrawRangeElements and the multi-draw command reach
    // this function too), each index plus the base vertex (section 10.4);
    // in COMPILE mode it is not executed.
    if (recordDisplayListClientArrayDraw(mode, 0, count, indices, type,
                                         "glDrawElementsBaseVertex",
                                         basevertex)) {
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
    if (classicDrawRefusedForMeshPipeline("glDrawElementsBaseVertex")) {
        return true;
    }
    // GL 4.6 compatibility section 21.3, as in drawArrays.
    if (impl_->selection.renderMode == GL_FEEDBACK) {
        return feedbackDrawCompat(mode, 0, count, indices, type, basevertex, 1,
                                  "glDrawElementsBaseVertex");
    }
    // A vertex array that generic attribute array 0 supersedes and that
    // cannot be read is not transferred (AppGLUnreadVertexArrayScope).
    AppGLUnreadVertexArrayScope unreadVertexArray(*impl_,
                                                  "glDrawElementsBaseVertex");
    impl_->noteDrawInQueryScope();
    if (isTransformFeedbackActive()) {
        return drawElementsInstancedBaseVertex(
            mode, count, type, indices, 1, basevertex, 0, drawID,
            forceDrawPrepReset);
    }
    // GL 4.6 §22.1 / §22.3 — pipeline-stats counter update for
    // non-GS indexed draws. GS path is handled via
    // writeGsXfbAndCheckDiscard below.
    {
        const GLuint progName = impl_->state->currentProgram();
        const GLProgramObject* p = progName != 0
            ? impl_->objects->programs().get(progName)
            : nullptr;
        if (p == nullptr || !p->gsPresent) {
            const GLsizei restartSkip = impl_->countRestartIndices(type, indices, count);
            impl_->updatePrimitiveCountersForNonGsDraw(mode, count, 1, restartSkip);
        }
    }

    if (impl_->frameGraph == nullptr) {
        return false;
    }
    impl_->ensureDefaultDrawableForViewportExtent();
    impl_->encodePendingWork();

    // Resolve element indices. GL 2.x compatibility allows client-side index
    // pointers when no GL_ELEMENT_ARRAY_BUFFER is bound; drawElements already
    // supports this path, and base-vertex variants must match it.
    const GLuint vaoName = impl_->state->boundVertexArray();
    GLVertexArrayObject* vao = (vaoName != 0)
        ? impl_->objects->vertexArrays().get(vaoName)
        : (appglCompatProfileEnabled()
            ? impl_->currentVertexArrayOrDefault()
            : nullptr);
    if (vao == nullptr) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const GLuint elementBufferName = vao->elementArrayBuffer;
    GLBufferObject* elementBuffer = nullptr;
    GLenum effectiveType = type;
    const void* effectivePtr = nullptr;
    std::size_t indexOffset = 0;
    thread_local std::vector<std::uint8_t> clientIndexScratch;
    clientIndexScratch.clear();
    if (elementBufferName == 0) {
        if (count > 0 && indices == nullptr) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        IndexExpansionResult result = expandElementIndices(count, type, indices);
        if (!result.ok) {
            pushError(result.error);
            return false;
        }
        clientIndexScratch = std::move(result.bytes);
        effectiveType = result.outputType;
        effectivePtr = clientIndexScratch.data();
        if (elementIndexTypeNeedsExpansion(type)) {
            logIndexExpansionCostClass(
                "drawElementsBaseVertex-client", 0, type, effectiveType,
                count, clientIndexScratch.size(), false, 0);
        }
    } else {
        elementBuffer = impl_->objects->buffers().get(elementBufferName);
        if (elementBuffer == nullptr || elementBuffer->shadowBytes.empty()) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }

        indexOffset = reinterpret_cast<std::uintptr_t>(indices);
        if (indexOffset > elementBuffer->shadowBytes.size()) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        const void* indexPtr = elementBuffer->shadowBytes.data() + indexOffset;
        effectivePtr = indexPtr;

        // Handle GL_UNSIGNED_BYTE expansion (same as drawElements).
        if (elementIndexTypeNeedsExpansion(type)) {
            const bool expansionCacheHit =
                elementBuffer->cachedExpansionGeneration == elementBuffer->indexExpansionGeneration &&
                !elementBuffer->cachedExpandedIndices.empty();
            if (!expansionCacheHit) {
                const GLsizei totalIndices = static_cast<GLsizei>(elementBuffer->shadowBytes.size());
                IndexExpansionResult result = expandElementIndices(
                    totalIndices, type, elementBuffer->shadowBytes.data());
                if (!result.ok) {
                    pushError(result.error);
                    return false;
                }
                elementBuffer->cachedExpandedIndices = std::move(result.bytes);
                elementBuffer->cachedExpansionGeneration = elementBuffer->indexExpansionGeneration;
                impl_->noteR5ExpandedIndexCacheRebuilt(*elementBuffer);
            }
            effectiveType = GL_UNSIGNED_SHORT;
            const std::size_t expandedOffset = indexOffset * sizeof(GLushort);
            effectivePtr = elementBuffer->cachedExpandedIndices.data() + expandedOffset;
            impl_->touchR5ExpandedIndexCache(*elementBuffer);
            logIndexExpansionCostClass(
                "drawElementsBaseVertex", elementBufferName, type, effectiveType,
                static_cast<GLsizei>(elementBuffer->shadowBytes.size()),
                elementBuffer->cachedExpandedIndices.size(), expansionCacheHit,
                elementBuffer->cachedExpansionGeneration);
        }
    }

    // GL_NV_fill_rectangle: as in drawArrays, over the indices with the base
    // vertex added (the primitives were counted above).
    if (impl_->tryFillRectangleVertexReplay(
            mode, /*first=*/0, count, effectiveType, type, effectivePtr,
            /*indicesHoldRestarts=*/true, basevertex, /*instanceCount=*/1,
            /*baseInstance=*/0, drawID, /*countPrimitives=*/false)) {
        return true;
    }

    const GLuint currentProgramNameForLegacyDraw = impl_->state->currentProgram();
    const GLProgramObject* currentProgramForLegacyDraw =
        currentProgramNameForLegacyDraw != 0
            ? impl_->objects->programs().get(currentProgramNameForLegacyDraw)
            : nullptr;
    const bool transformFeedbackActiveForLegacyDraw =
        isTransformFeedbackActive();
    const bool transformFeedbackCaptureActiveForLegacyDraw =
        transformFeedbackActiveForLegacyDraw && !isTransformFeedbackPaused();
    const bool requiresTranslatedLegacyTfCapture =
        transformFeedbackCaptureActiveForLegacyDraw &&
        currentProgramForLegacyDraw != nullptr &&
        currentProgramForLegacyDraw->hasExecutable() &&
        currentProgramForLegacyDraw->hasTranslatedPipeline &&
        !currentProgramForLegacyDraw->transformFeedbackVaryingNames.empty();
    const bool routeLegacyClientArrayThroughTranslatedProgram = [&]() {
        if (requiresTranslatedLegacyTfCapture ||
            currentProgramForLegacyDraw == nullptr ||
            !currentProgramForLegacyDraw->hasExecutable() ||
            !currentProgramForLegacyDraw->hasTranslatedPipeline ||
            currentProgramForLegacyDraw->hasTessellation ||
            currentProgramForLegacyDraw->gsPresent) {
            return false;
        }
        if (!appglLegacyVertexArrayReadable(impl_->legacyVertexArray)) {
            return false;
        }
        // An input whose generic array is enabled reads that array at any
        // location (GL 4.6 compatibility profile, section 10.4): the route
        // copies the generic arrays the program reads beside the
        // fixed-function record, as for the instanced element draws. The
        // encoder refuses a draw whose array it cannot copy, and the draw
        // then keeps the route it had; so does a draw past the first of a
        // multi-draw whose program reads gl_DrawID.
        const GLVertexArrayObject* currentVao =
            impl_->currentVertexArrayOrDefault();
        bool hasPositionInput = false;
        for (const auto& input :
             currentProgramForLegacyDraw->vertexReflection.vertexInputs) {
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
                    "glDrawElementsBaseVertex", *currentProgramForLegacyDraw,
                    input, currentVao, impl_->kMaxImmediateDoubleAttribs) ||
                appglLegacyRouteFeedsConventionalInput(
                    "glDrawElementsBaseVertex", *impl_,
                    *currentProgramForLegacyDraw, input, currentVao);
            if (input.containsFp64 || !supportedLocation) {
                return false;
            }
            hasPositionInput = hasPositionInput ||
                location == 0 || sourceLocation == 0;
        }
        if (!hasPositionInput) {
            return false;
        }
        if (drawID != 0 &&
            currentProgramForLegacyDraw->shaderDrawIDUniformLocation >= 0 &&
            appglProgramReadsEnabledGenericArray(
                *currentProgramForLegacyDraw, currentVao)) {
            return false;
        }
        const auto& raster = impl_->state->rasterState();
        return polygonModesFill(raster);
    }();
    const bool suppressLegacyFixedFunctionForTf =
        transformFeedbackCaptureActiveForLegacyDraw;
    const bool hasProgrammableDrawForLegacyFallback =
        currentProgramNameForLegacyDraw != 0 ||
        impl_->state->currentProgramPipeline() != 0;
    std::vector<std::uint32_t> legacyRebasedIndices;
    const bool haveLegacyRebasedIndices =
        appglBuildBaseVertexRebasedIndices(
            effectivePtr, effectiveType, count, basevertex,
            legacyRebasedIndices);
    const bool legacyRouteTranslated =
        routeLegacyClientArrayThroughTranslatedProgram &&
        haveLegacyRebasedIndices &&
        impl_->encodeLegacyClientArrayTranslatedProgramDraw(
            mode, legacyRebasedIndices.data(), count, GL_UNSIGNED_INT,
            "drawElementsBaseVertex-legacy-logical-vertex-id",
            /*instanceCount=*/1, /*baseInstance=*/0,
            /*shaderBaseVertex=*/basevertex,
            /*feedEnabledGenericArrays=*/true);
    if (routeLegacyClientArrayThroughTranslatedProgram &&
        haveLegacyRebasedIndices &&
        appglProgramReadsEnabledGenericArray(
            *currentProgramForLegacyDraw,
            impl_->currentVertexArrayOrDefault())) {
        appglTraceLegacyClientGenericArrayDraw(
            "glDrawElementsBaseVertex", legacyRouteTranslated,
            "translated-path");
    }
    if (legacyRouteTranslated) {
        return true;
    }
    if (!suppressLegacyFixedFunctionForTf &&
        !hasProgrammableDrawForLegacyFallback &&
        !requiresTranslatedLegacyTfCapture &&
        haveLegacyRebasedIndices &&
        encodeLegacyClientArrayDraw(
            mode, 0, count, legacyRebasedIndices.data(), GL_UNSIGNED_INT,
            /*indicesAlreadyResolved=*/true,
            routeLegacyClientArrayThroughTranslatedProgram
                ? "glDrawElementsBaseVertex-translated-fallback"
                : "glDrawElementsBaseVertex")) {
        return true;
    }

    // Try translated shader pipeline first.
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

    // GL_INTEL_conservative_rasterization, as in drawArrays (the primitive
    // counters were credited above): the indices as the draw reads them,
    // the base vertex added.
    if (program != nullptr && impl_->state->isEnabled(0x83FE)) {
        GLVertexArrayObject* conservativeVao = impl_->currentVertexArrayOrDefault();
        std::vector<std::uint32_t> conservativeList;
        if (conservativeVao != nullptr &&
            appglConservativeElementList(mode, type, effectiveType, effectivePtr, count,
                                         basevertex, *impl_->state, conservativeList) &&
            impl_->encodeConservativeVertexReplay(
                *program, programName, *conservativeVao, GL_TRIANGLES, 0,
                static_cast<GLsizei>(conservativeList.size()), conservativeList.data(),
                /*instanceCount=*/1, /*baseInstance=*/0)) {
            return true;
        }
    }
    // The vertex stage on the CPU, as in drawArrays: the triangles of the
    // indices as the draw reads them, the base vertex added.
    if (program != nullptr && program->vertexStageOnCpu) {
        GLVertexArrayObject* cpuStageVao = impl_->currentVertexArrayOrDefault();
        std::vector<std::uint32_t> cpuStageList;
        if (cpuStageVao != nullptr &&
            appglConservativeElementList(mode, type, effectiveType, effectivePtr, count,
                                         basevertex, *impl_->state, cpuStageList) &&
            impl_->encodeVertexStageOnCpuDraw(
                *program, programName, *cpuStageVao, GL_TRIANGLES, 0,
                static_cast<GLsizei>(cpuStageList.size()), cpuStageList.data(),
                /*instanceCount=*/1, /*baseInstance=*/0)) {
            return true;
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
    // Tessellation-emulation hook for base-vertex indexed draws. Metal has no
    // tessellation stages, so AppGL emulates them on the CPU; this hook exists
    // in glDrawArrays, glDrawElements and drawElementsInstancedBaseVertex, but
    // was missing here. Without it a bound tessellation program silently loses
    // its TCS/TES and the raw patch control points are rasterised -- no GL
    // error, just wrong geometry. Nothing reached this path until
    // GL_ARB_tessellation_shader was advertised; CTS
    // draw_elements_base_vertex_tests.AEP_shader_stages is the first case to
    // do so.
    //
    // Mirrors the instanced sibling below, minus the instance arguments, with
    // indices rebased by basevertex before emulation (the emulator resolves
    // vertex data itself, so the bias has to be in the indices it is given).
    // Ordered before the GS hook and guarded on !geometryEmulated so the
    // passthrough/interpreter precedence matches every other draw path.
    if (tessProgram != nullptr &&
        (tessProgram->tessellationEmulated || tessProgram->tessellationInterpreted) &&
        !tessProgram->geometryEmulated && count > 0) {
        std::vector<std::uint32_t> tidx32;
        if (effectiveType == GL_UNSIGNED_INT) {
            tidx32.assign(count, 0);
            std::memcpy(tidx32.data(), effectivePtr, count * sizeof(std::uint32_t));
        } else if (effectiveType == GL_UNSIGNED_SHORT) {
            tidx32.assign(count, 0);
            const std::uint16_t* src16 =
                static_cast<const std::uint16_t*>(effectivePtr);
            for (GLsizei i = 0; i < count; ++i) tidx32[i] = src16[i];
        } else if (effectiveType == GL_UNSIGNED_BYTE) {
            tidx32.assign(count, 0);
            const std::uint8_t* src8 =
                static_cast<const std::uint8_t*>(effectivePtr);
            for (GLsizei i = 0; i < count; ++i) tidx32[i] = src8[i];
        }
        impl_->compactRestartIndicesForPatchTess(type, tidx32);
        if (!tidx32.empty()) {
            if (basevertex != 0) {
                for (auto& v : tidx32) v = static_cast<std::uint32_t>(
                    static_cast<std::int32_t>(v) + basevertex);
            }
            const GLsizei tessCount = static_cast<GLsizei>(tidx32.size());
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
                *tessProgram, *vao, *impl_->objects, *impl_->state,
                mode, tessCount, /*first=*/0, tidx32.data(),
                /*instanceCount=*/1, /*baseInstance=*/0,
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

    // GS emul hook for base-vertex indexed draws (drawRangeElements
    // funnels here too).
    if (program != nullptr && program->geometryEmulated && count > 0) {
        const bool dcr4eExactNoLegacy =
            dcr4eRequiresExactCpuGsNoLegacyFallback(
                program, mode, isTransformFeedbackActive());
        std::vector<std::uint32_t> idx32(static_cast<std::size_t>(count));
        if (effectiveType == GL_UNSIGNED_INT) {
            const std::uint32_t* src32 = static_cast<const std::uint32_t*>(effectivePtr);
            std::memcpy(idx32.data(), src32, count * sizeof(std::uint32_t));
        } else if (effectiveType == GL_UNSIGNED_SHORT) {
            const std::uint16_t* src16 = static_cast<const std::uint16_t*>(effectivePtr);
            for (GLsizei i = 0; i < count; ++i) idx32[i] = src16[i];
        } else {
            idx32.clear();
        }
        if (!idx32.empty()) {
            // Tessellation feeding a geometry shader. The tess-only hook above
            // is guarded on !geometryEmulated, so this combination reaches here
            // instead and must run tessellation FIRST and hand the result to the
            // GS as a prior stage -- otherwise the GS consumes raw patch control
            // points. Mirrors drawElementsInstancedBaseVertex; CTS
            // draw_elements_base_vertex_tests.AEP_shader_stages is exactly this
            // shape (the Android Extension Pack bundles tess AND geometry).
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
                        *program, impl_->matrixState,
                        impl_->state->isEnabled(GL_VERTEX_PROGRAM_TWO_SIDE),
                        impl_->vertexColorClampActive(),
                        0, 0, 0, nullptr, nullptr, nullptr, 1.0f, 0.0f, 1.0f,
                        &impl_->clipPlanes, emulClipMask)) {
                    program->markUniformsDirty();
                }
            }
            const bool hasTess = program->tessellationEmulated ||
                                 program->tessellationInterpreted;
            if (hasTess) {
                std::vector<std::uint32_t> tessIdx32 = idx32;
                impl_->compactRestartIndicesForPatchTess(type, tessIdx32);
                if (!tessIdx32.empty()) {
                    if (basevertex != 0) {
                        for (auto& v : tessIdx32) {
                            v = static_cast<std::uint32_t>(
                                static_cast<std::int32_t>(v) + basevertex);
                        }
                    }
                    const GLsizei tessCount =
                        static_cast<GLsizei>(tessIdx32.size());
                    priorStage = appgl::emulateTessellationDraw(
                        *program, *vao, *impl_->objects, *impl_->state,
                        mode, tessCount, /*first=*/0, tessIdx32.data());
                    if (!priorStage.ok && !priorStage.diagnostic.empty()) {
                        APPGL_LOG(SHADER,
                                  @"drawElementsBaseVertex tess+GS: tess-emul: %s",
                                  priorStage.diagnostic.c_str());
                    }
                }
            }
            if (basevertex != 0) {
                for (auto& v : idx32) v = static_cast<std::uint32_t>(
                    static_cast<std::int32_t>(v) + basevertex);
            }
            appgl::EmulatedDraw ed = appgl::emulateGeometryDraw(
                *program, *vao, *impl_->objects, *impl_->state,
                mode, count, /*first=*/0, idx32.data(),
                /*instancecount=*/1, /*baseinstance=*/0,
                nullptr, nullptr, nullptr, nullptr,
                (hasTess && priorStage.ok) ? &priorStage : nullptr);
            if (ed.ok) {
                if (impl_->writeGsXfbAndCheckDiscard(*program, ed)) return true;
                if (ed.vertexCount == 0) return true;
                if (!program->geometryEmulatedTransformFeedbackOnly &&
                    impl_->encodeEmulatedGsDraw(*program, programName, ed)) return true;
                if (!program->geometryEmulatedTransformFeedbackOnly &&
                    dcr4eExactNoLegacy) {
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

    // GL 4.6 section 13.7: the primitives of a program whose vertex shader
    // writes cull distances are culled on the CPU, as in glDrawElements
    // (emulateVsCullPrepass), from the vertices the draw reads: its
    // elements with the base vertex added (section 10.4). The primitive
    // counters were credited above.
    if (program != nullptr && program->needsCullDistancePrepass &&
        program->hasTranslatedPipeline && count > 0 &&
        effectivePtr != nullptr &&
        (mode == GL_POINTS || mode == GL_LINES || mode == GL_TRIANGLES ||
         mode == GL_LINE_STRIP || mode == GL_LINE_LOOP ||
         mode == GL_TRIANGLE_STRIP || mode == GL_TRIANGLE_FAN)) {
        std::vector<std::uint32_t> cullElements;
        if (appglBuildBaseVertexRebasedIndices(effectivePtr, effectiveType,
                                               count, basevertex,
                                               cullElements)) {
            std::vector<std::uint32_t> filteredIdx;
            std::string cullDiag;
            const bool prepassOk = appgl::emulateVsCullPrepass(
                *program, *vao, *impl_->objects, *impl_->state,
                mode, count, /*first=*/0, cullElements.data(),
                /*instanceCount=*/1, /*baseInstance=*/0,
                filteredIdx, &cullDiag);
            if (prepassOk) {
                if (filteredIdx.empty() ||
                    impl_->dispatchCullFilteredDraw(
                        *program, *vao, programName, mode, filteredIdx)) {
                    return true;
                }
            } else if (!cullDiag.empty()) {
                APPGL_LOG(SHADER, @"drawElementsBaseVertex cull-prepass: %s",
                          cullDiag.c_str());
            }
        }
    }

    if (program != nullptr && program->hasTranslatedPipeline) {
        if (vao->attributes.empty()) {
            reportTranslatedFallbackOnce(program, programName,
                TranslatedFallbackGate::EmptyAttributes, "drawElementsBaseVertex",
                vaoName, 0, 0, 0);
        }
        if (!vao->attributes.empty()) {
            bool vaoLayoutCacheHit = false;
            const auto& vaoLayout =
                cachedVertexArrayLayout(
                    *vao, vertexArrayHoldsEnabledInstancedArray(*vao),
                    &vaoLayoutCacheHit,
                    false, true, &impl_->coldPathProfile);
            GLBufferObject* vbo = (vaoLayout.primaryBufferName != 0)
                ? impl_->objects->buffers().get(vaoLayout.primaryBufferName)
                : nullptr;
            // A program that reads a client array draws from the generic
            // client snapshot, every array from its own source.
            if (appglDrawBaseVertexElementsFromClientSnapshot(
                    *this, *impl_, *program, programName, drawID, mode, type,
                    effectiveType, effectivePtr, count, basevertex,
                    /*instanceCount=*/1, /*baseInstance=*/0, vaoName, *vao,
                    "drawElementsBaseVertex-client-snapshot")) {
                return true;
            }
            if (vbo == nullptr) {
                reportTranslatedFallbackOnce(program, programName,
                    TranslatedFallbackGate::NullVBO, "drawElementsBaseVertex",
                    vaoName, vao->attributes.size(), vaoLayout.primaryBufferName, 0);
            } else if (vbo->shadowBytes.empty()) {
                reportTranslatedFallbackOnce(program, programName,
                    TranslatedFallbackGate::ShadowBytesEmpty, "drawElementsBaseVertex",
                    vaoName, vao->attributes.size(), vaoLayout.primaryBufferName, 0);
            }
            if (vbo != nullptr && !vbo->shadowBytes.empty()) {
                const std::size_t posStride = vaoLayout.primaryStride;
                const std::size_t startOff = vaoLayout.primaryBaseOffset;

                if (startOff > vbo->shadowBytes.size()) {
                    reportTranslatedFallbackOnce(program, programName,
                        TranslatedFallbackGate::OffsetOverflow, "drawElementsBaseVertex",
                        vaoName, vao->attributes.size(), vaoLayout.primaryBufferName,
                        vbo->shadowBytes.size());
                }
                if (startOff <= vbo->shadowBytes.size()) {
                    // GL 4.6 core section 10.3.6 applies primitive restart
                    // to the base-vertex element draws as to every
                    // DrawElements command, the element compared before
                    // basevertex is added. Metal ends a strip only at the
                    // all-ones index of the index type, so when the restart
                    // index occurs in the drawn elements they are drawn as
                    // the primitives of each segment, as glDrawElements
                    // draws them, and the element buffer is not handed to
                    // the encoder.
                    std::vector<std::uint32_t> restartExpandedIndices;
                    GLenum restartExpandedMode = mode;
                    const bool useRestartExpansion =
                        buildPrimitiveRestartExpandedElements(
                            mode, type, effectiveType, effectivePtr, count,
                            *impl_->state, restartExpandedIndices,
                            restartExpandedMode);
                    static const bool tracePrimitiveRestart =
                        std::getenv("APPGL_TRACE_PRIMITIVE_RESTART") != nullptr;
                    if (tracePrimitiveRestart &&
                        (impl_->state->isEnabled(GL_PRIMITIVE_RESTART) ||
                         impl_->state->isEnabled(GL_PRIMITIVE_RESTART_FIXED_INDEX))) {
                        std::fprintf(stderr,
                            "[APPGL] primitive-restart route=base-vertex"
                            " mode=0x%04x count=%d basevertex=%d expanded=%d"
                            " expanded-mode=0x%04x expanded-count=%zu\n",
                            static_cast<unsigned>(mode),
                            static_cast<int>(count),
                            static_cast<int>(basevertex),
                            useRestartExpansion ? 1 : 0,
                            static_cast<unsigned>(restartExpandedMode),
                            restartExpandedIndices.size());
                    }
                    if (useRestartExpansion && restartExpandedIndices.empty()) {
                        // Every segment is shorter than one primitive.
                        return true;
                    }
                    TranslatedDrawInfo& tdi = reusableTranslatedDrawInfo();
                    tdi.mode = mode;
                    tdi.vertexCount = count;
                    tdi.baseVertex = basevertex;
                    tdi.shaderBaseVertex = basevertex;
                    tdi.vertexData = vbo->shadowBytes.data() + startOff;
                    tdi.vertexDataByteCount = vbo->shadowBytes.size() - startOff;
                    tdi.vertexStride = posStride;
                    tdi.metalVertexBuffer = vbo->metalBuffer;
                    if (impl_->frameGraph != nullptr) {
                        vbo->liveBindSubmitIndex =
                            impl_->frameGraph->openCommandBufferSubmitIndex();
                    }
                    tdi.metalVertexBufferOffset = startOff;
                    tdi.glVertexBuffer = vaoLayout.primaryBufferName;
                    tdi.indices = effectivePtr;
                    tdi.indexCount = count;
                    tdi.indexType = effectiveType;
                    tdi.glIndexBuffer = elementBufferName;
                    if (useRestartExpansion) {
                        const GLsizei expandedCount = static_cast<GLsizei>(
                            restartExpandedIndices.size());
                        tdi.mode = restartExpandedMode;
                        tdi.vertexCount = expandedCount;
                        tdi.indices = restartExpandedIndices.data();
                        tdi.indexCount = expandedCount;
                        tdi.indexType = GL_UNSIGNED_INT;
                    } else if (!elementIndexTypeNeedsExpansion(type) &&
                        elementBuffer != nullptr &&
                        elementBuffer->metalBuffer != nullptr) {
                        tdi.metalIndexBuffer = elementBuffer->metalBuffer;
                        if (impl_->frameGraph != nullptr) {
                            elementBuffer->liveBindSubmitIndex =
                                impl_->frameGraph->openCommandBufferSubmitIndex();
                        }
                        tdi.metalIndexBufferOffset = indexOffset;
                    }
                    populateTranslatedDrawFixedFunctionState(
                        tdi, *impl_->state, effectiveFragmentShadingRateForProgram(*this, program), this);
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

                    applyCachedVertexArrayLayout(
                        vaoLayout, *impl_->objects, tdi, 0,
                        false, false, &impl_->coldPathProfile,
                        impl_->frameGraph.get());
                    traceOneInstanceDrawInstancedArrays(
                        "glDrawElementsBaseVertex", vaoLayout);

                    logStateResolveCostClass(
                        "drawElementsBaseVertex", programName, vaoName,
                        tdi, vao->attributes.size(), vaoLayoutCacheHit);
                    const double bindingConstructionUniformPackUs =
                        impl_->prepareBindingConstructionUniformBuffers(
                            *program, programName, drawID, tdi,
                            "drawElementsBaseVertex");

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
                            /*genericVertexAttributesPrepared=*/false);
                    const bool ok = impl_->encodeTranslatedDrawAndMarkFbo(
                        tdi, &preflight);
                    if (ok) {
                        return true;
                    }
                    if (reportTranslatedFallbackOnce(program, programName,
                            TranslatedFallbackGate::EncodeFailed, "drawElementsBaseVertex",
                            vaoName, vao->attributes.size(), vaoLayout.primaryBufferName,
                            vbo->shadowBytes.size())) {
                        recordPipelineBuildFailureOnce(program, programName, pipelineBuildError);
                    }
                }
            }
        }
    }

    // Fallback: solid-color draw path.
    SolidColorDrawSetup setup = buildSolidColorDrawSetup(
        *impl_->state,
        *impl_->objects,
        mode,
        "glDrawElementsBaseVertex",
        GL_SHADING_RATE_1X1_PIXELS_EXT,
        impl_->immediate.currentColor
    );
    if (!setup.ok) {
        emitDebugMessage(
            GL_DEBUG_SOURCE_API,
            GL_DEBUG_TYPE_OTHER,
            0,
            GL_DEBUG_SEVERITY_LOW,
            "glDrawElementsBaseVertex: draw skipped (no translated pipeline and solid-color path unsupported)"
        );
        return false;
    }

    setup.info.vertexCount = count;
    setup.info.baseVertex = basevertex;
    setup.info.indices = effectivePtr;
    setup.info.indexCount = count;
    setup.info.indexType = effectiveType;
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
    const bool solidOk = impl_->frameGraph->encodeSolidColorDraw(setup.info);
    if (solidOk) {
        impl_->markBoundDrawFramebufferWritesForMetalDraw(setup.info);
    }
    if (solidOk && impl_->state->boundDrawFramebuffer() == 0) {
        impl_->invalidateDefaultFramebufferShadow();
    }
    if (!solidOk) {
        emitDebugMessage(
            GL_DEBUG_SOURCE_API,
            GL_DEBUG_TYPE_ERROR,
            0,
            GL_DEBUG_SEVERITY_HIGH,
            "glDrawElementsBaseVertex: MetalFrameGraph failed to encode draw"
        );
    }
    return solidOk;
}

bool GLContext::drawRangeElementsBaseVertex(GLenum mode, GLuint start, GLuint end, GLsizei count, GLenum type, const void* indices, GLint basevertex) {
    AssemblyDrawScope assemblyScope(*this, "glDrawRangeElementsBaseVertex");
    if (!assemblyScope.proceed()) {
        return false;
    }
    // Per the GL spec, start/end are range hints only. The spec says we MAY
    // use them for validation but MUST NOT reject draws where indices fall
    // outside [start, end]. We validate the basic constraints and delegate
    // to drawElementsBaseVertex for the actual draw.
    if (count < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (end < start) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    return drawElementsBaseVertex(mode, count, type, indices, basevertex);
}

bool GLContext::drawElementsInstancedBaseVertex(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei instancecount, GLint basevertex, GLuint baseinstance, GLuint drawID, bool forceDrawPrepReset) {
    AssemblyDrawScope assemblyScope(*this, "glDrawElementsInstancedBaseVertex");
    if (!assemblyScope.proceed()) {
        return false;
    }
    if (rejectDisplayListCompileInstancedDraw("glDrawElementsInstancedBaseVertex")) {
        return false;
    }
    if (!isValidDrawMode(mode)) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    if (count < 0 || instancecount < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (count == 0 || instancecount == 0) {
        return true;
    }
    if (!isSupportedElementIndexType(type)) {
        pushError(GL_INVALID_ENUM);
        return false;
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
    if (classicDrawRefusedForMeshPipeline("glDrawElementsInstancedBaseVertex")) {
        return true;
    }
    // GL 4.6 compatibility section 21.3, as in drawArrays.
    if (impl_->selection.renderMode == GL_FEEDBACK) {
        return feedbackDrawCompat(mode, 0, count, indices, type, basevertex, instancecount,
                                  "glDrawElementsInstancedBaseVertex");
    }
    // A vertex array that generic attribute array 0 supersedes and that
    // cannot be read is not transferred (AppGLUnreadVertexArrayScope).
    AppGLUnreadVertexArrayScope unreadVertexArray(
        *impl_, "glDrawElementsInstancedBaseVertex");
    impl_->noteDrawInQueryScope();
    // GL 4.6 §11.3.1: draw-mode / GS-input-topology compat. See
    // drawArraysInstanced for the rationale — the drawElements
    // indirect path lands here so the gate must live at this level
    // to catch `draw_indirect.negative-gshIncompatible-elements`.
    {
        const GLuint progName = impl_->state->currentProgram();
        const GLProgramObject* p = progName != 0
            ? impl_->objects->programs().get(progName)
            : nullptr;
        // Tess-in-pipeline escape — see drawArrays for rationale.
        if (p != nullptr && p->gsPresent && !p->hasTessellation &&
            !isDrawModeCompatibleWithGs(mode, p->gsInputTopology)) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        // GL 4.6 §22.1 / §22.3 — pipeline-stats counter update.
        if (p == nullptr || !p->gsPresent) {
            const GLsizei restartSkip = impl_->countRestartIndices(type, indices, count);
            impl_->updatePrimitiveCountersForNonGsDraw(mode, count, instancecount, restartSkip);
        }
    }
    impl_->touchR5Residency(MetalR5ResidencyTouchKind::Draw);

    if (impl_->frameGraph == nullptr) {
        return false;
    }
    impl_->ensureDefaultDrawableForViewportExtent();
    impl_->encodePendingWork();

    // Resolve element indices. In compatibility profile with no
    // GL_ELEMENT_ARRAY_BUFFER, `indices` is a client pointer, not an offset.
    const GLuint vaoName = impl_->state->boundVertexArray();
    GLVertexArrayObject* vao = (vaoName != 0)
        ? impl_->objects->vertexArrays().get(vaoName)
        : (appglCompatProfileEnabled()
            ? impl_->currentVertexArrayOrDefault()
            : nullptr);
    if (vao == nullptr) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const GLuint elementBufferName = vao->elementArrayBuffer;
    GLBufferObject* elementBuffer = nullptr;
    GLenum effectiveType = type;
    const void* effectivePtr = nullptr;
    std::size_t indexOffset = 0;
    thread_local std::vector<std::uint8_t> clientIndexScratch;
    clientIndexScratch.clear();
    if (elementBufferName == 0) {
        if (count > 0 && indices == nullptr) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        IndexExpansionResult result = expandElementIndices(count, type, indices);
        if (!result.ok) {
            pushError(result.error);
            return false;
        }
        clientIndexScratch = std::move(result.bytes);
        effectiveType = result.outputType;
        effectivePtr = clientIndexScratch.data();
        if (elementIndexTypeNeedsExpansion(type)) {
            logIndexExpansionCostClass(
                "drawElementsInstancedBaseVertex-client", 0,
                type, effectiveType, count, clientIndexScratch.size(),
                false, 0);
        }
    } else {
        elementBuffer = impl_->objects->buffers().get(elementBufferName);
        if (elementBuffer == nullptr || elementBuffer->shadowBytes.empty()) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }

        indexOffset = reinterpret_cast<std::uintptr_t>(indices);
        if (indexOffset > elementBuffer->shadowBytes.size()) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        const void* indexPtr = elementBuffer->shadowBytes.data() + indexOffset;
        effectivePtr = indexPtr;

        if (elementIndexTypeNeedsExpansion(type)) {
            const bool expansionCacheHit =
                elementBuffer->cachedExpansionGeneration == elementBuffer->indexExpansionGeneration &&
                !elementBuffer->cachedExpandedIndices.empty();
            if (!expansionCacheHit) {
                const GLsizei totalIndices = static_cast<GLsizei>(elementBuffer->shadowBytes.size());
                IndexExpansionResult result = expandElementIndices(
                    totalIndices, type, elementBuffer->shadowBytes.data());
                if (!result.ok) {
                    pushError(result.error);
                    return false;
                }
                elementBuffer->cachedExpandedIndices = std::move(result.bytes);
                elementBuffer->cachedExpansionGeneration = elementBuffer->indexExpansionGeneration;
                impl_->noteR5ExpandedIndexCacheRebuilt(*elementBuffer);
            }
            effectiveType = GL_UNSIGNED_SHORT;
            const std::size_t expandedOffset = indexOffset * sizeof(GLushort);
            effectivePtr = elementBuffer->cachedExpandedIndices.data() + expandedOffset;
            impl_->touchR5ExpandedIndexCache(*elementBuffer);
            logIndexExpansionCostClass(
                "drawElementsInstancedBaseVertex", elementBufferName,
                type, effectiveType,
                static_cast<GLsizei>(elementBuffer->shadowBytes.size()),
                elementBuffer->cachedExpandedIndices.size(), expansionCacheHit,
                elementBuffer->cachedExpansionGeneration);
        }
    }

    // GL_NV_fill_rectangle: as in drawArrays, over the indices with the base
    // vertex added, once per instance (the primitives were counted above).
    if (impl_->tryFillRectangleVertexReplay(
            mode, /*first=*/0, count, effectiveType, type, effectivePtr,
            /*indicesHoldRestarts=*/true, basevertex, instancecount,
            baseinstance, drawID, /*countPrimitives=*/false)) {
        return true;
    }

    const GLuint currentProgramNameForLegacyDraw = impl_->state->currentProgram();
    const GLProgramObject* currentProgramForLegacyDraw =
        currentProgramNameForLegacyDraw != 0
            ? impl_->objects->programs().get(currentProgramNameForLegacyDraw)
            : nullptr;
    const bool transformFeedbackActiveForLegacyDraw =
        isTransformFeedbackActive();
    const bool transformFeedbackCaptureActiveForLegacyDraw =
        transformFeedbackActiveForLegacyDraw && !isTransformFeedbackPaused();
    const bool requiresTranslatedLegacyTfCapture =
        transformFeedbackCaptureActiveForLegacyDraw &&
        currentProgramForLegacyDraw != nullptr &&
        currentProgramForLegacyDraw->hasExecutable() &&
        currentProgramForLegacyDraw->hasTranslatedPipeline &&
        !currentProgramForLegacyDraw->transformFeedbackVaryingNames.empty();
    const bool routeLegacyClientArrayThroughTranslatedProgram = [&]() {
        if (requiresTranslatedLegacyTfCapture ||
            currentProgramForLegacyDraw == nullptr ||
            !currentProgramForLegacyDraw->hasExecutable() ||
            !currentProgramForLegacyDraw->hasTranslatedPipeline ||
            currentProgramForLegacyDraw->hasTessellation ||
            currentProgramForLegacyDraw->gsPresent) {
            return false;
        }
        if (!appglLegacyVertexArrayReadable(impl_->legacyVertexArray)) {
            return false;
        }
        // An input whose generic array is enabled reads that array at any
        // location (GL 4.6 compatibility profile, section 10.4); the encoder
        // refuses the draw when it cannot copy the array, and the draw then
        // keeps the routes below.
        const GLVertexArrayObject* currentVao =
            impl_->currentVertexArrayOrDefault();
        bool hasPositionInput = false;
        for (const auto& input :
             currentProgramForLegacyDraw->vertexReflection.vertexInputs) {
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
                    "glDrawElementsInstancedBaseVertex",
                    *currentProgramForLegacyDraw, input, currentVao,
                    impl_->kMaxImmediateDoubleAttribs) ||
                appglLegacyRouteFeedsConventionalInput(
                    "glDrawElementsInstancedBaseVertex", *impl_,
                    *currentProgramForLegacyDraw, input, currentVao);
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
    const bool suppressLegacyFixedFunctionForTf =
        transformFeedbackCaptureActiveForLegacyDraw;
    const bool hasProgrammableDrawForLegacyFallback =
        currentProgramNameForLegacyDraw != 0 ||
        impl_->state->currentProgramPipeline() != 0;
    std::vector<std::uint32_t> legacyRebasedIndices;
    const bool haveLegacyRebasedIndices =
        appglBuildBaseVertexRebasedIndices(
            effectivePtr, effectiveType, count, basevertex,
            legacyRebasedIndices);
    if (routeLegacyClientArrayThroughTranslatedProgram &&
        haveLegacyRebasedIndices &&
        impl_->encodeLegacyClientArrayTranslatedProgramDraw(
            mode, legacyRebasedIndices.data(), count, GL_UNSIGNED_INT,
            "drawElementsInstancedBaseVertex-legacy-logical-vertex-id",
            instancecount, baseinstance, basevertex,
            /*feedEnabledGenericArrays=*/true)) {
        return true;
    }
    if (!suppressLegacyFixedFunctionForTf &&
        !hasProgrammableDrawForLegacyFallback &&
        !requiresTranslatedLegacyTfCapture &&
        haveLegacyRebasedIndices &&
        encodeLegacyClientArrayDraw(
            mode, 0, count, legacyRebasedIndices.data(), GL_UNSIGNED_INT,
            /*indicesAlreadyResolved=*/true,
            routeLegacyClientArrayThroughTranslatedProgram
                ? "glDrawElementsInstancedBaseVertex-translated-fallback"
                : "glDrawElementsInstancedBaseVertex")) {
        return true;
    }

    // Try translated shader pipeline first.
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

    // GL_INTEL_conservative_rasterization, as in drawElementsBaseVertex,
    // once for each instance from baseinstance.
    if (program != nullptr && impl_->state->isEnabled(0x83FE)) {
        GLVertexArrayObject* conservativeVao = impl_->currentVertexArrayOrDefault();
        std::vector<std::uint32_t> conservativeList;
        if (conservativeVao != nullptr &&
            appglConservativeElementList(mode, type, effectiveType, effectivePtr, count,
                                         basevertex, *impl_->state, conservativeList) &&
            impl_->encodeConservativeVertexReplay(
                *program, programName, *conservativeVao, GL_TRIANGLES, 0,
                static_cast<GLsizei>(conservativeList.size()), conservativeList.data(),
                instancecount, baseinstance)) {
            return true;
        }
    }
    // The vertex stage on the CPU, as in drawElementsBaseVertex, once for
    // each instance from baseinstance.
    if (program != nullptr && program->vertexStageOnCpu) {
        GLVertexArrayObject* cpuStageVao = impl_->currentVertexArrayOrDefault();
        std::vector<std::uint32_t> cpuStageList;
        if (cpuStageVao != nullptr &&
            appglConservativeElementList(mode, type, effectiveType, effectivePtr, count,
                                         basevertex, *impl_->state, cpuStageList) &&
            impl_->encodeVertexStageOnCpuDraw(
                *program, programName, *cpuStageVao, GL_TRIANGLES, 0,
                static_cast<GLsizei>(cpuStageList.size()), cpuStageList.data(),
                instancecount, baseinstance)) {
            return true;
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
    // Phase 3f-16: tess-emul for instanced indexed draws. Mirrors
    // the GS path below; the only shared code is the idx32 expand
    // + optional basevertex bias. Kept as a separate block so the
    // passthrough/interpreter precedence over GS-emul (they're
    // mutually exclusive via !geometryEmulated) is preserved.
    if (tessProgram != nullptr &&
        (tessProgram->tessellationEmulated || tessProgram->tessellationInterpreted) &&
        !tessProgram->geometryEmulated && count > 0 && instancecount > 0) {
        std::vector<std::uint32_t> tidx32;
        if (effectiveType == GL_UNSIGNED_INT) {
            tidx32.assign(count, 0);
            std::memcpy(tidx32.data(), effectivePtr, count * sizeof(std::uint32_t));
        } else if (effectiveType == GL_UNSIGNED_SHORT) {
            tidx32.assign(count, 0);
            const std::uint16_t* src16 =
                static_cast<const std::uint16_t*>(effectivePtr);
            for (GLsizei i = 0; i < count; ++i) tidx32[i] = src16[i];
        }
        impl_->compactRestartIndicesForPatchTess(type, tidx32);
        if (!tidx32.empty()) {
            if (basevertex != 0) {
                for (auto& v : tidx32) v = static_cast<std::uint32_t>(
                    static_cast<std::int32_t>(v) + basevertex);
            }
            const GLsizei tessCount = static_cast<GLsizei>(tidx32.size());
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
                *tessProgram, *vao, *impl_->objects, *impl_->state,
                mode, tessCount, /*first=*/0, tidx32.data(),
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

    // GS emul hook for instanced indexed draws. See drawElements
    // and drawArraysInstanced for the sibling paths.
    if (program != nullptr && program->geometryEmulated && count > 0 && instancecount > 0) {
        const bool dcr4eExactNoLegacy =
            dcr4eRequiresExactCpuGsNoLegacyFallback(
                program, mode, isTransformFeedbackActive());
        std::vector<std::uint32_t> idx32(static_cast<std::size_t>(count));
        if (effectiveType == GL_UNSIGNED_INT) {
            const std::uint32_t* src32 = static_cast<const std::uint32_t*>(effectivePtr);
            std::memcpy(idx32.data(), src32, count * sizeof(std::uint32_t));
        } else if (effectiveType == GL_UNSIGNED_SHORT) {
            const std::uint16_t* src16 = static_cast<const std::uint16_t*>(effectivePtr);
            for (GLsizei i = 0; i < count; ++i) idx32[i] = src16[i];
        } else {
            idx32.clear();
        }
        if (!idx32.empty()) {
            const auto vsTexMap = impl_->buildSampledTextureMap(
                program->vertexSpirv,
                &program->vertexReflection, *program);
            const auto gsTexMap = impl_->buildSampledTextureMap(
                program->geometrySpirv,
                &program->geometryReflection, *program);
            const auto vsImgMap = impl_->buildStorageImageMap(
                program->vertexSpirv,
                &program->vertexReflection, *program);
            const auto gsImgMap = impl_->buildStorageImageMap(
                program->geometrySpirv,
                &program->geometryReflection, *program);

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
                        *program, impl_->matrixState,
                        impl_->state->isEnabled(GL_VERTEX_PROGRAM_TWO_SIDE),
                        impl_->vertexColorClampActive(),
                        0, 0, 0, nullptr, nullptr, nullptr, 1.0f, 0.0f, 1.0f,
                        &impl_->clipPlanes, emulClipMask)) {
                    program->markUniformsDirty();
                }
            }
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
                std::vector<std::uint32_t> tessIdx32 = idx32;
                impl_->compactRestartIndicesForPatchTess(type, tessIdx32);
                if (!tessIdx32.empty()) {
                    if (basevertex != 0) {
                        for (auto& v : tessIdx32) {
                            v = static_cast<std::uint32_t>(
                                static_cast<std::int32_t>(v) + basevertex);
                        }
                    }
                    const GLsizei tessCount =
                        static_cast<GLsizei>(tessIdx32.size());
                    priorStage = appgl::emulateTessellationDraw(
                        *program, *vao, *impl_->objects, *impl_->state,
                        mode, tessCount, /*first=*/0, tessIdx32.data(),
                        instancecount, baseinstance,
                        tcsSamMap.empty() ? nullptr : &tcsSamMap,
                        tcsImgMap.empty() ? nullptr : &tcsImgMap,
                        tesSamMap.empty() ? nullptr : &tesSamMap,
                        tesImgMap.empty() ? nullptr : &tesImgMap,
                        vsTexMap.empty() ? nullptr : &vsTexMap,
                        vsImgMap.empty() ? nullptr : &vsImgMap);
                    if (!priorStage.ok && !priorStage.diagnostic.empty()) {
                        APPGL_LOG(SHADER,
                                  @"drawElementsInstancedBaseVertex tess+GS: tess-emul: %s",
                                  priorStage.diagnostic.c_str());
                    }
                }
            }

            std::vector<std::uint32_t> geomIdx32 = idx32;
            // basevertex applied per GL 4.6 §10.6.3: each element
            // index gets `basevertex` added before VBO fetch.
            if (basevertex != 0) {
                for (auto& v : geomIdx32) {
                    v = static_cast<std::uint32_t>(
                        static_cast<std::int32_t>(v) + basevertex);
                }
            }
            appgl::EmulatedDraw ed = appgl::emulateGeometryDraw(
                *program, *vao, *impl_->objects, *impl_->state,
                mode, count, /*first=*/0, geomIdx32.data(),
                instancecount, baseinstance,
                vsTexMap.empty() ? nullptr : &vsTexMap,
                gsTexMap.empty() ? nullptr : &gsTexMap,
                vsImgMap.empty() ? nullptr : &vsImgMap,
                gsImgMap.empty() ? nullptr : &gsImgMap,
                (hasTess && priorStage.ok) ? &priorStage : nullptr);
            if (ed.ok) {
                if (impl_->writeGsXfbAndCheckDiscard(*program, ed)) return true;
                if (ed.vertexCount == 0) return true;
                if (!program->geometryEmulatedTransformFeedbackOnly &&
                    impl_->encodeEmulatedGsDraw(*program, programName, ed)) return true;
                if (!program->geometryEmulatedTransformFeedbackOnly &&
                    dcr4eExactNoLegacy) {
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
        count > 0 && instancecount > 0 &&
        effectivePtr != nullptr) {
        std::vector<std::uint32_t> idx32(static_cast<std::size_t>(count));
        if (effectiveType == GL_UNSIGNED_INT) {
            std::memcpy(idx32.data(), effectivePtr, count * sizeof(std::uint32_t));
        } else if (effectiveType == GL_UNSIGNED_SHORT) {
            const std::uint16_t* src16 =
                static_cast<const std::uint16_t*>(effectivePtr);
            for (GLsizei i = 0; i < count; ++i) idx32[i] = src16[i];
        } else {
            idx32.clear();
        }
        if (!idx32.empty() && basevertex != 0) {
            for (auto& v : idx32) {
                v = static_cast<std::uint32_t>(
                    static_cast<std::int32_t>(v) + basevertex);
            }
        }

        std::vector<std::uint32_t> capIdx;
        if (!idx32.empty()) {
            const std::size_t n = idx32.size();
            switch (mode) {
                case GL_POINTS:
                case GL_LINES:
                case GL_TRIANGLES:
                    capIdx = idx32;
                    break;
                case GL_LINE_STRIP:
                    if (n >= 2) {
                        capIdx.reserve(2 * (n - 1));
                        for (std::size_t i = 0; i + 1 < n; ++i) {
                            capIdx.push_back(idx32[i]);
                            capIdx.push_back(idx32[i + 1]);
                        }
                    }
                    break;
                case GL_LINE_LOOP:
                    if (n >= 2) {
                        capIdx.reserve(2 * n);
                        for (std::size_t i = 0; i < n; ++i) {
                            capIdx.push_back(idx32[i]);
                            capIdx.push_back(idx32[(i + 1) % n]);
                        }
                    }
                    break;
                case GL_TRIANGLE_STRIP:
                    if (n >= 3) {
                        capIdx.reserve(3 * (n - 2));
                        for (std::size_t i = 0; i + 2 < n; ++i) {
                            if ((i & 1u) == 0u) {
                                capIdx.push_back(idx32[i]);
                                capIdx.push_back(idx32[i + 1]);
                                capIdx.push_back(idx32[i + 2]);
                            } else {
                                capIdx.push_back(idx32[i + 1]);
                                capIdx.push_back(idx32[i]);
                                capIdx.push_back(idx32[i + 2]);
                            }
                        }
                    }
                    break;
                case GL_TRIANGLE_FAN:
                    if (n >= 3) {
                        capIdx.reserve(3 * (n - 2));
                        for (std::size_t i = 1; i + 1 < n; ++i) {
                            capIdx.push_back(idx32[0]);
                            capIdx.push_back(idx32[i]);
                            capIdx.push_back(idx32[i + 1]);
                        }
                    }
                    break;
                default:
                    capIdx.clear();
                    break;
            }
        }
        if (!capIdx.empty() && !program->vertexSpirv.empty()) {
            const GLenum capTopology =
                (mode == GL_POINTS) ? GL_POINTS :
                (mode == GL_LINES || mode == GL_LINE_STRIP || mode == GL_LINE_LOOP) ? GL_LINES :
                GL_TRIANGLES;
            const auto vsTexMap = impl_->buildSampledTextureMap(
                program->vertexSpirv,
                &program->vertexReflection, *program);
            const auto vsImgMap = impl_->buildStorageImageMap(
                program->vertexSpirv,
                &program->vertexReflection, *program);
            appgl::EmulatedDraw ed = appgl::emulateVsOnlyDrawForTf(
                *program, *vao, *impl_->objects, *impl_->state,
                capTopology, static_cast<GLsizei>(capIdx.size()), /*first=*/0,
                instancecount, baseinstance,
                capIdx.data(),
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
                APPGL_LOG(SHADER, @"drawElementsInstancedBaseVertex VS-only-TF: %s",
                          ed.diagnostic.c_str());
            }
        }
    }

    if (program != nullptr && program->hasTranslatedPipeline) {
        if (vao->attributes.empty()) {
            reportTranslatedFallbackOnce(program, programName,
                TranslatedFallbackGate::EmptyAttributes, "drawElementsInstancedBaseVertex",
                vaoName, 0, 0, 0);
        }
        if (!vao->attributes.empty()) {
            bool vaoLayoutCacheHit = false;
            const auto& vaoLayout =
                cachedVertexArrayLayout(
                    *vao, true, &vaoLayoutCacheHit,
                    true, false, &impl_->coldPathProfile);
            GLBufferObject* vbo = (vaoLayout.primaryBufferName != 0)
                ? impl_->objects->buffers().get(vaoLayout.primaryBufferName)
                : nullptr;
            AppGLBaseVertexPackedClientDraw packedClientDraw;
            if (vbo == nullptr &&
                appglBuildBaseVertexGenericClientDraw(
                    *program, *vao, *impl_->objects, effectivePtr,
                    effectiveType, count, basevertex, packedClientDraw)) {
                TranslatedDrawInfo& tdi = reusableTranslatedDrawInfo();
                tdi.mode = mode;
                tdi.vertexCount = count;
                tdi.baseVertex = 0;
                tdi.shaderBaseVertex = basevertex;
                tdi.instanceCount = instancecount;
                tdi.baseInstance = baseinstance;
                tdi.vertexData = packedClientDraw.vertexBytes.data();
                tdi.vertexDataByteCount = packedClientDraw.vertexBytes.size();
                tdi.vertexStride = packedClientDraw.vertexStride;
                tdi.metalVertexBuffer = nullptr;
                tdi.metalVertexBufferOffset = 0;
                tdi.glVertexBuffer = 0;
                tdi.indices = nullptr;
                tdi.indexCount = 0;
                tdi.indexType = 0;
                tdi.glIndexBuffer = 0;
                tdi.metalIndexBuffer = nullptr;
                tdi.metalIndexBufferOffset = 0;
                tdi.vertexAttributeLayouts =
                    std::move(packedClientDraw.layouts);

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

                logStateResolveCostClass(
                    "drawElementsInstancedBaseVertex-client-generic",
                    programName, vaoName, tdi, vao->attributes.size(),
                    vaoLayoutCacheHit);
                const double bindingConstructionUniformPackUs =
                    impl_->prepareBindingConstructionUniformBuffers(
                        *program, programName, drawID, tdi,
                        "drawElementsInstancedBaseVertex-client-generic");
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
                        tdi.fboStencilTexture =
                            impl_->resolveFBOSeparateStencilTarget(
                                &tdi.fboStencilSlice,
                                &tdi.fboStencilLevel);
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
                        /*genericVertexAttributesPrepared=*/false);
                const bool ok = impl_->encodeTranslatedDrawAndMarkFbo(
                    tdi, &preflight);
                if (ok) {
                    return true;
                }
                if (reportTranslatedFallbackOnce(
                        program, programName,
                        TranslatedFallbackGate::EncodeFailed,
                        "drawElementsInstancedBaseVertex-client-generic",
                        vaoName, vao->attributes.size(),
                        vaoLayout.primaryBufferName,
                        packedClientDraw.vertexBytes.size())) {
                    recordPipelineBuildFailureOnce(
                        program, programName, pipelineBuildError);
                }
            }
            // A client array the packed draw above does not take (another
            // type, a buffer array beside it, a vertex number the program
            // reads): the generic client snapshot, every array from its own
            // source.
            if (appglDrawBaseVertexElementsFromClientSnapshot(
                    *this, *impl_, *program, programName, drawID, mode, type,
                    effectiveType, effectivePtr, count, basevertex,
                    instancecount, baseinstance, vaoName, *vao,
                    "drawElementsInstancedBaseVertex-client-snapshot")) {
                return true;
            }
            if (vbo == nullptr) {
                reportTranslatedFallbackOnce(program, programName,
                    TranslatedFallbackGate::NullVBO, "drawElementsInstancedBaseVertex",
                    vaoName, vao->attributes.size(), vaoLayout.primaryBufferName, 0);
            } else if (vbo->shadowBytes.empty()) {
                reportTranslatedFallbackOnce(program, programName,
                    TranslatedFallbackGate::ShadowBytesEmpty, "drawElementsInstancedBaseVertex",
                    vaoName, vao->attributes.size(), vaoLayout.primaryBufferName, 0);
            }
            if (vbo != nullptr && !vbo->shadowBytes.empty()) {
                const std::size_t posStride = vaoLayout.primaryStride;
                const std::size_t startOff = vaoLayout.primaryBaseOffset;

                if (startOff > vbo->shadowBytes.size()) {
                    reportTranslatedFallbackOnce(program, programName,
                        TranslatedFallbackGate::OffsetOverflow, "drawElementsInstancedBaseVertex",
                        vaoName, vao->attributes.size(), vaoLayout.primaryBufferName,
                        vbo->shadowBytes.size());
                }
                if (startOff <= vbo->shadowBytes.size()) {
                    // GL 4.6 core section 10.3.6: in every DrawElements
                    // command an element equal to the primitive restart
                    // index ends the primitive and is not processed as a
                    // vertex, the comparison made before basevertex is
                    // added. Metal ends a strip only at the all-ones index
                    // of the index type, so when the restart index occurs
                    // in the drawn elements they are drawn as the
                    // primitives of each segment, as glDrawElements draws
                    // them, with this draw's instances, base vertex and
                    // base instance, and the element buffer is not handed
                    // to the encoder.
                    std::vector<std::uint32_t> restartExpandedIndices;
                    GLenum restartExpandedMode = mode;
                    const bool useRestartExpansion =
                        buildPrimitiveRestartExpandedElements(
                            mode, type, effectiveType, effectivePtr, count,
                            *impl_->state, restartExpandedIndices,
                            restartExpandedMode);
                    static const bool tracePrimitiveRestart =
                        std::getenv("APPGL_TRACE_PRIMITIVE_RESTART") != nullptr;
                    if (tracePrimitiveRestart &&
                        (impl_->state->isEnabled(GL_PRIMITIVE_RESTART) ||
                         impl_->state->isEnabled(GL_PRIMITIVE_RESTART_FIXED_INDEX))) {
                        std::fprintf(stderr,
                            "[APPGL] primitive-restart route=instanced"
                            " mode=0x%04x count=%d instances=%d expanded=%d"
                            " expanded-mode=0x%04x expanded-count=%zu\n",
                            static_cast<unsigned>(mode),
                            static_cast<int>(count),
                            static_cast<int>(instancecount),
                            useRestartExpansion ? 1 : 0,
                            static_cast<unsigned>(restartExpandedMode),
                            restartExpandedIndices.size());
                    }
                    if (useRestartExpansion && restartExpandedIndices.empty()) {
                        // Every segment is shorter than one primitive.
                        return true;
                    }
                    // C51 draw-prep memo: identical generation key =>
                    // reuse the persistent tdi's prepared blocks. The
                    // SSO/subroutine hazard recomputes EVERY draw and is
                    // never memoized (S23 lesson).
                    bool memoHit = false;
                    bool memoHazard = false;
                    bool memoHazardComputed = false;
                    if (forceDrawPrepReset) {
                        impl_->drawPrepMemo.valid = false;
                    } else if (impl_->drawPrepMemoEnabled()) {
                        const bool hazard =
                            currentDrawHasProgramPipelineOrSubroutinePlanCacheHazard(
                                impl_->state.get(), impl_->objects.get());
                        memoHazard = hazard;
                        memoHazardComputed = true;
                        auto& memo = impl_->drawPrepMemo;
                        const std::uint64_t stateGen = impl_->state->stateGeneration();
                        const GLuint drawFbo = impl_->state->boundDrawFramebuffer();
                        if (memo.valid && !hazard &&
                            memo.stateGen == stateGen &&
                            memo.program == programName &&
                            memo.programExecGen == program->executableGeneration &&
                            memo.pipelineEmuFrag == program->pipelineEmulationFragmentProgram &&
                            memo.vao == vaoName &&
                            memo.vaoAttribGen == vao->attribGeneration &&
                            memo.drawFbo == drawFbo) {
                            memoHit = true;
                            ++impl_->prepMemoHits;
                        } else {
                            ++impl_->prepMemoMisses;
                            if (memo.valid) {
                                if (hazard) ++impl_->prepMemoBustsHazard;
                                else if (memo.stateGen != stateGen) {
                                    ++impl_->prepMemoBustsStateGen;
                                    // C52(a): bust topology — every domain
                                    // that advanced since the snapshot.
                                    for (unsigned d = 0; d < appgl::GLStateTracker::kDomainCount; ++d) {
                                        if (impl_->state->domainGeneration(d) != memo.domainGens[d]) {
                                            ++impl_->prepMemoBustsByDomain[d];
                                        }
                                    }
                                }
                                else if (memo.program != programName ||
                                         memo.programExecGen != program->executableGeneration ||
                                         memo.pipelineEmuFrag != program->pipelineEmulationFragmentProgram)
                                    ++impl_->prepMemoBustsProgram;
                                else if (memo.vao != vaoName ||
                                         memo.vaoAttribGen != vao->attribGeneration)
                                    ++impl_->prepMemoBustsVao;
                                else ++impl_->prepMemoBustsFbo;
                            }
                            memo.valid = !hazard;
                            memo.stateGen = stateGen;
                            for (unsigned d = 0; d < appgl::GLStateTracker::kDomainCount; ++d) {
                                memo.domainGens[d] = impl_->state->domainGeneration(d);
                            }
                            memo.program = programName;
                            memo.programExecGen = program->executableGeneration;
                            memo.pipelineEmuFrag = program->pipelineEmulationFragmentProgram;
                            memo.vao = vaoName;
                            memo.vaoAttribGen = vao->attribGeneration;
                            memo.drawFbo = drawFbo;
                        }
                    }
                    TranslatedDrawInfo& tdi = reusableTranslatedDrawInfo(/*reset=*/!memoHit);
                    tdi.prepMemoHit = memoHit;  // C51 lever 2 input
                    tdi.hazardPrecomputed = memoHazardComputed;
                    tdi.hazardPrecomputedValue = memoHazard;
                    tdi.mode = mode;
                    tdi.vertexCount = count;
                    tdi.baseVertex = basevertex;
                    tdi.shaderBaseVertex = basevertex;
                    tdi.instanceCount = instancecount;
                    tdi.baseInstance = baseinstance;
                    tdi.vertexData = vbo->shadowBytes.data() + startOff;
                    tdi.vertexDataByteCount = vbo->shadowBytes.size() - startOff;
                    tdi.vertexStride = posStride;
                    tdi.metalVertexBuffer = vbo->metalBuffer;
                    if (impl_->frameGraph != nullptr) {
                        vbo->liveBindSubmitIndex =
                            impl_->frameGraph->openCommandBufferSubmitIndex();
                    }
                    tdi.metalVertexBufferOffset = startOff;
                    tdi.glVertexBuffer = vaoLayout.primaryBufferName;
                    tdi.indices = effectivePtr;
                    tdi.indexCount = count;
                    tdi.indexType = effectiveType;
                    tdi.glIndexBuffer = elementBufferName;
                    // C51: conditionally-set per-draw fields MUST reset
                    // before their conditional on the no-reset (memo HIT)
                    // path — a ubyte-index draw after a direct-index draw
                    // otherwise inherits the previous draw's stale Metal
                    // index buffer (the basevertex 5-case sweep catch).
                    tdi.metalIndexBuffer = nullptr;
                    tdi.metalIndexBufferOffset = 0;
                    if (useRestartExpansion) {
                        const GLsizei expandedCount = static_cast<GLsizei>(
                            restartExpandedIndices.size());
                        tdi.mode = restartExpandedMode;
                        tdi.vertexCount = expandedCount;
                        tdi.indices = restartExpandedIndices.data();
                        tdi.indexCount = expandedCount;
                        tdi.indexType = GL_UNSIGNED_INT;
                    } else if (!elementIndexTypeNeedsExpansion(type) &&
                        elementBuffer != nullptr &&
                        elementBuffer->metalBuffer != nullptr) {
                        tdi.metalIndexBuffer = elementBuffer->metalBuffer;
                        if (impl_->frameGraph != nullptr) {
                            elementBuffer->liveBindSubmitIndex =
                                impl_->frameGraph->openCommandBufferSubmitIndex();
                        }
                        tdi.metalIndexBufferOffset = indexOffset;
                    }
                    if (!memoHit) {
                    populateTranslatedDrawFixedFunctionState(
                        tdi, *impl_->state, effectiveFragmentShadingRateForProgram(*this, program), this);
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

                    applyCachedVertexArrayLayout(
                        vaoLayout, *impl_->objects, tdi, 0,
                        false, false, &impl_->coldPathProfile,
                        impl_->frameGraph.get());

                    logStateResolveCostClass(
                        "drawElementsInstancedBaseVertex", programName, vaoName,
                        tdi, vao->attributes.size(), vaoLayoutCacheHit);
                    }  // !memoHit — prepared blocks reused on hit
                    const double bindingConstructionUniformPackUs =
                        impl_->prepareBindingConstructionUniformBuffers(
                            *program, programName, drawID, tdi,
                            "drawElementsInstancedBaseVertex");

                    if (memoHit) {
                        // Sampler resolve always runs (producer drains /
                        // coherence carve-out); its push vectors must not
                        // accumulate across reuse.
                        tdi.fragmentTextures.clear();
                        tdi.vertexTextures.clear();
                        // Stage C: resolveSamplerBindings ALSO appends
                        // per-draw to sampledTextureNames — without this
                        // clear the vector grows across hits and the
                        // wrapper's marking loops go O(n^2) per frame
                        // (the Gate-1 residual: +4.6us/draw on textured
                        // warm arms, invisible on untextured quads).
                        tdi.sampledTextureNames.clear();
                        impl_->resolveSamplerBindings(*program, tdi);
                        // Coherent maps, unmaps, and rename-on-write can
                        // change the concrete UBO source bytes/pointers without
                        // changing the draw-prep memo's state key. Refresh UBOs
                        // on memo hits as narrowly as the sampler refresh above,
                        // preserving the existing SSBO/image/cache policy.
                        impl_->resolveUBOBindings(*program, tdi);
                    } else {
                        impl_->resolveBindingConstructionForTranslatedDraw(
                            *program, tdi, bindingConstructionUniformPackUs);
                    }

                    // RC-A02: resolve FBO render target.
                    if (!memoHit) {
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
                            /*genericVertexAttributesPrepared=*/false);
                    const bool ok = impl_->encodeTranslatedDrawAndMarkFbo(
                        tdi, &preflight);
                    if (ok) {
                        return true;
                    }
                    if (reportTranslatedFallbackOnce(program, programName,
                            TranslatedFallbackGate::EncodeFailed, "drawElementsInstancedBaseVertex",
                            vaoName, vao->attributes.size(), vaoLayout.primaryBufferName,
                            vbo->shadowBytes.size())) {
                        recordPipelineBuildFailureOnce(program, programName, pipelineBuildError);
                    }
                }
            }
        }
    }

    // Fallback: solid-color draw path (no instancing support in solid-color).
    SolidColorDrawSetup setup = buildSolidColorDrawSetup(
        *impl_->state,
        *impl_->objects,
        mode,
        "glDrawElementsInstancedBaseVertex",
        GL_SHADING_RATE_1X1_PIXELS_EXT,
        impl_->immediate.currentColor
    );
    if (!setup.ok) {
        emitDebugMessage(
            GL_DEBUG_SOURCE_API,
            GL_DEBUG_TYPE_OTHER,
            0,
            GL_DEBUG_SEVERITY_LOW,
            "glDrawElementsInstancedBaseVertex: draw skipped (no translated pipeline and solid-color path unsupported)"
        );
        return false;
    }

    setup.info.vertexCount = count;
    setup.info.baseVertex = basevertex;
    setup.info.indices = effectivePtr;
    setup.info.indexCount = count;
    setup.info.indexType = effectiveType;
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
    const bool solidOk = impl_->frameGraph->encodeSolidColorDraw(setup.info);
    if (solidOk) {
        impl_->markBoundDrawFramebufferWritesForMetalDraw(setup.info);
    }
    if (solidOk && impl_->state->boundDrawFramebuffer() == 0) {
        impl_->invalidateDefaultFramebufferShadow();
    }
    if (!solidOk) {
        emitDebugMessage(
            GL_DEBUG_SOURCE_API,
            GL_DEBUG_TYPE_ERROR,
            0,
            GL_DEBUG_SEVERITY_HIGH,
            "glDrawElementsInstancedBaseVertex: MetalFrameGraph failed to encode draw"
        );
    }
    return solidOk;
}

bool GLContext::multiDrawArrays(GLenum mode, const GLint* first, const GLsizei* count, GLsizei drawcount) {
    AssemblyDrawScope assemblyScope(*this, "glMultiDrawArrays");
    if (!assemblyScope.proceed()) {
        return false;
    }
    if (!isValidDrawMode(mode)) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    if (drawcount < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (drawcount > 0 && (first == nullptr || count == nullptr)) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    for (GLsizei i = 0; i < drawcount; ++i) {
        if (count[i] < 0) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
    }
    for (GLsizei i = 0; i < drawcount; ++i) {
        if (count[i] > 0) {
            drawArrays(mode, first[i], count[i], static_cast<GLuint>(i));
        }
    }
    return true;
}

bool GLContext::multiDrawElements(GLenum mode, const GLsizei* count, GLenum type, const void* const* indices, GLsizei drawcount) {
    AssemblyDrawScope assemblyScope(*this, "glMultiDrawElements");
    if (!assemblyScope.proceed()) {
        return false;
    }
    if (!isValidDrawMode(mode)) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    if (drawcount < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (!isSupportedElementIndexType(type)) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    if (drawcount > 0 && (count == nullptr || indices == nullptr)) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    for (GLsizei i = 0; i < drawcount; ++i) {
        if (count[i] < 0) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
    }
    for (GLsizei i = 0; i < drawcount; ++i) {
        if (count[i] > 0) {
            drawElements(mode, count[i], type, indices[i], static_cast<GLuint>(i));
        }
    }
    return true;
}

bool GLContext::multiDrawElementsBaseVertex(GLenum mode, const GLsizei* count, GLenum type, const void* const* indices, GLsizei drawcount, const GLint* basevertex) {
    AssemblyDrawScope assemblyScope(*this, "glMultiDrawElementsBaseVertex");
    if (!assemblyScope.proceed()) {
        return false;
    }
    if (!isValidDrawMode(mode)) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    if (drawcount < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (!isSupportedElementIndexType(type)) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    // GL 4.6 §10.5: per-sub-draw count must be non-negative. Check
    // ALL entries up-front so an out-of-bounds value doesn't silently
    // drop some sub-draws before the error is reported. CTS
    // `draw_elements_base_vertex_tests.invalid_count_argument` asserts
    // INVALID_VALUE.
    if (count != nullptr) {
        for (GLsizei i = 0; i < drawcount; ++i) {
            if (count[i] < 0) {
                pushError(GL_INVALID_VALUE);
                return false;
            }
        }
    }
    // Multi-draw decomposes into individual draws per the GL spec.
    const bool sparseMultiDrawState =
        impl_->currentDrawStateReferencesSparseBuffer(/*indirectBufferName=*/0);
    for (GLsizei i = 0; i < drawcount; ++i) {
        if (count[i] > 0) {
            const bool forceDrawPrepReset =
                sparseMultiDrawState ||
                drawcount > 1 ||
                static_cast<GLuint>(i) != 0 ||
                basevertex[i] != 0;
            drawElementsBaseVertex(mode, count[i], type, indices[i],
                                   basevertex[i], static_cast<GLuint>(i),
                                   forceDrawPrepReset);
        }
    }
    return true;
}
