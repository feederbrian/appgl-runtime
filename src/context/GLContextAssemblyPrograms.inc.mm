// This file is textually included by GLContext.mm. Do not compile it directly.
// The program objects of ARB_vertex_program and ARB_fragment_program: the
// object model, the program strings, the environment and local parameters
// and the queries (section 2.14.1 and section 6.1.12 of the vertex program
// text, section 3.11.1 of the fragment program text). The assembler parses
// and lowers the strings (shader/AssemblyProgram.h).

assembly::Limits assemblyProgramLimits(assembly::ProgramKind kind,
                                       const AssemblyContextLimits& context) {
    assembly::Limits limits = assembly::defaultLimits(kind);
    // One number for each limit: the parser enforces it and GetProgramivARB
    // reports it. Every minimum of either extension text is met.
    limits.maxInstructions = 4096;
    limits.maxAluInstructions = 4096;
    limits.maxTexInstructions = 4096;
    // The lowering has no limit on texture indirections, so their limit
    // equals the limit on texture instructions (section 3.11.3.6 of the
    // fragment program text).
    limits.maxTexIndirections = limits.maxTexInstructions;
    limits.maxLocalParameters = 1024;
    limits.maxEnvParameters = 256;
    limits.maxParameters = 1024;
    limits.maxTemporaries = 256;
    limits.maxAttributes = 16;
    limits.maxLights = context.lights;
    limits.maxClipPlanes = context.clipPlanes;
    limits.maxTextureUnits = context.textureUnits;
    limits.maxTextureCoords = context.textureCoords;
    limits.maxTextureImageUnits = context.textureImageUnits;
    limits.maxGenericAttributes = context.vertexAttribs;
    limits.maxDrawBuffers = context.drawBuffers;
    limits.maxProgramMatrices = static_cast<int>(kAssemblyProgramMatrices);
    return limits;
}

namespace {

using namespace assembly_tokens;

bool assemblyVertexProgramsAvailable() {
    return appglCompatProfileEnabled() && extensions::arbVertexProgramRequested();
}

bool assemblyFragmentProgramsAvailable() {
    return appglCompatProfileEnabled() && extensions::arbFragmentProgramRequested();
}

bool assemblyProgramsAvailable() {
    return assemblyVertexProgramsAvailable() || assemblyFragmentProgramsAvailable();
}

}  // namespace

bool GLContext::assemblyProgramTargetSupported(GLenum target) const {
    if (target == kVertexProgram) {
        return assemblyVertexProgramsAvailable();
    }
    if (target == kFragmentProgram) {
        return assemblyFragmentProgramsAvailable();
    }
    return false;
}

bool GLContext::assemblyProgramMatricesSupported() const {
    return assemblyProgramsAvailable();
}

AssemblyProgramTarget* GLContext::assemblyTarget(GLenum target) {
    if (!assemblyProgramTargetSupported(target)) {
        return nullptr;
    }
    AssemblyProgramTarget& state = target == kVertexProgram
        ? impl_->assembly.vertex
        : impl_->assembly.fragment;
    if (!state.limitsKnown) {
        AssemblyContextLimits context;
        GLint value = 0;
        auto read = [&](GLenum pname, GLint& out) {
            if (impl_->capabilities != nullptr &&
                impl_->capabilities->queryInteger(pname, &value) && value > 0) {
                out = value;
            }
        };
        read(GL_MAX_TEXTURE_IMAGE_UNITS, context.textureImageUnits);
        read(0x8871 /* MAX_TEXTURE_COORDS */, context.textureCoords);
        read(0x84E2 /* MAX_TEXTURE_UNITS */, context.textureUnits);
        read(GL_MAX_VERTEX_ATTRIBS, context.vertexAttribs);
        read(0x0D31 /* MAX_LIGHTS */, context.lights);
        read(GL_MAX_CLIP_DISTANCES, context.clipPlanes);
        read(GL_MAX_DRAW_BUFFERS, context.drawBuffers);
        state.limits = assemblyProgramLimits(
            target == kVertexProgram ? assembly::ProgramKind::Vertex
                                     : assembly::ProgramKind::Fragment,
            context);
        state.env.assign(static_cast<std::size_t>(state.limits.maxEnvParameters),
                         std::array<float, 4>{0.0f, 0.0f, 0.0f, 0.0f});
        state.defaultObject.target = target;
        state.limitsKnown = true;
    }
    return &state;
}

