// This file is textually included by GLContextShader.inc.mm. Do not compile it directly.
// It contains the GLContext shader-program query method body split out for navigation only.

namespace {

bool isPublicProgramUniform(const GLProgramUniformInfo& uniform) {
    return !uniform.implementationInternal;
}

std::size_t publicProgramUniformCount(const GLProgramObject& program) {
    return static_cast<std::size_t>(std::count_if(
        program.uniforms.begin(), program.uniforms.end(),
        [](const GLProgramUniformInfo& uniform) {
            return isPublicProgramUniform(uniform);
        }));
}

const GLProgramUniformInfo* publicProgramUniformAt(
    const GLProgramObject& program,
    std::size_t publicIndex) {
    std::size_t index = 0;
    for (const auto& uniform : program.uniforms) {
        if (!isPublicProgramUniform(uniform)) {
            continue;
        }
        if (index == publicIndex) {
            return &uniform;
        }
        ++index;
    }
    return nullptr;
}

struct ActiveUniformQueryEntry {
    std::string name;
    GLenum type = 0;
    GLint size = 1;
};

// GL 4.6 §7.3.1 spells an array uniform's resource name with the "[0]"
// suffix; `defaultBlockActiveExtent` is keyed by the declared name.
std::string strippedUniformResourceName(const std::string& name) {
    if (name.size() >= 3 && name.compare(name.size() - 3, 3, "[0]") == 0) {
        return name.substr(0, name.size() - 3);
    }
    return name;
}

// The link-time decision, read back. `active` is false only for a name the
// linker resolved AND found unreachable; absence means "not resolvable",
// which is fully active. See GLProgramObject::defaultBlockActiveExtent.
GLint programUniformActiveExtent(
    const GLProgramObject& program,
    const std::string& declaredName,
    GLint declaredSize,
    bool& active) {
    active = true;
    const GLint declared = std::max<GLint>(declaredSize, 1);
    const auto it = program.defaultBlockActiveExtent.find(declaredName);
    if (it == program.defaultBlockActiveExtent.end()) {
        return declared;
    }
    if (it->second <= 0) {
        active = false;
        return 0;
    }
    return std::min<GLint>(declared, it->second);
}

// One entry of the UNIFORM interface's resource list as GetActiveUniform
// reports it. Inactive default-block uniforms were already dropped from
// the list at link, so the enumeration is verbatim; what is left to apply
// is the active *extent* of an array uniform, which GetActiveUniform
// reports as `size`.
ActiveUniformQueryEntry activeUniformQueryEntryForResource(
    const GLProgramObject& program,
    const GLProgramResourceEntry& resource) {
    bool active = true;
    const GLint extent = programUniformActiveExtent(
        program,
        strippedUniformResourceName(resource.name),
        resource.arraySize,
        active);
    return {
        resource.name,
        resource.type,
        active ? std::max<GLint>(extent, 1)
               : std::max<GLint>(resource.arraySize, 1)
    };
}

std::vector<ActiveUniformQueryEntry> activeUniformQueryEntries(
    const GLProgramObject& program,
    GLObjectStore& objects) {
    std::vector<ActiveUniformQueryEntry> entries;
    // Nameless SPIR-V programs USED to return an empty enumeration here —
    // defensible only while such programs had no uniform table at all. The
    // ARB_gl_spirv repack now builds real (possibly empty-named) entries,
    // and simple-without-names asserts ACTIVE_UNIFORMS counts them; the
    // stripped-name contract lives in ACTIVE_UNIFORM_MAX_LENGTH == 1.

    // GL 4.6 sec. 7.3.1.1: "the index of a resource in the UNIFORM interface
    // ... is the same as the active uniform index" that GetActiveUniform,
    // GetActiveUniformName, GetActiveUniformsiv, GetUniformIndices and
    // UNIFORM_BLOCK_ACTIVE_UNIFORM_INDICES all use, and sec. 7.6 bounds that
    // one index space by ACTIVE_UNIFORMS. So this enumeration has to be the
    // linker's resourceUniforms list -- one entry per index, in order.
    //
    // Enumerating a *filtered* list here while every other query kept
    // indexing resourceUniforms raw split the index space in two:
    // ACTIVE_UNIFORMS counted the short list, block indices addressed the
    // long one. CTS then reads "Invalid active uniform index 5 in block
    // 'BlockE'" (glcUniformBlockCase.cpp:1781) after enumerating only 0..4,
    // and program_interface_query.uniform-types reads ACTIVE_UNIFORMS = 14
    // against UNIFORM/ACTIVE_RESOURCES = 52 for the same program.
    if (!program.resourceUniforms.empty()) {
        entries.reserve(program.resourceUniforms.size());
        for (const auto& resource : program.resourceUniforms) {
            entries.push_back(
                activeUniformQueryEntryForResource(program, resource));
        }
        return entries;
    }

    // Programs that never reached SPIRV-Cross carry no resource list; the
    // bare uniform list is the index space, minus AppGL's own internals.
    entries.reserve(publicProgramUniformCount(program));
    for (const auto& uniform : program.uniforms) {
        if (!isPublicProgramUniform(uniform)) {
            continue;
        }
        bool active = true;
        const GLint extent = programUniformActiveExtent(
            program, uniform.name, uniform.arraySize, active);
        if (!active) {
            continue;
        }
        entries.push_back({
            uniform.name,
            uniform.type,
            std::max<GLint>(extent, 1)
        });
    }
    return entries;
}

// The entry `index` of activeUniformQueryEntries. A program with a
// resource list answers from that one resource instead of building the
// whole list: GetActiveUniform is called once per index, and a list built
// per call made reading every active uniform cost the square of their
// number (and a search by name through GetActiveUniform, as programs do,
// the cube).
bool activeUniformQueryEntryAt(const GLProgramObject& program,
                               GLObjectStore& objects,
                               std::size_t index,
                               ActiveUniformQueryEntry& out) {
    if (!program.resourceUniforms.empty()) {
        if (index >= program.resourceUniforms.size()) {
            return false;
        }
        out = activeUniformQueryEntryForResource(
            program, program.resourceUniforms[index]);
        return true;
    }
    const auto entries = activeUniformQueryEntries(program, objects);
    if (index >= entries.size()) {
        return false;
    }
    out = entries[index];
    return true;
}

bool isImplementationInternalUniformLocation(
    const GLProgramObject& program,
    GLint location) {
    if (location < 0) {
        return false;
    }
    for (const auto& uniform : program.uniforms) {
        const GLint slots = std::max<GLint>(uniform.arraySize, 1);
        if (uniform.location >= 0 &&
            location >= uniform.location &&
            location < uniform.location + slots) {
            return uniform.implementationInternal;
        }
    }
    return false;
}

}  // namespace