AssemblyProgramObject* GLContext::assemblyBoundObject(GLenum target) {
    AssemblyProgramTarget* state = assemblyTarget(target);
    if (state == nullptr) {
        return nullptr;
    }
    if (state->bound == 0) {
        return &state->defaultObject;
    }
    auto found = impl_->assembly.objects.find(state->bound);
    return found != impl_->assembly.objects.end() ? &found->second : nullptr;
}

// Section 2.6.3 of either text lists the commands allowed between Begin and
// End; none of the program object commands is among them. While neither
// extension is available the commands are not part of the library's
// interface (appglGetProcAddress resolves none of them); called through
// their symbols they change nothing and generate INVALID_OPERATION.
bool GLContext::assemblyCommandOutsideBeginEnd(const char* command) {
    if (!assemblyProgramsAvailable()) {
        pushError(GL_INVALID_OPERATION, command, "no program extension is available");
        return false;
    }
    if (impl_->immediate.active) {
        pushError(GL_INVALID_OPERATION, command, "inside Begin/End");
        return false;
    }
    return true;
}

void GLContext::programStringARB(GLenum target, GLenum format, GLsizei len, const void* string) {
    // Section 5.4 of the vertex program text: ProgramStringARB is placed in
    // a display list under construction, with its own copy of the string.
    if (displayListCompiling()) {
        std::string copy;
        if (string != nullptr && len > 0) {
            copy.assign(static_cast<const char*>(string), static_cast<std::size_t>(len));
        }
        const bool nullString = string == nullptr;
        if (recordDisplayListCallback([target, format, len, copy, nullString](GLContext& context) {
                context.programStringARB(target, format, len,
                                         nullString ? nullptr : copy.data());
            })) {
            return;
        }
    }
    if (!assemblyCommandOutsideBeginEnd("glProgramStringARB")) {
        return;
    }
    if (assemblyTarget(target) == nullptr) {
        pushError(GL_INVALID_ENUM, "glProgramStringARB", "target is not a program target");
        return;
    }
    if (format != kProgramFormatAscii) {
        pushError(GL_INVALID_ENUM, "glProgramStringARB", "format is not PROGRAM_FORMAT_ASCII_ARB");
        return;
    }
    // GL 4.6 section 2.3.1: a negative count is INVALID_VALUE.
    if (len < 0 || (len > 0 && string == nullptr)) {
        pushError(GL_INVALID_VALUE, "glProgramStringARB", "len is negative or string is null");
        return;
    }
    AssemblyProgramObject* bound = assemblyBoundObject(target);
    if (bound == nullptr) {
        pushError(GL_INVALID_OPERATION, "glProgramStringARB", "no program object is bound");
        return;
    }
    loadAssemblyProgramString(*bound, target, len, string, "glProgramStringARB");
}

// The string of ProgramStringARB or NamedProgramStringEXT, after their own
// checks, parsed and lowered into `loaded`.
void GLContext::loadAssemblyProgramString(AssemblyProgramObject& loaded, GLenum target, GLsizei len,
                                          const void* string, const char* command) {
    AssemblyProgramObject* object = &loaded;
    AssemblyProgramTarget& state = *assemblyTarget(target);
    const bool vertex = target == kVertexProgram;
    assembly::ParseOptions options;
    options.acceptNvVertexProgram2 = vertex && extensions::nvVertexProgram2OptionRequested();
    options.acceptNvVertexProgram3 = vertex && extensions::nvVertexProgram3Requested();
    options.acceptNvFragmentProgram = !vertex && extensions::nvFragmentProgramOptionRequested();
    options.acceptFragmentProgramShadow = extensions::arbFragmentProgramShadowRequested();
    // An option of another extension is legal when that extension is
    // advertised (the option mechanism of section 2.14.4.5 of the vertex
    // program text and 3.11.4.5 of the fragment program text).
    options.acceptDrawBuffers =
        extensions::ExtensionRegistry::isExtensionActive("GL_ARB_draw_buffers");
    options.acceptAtiDrawBuffers =
        extensions::ExtensionRegistry::isExtensionActive("GL_ATI_draw_buffers");
    options.acceptFragmentCoordConventions =
        extensions::ExtensionRegistry::isExtensionActive("GL_ARB_fragment_coord_conventions");
    options.limits = state.limits;
    const std::string_view text(static_cast<const char*>(string), static_cast<std::size_t>(len));
    assembly::ParseResult parsed = assembly::parseProgram(
        vertex ? assembly::ProgramKind::Vertex : assembly::ProgramKind::Fragment, text, options);
    if (parsed.ok) {
        assembly::LoweredProgram lowered = assembly::lowerToGlsl(parsed.program);
        if (!lowered.ok) {
            // A program the lowering cannot write is a program that does not
            // load: no draw meets a valid program it cannot run.
            parsed.ok = false;
            parsed.errorPosition = len;
            parsed.errorString = "the program cannot be translated: " + lowered.error;
        } else {
            object->text.assign(text.data(), text.size());
            object->valid = true;
            object->generation = ++impl_->assemblyLoadSerial;
            object->program = std::move(parsed.program);
            object->lowered = std::move(lowered);
            impl_->assembly.errorPosition = -1;
            impl_->assembly.errorString.clear();
            return;
        }
    }
    // The error position is a byte offset into the string, or len for an
    // error found only after the whole string was scanned. A string that does
    // not load leaves the program object as it was.
    impl_->assembly.errorPosition =
        std::clamp<GLint>(parsed.errorPosition, 0, static_cast<GLint>(len));
    impl_->assembly.errorString = parsed.errorString;
    pushError(GL_INVALID_OPERATION, command, parsed.errorString);
}

// GL_EXT_direct_state_access, its additions to section 2.14.1 of the vertex
// program text: the program object a Named command acts on. Zero is the
// target's default object. An unused name becomes used, as a program object
// of the target with its initial values, as BindProgramARB would make it but
// without changing the target's binding; this happens before any other error
// check (the extension's addition to section 2.5). An object of the other
// target is INVALID_OPERATION.
AssemblyProgramObject* GLContext::assemblyNamedObject(GLuint program, GLenum target, const char* command) {
    AssemblyProgramTarget* state = assemblyTarget(target);
    if (state == nullptr) {
        pushError(GL_INVALID_ENUM, command, "target is not a program target");
        return nullptr;
    }
    if (program == 0) {
        return &state->defaultObject;
    }
    auto found = impl_->assembly.objects.find(program);
    if (found == impl_->assembly.objects.end()) {
        AssemblyProgramObject& created = impl_->assembly.objects[program];
        created.target = target;
        impl_->assembly.reservedNames.erase(program);
        return &created;
    }
    if (found->second.target != target) {
        pushError(GL_INVALID_OPERATION, command, "the program object belongs to the other target");
        return nullptr;
    }
    return &found->second;
}

void GLContext::namedProgramStringEXT(GLuint program, GLenum target, GLenum format, GLsizei len,
                                      const void* string) {
    // Placed in a display list under construction with its own copy of the
    // string, as ProgramStringARB is (section 5.4 of the vertex program text;
    // the extension adds the Named commands to no list of commands executed
    // immediately).
    if (displayListCompiling()) {
        std::string copy;
        if (string != nullptr && len > 0) {
            copy.assign(static_cast<const char*>(string), static_cast<std::size_t>(len));
        }
        const bool nullString = string == nullptr;
        if (recordDisplayListCallback([program, target, format, len, copy, nullString](GLContext& context) {
                context.namedProgramStringEXT(program, target, format, len,
                                              nullString ? nullptr : copy.data());
            })) {
            return;
        }
    }
    if (!assemblyCommandOutsideBeginEnd("glNamedProgramStringEXT")) {
        return;
    }
    AssemblyProgramObject* object = assemblyNamedObject(program, target, "glNamedProgramStringEXT");
    if (object == nullptr) {
        return;
    }
    if (format != kProgramFormatAscii) {
        pushError(GL_INVALID_ENUM, "glNamedProgramStringEXT", "format is not PROGRAM_FORMAT_ASCII_ARB");
        return;
    }
    if (len < 0 || (len > 0 && string == nullptr)) {
        pushError(GL_INVALID_VALUE, "glNamedProgramStringEXT", "len is negative or string is null");
        return;
    }
    loadAssemblyProgramString(*object, target, len, string, "glNamedProgramStringEXT");
}