bool GLContext::useProgram(GLuint program) {
    // Store the name, not an object pointer or the current executable. Compile
    // alone must not bind/delete/reset anything; replay revalidates the object
    // and the then-current transform-feedback state through this same method.
    // The callback helper executes neither during capture nor during replay:
    // COMPILE_AND_EXECUTE falls through exactly once, and replay cannot recapture.
    if (recordDisplayListCallback([program](GLContext& replayContext) {
            (void)replayContext.useProgram(program);
        })) {
        return true;
    }
    if (immediateModeActiveCompat()) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (program != 0) {
        GLProgramObject* object = impl_->objects->programs().get(program);
        if (object == nullptr) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
        if (!object->linked) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
    }
    // Sprint 9 Phase 1 (CKPT101): GL 4.6 §13.2.2 — UseProgram must
    // generate INVALID_OPERATION when transform feedback is active and
    // not paused on the currently-bound TF object. CTS
    // `transform_feedback.api_errors_test` plants beginTransformFeedback
    // then calls useProgram(0) and asserts the error is generated.
    const bool tfActive = isTransformFeedbackActive();
    const bool tfPaused = impl_->isTfPausedOnBoundImpl();
    if (tfActive && !tfPaused) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // GL 4.6 §7.3 deferred-delete protocol: if the outgoing current
    // program was already flagged deleteRequested by a prior
    // glDeleteProgram, this is the moment it actually gets erased —
    // after the state->useProgram() call below has made it no longer
    // current. See deleteProgram for the rationale. Skip when the
    // outgoing program is the same as the incoming program (redundant
    // glUseProgram(N)→glUseProgram(N)).
    const GLuint outgoing = impl_->state->programBoundByUseProgram();
    bool finalizeOutgoingAfterSwitch = false;
    if (outgoing != 0 && outgoing != program) {
        GLProgramObject* outgoingObj = impl_->objects->programs().get(outgoing);
        if (outgoingObj != nullptr && outgoingObj->deleteRequested) {
            finalizeOutgoingAfterSwitch = true;
        }
    }
    // GL_EXT_separate_shader_objects: UseProgram is UseShaderProgramEXT of
    // each stage and ActiveProgramEXT with the same program. A program those
    // commands bound that is flagged for deletion goes once nothing binds it.
    GLuint outgoingExtPrograms[4] = {0, 0, 0, 0};
    if (impl_->state->extStageBindingsSet()) {
        outgoingExtPrograms[0] = impl_->state->extStageProgram(GL_VERTEX_SHADER);
        outgoingExtPrograms[1] = impl_->state->extStageProgram(GL_GEOMETRY_SHADER);
        outgoingExtPrograms[2] = impl_->state->extStageProgram(GL_FRAGMENT_SHADER);
        outgoingExtPrograms[3] = impl_->state->extActiveProgram();
    }
    impl_->state->useProgram(program);
    impl_->state->setExtProgramsFromUseProgram(program);
    impl_->refreshExtDrawBindings();
    if (finalizeOutgoingAfterSwitch) {
        impl_->finalizeDeletedProgramIfUnused(outgoing);
    }
    for (const GLuint previous : outgoingExtPrograms) {
        if (previous != 0 && previous != program && previous != outgoing) {
            impl_->finalizeDeletedProgramIfUnused(previous);
        }
    }
    if (program != 0) {
        GLProgramObject* object = impl_->objects->programs().get(program);
        if (object != nullptr) {
            resetProgramSubroutineSelections(*object, true);
        }
    }
    impl_->touchR5Residency(MetalR5ResidencyTouchKind::ProgramBind);
    return true;
}

// GL_EXT_separate_shader_objects (EXT_separate_shader_objects.gl.txt, its
// additions to section 2.20.2 and its Errors). UseShaderProgramEXT makes a
// successfully linked program the current program of the vertex, geometry
// or fragment stage, zero leaving the stage to fixed-function processing;
// ActiveProgramEXT makes one the program the Uniform commands update. Both
// are compiled into a display list under construction (its issue 9) and
// refused between Begin and End. A stage binding does not change while
// transform feedback is active and not paused, as for UseProgram (issue
// 6a); the active program may (issue 6b). A name that is neither zero nor a
// program is INVALID_VALUE, a shader's name INVALID_OPERATION (OpenGL 4.6
// compatibility section 7.3, UseProgram). While the extension's flag is off,
// or in a context of the core profile, the commands do nothing.
bool GLContext::extSeparateShaderObjectsAvailable() const {
    return extensions::extSeparateShaderObjectsRequested() &&
           appglCompatProfileEnabled();
}

bool GLContext::useShaderProgramEXT(GLenum type, GLuint program) {
    if (!extSeparateShaderObjectsAvailable()) {
        return false;
    }
    if (recordDisplayListCallback([type, program](GLContext& replayContext) {
            (void)replayContext.useShaderProgramEXT(type, program);
        })) {
        return true;
    }
    if (immediateModeActiveCompat()) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    // GEOMETRY_SHADER_ARB is GEOMETRY_SHADER, and the context lists
    // GL_ARB_geometry_shader4, so the geometry stage is a stage here.
    if (type != GL_VERTEX_SHADER && type != GL_GEOMETRY_SHADER &&
        type != GL_FRAGMENT_SHADER) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    if (program != 0) {
        const GLProgramObject* object = impl_->objects->programs().get(program);
        if (object == nullptr) {
            pushError(isShader(program) ? GL_INVALID_OPERATION : GL_INVALID_VALUE);
            return false;
        }
        // A program is successfully linked when its last link succeeded
        // (LINK_STATUS); an executable alone does not make it one.
        if (!object->linked || !object->lastLinkSucceeded) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
    }
    if (isTransformFeedbackActive() && !impl_->isTfPausedOnBoundImpl()) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const GLuint outgoing = impl_->state->extStageProgram(type);
    impl_->state->setExtStageProgram(type, program);
    impl_->refreshExtDrawBindings();
    if (outgoing != 0 && outgoing != program) {
        impl_->finalizeDeletedProgramIfUnused(outgoing);
    }
    impl_->touchR5Residency(MetalR5ResidencyTouchKind::ProgramBind);
    return true;
}

bool GLContext::activeProgramEXT(GLuint program) {
    if (!extSeparateShaderObjectsAvailable()) {
        return false;
    }
    if (recordDisplayListCallback([program](GLContext& replayContext) {
            (void)replayContext.activeProgramEXT(program);
        })) {
        return true;
    }
    if (immediateModeActiveCompat()) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (program != 0) {
        const GLProgramObject* object = impl_->objects->programs().get(program);
        if (object == nullptr) {
            pushError(isShader(program) ? GL_INVALID_OPERATION : GL_INVALID_VALUE);
            return false;
        }
        // A program is successfully linked when its last link succeeded
        // (LINK_STATUS); an executable alone does not make it one.
        if (!object->linked || !object->lastLinkSucceeded) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
    }
    const GLuint outgoing = impl_->state->extActiveProgram();
    impl_->state->setExtActiveProgram(program);
    impl_->refreshExtDrawBindings();
    if (outgoing != 0 && outgoing != program) {
        impl_->finalizeDeletedProgramIfUnused(outgoing);
    }
    return true;
}

// The current program of each stage the extension names, its New State:
// VERTEX_SHADER, GEOMETRY_SHADER_ARB and FRAGMENT_SHADER as Get values.
bool GLContext::queryExtSeparateShaderObjectState(GLenum pname, GLuint& value) const {
    if ((pname != GL_VERTEX_SHADER && pname != GL_GEOMETRY_SHADER &&
         pname != GL_FRAGMENT_SHADER) ||
        !extSeparateShaderObjectsAvailable()) {
        return false;
    }
    value = impl_->state->extStageProgram(pname);
    return true;
}