void GLContext::bindProgramARB(GLenum target, GLuint program) {
    if (recordDisplayListCallback([target, program](GLContext& context) {
            context.bindProgramARB(target, program);
        })) {
        return;
    }
    if (!assemblyCommandOutsideBeginEnd("glBindProgramARB")) {
        return;
    }
    AssemblyProgramTarget* state = assemblyTarget(target);
    if (state == nullptr) {
        pushError(GL_INVALID_ENUM, "glBindProgramARB", "target is not a program target");
        return;
    }
    if (program == 0) {
        state->bound = 0;
        return;
    }
    auto found = impl_->assembly.objects.find(program);
    if (found == impl_->assembly.objects.end()) {
        // Binding an unused name creates the program object with the
        // target and its default values.
        AssemblyProgramObject& created = impl_->assembly.objects[program];
        created.target = target;
        impl_->assembly.reservedNames.erase(program);
    } else if (found->second.target != target) {
        pushError(GL_INVALID_OPERATION, "glBindProgramARB",
                  "the program object belongs to the other target");
        return;
    }
    state->bound = program;
}

void GLContext::deleteProgramsARB(GLsizei n, const GLuint* programs) {
    if (!assemblyCommandOutsideBeginEnd("glDeleteProgramsARB")) {
        return;
    }
    if (n < 0) {
        pushError(GL_INVALID_VALUE, "glDeleteProgramsARB", "n is negative");
        return;
    }
    if (programs == nullptr) {
        return;
    }
    for (GLsizei i = 0; i < n; ++i) {
        const GLuint name = programs[i];
        if (name == 0) {
            continue;
        }
        // A deleted object bound to a target is as though BindProgramARB
        // first bound zero to that target; its name is again unused.
        if (impl_->assembly.vertex.bound == name) {
            impl_->assembly.vertex.bound = 0;
        }
        if (impl_->assembly.fragment.bound == name) {
            impl_->assembly.fragment.bound = 0;
        }
        impl_->assembly.objects.erase(name);
        impl_->assembly.reservedNames.erase(name);
    }
}

void GLContext::genProgramsARB(GLsizei n, GLuint* programs) {
    if (!assemblyCommandOutsideBeginEnd("glGenProgramsARB")) {
        return;
    }
    if (n < 0) {
        pushError(GL_INVALID_VALUE, "glGenProgramsARB", "n is negative");
        return;
    }
    if (programs == nullptr) {
        return;
    }
    AssemblyProgramContextState& assembly = impl_->assembly;
    for (GLsizei i = 0; i < n; ++i) {
        GLuint name = assembly.nextGeneratedName;
        while (name == 0 || assembly.objects.count(name) != 0 ||
               assembly.reservedNames.count(name) != 0) {
            ++name;
        }
        assembly.reservedNames.insert(name);
        assembly.nextGeneratedName = name + 1;
        programs[i] = name;
    }
}

GLboolean GLContext::isProgramARB(GLuint program) {
    if (!assemblyCommandOutsideBeginEnd("glIsProgramARB")) {
        return GL_FALSE;
    }
    // A name GenProgramsARB returned and no BindProgramARB used is not the
    // name of a program object.
    return program != 0 && impl_->assembly.objects.count(program) != 0 ? GL_TRUE : GL_FALSE;
}

void GLContext::programEnvParameterARB(GLenum target, GLuint index, const GLfloat* values) {
    if (values == nullptr) {
        return;
    }
    const std::array<float, 4> copy{values[0], values[1], values[2], values[3]};
    if (recordDisplayListCallback([target, index, copy](GLContext& context) {
            context.programEnvParameterARB(target, index, copy.data());
        })) {
        return;
    }
    if (!assemblyCommandOutsideBeginEnd("glProgramEnvParameter4fARB")) {
        return;
    }
    AssemblyProgramTarget* state = assemblyTarget(target);
    if (state == nullptr) {
        pushError(GL_INVALID_ENUM, "glProgramEnvParameter4fARB", "target is not a program target");
        return;
    }
    if (index >= state->env.size()) {
        pushError(GL_INVALID_VALUE, "glProgramEnvParameter4fARB",
                  "index is not less than MAX_PROGRAM_ENV_PARAMETERS_ARB");
        return;
    }
    state->env[index] = copy;
}

void GLContext::programLocalParameterARB(GLenum target, GLuint index, const GLfloat* values) {
    if (values == nullptr) {
        return;
    }
    const std::array<float, 4> copy{values[0], values[1], values[2], values[3]};
    if (recordDisplayListCallback([target, index, copy](GLContext& context) {
            context.programLocalParameterARB(target, index, copy.data());
        })) {
        return;
    }
    if (!assemblyCommandOutsideBeginEnd("glProgramLocalParameter4fARB")) {
        return;
    }
    AssemblyProgramTarget* state = assemblyTarget(target);
    if (state == nullptr) {
        pushError(GL_INVALID_ENUM, "glProgramLocalParameter4fARB", "target is not a program target");
        return;
    }
    if (index >= static_cast<GLuint>(state->limits.maxLocalParameters)) {
        pushError(GL_INVALID_VALUE, "glProgramLocalParameter4fARB",
                  "index is not less than MAX_PROGRAM_LOCAL_PARAMETERS_ARB");
        return;
    }
    AssemblyProgramObject* object = assemblyBoundObject(target);
    if (object == nullptr) {
        return;
    }
    if (object->locals.empty()) {
        object->locals.assign(static_cast<std::size_t>(state->limits.maxLocalParameters),
                              std::array<float, 4>{0.0f, 0.0f, 0.0f, 0.0f});
    }
    object->locals[index] = copy;
}

void GLContext::namedProgramLocalParameterEXT(GLuint program, GLenum target, GLuint index,
                                              const GLfloat* values) {
    if (values == nullptr) {
        return;
    }
    const std::array<float, 4> copy{values[0], values[1], values[2], values[3]};
    if (recordDisplayListCallback([program, target, index, copy](GLContext& context) {
            context.namedProgramLocalParameterEXT(program, target, index, copy.data());
        })) {
        return;
    }
    if (!assemblyCommandOutsideBeginEnd("glNamedProgramLocalParameter4fvEXT")) {
        return;
    }
    AssemblyProgramObject* object = assemblyNamedObject(program, target, "glNamedProgramLocalParameter4fvEXT");
    if (object == nullptr) {
        return;
    }
    const AssemblyProgramTarget& state = *assemblyTarget(target);
    if (index >= static_cast<GLuint>(state.limits.maxLocalParameters)) {
        pushError(GL_INVALID_VALUE, "glNamedProgramLocalParameter4fvEXT",
                  "index is not less than MAX_PROGRAM_LOCAL_PARAMETERS_ARB");
        return;
    }
    if (object->locals.empty()) {
        object->locals.assign(static_cast<std::size_t>(state.limits.maxLocalParameters),
                              std::array<float, 4>{0.0f, 0.0f, 0.0f, 0.0f});
    }
    object->locals[index] = copy;
}

bool GLContext::getProgramEnvParameterARB(GLenum target, GLuint index, GLfloat* values) {
    if (!assemblyCommandOutsideBeginEnd("glGetProgramEnvParameterfvARB")) {
        return false;
    }
    AssemblyProgramTarget* state = assemblyTarget(target);
    if (state == nullptr) {
        pushError(GL_INVALID_ENUM, "glGetProgramEnvParameterfvARB", "target is not a program target");
        return false;
    }
    if (index >= state->env.size()) {
        pushError(GL_INVALID_VALUE, "glGetProgramEnvParameterfvARB",
                  "index is not less than MAX_PROGRAM_ENV_PARAMETERS_ARB");
        return false;
    }
    if (values != nullptr) {
        for (int c = 0; c < 4; ++c) {
            values[c] = state->env[index][static_cast<std::size_t>(c)];
        }
    }
    return true;
}