bool GLContext::validateProgram(GLuint program) {
    GLProgramObject* object = impl_->objects->programs().get(program);
    if (object == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (!object->linked) {
        object->validated = false;
        object->validateLog = "program is not linked";
        return false;
    }
    if (programHasSamplerTypeConflict(*object)) {
        object->validated = false;
        object->validateLog =
            "Program has active samplers of different types on the same texture unit.";
        return false;
    }
    object->validated = true;
    object->validateLog = "validation passed";
    return object->validated;
}

bool GLContext::getProgramiv(GLuint program, GLenum pname, GLint* params) {
    GLProgramObject* object = impl_->objects->programs().get(program);
    if (object == nullptr || params == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    switch (pname) {
        case GL_DELETE_STATUS:
            *params = object->deleteRequested ? GL_TRUE : GL_FALSE;
            return true;
        case GL_LINK_STATUS:
            *params = object->lastLinkSucceeded ? GL_TRUE : GL_FALSE;
            return true;
        case 0x91B1:   // GL_COMPLETION_STATUS_KHR / _ARB
            // Synchronous link — always complete post-glLinkProgram.
            // See matching case in getShaderiv for rationale.
            *params = GL_TRUE;
            return true;
        case GL_VALIDATE_STATUS:
            *params = object->validated ? GL_TRUE : GL_FALSE;
            return true;
        case GL_INFO_LOG_LENGTH: {
            const std::string& log = object->validateLog.empty() ? object->linkLog : object->validateLog;
            *params = static_cast<GLint>(log.size() + (log.empty() ? 0 : 1));
            return true;
        }
        case GL_ATTACHED_SHADERS:
            *params = static_cast<GLint>(object->attachedShaders.size());
            return true;
        case GL_ACTIVE_UNIFORMS: {
            const auto entries = activeUniformQueryEntries(*object, *impl_->objects);
            *params = static_cast<GLint>(entries.size());
            if (std::getenv("APPGL_TRACE_PROGRAM_INTERFACE") != nullptr) {
                for (const auto& e : entries) {
                    std::fprintf(stderr, "[APPGL_PIQ] program=%u ACTIVE_UNIFORMS name='%s' type=0x%X size=%d\n",
                                 static_cast<unsigned>(program), e.name.c_str(), static_cast<unsigned>(e.type), static_cast<int>(e.size));
                }
                for (const auto& u : object->resourceUniforms) {
                    std::fprintf(stderr, "[APPGL_PIQ] program=%u resourceUniforms name='%s' type=0x%X location=%d blockIndex=%d arraySize=%d offset=%d referencedBy=0x%X\n",
                                 static_cast<unsigned>(program), u.name.c_str(), static_cast<unsigned>(u.type), static_cast<int>(u.location),
                                 static_cast<int>(u.blockIndex), static_cast<int>(u.arraySize), static_cast<int>(u.offset), static_cast<unsigned>(u.referencedBy));
                }
                std::fflush(stderr);
            }
            return true;
        }
        case GL_ACTIVE_UNIFORM_MAX_LENGTH: {
            if (object->spirvResourcesNameless) {
                *params = 1;
                return true;
            }
            std::size_t maxLen = 0;
            for (const auto& u :
                 activeUniformQueryEntries(*object, *impl_->objects)) {
                maxLen = std::max(maxLen, u.name.size() + 1);
            }
            *params = static_cast<GLint>(maxLen);
            return true;
        }
        case GL_ACTIVE_ATTRIBUTES:
            *params = static_cast<GLint>(object->attributes.size());
            return true;
        case GL_ACTIVE_ATTRIBUTE_MAX_LENGTH: {
            if (object->spirvResourcesNameless) {
                *params = 1;
                return true;
            }
            std::size_t maxLen = 0;
            for (const auto& a : object->attributes) {
                maxLen = std::max(maxLen, a.name.size() + 1);
            }
            *params = static_cast<GLint>(maxLen);
            return true;
        }
        // Tessellation program queries (GL 4.0). §7.13: INVALID_OPERATION
        // unless the program is linked AND contains the stage the pname
        // reflects. Gate on linkedStageBits, deliberately NOT on an
        // attachedShaders scan like the compute case below:
        // glCreateShaderProgramv detaches its shader after linking, so a
        // scan would false-error legitimate queries on separable programs.
        case GL_TESS_CONTROL_OUTPUT_VERTICES:
            if (!object->linked ||
                (object->linkedStageBits & GL_TESS_CONTROL_SHADER_BIT) == 0) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            *params = object->tessControlOutputVertices;
            return true;
        case GL_TESS_GEN_MODE:
        case GL_TESS_GEN_SPACING:
        case GL_TESS_GEN_VERTEX_ORDER:
        case GL_TESS_GEN_POINT_MODE:
            if (!object->linked ||
                (object->linkedStageBits & GL_TESS_EVALUATION_SHADER_BIT) == 0) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            switch (pname) {
                case GL_TESS_GEN_MODE:
                    *params = static_cast<GLint>(object->tessGenMode);
                    break;
                case GL_TESS_GEN_SPACING:
                    *params = static_cast<GLint>(object->tessGenSpacing);
                    break;
                case GL_TESS_GEN_VERTEX_ORDER:
                    *params = static_cast<GLint>(object->tessGenVertexOrder);
                    break;
                default:
                    *params = static_cast<GLint>(object->tessGenPointMode);
                    break;
            }
            return true;
        // Uniform block queries (GL 3.1+)
        case GL_ACTIVE_UNIFORM_BLOCKS:
            *params = static_cast<GLint>(object->resourceUniformBlocks.size());
            return true;
        case GL_ACTIVE_UNIFORM_BLOCK_MAX_NAME_LENGTH: {
            if (object->spirvResourcesNameless) {
                *params = 1;
                return true;
            }
            std::size_t maxLen = 0;
            for (const auto& block : object->resourceUniformBlocks) {
                maxLen = std::max(maxLen, block.name.size() + 1);
            }
            *params = static_cast<GLint>(maxLen);
            return true;
        }
        // Compute shader queries (GL 4.3+)
        case GL_COMPUTE_WORK_GROUP_SIZE: {
            // GL 4.6 §7.13: INVALID_OPERATION if the program has not
            // been linked successfully, or has been linked but
            // contains no compute shader. Checked by
            // KHR-GL46.compute_shader.api-program. Otherwise returns
            // the shader's local_size_{x,y,z} as declared by the
            // `layout(local_size_x = N) in;` execution mode, populated
            // at link time via extractComputeModes.
            bool hasComputeStage = false;
            for (GLuint shaderId : object->attachedShaders) {
                const GLShaderObject* sh = impl_->objects->shaders().get(shaderId);
                if (sh != nullptr && sh->stage == GL_COMPUTE_SHADER) {
                    hasComputeStage = true;
                    break;
                }
            }
            if (!object->linked || !hasComputeStage) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            // GL_ARB_compute_variable_group_size: "a program without a
            // workgroup size specified at compile time will be considered to
            // have a size of zero in each dimension".
            if (object->computeLocalSizeVariable) {
                params[0] = params[1] = params[2] = 0;
                return true;
            }
            params[0] = static_cast<GLint>(object->computeLocalSizeX);
            params[1] = static_cast<GLint>(object->computeLocalSizeY);
            params[2] = static_cast<GLint>(object->computeLocalSizeZ);
            return true;
        }
        // Transform feedback queries (GL 3.0+)
        case GL_TRANSFORM_FEEDBACK_BUFFER_MODE:
            *params = static_cast<GLint>(object->transformFeedbackBufferMode);
            return true;
        case GL_TRANSFORM_FEEDBACK_VARYINGS:
            *params = static_cast<GLint>(object->transformFeedbackVaryingNames.size());
            return true;
        case GL_TRANSFORM_FEEDBACK_VARYING_MAX_LENGTH: {
            if (object->spirvResourcesNameless) {
                *params = 1;
                return true;
            }
            std::size_t maxLen = 0;
            for (const auto& v : object->transformFeedbackVaryingNames) {
                maxLen = std::max(maxLen, v.size() + 1);
            }
            *params = static_cast<GLint>(maxLen);
            return true;
        }
        // GL_ARB_geometry_shader4 request queries are intentionally distinct
        // from the core linked-executable queries below. They remain readable
        // before link and after a failed relink.
        case GL_GEOMETRY_VERTICES_OUT_ARB:
            *params = object->arbGeometryShader4.verticesOut;
            return true;
        case GL_GEOMETRY_INPUT_TYPE_ARB:
            *params = static_cast<GLint>(object->arbGeometryShader4.inputType);
            return true;
        case GL_GEOMETRY_OUTPUT_TYPE_ARB:
            *params = static_cast<GLint>(object->arbGeometryShader4.outputType);
            return true;
        // Geometry shader queries (GL 3.2+). GL 4.6 §7.13 "Program
        // Queries": GL_GEOMETRY_* pnames generate GL_INVALID_OPERATION
        // when the program has not been successfully linked with a
        // geometry shader stage. `gsPresent` is populated at link
        // time by `detectGeometryEmulatable` — it's true whenever the
        // linked program contains a GS, independent of whether the
        // CPU emulator can handle the shader body.
        case GL_GEOMETRY_VERTICES_OUT:
            if (!object->linked || !object->gsPresent) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            *params = static_cast<GLint>(object->gsMaxVertices);
            return true;
        case GL_GEOMETRY_INPUT_TYPE:
            if (!object->linked || !object->gsPresent) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            *params = static_cast<GLint>(object->gsInputTopology);
            return true;
        case GL_GEOMETRY_OUTPUT_TYPE:
            if (!object->linked || !object->gsPresent) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            *params = static_cast<GLint>(object->gsOutputTopology);
            return true;
        case GL_GEOMETRY_SHADER_INVOCATIONS:
            if (!object->linked || !object->gsPresent) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            *params = static_cast<GLint>(object->gsInvocations);
            return true;
        // Program binary / separable (GL 4.1+)
        case GL_PROGRAM_BINARY_LENGTH:
            // Section 7.5: the size of the binary GetProgramBinary returns;
            // zero while the program has no successfully linked executable.
            *params = programBinaryLength(*object);
            return true;
        case GL_PROGRAM_SEPARABLE:
            *params = object->linked
                ? (object->separable ? GL_TRUE : GL_FALSE)
                : (object->separableLinked ? GL_TRUE : GL_FALSE);
            return true;
        case GL_PROGRAM_BINARY_RETRIEVABLE_HINT:
            // The value in effect: ProgramParameteri's request takes effect
            // at the next successful LinkProgram or ProgramBinary (7.3, 7.5).
            *params = object->binaryRetrievableHint ? GL_TRUE : GL_FALSE;
            return true;
        // Atomic counter buffers (GL 4.2+)
        case GL_ACTIVE_ATOMIC_COUNTER_BUFFERS:
            *params = static_cast<GLint>(object->resourceAtomicCounterBuffers.size());
            return true;
        // GL_EXT_mesh_shader, section 7.14: INVALID_OPERATION when the program
        // has not been linked successfully, or does not contain objects to
        // form a task shader (TASK_WORK_GROUP_SIZE_EXT) or a mesh shader (the
        // other four). The five are names while those stages are available.
        case GL_TASK_WORK_GROUP_SIZE_EXT:
        case GL_MESH_WORK_GROUP_SIZE_EXT:
        case GL_MESH_VERTICES_OUT_EXT:
        case GL_MESH_PRIMITIVES_OUT_EXT:
        case GL_MESH_OUTPUT_TYPE_EXT: {
            if (impl_->capabilities == nullptr ||
                !impl_->capabilities->meshShaderStagesAvailable()) {
                pushError(GL_INVALID_ENUM);
                return false;
            }
            const GLbitfield stageBit = pname == GL_TASK_WORK_GROUP_SIZE_EXT
                ? static_cast<GLbitfield>(GL_TASK_SHADER_BIT_EXT)
                : static_cast<GLbitfield>(GL_MESH_SHADER_BIT_EXT);
            if (!object->linked || (object->linkedStageBits & stageBit) == 0 ||
                !object->isMeshPipelineProgram()) {
                pushError(GL_INVALID_OPERATION);
                return false;
            }
            const auto& mesh = object->meshPipeline;
            switch (pname) {
                case GL_TASK_WORK_GROUP_SIZE_EXT:
                    for (std::size_t i = 0; i < 3; ++i) {
                        params[i] = static_cast<GLint>(mesh.taskLocalSize[i]);
                    }
                    break;
                case GL_MESH_WORK_GROUP_SIZE_EXT:
                    for (std::size_t i = 0; i < 3; ++i) {
                        params[i] = static_cast<GLint>(mesh.meshLocalSize[i]);
                    }
                    break;
                case GL_MESH_VERTICES_OUT_EXT:
                    *params = static_cast<GLint>(mesh.maxVertices);
                    break;
                case GL_MESH_PRIMITIVES_OUT_EXT:
                    *params = static_cast<GLint>(mesh.maxPrimitives);
                    break;
                default:
                    *params = static_cast<GLint>(mesh.outputType);
                    break;
            }
            return true;
        }
        default:
            pushError(GL_INVALID_ENUM);
            return false;
    }
}

bool GLContext::getProgramInfoLog(GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog) {
    GLProgramObject* object = impl_->objects->programs().get(program);
    if (object == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    const std::string& log = object->validateLog.empty() ? object->linkLog : object->validateLog;
    copyStringToBuffer(log, bufSize, length, infoLog);
    return true;
}

bool GLContext::getAttachedShaders(GLuint program, GLsizei maxCount, GLsizei* count, GLuint* shaders) {
    GLProgramObject* object = impl_->objects->programs().get(program);
    if (object == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    const GLsizei n = std::min<GLsizei>(maxCount, static_cast<GLsizei>(object->attachedShaders.size()));
    if (shaders != nullptr) {
        for (GLsizei i = 0; i < n; ++i) {
            shaders[i] = object->attachedShaders[static_cast<std::size_t>(i)];
        }
    }
    if (count != nullptr) {
        *count = n;
    }
    return true;
}

bool GLContext::bindAttribLocation(GLuint program, GLuint index, const GLchar* name) {
    GLProgramObject* object = impl_->objects->programs().get(program);
    if (object == nullptr || name == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // GL 4.6 section 11.1.1: an index greater than or equal to
    // MAX_VERTEX_ATTRIBS is an INVALID_VALUE error. Like every command that
    // generates an error (section 2.3.1), the call then has no effect: a
    // binding the name had before stays.
    if (index >= static_cast<GLuint>(impl_->objects->maxVertexAttribs())) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (std::strncmp(name, "gl_", 3) == 0) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    object->requestedAttribLocations[std::string(name)] = index;
    return true;
}

GLint GLContext::getAttribLocation(GLuint program, const GLchar* name) {
    GLProgramObject* object = impl_->objects->programs().get(program);
    if (object == nullptr || name == nullptr) {
        pushError(GL_INVALID_VALUE);
        return -1;
    }
    if (!object->linked) {
        pushError(GL_INVALID_OPERATION);
        return -1;
    }
    // F58-e: a nameless SPIR-V program has no attribute names to match.
    if (object->spirvResourcesNameless) {
        return -1;
    }
    const std::string lookup = name;
    // GL 4.6 §7.3.1: if name includes `[N]` suffix, return base attribute's
    // location + N. Shaders can declare `in float clipdistance_data[8]` and
    // CTS looks up `clipdistance_data[0]` through `clipdistance_data[7]`
    // expecting consecutive locations — our reflection only records the
    // array's base name, so we need to parse the suffix and do the math.
    std::string baseName = lookup;
    int arrayIndex = 0;
    if (!lookup.empty() && lookup.back() == ']') {
        const auto bracketPos = lookup.rfind('[');
        if (bracketPos != std::string::npos) {
            const std::string idxStr = lookup.substr(bracketPos + 1,
                lookup.size() - bracketPos - 2);
            // Accept only non-negative decimal integers.
            bool ok = !idxStr.empty();
            for (char c : idxStr) {
                if (c < '0' || c > '9') { ok = false; break; }
            }
            if (ok) {
                arrayIndex = std::atoi(idxStr.c_str());
                baseName = lookup.substr(0, bracketPos);
            }
        }
    }
    for (const auto& attrib : object->attributes) {
        if (attrib.name == lookup) {
            return attrib.conventionalBuiltin ? -1 : attrib.location;
        }
        if (attrib.name == baseName) {
            if (attrib.conventionalBuiltin) {
                return -1;
            }
            auto arrayElementLocationStride = [](GLenum type) -> GLint {
                switch (type) {
                    case GL_FLOAT_MAT2:    case GL_DOUBLE_MAT2:
                    case GL_FLOAT_MAT2x3:  case GL_DOUBLE_MAT2x3:
                    case GL_FLOAT_MAT2x4:  case GL_DOUBLE_MAT2x4:
                        return 2;
                    case GL_FLOAT_MAT3:    case GL_DOUBLE_MAT3:
                    case GL_FLOAT_MAT3x2:  case GL_DOUBLE_MAT3x2:
                    case GL_FLOAT_MAT3x4:  case GL_DOUBLE_MAT3x4:
                        return 3;
                    case GL_FLOAT_MAT4:    case GL_DOUBLE_MAT4:
                    case GL_FLOAT_MAT4x2:  case GL_DOUBLE_MAT4x2:
                    case GL_FLOAT_MAT4x3:  case GL_DOUBLE_MAT4x3:
                        return 4;
                    default:
                        return 1;
                }
            };
            return attrib.location +
                arrayIndex * arrayElementLocationStride(attrib.type);
        }
    }
    return -1;
}

bool GLContext::getActiveAttrib(GLuint program, GLuint index, GLsizei bufSize, GLsizei* length, GLint* size, GLenum* type, GLchar* name) {
    GLProgramObject* object = impl_->objects->programs().get(program);
    if (object == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (index >= object->attributes.size()) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    const auto& attrib = object->attributes[index];
    if (size != nullptr) {
        *size = std::max<GLint>(attrib.arraySize, 1);
    }
    if (type != nullptr) {
        *type = attrib.type;
    }
    copyStringToBuffer(object->spirvResourcesNameless ? std::string() : attrib.name,
                       bufSize, length, name);
    return true;
}

GLint GLContext::getUniformLocation(GLuint program, const GLchar* name) {
    GLProgramObject* object = impl_->objects->programs().get(program);
    if (object == nullptr || name == nullptr) {
        pushError(GL_INVALID_VALUE);
        return -1;
    }
    if (!object->linked) {
        pushError(GL_INVALID_OPERATION);
        return -1;
    }
    // F58-e: a nameless SPIR-V program has no uniform names to match.
    if (object->spirvResourcesNameless) {
        return -1;
    }
    const std::string lookup = name;
    auto parseStrictArrayIndex = [](const std::string& s, long& out) -> bool {
        if (s.empty()) return false;
        for (char c : s) {
            if (c < '0' || c > '9') return false;
        }
        char* endp = nullptr;
        out = std::strtol(s.c_str(), &endp, 10);
        return endp != nullptr && *endp == '\0' && out >= 0;
    };
    auto parsePureArrayElementLookup =
        [&](const std::string& text,
            std::string& baseName,
            std::vector<GLint>& indices) -> bool {
        indices.clear();
        const std::size_t firstBracket = text.find('[');
        if (firstBracket == std::string::npos) {
            baseName = text;
            return !baseName.empty();
        }
        baseName = text.substr(0, firstBracket);
        if (baseName.empty()) return false;
        std::size_t p = firstBracket;
        while (p < text.size()) {
            if (text[p] != '[') return false;
            const std::size_t close = text.find(']', p + 1);
            if (close == std::string::npos) return false;
            long idx = 0;
            if (!parseStrictArrayIndex(text.substr(p + 1, close - p - 1), idx)) {
                return false;
            }
            indices.push_back(static_cast<GLint>(idx));
            p = close + 1;
        }
        return !indices.empty();
    };
    auto flattenUniformArrayIndex =
        [](const GLProgramUniformInfo& uniform,
           const std::vector<GLint>& indices,
           GLint& flatIndex) -> bool {
        if (indices.empty()) {
            flatIndex = 0;
            return true;
        }
        if (uniform.arrayDimensions.empty()) {
            if (indices.size() != 1) return false;
            if (indices[0] < 0 || indices[0] >= uniform.arraySize) return false;
            flatIndex = indices[0];
            return true;
        }
        if (indices.size() != uniform.arrayDimensions.size()) return false;
        GLint flat = 0;
        for (std::size_t i = 0; i < indices.size(); ++i) {
            const GLint dim = uniform.arrayDimensions[i];
            if (dim <= 0 || indices[i] < 0 || indices[i] >= dim) return false;
            flat = flat * dim + indices[i];
        }
        if (flat < 0 || flat >= uniform.arraySize) return false;
        flatIndex = flat;
        return true;
    };
    // GetUniformLocation and GetProgramResourceLocation are required to
    // agree (CTS explicit_uniform_location.uniform-loc-mix-with-implicit3
    // compares them directly). They do because both now resolve against
    // the one link-time decision: this side reads
    // `defaultBlockActiveExtent`, and the resource side simply does not
    // carry an entry for a uniform the linker found inactive. Inferring
    // "inactive" here from a text scan of the *currently attached* shader
    // sources instead made GetUniformLocation answer -1 where
    // GetProgramResourceLocation answered 0, and made
    // ProgramUniform4f(GetUniformLocation(p, "u_clrPB"), ...) a silent
    // no-op once an unrelated shader was attached to an already-linked p
    // (es31cSeparateShaderObjsTests.cpp:2464).
    auto activeLocationExtent =
        [&](const GLProgramUniformInfo& uniform) -> GLint {
        bool active = true;
        const GLint extent = programUniformActiveExtent(
            *object, uniform.name, uniform.arraySize, active);
        return active ? std::max<GLint>(extent, 1) : 0;
    };
    auto uniformLocationForFlatIndex =
        [&](const GLProgramUniformInfo& uniform, GLint flatIndex) -> GLint {
        if (!isPublicProgramUniform(uniform) || uniform.location < 0 ||
            flatIndex < 0) {
            return -1;
        }
        const GLint activeExtent = activeLocationExtent(uniform);
        if (activeExtent <= 0 || flatIndex >= activeExtent) {
            return -1;
        }
        return uniform.location + flatIndex;
    };
    auto lookupUniformLocation = [&](const std::string& text) -> GLint {
        for (const auto& uniform : object->uniforms) {
            if (isPublicProgramUniform(uniform) && uniform.name == text) {
                return uniformLocationForFlatIndex(uniform, 0);
            }
        }
        std::string baseName;
        std::vector<GLint> indices;
        if (parsePureArrayElementLookup(text, baseName, indices)) {
            for (const auto& uniform : object->uniforms) {
                GLint flatIndex = 0;
                if (isPublicProgramUniform(uniform) &&
                    uniform.name == baseName && uniform.location >= 0 &&
                    flattenUniformArrayIndex(uniform, indices, flatIndex)) {
                    return uniformLocationForFlatIndex(uniform, flatIndex);
                }
            }
        }
        return -1;
    };
    const GLint directLocation = lookupUniformLocation(lookup);
    if (directLocation >= 0) {
        return directLocation;
    }
    // GL 4.6 §7.6.1: array-element lookup — `glGetUniformLocation(prog,
    // "u[k]")` for a uniform declared `uniform T u[N]` must return
    // `location(u) + k` when 0 <= k < N. Uniforms are stored by base name
    // ("u"), so the exact-match loop above misses. Parse the trailing
    // [k] subscript and index into the base.
    //
    // Use `rfind('[')` not `find('[')` so deeply-nested names like
    // `l[2].b[1].d[0]` split as base=`l[2].b[1].d`, idx=0 — not
    // base=`l`, idx=`2].b[1].d[0`. CTS
    // `program_interface_query.uniform-types` declares
    // `uniform UU l[3]` where UU contains `U b[2]` containing
    // `float d[2]`, and asserts
    // glGetUniformLocation("l[2].b[1].d[0]") finds the terminal leaf.
    //
    // Covers KHR-GL46.explicit_uniform_location.uniform-loc-arrays-*
    // which exercise `layout(location = N) uniform T arr[M]` and expect
    // u[0]=N, u[1]=N+1, …, u[M-1]=N+M-1.
    const auto openBracket = lookup.rfind('[');
    if (openBracket != std::string::npos && lookup.back() == ']') {
        const std::string baseName = lookup.substr(0, openBracket);
        const std::string indexStr = lookup.substr(openBracket + 1, lookup.size() - openBracket - 2);
        if (!baseName.empty() && !indexStr.empty()) {
            // Parse the subscript (decimal only; GLSL array subscripts are plain ints).
            char* endp = nullptr;
            const long idx = std::strtol(indexStr.c_str(), &endp, 10);
            if (endp && *endp == '\0' && idx >= 0) {
                for (const auto& uniform : object->uniforms) {
                    if (isPublicProgramUniform(uniform) &&
                        uniform.name == baseName && uniform.arraySize >= 1
                        && idx < static_cast<long>(uniform.arraySize)
                        && uniform.location >= 0) {
                        return uniformLocationForFlatIndex(
                            uniform, static_cast<GLint>(idx));
                    }
                }
            }
        }
    }
    // Fallback: try with _appgl_ prefix reverse-mapping.
    // CompatShaderRewrite renames `sampler` → `_appgl_sampler` for glslang
    // compat; try the rewritten name if the original wasn't found.
    {
        std::string rewritten = lookup;
        const std::string from = "sampler";
        const std::string to = "_appgl_sampler";
        std::string::size_type pos = 0;
        bool changed = false;
        while ((pos = rewritten.find(from, pos)) != std::string::npos) {
            // Word-boundary check: don't replace inside sampler2D etc.
            bool leftOk = (pos == 0) || (!std::isalnum(static_cast<unsigned char>(rewritten[pos - 1])) && rewritten[pos - 1] != '_');
            std::size_t end = pos + from.size();
            bool rightOk = (end >= rewritten.size()) || (!std::isalnum(static_cast<unsigned char>(rewritten[end])) && rewritten[end] != '_');
            if (leftOk && rightOk) {
                rewritten.replace(pos, from.size(), to);
                pos += to.size();
                changed = true;
            } else {
                pos += 1;
            }
        }
        if (changed) {
            const GLint rewrittenLocation = lookupUniformLocation(rewritten);
            if (rewrittenLocation >= 0) {
                return rewrittenLocation;
            }
            // Pass 2: array-element subscript lookup on the rewritten name.
            // Mirrors the non-rewritten `lookup[k]` → `base + k` path above.
            // Needed when CTS asks for `sampler[0]` on a uniform declared
            // `uniform usampler2D sampler[N]` — `sampler` is a Metal reserved
            // word, CompatShaderRewrite renamed it to `_appgl_sampler`, so
            // the base-name subscript loop at the top of this function only
            // searches for base=`sampler` and finds nothing. The rewritten
            // form `_appgl_sampler[0]` matches base=`_appgl_sampler` here.
            const auto openBracketR = rewritten.rfind('[');
            if (openBracketR != std::string::npos && rewritten.back() == ']') {
                const std::string baseR = rewritten.substr(0, openBracketR);
                const std::string idxStrR = rewritten.substr(openBracketR + 1, rewritten.size() - openBracketR - 2);
                if (!baseR.empty() && !idxStrR.empty()) {
                    char* endpR = nullptr;
                    const long idxR = std::strtol(idxStrR.c_str(), &endpR, 10);
                    if (endpR && *endpR == '\0' && idxR >= 0) {
                        for (const auto& uniform : object->uniforms) {
                            if (isPublicProgramUniform(uniform) &&
                                uniform.name == baseR && uniform.arraySize >= 1
                                && idxR < static_cast<long>(uniform.arraySize)
                                && uniform.location >= 0) {
                                return uniformLocationForFlatIndex(
                                    uniform, static_cast<GLint>(idxR));
                            }
                        }
                    }
                }
            }
        }
    }
    return -1;
}

bool GLContext::getActiveUniform(GLuint program, GLuint index, GLsizei bufSize, GLsizei* length, GLint* size, GLenum* type, GLchar* name) {
    if (immediateModeActiveCompat()) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    GLProgramObject* object = impl_->objects->programs().get(program);
    if (object == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    ActiveUniformQueryEntry uniform;
    if (!activeUniformQueryEntryAt(*object, *impl_->objects,
                                   static_cast<std::size_t>(index), uniform)) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (size != nullptr) {
        *size = std::max<GLint>(uniform.size, 1);
    }
    if (type != nullptr) {
        *type = uniform.type;
    }
    copyStringToBuffer(object->spirvResourcesNameless ? std::string() : uniform.name,
                       bufSize, length, name);
    return true;
}

namespace {

struct ActiveUniformLocationSlots {
    GLint slots = 0;
    bool inactiveExplicitNoop = false;
};

// How many location slots of `uniform` resolve, out of the link-time
// decision. `inactiveExplicitNoop` marks the one case GL keeps addressable
// while inactive: a uniform carrying an explicit location, whose slots
// still accept glUniform* as a no-op.
ActiveUniformLocationSlots activeUniformLocationSlots(
    const GLProgramObject& program,
    GLObjectStore& objects,
    const GLProgramUniformInfo& uniform) {
    (void)objects;
    bool active = true;
    const GLint extent = programUniformActiveExtent(
        program, uniform.name, uniform.arraySize, active);
    if (!active) {
        // An inactive uniform that still carries an explicit location:
        // glUniform* on that location is a legal no-op rather than an
        // error (GL 4.6 §7.6.1, ARB_explicit_uniform_location).
        if (uniform.explicitLocation >= 0) {
            return { std::max<GLint>(uniform.arraySize, 1), true };
        }
        return { 0, false };
    }
    return { std::max<GLint>(extent, 1), false };
}

GLProgramUniformValue* lookupUniformValue(
    GLProgramObject* program,
    GLObjectStore& objects,
    GLint location) {
    if (program == nullptr || location < 0) {
        return nullptr;
    }
    if (isImplementationInternalUniformLocation(*program, location)) {
        return nullptr;
    }
    for (const auto& u : program->uniforms) {
        if (!isPublicProgramUniform(u) || u.location < 0) {
            continue;
        }
        const GLint declaredSlots = std::max<GLint>(u.arraySize, 1);
        if (location >= u.location && location < u.location + declaredSlots) {
            const ActiveUniformLocationSlots activeSlots =
                activeUniformLocationSlots(*program, objects, u);
            if (activeSlots.inactiveExplicitNoop) {
                return nullptr;
            }
            if (activeSlots.slots <= 0 ||
                location >= u.location + activeSlots.slots) {
                return nullptr;
            }
            auto base = program->uniformValues.find(u.location);
            if (base != program->uniformValues.end()) {
                return &base->second;
            }
            return nullptr;
        }
    }
    auto it = program->uniformValues.find(location);
    if (it != program->uniformValues.end()) {
        return &it->second;
    }
    return nullptr;
}

// Resolve (slot, elementIndex) for a uniform location. elementIndex is the
// zero-based offset inside the array for array-element locations; 0 for the
// base location or a non-array uniform. Returns (nullptr, 0) if the location
// is invalid.
struct UniformSlotRef {
    GLProgramUniformValue* slot = nullptr;
    GLint elementIndex = 0;
    GLint arraySize = 1;
    GLenum type = 0;
    bool rejectEsImageUnitUpdate = false;
    bool inactiveExplicitNoop = false;
    // The uniform the location belongs to is declared as an array (or
    // spans more than one location).
    bool isArray = false;
};

UniformSlotRef resolveUniformSlot(
    GLProgramObject* program,
    GLObjectStore& objects,
    GLint location) {
    UniformSlotRef r;
    if (program == nullptr || location < 0) {
        return r;
    }
    if (isImplementationInternalUniformLocation(*program, location)) {
        return r;
    }
    for (const auto& u : program->uniforms) {
        if (!isPublicProgramUniform(u)) {
            continue;
        }
        const GLint slots = std::max<GLint>(u.arraySize, 1);
        if (u.location >= 0 && location >= u.location &&
            location < u.location + slots) {
            const ActiveUniformLocationSlots activeSlots =
                activeUniformLocationSlots(*program, objects, u);
            if (activeSlots.inactiveExplicitNoop &&
                location < u.location + activeSlots.slots) {
                r.elementIndex = location - u.location;
                r.arraySize = activeSlots.slots;
                r.type = u.type;
                r.inactiveExplicitNoop = true;
                return r;
            }
            if (activeSlots.slots <= 0 ||
                location >= u.location + activeSlots.slots) {
                return r;
            }
            auto base = program->uniformValues.find(u.location);
            if (base != program->uniformValues.end()) {
                r.slot = &base->second;
                r.elementIndex = location - u.location;
                r.arraySize = activeSlots.slots;
                r.type = u.type;
                r.rejectEsImageUnitUpdate =
                    u.declaredInEsProfile && isImageUniformType(u.type);
                r.isArray = u.isArray || u.arraySize > 1;
            }
            return r;
        }
    }
    auto it = program->uniformValues.find(location);
    if (it != program->uniformValues.end()) {
        r.slot = &it->second;
        r.elementIndex = 0;
        r.arraySize = it->second.arraySize;
        r.type = it->second.type;
        r.isArray = it->second.arraySize > 1;
        return r;
    }
    for (const auto& u : program->uniforms) {
        if (isPublicProgramUniform(u) &&
            u.arraySize > 1 && location > u.location
            && location < u.location + u.arraySize) {
            const ActiveUniformLocationSlots activeSlots =
                activeUniformLocationSlots(*program, objects, u);
            if (activeSlots.inactiveExplicitNoop &&
                location < u.location + activeSlots.slots) {
                r.elementIndex = location - u.location;
                r.arraySize = activeSlots.slots;
                r.type = u.type;
                r.inactiveExplicitNoop = true;
                return r;
            }
            if (activeSlots.slots <= 0 ||
                location >= u.location + activeSlots.slots) {
                return r;
            }
            auto base = program->uniformValues.find(u.location);
            if (base != program->uniformValues.end()) {
                r.slot = &base->second;
                r.elementIndex = location - u.location;
                r.arraySize = activeSlots.slots;
                r.type = u.type;
                r.isArray = true;
            }
            return r;
        }
    }
    return r;
}

// Returns the number of scalar components a uniform of the given GLenum
// type contains (1 for scalar/sampler, 4 for vec4, 16 for mat4, etc.).
// Used by glGetUniform* to cap the memcpy at the real per-element width —
// without this, querying location+k of a sampler-array uniform would
// clobber the caller's single-int stack buffer (memcpy'd the full
// ints.size()). Observed as SIGSEGV in CTS layout_binding.sampler3D
// because the bumped per-stage tex cap made the test exercise a path
// that stressed the latent buffer overrun.
std::size_t uniformTypeComponentCount(GLenum type) {
    switch (type) {
        case GL_FLOAT_VEC2: case GL_INT_VEC2: case GL_UNSIGNED_INT_VEC2:
        case GL_BOOL_VEC2: case GL_DOUBLE_VEC2:
        case GL_INT64_VEC2_ARB: case GL_UNSIGNED_INT64_VEC2_ARB:
            return 2;
        case GL_FLOAT_VEC3: case GL_INT_VEC3: case GL_UNSIGNED_INT_VEC3:
        case GL_BOOL_VEC3: case GL_DOUBLE_VEC3:
        case GL_INT64_VEC3_ARB: case GL_UNSIGNED_INT64_VEC3_ARB:
            return 3;
        case GL_FLOAT_VEC4: case GL_INT_VEC4: case GL_UNSIGNED_INT_VEC4:
        case GL_BOOL_VEC4: case GL_DOUBLE_VEC4:
        case GL_INT64_VEC4_ARB: case GL_UNSIGNED_INT64_VEC4_ARB:
            return 4;
        case GL_FLOAT_MAT2: case GL_DOUBLE_MAT2:       return 4;
        case GL_FLOAT_MAT3: case GL_DOUBLE_MAT3:       return 9;
        case GL_FLOAT_MAT4: case GL_DOUBLE_MAT4:       return 16;
        case GL_FLOAT_MAT2x3: case GL_DOUBLE_MAT2x3:   return 6;
        case GL_FLOAT_MAT2x4: case GL_DOUBLE_MAT2x4:   return 8;
        case GL_FLOAT_MAT3x2: case GL_DOUBLE_MAT3x2:   return 6;
        case GL_FLOAT_MAT3x4: case GL_DOUBLE_MAT3x4:   return 12;
        case GL_FLOAT_MAT4x2: case GL_DOUBLE_MAT4x2:   return 8;
        case GL_FLOAT_MAT4x3: case GL_DOUBLE_MAT4x3:   return 12;
        default: return 1;  // scalars, samplers, images
    }
}

GLint roundFp64UniformToGLint(GLdouble value) {
    const GLfloat narrowed = static_cast<GLfloat>(value);
    return static_cast<GLint>(std::floor(narrowed + 0.5f));
}

GLuint roundFp64UniformToGLuint(GLdouble value) {
    if (!(value > 0.0)) {
        return 0u;
    }
    const GLfloat narrowed = static_cast<GLfloat>(value);
    return static_cast<GLuint>(std::floor(narrowed + 0.5f));
}

// GL 4.6 §2.2.2: a query that returns integers for floating-point state
// rounds the value to the nearest integer, an unsigned query first clamps
// a negative value to zero, and a value the returned type cannot hold
// becomes the nearest one it can. glGetUniformiv / uiv read a float
// uniform this way, and the 64-bit forms a float or double one.
template <typename Destination>
Destination roundUniformToInteger(GLdouble value) {
    if (std::isnan(value)) {
        return Destination{0};
    }
    // Halves round up, as for the other state queries. Splitting off the
    // fraction keeps integers above 2^52 exact, where adding 0.5 would not.
    GLdouble rounded = std::floor(value);
    if (value - rounded >= 0.5) {
        rounded += 1.0;
    }
    // max() + 1 is a power of two and so exact as a double, where max()
    // itself is not for the 64-bit types.
    const GLdouble pastMax =
        static_cast<GLdouble>(std::numeric_limits<Destination>::max() / 2 + 1) * 2.0;
    if (rounded >= pastMax) {
        return std::numeric_limits<Destination>::max();
    }
    if (rounded <= static_cast<GLdouble>(std::numeric_limits<Destination>::lowest())) {
        return std::numeric_limits<Destination>::lowest();
    }
    return static_cast<Destination>(rounded);
}

}  // namespace

bool GLContext::getUniformfv(GLuint program, GLint location, GLfloat* params) {
    if (params == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // GL 4.6 §7.7: pass a shader handle → INVALID_OPERATION.
    if (impl_->objects->shaders().get(program) != nullptr) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    GLProgramObject* object = impl_->objects->programs().get(program);
    if (object == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    UniformSlotRef ref = resolveUniformSlot(object, *impl_->objects, location);
    if (ref.slot == nullptr) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    GLProgramUniformValue* value = ref.slot;
    const std::size_t components = uniformTypeComponentCount(ref.type ? ref.type : value->type);
    const std::size_t offset = static_cast<std::size_t>(ref.elementIndex) * components;
    if (!value->doubles.empty()) {
        const std::size_t avail = value->doubles.size() > offset
            ? std::min(components, value->doubles.size() - offset) : 0;
        for (std::size_t i = 0; i < avail; ++i) {
            params[i] = static_cast<GLfloat>(value->doubles[offset + i]);
        }
    } else if (!value->floats.empty()) {
        const std::size_t avail = value->floats.size() > offset
            ? std::min(components, value->floats.size() - offset) : 0;
        if (avail > 0) {
            std::memcpy(params, value->floats.data() + offset, avail * sizeof(GLfloat));
        }
    } else if (!value->ints.empty()) {
        const std::size_t avail = value->ints.size() > offset
            ? std::min(components, value->ints.size() - offset) : 0;
        for (std::size_t i = 0; i < avail; ++i) {
            params[i] = static_cast<GLfloat>(value->ints[offset + i]);
        }
    } else if (!value->uints.empty()) {
        const std::size_t avail = value->uints.size() > offset
            ? std::min(components, value->uints.size() - offset) : 0;
        for (std::size_t i = 0; i < avail; ++i) {
            params[i] = static_cast<GLfloat>(value->uints[offset + i]);
        }
    }
    return true;
}

bool GLContext::getUniformiv(GLuint program, GLint location, GLint* params) {
    if (params == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (impl_->objects->shaders().get(program) != nullptr) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    GLProgramObject* object = impl_->objects->programs().get(program);
    if (object == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    UniformSlotRef ref = resolveUniformSlot(object, *impl_->objects, location);
    if (ref.slot == nullptr) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    GLProgramUniformValue* value = ref.slot;
    const std::size_t components = uniformTypeComponentCount(ref.type ? ref.type : value->type);
    const std::size_t offset = static_cast<std::size_t>(ref.elementIndex) * components;
    if (!value->doubles.empty()) {
        const std::size_t avail = value->doubles.size() > offset
            ? std::min(components, value->doubles.size() - offset) : 0;
        for (std::size_t i = 0; i < avail; ++i) {
            params[i] = roundFp64UniformToGLint(value->doubles[offset + i]);
        }
    } else if (!value->ints.empty()) {
        const std::size_t avail = value->ints.size() > offset
            ? std::min(components, value->ints.size() - offset) : 0;
        if (avail > 0) {
            std::memcpy(params, value->ints.data() + offset, avail * sizeof(GLint));
        }
    } else if (!value->floats.empty()) {
        const std::size_t avail = value->floats.size() > offset
            ? std::min(components, value->floats.size() - offset) : 0;
        for (std::size_t i = 0; i < avail; ++i) {
            params[i] = roundUniformToInteger<GLint>(value->floats[offset + i]);
        }
    } else if (!value->uints.empty()) {
        const std::size_t avail = value->uints.size() > offset
            ? std::min(components, value->uints.size() - offset) : 0;
        for (std::size_t i = 0; i < avail; ++i) {
            params[i] = static_cast<GLint>(value->uints[offset + i]);
        }
    }
    return true;
}

bool GLContext::getUniformuiv(GLuint program, GLint location, GLuint* params) {
    if (params == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (impl_->objects->shaders().get(program) != nullptr) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    GLProgramObject* object = impl_->objects->programs().get(program);
    if (object == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    UniformSlotRef ref = resolveUniformSlot(object, *impl_->objects, location);
    if (ref.slot == nullptr) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    GLProgramUniformValue* value = ref.slot;
    const std::size_t components = uniformTypeComponentCount(ref.type ? ref.type : value->type);
    const std::size_t offset = static_cast<std::size_t>(ref.elementIndex) * components;
    if (!value->doubles.empty()) {
        const std::size_t avail = value->doubles.size() > offset
            ? std::min(components, value->doubles.size() - offset) : 0;
        for (std::size_t i = 0; i < avail; ++i) {
            params[i] = roundFp64UniformToGLuint(value->doubles[offset + i]);
        }
    } else if (!value->uints.empty()) {
        const std::size_t avail = value->uints.size() > offset
            ? std::min(components, value->uints.size() - offset) : 0;
        if (avail > 0) {
            std::memcpy(params, value->uints.data() + offset, avail * sizeof(GLuint));
        }
    } else if (!value->ints.empty()) {
        const std::size_t avail = value->ints.size() > offset
            ? std::min(components, value->ints.size() - offset) : 0;
        for (std::size_t i = 0; i < avail; ++i) {
            params[i] = static_cast<GLuint>(value->ints[offset + i]);
        }
    } else if (!value->floats.empty()) {
        const std::size_t avail = value->floats.size() > offset
            ? std::min(components, value->floats.size() - offset) : 0;
        for (std::size_t i = 0; i < avail; ++i) {
            params[i] = roundUniformToInteger<GLuint>(value->floats[offset + i]);
        }
    }
    return true;
}