bool GLContext::getProgramLocalParameterARB(GLenum target, GLuint index, GLfloat* values) {
    if (!assemblyCommandOutsideBeginEnd("glGetProgramLocalParameterfvARB")) {
        return false;
    }
    AssemblyProgramTarget* state = assemblyTarget(target);
    if (state == nullptr) {
        pushError(GL_INVALID_ENUM, "glGetProgramLocalParameterfvARB", "target is not a program target");
        return false;
    }
    if (index >= static_cast<GLuint>(state->limits.maxLocalParameters)) {
        pushError(GL_INVALID_VALUE, "glGetProgramLocalParameterfvARB",
                  "index is not less than MAX_PROGRAM_LOCAL_PARAMETERS_ARB");
        return false;
    }
    const AssemblyProgramObject* object = assemblyBoundObject(target);
    if (values != nullptr) {
        for (int c = 0; c < 4; ++c) {
            values[c] = object != nullptr && index < object->locals.size()
                ? object->locals[index][static_cast<std::size_t>(c)]
                : 0.0f;
        }
    }
    return true;
}

bool GLContext::getNamedProgramLocalParameterEXT(GLuint program, GLenum target, GLuint index,
                                                 GLfloat* values) {
    if (!assemblyCommandOutsideBeginEnd("glGetNamedProgramLocalParameterfvEXT")) {
        return false;
    }
    const AssemblyProgramObject* object =
        assemblyNamedObject(program, target, "glGetNamedProgramLocalParameterfvEXT");
    if (object == nullptr) {
        return false;
    }
    const AssemblyProgramTarget& state = *assemblyTarget(target);
    if (index >= static_cast<GLuint>(state.limits.maxLocalParameters)) {
        pushError(GL_INVALID_VALUE, "glGetNamedProgramLocalParameterfvEXT",
                  "index is not less than MAX_PROGRAM_LOCAL_PARAMETERS_ARB");
        return false;
    }
    if (values != nullptr) {
        for (int c = 0; c < 4; ++c) {
            values[c] = index < object->locals.size()
                ? object->locals[index][static_cast<std::size_t>(c)]
                : 0.0f;
        }
    }
    return true;
}

void GLContext::getProgramivARB(GLenum target, GLenum pname, GLint* params) {
    if (!assemblyCommandOutsideBeginEnd("glGetProgramivARB")) {
        return;
    }
    AssemblyProgramTarget* state = assemblyTarget(target);
    if (state == nullptr) {
        pushError(GL_INVALID_ENUM, "glGetProgramivARB", "target is not a program target");
        return;
    }
    assemblyProgramiv(target, assemblyBoundObject(target), pname, params, "glGetProgramivARB");
}

void GLContext::getNamedProgramivEXT(GLuint program, GLenum target, GLenum pname, GLint* params) {
    if (!assemblyCommandOutsideBeginEnd("glGetNamedProgramivEXT")) {
        return;
    }
    const AssemblyProgramObject* object = assemblyNamedObject(program, target, "glGetNamedProgramivEXT");
    if (object == nullptr) {
        return;
    }
    assemblyProgramiv(target, object, pname, params, "glGetNamedProgramivEXT");
}

// The answer of GetProgramivARB and GetNamedProgramivEXT for `object`. The
// per-target values (the binding, the limits) are the target's for either
// (the extension's issue 19: GetNamedProgramivEXT takes the same names).
void GLContext::assemblyProgramiv(GLenum target, const AssemblyProgramObject* object, GLenum pname,
                                  GLint* params, const char* command) {
    AssemblyProgramTarget* state = assemblyTarget(target);
    const bool fragment = target == kFragmentProgram;
    const assembly::Limits& limits = state->limits;
    const bool loaded = object != nullptr && object->valid;
    const assembly::Program* program = loaded ? &object->program : nullptr;
    auto count = [&](int assembly::Program::*member) -> GLint {
        return program != nullptr ? static_cast<GLint>(program->*member) : 0;
    };
    GLint value = 0;
    switch (pname) {
        case kProgramLength:
            value = object != nullptr ? static_cast<GLint>(object->text.size()) : 0;
            break;
        case kProgramFormat:
            value = static_cast<GLint>(kProgramFormatAscii);
            break;
        case kProgramBinding:
            value = static_cast<GLint>(state->bound);
            break;
        case kMaxProgramLocalParameters:
            value = limits.maxLocalParameters;
            break;
        case kMaxProgramEnvParameters:
            value = limits.maxEnvParameters;
            break;
        // The native limits and counts are the same numbers: the program runs
        // as one translated shader stage, with no smaller machine beneath.
        case kMaxProgramInstructions:
        case kMaxProgramNativeInstructions:
            value = limits.maxInstructions;
            break;
        case kProgramInstructions:
        case kProgramNativeInstructions:
            value = count(&assembly::Program::instructionCount);
            break;
        case kMaxProgramTemporaries:
        case kMaxProgramNativeTemporaries:
            value = limits.maxTemporaries;
            break;
        case kProgramTemporaries:
        case kProgramNativeTemporaries:
            value = count(&assembly::Program::temporaryCount);
            break;
        case kMaxProgramParameters:
        case kMaxProgramNativeParameters:
            value = limits.maxParameters;
            break;
        case kProgramParameters:
        case kProgramNativeParameters:
            value = count(&assembly::Program::parameterCount);
            break;
        case kMaxProgramAttribs:
        case kMaxProgramNativeAttribs:
            value = limits.maxAttributes;
            break;
        case kProgramAttribs:
        case kProgramNativeAttribs:
            value = count(&assembly::Program::attributeCount);
            break;
        // The fragment program text's interactions with ARB_vertex_program:
        // the address register queries are answered for the fragment target
        // too (no fragment program has address registers).
        case kMaxProgramAddressRegisters:
        case kMaxProgramNativeAddressRegisters:
            if (fragment && !assemblyVertexProgramsAvailable()) {
                pushError(GL_INVALID_ENUM, command, "pname is not a program query");
                return;
            }
            value = limits.maxAddressRegisters;
            break;
        case kProgramAddressRegisters:
        case kProgramNativeAddressRegisters:
            if (fragment && !assemblyVertexProgramsAvailable()) {
                pushError(GL_INVALID_ENUM, command, "pname is not a program query");
                return;
            }
            value = count(&assembly::Program::addressRegisterCount);
            break;
        case kProgramUnderNativeLimits:
            value = 1;
            break;
        case kMaxProgramAluInstructions:
        case kMaxProgramNativeAluInstructions:
        case kMaxProgramTexInstructions:
        case kMaxProgramNativeTexInstructions:
        case kMaxProgramTexIndirections:
        case kMaxProgramNativeTexIndirections:
        case kProgramAluInstructions:
        case kProgramNativeAluInstructions:
        case kProgramTexInstructions:
        case kProgramNativeTexInstructions:
        case kProgramTexIndirections:
        case kProgramNativeTexIndirections:
            if (!fragment) {
                pushError(GL_INVALID_ENUM, command,
                          "pname is a fragment program query");
                return;
            }
            switch (pname) {
                case kMaxProgramAluInstructions:
                case kMaxProgramNativeAluInstructions:
                    value = limits.maxAluInstructions;
                    break;
                case kMaxProgramTexInstructions:
                case kMaxProgramNativeTexInstructions:
                    value = limits.maxTexInstructions;
                    break;
                case kMaxProgramTexIndirections:
                case kMaxProgramNativeTexIndirections:
                    value = limits.maxTexIndirections;
                    break;
                case kProgramAluInstructions:
                case kProgramNativeAluInstructions:
                    value = count(&assembly::Program::aluInstructionCount);
                    break;
                case kProgramTexInstructions:
                case kProgramNativeTexInstructions:
                    value = count(&assembly::Program::texInstructionCount);
                    break;
                default:
                    value = count(&assembly::Program::texIndirectionCount);
                    break;
            }
            break;
        default:
            pushError(GL_INVALID_ENUM, command, "pname is not a program query");
            return;
    }
    if (params != nullptr) {
        *params = value;
    }
}

void GLContext::getProgramStringARB(GLenum target, GLenum pname, void* string) {
    if (!assemblyCommandOutsideBeginEnd("glGetProgramStringARB")) {
        return;
    }
    if (assemblyTarget(target) == nullptr) {
        pushError(GL_INVALID_ENUM, "glGetProgramStringARB", "target is not a program target");
        return;
    }
    if (pname != kProgramString) {
        pushError(GL_INVALID_ENUM, "glGetProgramStringARB", "pname is not PROGRAM_STRING_ARB");
        return;
    }
    const AssemblyProgramObject* object = assemblyBoundObject(target);
    // PROGRAM_LENGTH_ARB bytes, as loaded, with no terminator added.
    if (string != nullptr && object != nullptr && !object->text.empty()) {
        std::memcpy(string, object->text.data(), object->text.size());
    }
}

void GLContext::getNamedProgramStringEXT(GLuint program, GLenum target, GLenum pname, void* string) {
    if (!assemblyCommandOutsideBeginEnd("glGetNamedProgramStringEXT")) {
        return;
    }
    const AssemblyProgramObject* object = assemblyNamedObject(program, target, "glGetNamedProgramStringEXT");
    if (object == nullptr) {
        return;
    }
    if (pname != kProgramString) {
        pushError(GL_INVALID_ENUM, "glGetNamedProgramStringEXT", "pname is not PROGRAM_STRING_ARB");
        return;
    }
    if (string != nullptr && !object->text.empty()) {
        std::memcpy(string, object->text.data(), object->text.size());
    }
}

// The context queries of either text: the enables, the error position, the
// program matrix limits and the current matrix. False for any other pname,
// and for these while neither extension is available (they are then names
// the context does not know). `values` takes up to sixteen.
bool GLContext::queryAssemblyProgramState(GLenum pname, GLdouble* values, int& count) {
    // GL_ATI_fragment_shader's state values, answered beside these
    // (GLContextFragmentShaderAti.inc.mm).
    if (queryAtiFragmentShaderState(pname, values, count)) {
        return true;
    }
    if (!assemblyProgramsAvailable()) {
        return false;
    }
    count = 1;
    switch (pname) {
        case kVertexProgram:
            if (!assemblyVertexProgramsAvailable()) {
                return false;
            }
            values[0] = impl_->state->isEnabled(kVertexProgram) ? 1.0 : 0.0;
            return true;
        case kFragmentProgram:
            if (!assemblyFragmentProgramsAvailable()) {
                return false;
            }
            values[0] = impl_->state->isEnabled(kFragmentProgram) ? 1.0 : 0.0;
            return true;
        case kProgramErrorPosition:
            values[0] = static_cast<GLdouble>(impl_->assembly.errorPosition);
            return true;
        case kMaxProgramMatrices:
            values[0] = static_cast<GLdouble>(kAssemblyProgramMatrices);
            return true;
        case kMaxProgramMatrixStackDepth:
            values[0] = static_cast<GLdouble>(kAssemblyProgramMatrixStackDepth);
            return true;
        case kCurrentMatrixStackDepth:
            values[0] = static_cast<GLdouble>(impl_->matrixState.stackDepth());
            return true;
        case kCurrentMatrix:
        case kTransposeCurrentMatrix: {
            const Matrix4 current = impl_->matrixState.currentMatrix();
            count = 16;
            for (int column = 0; column < 4; ++column) {
                for (int row = 0; row < 4; ++row) {
                    const float element = current.m[static_cast<std::size_t>(column * 4 + row)];
                    const int out = pname == kCurrentMatrix ? column * 4 + row : row * 4 + column;
                    values[out] = static_cast<GLdouble>(element);
                }
            }
            return true;
        }
        default:
            return false;
    }
}

const GLubyte* GLContext::assemblyProgramErrorString() const {
    if (!assemblyProgramsAvailable()) {
        return nullptr;
    }
    return reinterpret_cast<const GLubyte*>(impl_->assembly.errorString.c_str());
}
