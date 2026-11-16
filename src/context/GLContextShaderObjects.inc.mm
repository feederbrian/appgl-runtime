// This file is textually included by GLContextShader.inc.mm. Do not compile it directly.
// It contains the GLContext shader-object method body split out for navigation only.

GLuint GLContext::createShader(GLenum stage) {
    // GL_EXT_mesh_shader's task and mesh types are accepted only while those
    // stages are available (the device has Metal object and mesh functions
    // and the stages were requested at launch); otherwise they stay unknown
    // types.
    const bool meshPipelineStage =
        (stage == GL_TASK_SHADER_EXT || stage == GL_MESH_SHADER_EXT) &&
        impl_->capabilities != nullptr &&
        impl_->capabilities->meshShaderStagesAvailable();
    if (!isValidShaderStage(stage) && !meshPipelineStage) {
        pushError(GL_INVALID_ENUM);
        return 0;
    }
    // GL 4.6 §7.1: shaders and programs share a single name pool.
    // CTS `get_uniform_tests.gl_get_uniform` passes a shader handle
    // to `glGetUniform*` and expects INVALID_OPERATION — it uses
    // the numeric ID to discriminate, so if a shader and program
    // both had the same ID (separate table `nextId_` counters)
    // the discriminator broke.
    const GLuint id = impl_->objects->reserveSharedShaderProgramName();
    GLShaderObject* shader = impl_->objects->shaders().insertAt(id);
    if (shader != nullptr) {
        shader->stage = stage;
    }
    return id;
}

bool GLContext::deleteShader(GLuint shader) {
    if (shader == 0) {
        return true;
    }
    GLShaderObject* object = impl_->objects->shaders().get(shader);
    if (object == nullptr) {
        // Lenient no-op for unknown shader names (see deleteProgram for the
        // same tradeoff — CTS helper classes double-delete on error paths
        // and treat any queued error as a destructor throw).
        return true;
    }
    // Spec: a shader still attached to one or more programs is *flagged for
    // deletion* but not erased from the object store. The actual erase is
    // performed by detachShader / deleteProgram once the attachment count
    // reaches zero. (See `struct GLShaderObject` in GLObjectStore.h for the
    // BAR-side rationale — engines using RAII deleters call glDeleteShader
    // between glAttachShader and glLinkProgram, and the eager-erase Phase A
    // behaviour was masking every real compile result with the dummy
    // "attached shader is not compiled" link-log.)
    object->deleteRequested = true;
    if (object->attachmentCount == 0) {
        impl_->objects->shaders().erase(shader);
    }
    return true;
}

bool GLContext::isShader(GLuint shader) const {
    // Spec: glIsShader returns GL_FALSE for a shader name that has been
    // marked for deletion, even if the underlying object is still resident
    // because of outstanding program attachments. The object store still
    // holds the name (so the link path can resolve it) but the public
    // identity of the shader is gone the moment glDeleteShader runs.
    const GLShaderObject* object = impl_->objects->shaders().get(shader);
    if (object == nullptr) {
        return false;
    }
    return !object->deleteRequested;
}

bool GLContext::shaderSource(GLuint shader, GLsizei count, const GLchar* const* strings, const GLint* length) {
    GLShaderObject* object = impl_->objects->shaders().get(shader);
    if (object == nullptr) {
        if (impl_->objects->programs().get(shader) != nullptr) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (count < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    std::string concatenated;
    for (GLsizei i = 0; i < count; ++i) {
        if (strings == nullptr || strings[i] == nullptr) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
        if (length != nullptr && length[i] >= 0) {
            concatenated.append(strings[i], static_cast<std::size_t>(length[i]));
        } else {
            concatenated.append(strings[i]);
        }
    }
    // GL 4.6 section 7.1: "Changing the source code of a shader object with
    // ShaderSource does not change its compile status or the compiled shader
    // code." After a successful compile the new text waits for the next
    // CompileShader, and a link before then links the code compiled before
    // it. A shader not compiled, or associated with a SPIR-V module (the
    // same section: ShaderSource breaks that association), takes the text at
    // once and keeps no compile state.
    if (object->compiled && !object->isSpirvBinary) {
        object->pendingSource = std::move(concatenated);
        object->hasPendingSource = true;
        return true;
    }
    object->source = std::move(concatenated);
    object->pendingSource.clear();
    object->hasPendingSource = false;
    object->compiled = false;
    object->compileLog.clear();
    object->declaredUniforms.clear();
    object->declaredInputs.clear();
    object->declaredOutputs.clear();
    object->declaredStructLeafDefaults.clear();
    object->declaredAggregateInputs.clear();
    object->declaredAggregateOutputs.clear();
    // GL_ARB_gl_spirv / GL 4.6 §7.2: glShaderSource clears
    // GL_SPIR_V_BINARY_ARB back to FALSE. Also drop any previously
    // loaded SPIR-V binary so the glslang path takes over cleanly.
    object->isSpirvBinary = false;
    object->spirv.clear();
    object->spirvEntryPoint.clear();
    object->spirvSpecializationConstants.clear();
    return true;
}

bool GLContext::compileShader(GLuint shader, bool clearIncludeSearchPaths) {
    GLShaderObject* object = impl_->objects->shaders().get(shader);
    if (object == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }

    // GL_ARB_gl_spirv / GL 4.6 §7.2: "It is an error to call
    // `CompileShader` on a shader object whose `SPIR_V_BINARY_ARB`
    // state is TRUE." Such shaders must instead be finalized via
    // `glSpecializeShader`. Report INVALID_OPERATION and leave the
    // shader's state unchanged (keep `isSpirvBinary` true so a
    // subsequent glSpecializeShader still works).
    if (object->isSpirvBinary) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }

    // Text a ShaderSource loaded after the previous successful compile is
    // the text this compile compiles (GL 4.6 section 7.1).
    if (object->hasPendingSource) {
        object->source = std::move(object->pendingSource);
        object->pendingSource.clear();
        object->hasPendingSource = false;
    }

    // Clear any prior compile state so a re-compile of the same shader ID
    // starts from a clean slate (matches the GL spec, which allows source
    // replacement followed by another glCompileShader call).
    object->compiled = false;
    // CompileShader compiles without search points; CompileShaderIncludeARB
    // sets them on the object first and keeps them.
    if (clearIncludeSearchPaths) object->includeSearchPaths.clear();
    object->compileLog.clear();
    object->spirv.clear();
    object->spirvEntryPoint.clear();
    object->spirvSpecializationConstants.clear();
    object->declaredUniforms.clear();
    object->declaredInputs.clear();
    object->declaredOutputs.clear();
    object->declaredStructLeafDefaults.clear();
    object->declaredAggregateInputs.clear();
    object->declaredAggregateOutputs.clear();
    object->advancedBlendSupportMask = 0;
    object->advancedBlendSupportAll = false;

    // Diagnostic-ring tag and source hash used by the compile-stage record
    // pushed at the bottom of this function on both success and failure.
    // Hash uses std::hash<std::string> for cheapness — it isn't a
    // cryptographic identity, just a per-source key BAR can compare across
    // log samples to tell whether two compile attempts saw the same source.
    const std::string shaderTag = "shader-" + std::to_string(shader);
    auto compileSourceHash = [](const std::string& s) -> std::string {
        std::size_t h = std::hash<std::string>{}(s);
        char buf[18];
        std::snprintf(buf, sizeof(buf), "%016zx", h);
        return buf;
    };

    if (object->source.empty()) {
        object->compileLog = "shader source is empty";
        Runtime::shared().recordShaderTranslation({
            shaderTag, "compile", "", "", "", object->compileLog, "", false
        });
        return false;
    }

    const std::string sourceHash = compileSourceHash(object->source);
    if (object->stage == GL_FRAGMENT_SHADER) {
        object->advancedBlendSupportMask =
            scanAdvancedBlendSupportMask(object->source,
                                         &object->advancedBlendSupportAll);
        if (sourceDisablesAdvancedBlendLayouts(object->source)) {
            object->compileLog =
                "ERROR: GL_KHR_blend_equation_advanced layout qualifiers "
                "are not available after '#extension ... : disable'.";
            object->compiled = false;
            object->spirv.clear();
            Runtime::shared().recordShaderTranslation({
                shaderTag, "compile", sourceHash, "", "", object->compileLog, "", false
            });
            return true;
        }
    }

    // 0. Declared-version legality. The check reads the source as the
    //    application handed it over, before any rewrite adds text of its
    //    own, and refuses constructs the declared #version (and the enabled
    //    extensions) do not provide. glslang compiles every desktop source
    //    at 4.x rules, so without this a `#version 110` shader using a
    //    `layout` qualifier or `%` would compile when GL says it must not.
    {
        GlslDeclaredVersionStage declaredStage = GlslDeclaredVersionStage::Unknown;
        switch (object->stage) {
            case GL_VERTEX_SHADER: declaredStage = GlslDeclaredVersionStage::Vertex; break;
            case GL_FRAGMENT_SHADER: declaredStage = GlslDeclaredVersionStage::Fragment; break;
            case GL_GEOMETRY_SHADER: declaredStage = GlslDeclaredVersionStage::Geometry; break;
            case GL_TESS_CONTROL_SHADER: declaredStage = GlslDeclaredVersionStage::TessControl; break;
            case GL_TESS_EVALUATION_SHADER: declaredStage = GlslDeclaredVersionStage::TessEval; break;
            case GL_COMPUTE_SHADER: declaredStage = GlslDeclaredVersionStage::Compute; break;
            default: break;
        }
        std::string declaredVersionDiagnostic =
            glslDeclaredVersionDiagnostic(object->source, declaredStage);
        if (!declaredVersionDiagnostic.empty()) {
            object->compileLog = std::move(declaredVersionDiagnostic);
            object->compiled = false;
            object->spirv.clear();
            Runtime::shared().recordShaderTranslation({
                shaderTag, "compile", sourceHash, "", "", object->compileLog, "", false
            });
            return true;
        }
    }

    // 1. Compat-shader rewrite. Glslang's SPIR-V backend rejects
    //    `#version NNN compatibility` outright and rejects every
    //    fixed-function `gl_*` matrix identifier even in compat mode.
    //    The rewriter downgrades the version directive to `core` and
    //    synthesizes `appgl_*` uniforms (paired with `#define`s) for any
    //    referenced matrix builtin. Non-compat shaders that don't
    //    reference any legacy identifier come back unchanged.
    //
    //    Both passes (the lightweight scanner and the real glslang
    //    compile) operate on the rewritten source so the synthesized
    //    uniforms get picked up by the scanner and end up in
    //    declaredUniforms — which linkProgram lifts into
    //    programObject->uniforms with normal sequential locations.
    std::string geometryShader4CompileSource;
    bool hasGeometryShader4CompileView = false;
    const std::string* compatRewriteSource = &object->source;
    if (object->stage == GL_GEOMETRY_SHADER) {
        const GeometryShader4DirectiveState directive =
            scanGeometryShader4Directive(object->source);
        if (directive.active()) {
            const GeometryShader4SourceLayout sourceLayout =
                parseGeometryShader4SourceLayout(object->source);
            if (!sourceLayout.valid) {
                object->compileLog = sourceLayout.diagnostic;
                Runtime::shared().recordShaderTranslation({
                    shaderTag, "compile", sourceHash, "", "",
                    object->compileLog, "", false
                });
                return true;
            }
            GeometryShader4LinkPlan provisional;
            provisional.active = true;
            provisional.inputType = sourceLayout.hasInputType
                ? sourceLayout.inputType : GL_TRIANGLES;
            provisional.outputType = sourceLayout.hasOutputType
                ? sourceLayout.outputType : GL_POINTS;
            provisional.verticesOut = sourceLayout.hasVerticesOut
                ? sourceLayout.verticesOut : 1;
            provisional.inputFromSource = sourceLayout.hasInputType;
            provisional.outputFromSource = sourceLayout.hasOutputType;
            provisional.verticesOutFromSource = sourceLayout.hasVerticesOut;
            switch (provisional.inputType) {
                case GL_POINTS: provisional.verticesIn = 1; break;
                case GL_LINES: provisional.verticesIn = 2; break;
                case GL_LINES_ADJACENCY: provisional.verticesIn = 4; break;
                case GL_TRIANGLES: provisional.verticesIn = 3; break;
                case GL_TRIANGLES_ADJACENCY: provisional.verticesIn = 6; break;
                default: provisional.verticesIn = 0; break;
            }
            provisional.materializedInputCapacity = 256;
            GeometryShader4RewriteResult geometryRewrite =
                rewriteGeometryShader4Source(object->source, provisional);
            if (!geometryRewrite.valid) {
                object->compileLog = geometryRewrite.diagnostic;
                Runtime::shared().recordShaderTranslation({
                    shaderTag, "compile", sourceHash, "", "",
                    object->compileLog, "", false
                });
                return true;
            }
            geometryShader4CompileSource = std::move(geometryRewrite.source);
            compatRewriteSource = &geometryShader4CompileSource;
            hasGeometryShader4CompileView = true;
        }
    }
    CompatShaderRewriteResult rewrite =
        rewriteCompatShader(
            *compatRewriteSource, object->stage,
            hasGeometryShader4CompileView
                ? CompatShaderRewriteMode::ArbGeometryShader4LinkView
                : CompatShaderRewriteMode::Default);
    // GLSL 4.00 subroutines are unsupported by glslang's SPIR-V
    // backend ("feature not yet implemented"). Rewrite subroutine
    // syntax into plain GLSL that compiles — enough for CTS
    // `program_interface_query.subroutines-*` which only queries
    // the introspection tables (never actually draws).
    //   `subroutine TYPE NAME ( ... ) ;`                 → commented out
    //   `subroutine uniform TYPE NAME [ ... ] ;`          → commented out
    //   `subroutine ( TYPE_LIST ) RETTYPE FN ( ... ) { ... }`
    //                                                      → `RETTYPE FN ( ... ) { ... }`
    //   `UNIFNAME ( ... )` call sites (where UNIFNAME was a
    //     subroutine uniform)                              → `FIRST_IMPL_NAME ( ... )`
    // The real link-time `scanSubroutineDeclarations` then re-reads
    // the ORIGINAL (unrewritten) source so `resourceSubroutines*`
    // tables still reflect the user's declarations.
    std::string subroutineValidationError;
    auto rewriteSubroutinesForSpirv = [&](const std::string& in) -> std::string {
        // Strip comments for analysis but rewrite the original text
        // so we don't accidentally erase legitimate code.
        // Collect subroutine-uniform name → first compatible impl.
        // We do a two-pass line-based rewrite.
        std::unordered_map<std::string, std::string> uniformToImpl;
        std::unordered_map<std::string, std::vector<std::string>> typeToImpls;
        std::unordered_map<std::string, std::string> uniformToType;
        std::unordered_map<std::string, std::string> implToPrototype;
        struct ImplSignature {
            std::string name;
            std::string retType;
            std::string params;
            std::vector<std::string> typeNames;
        };
        std::vector<ImplSignature> implSignatures;
        struct SubUniformInfo {
            std::string typeName;
            std::vector<int> dims;
        };
        std::unordered_map<std::string, SubUniformInfo> subUniformInfo;
        // Sprint 17 Day 7+ Bank-Group-C dynamic-dispatch (v1):
        // capture subroutine-type prototype return-type + raw param
        // text. v1 covers void-return parameterless subroutines
        // (CTS viewport_index_subroutine — `subroutine void
        // indexSetter();`). Other shapes fall back to static
        // FIRST_IMPL_NAME substitution (current pre-Sprint-17
        // behavior; non-regressing for sister tests).
        std::unordered_map<std::string, std::string> typeReturn;
        std::unordered_map<std::string, std::string> typeParams;
        // Capture each subroutine impl's body text so v1 dispatch can
        // INLINE `{body}` at call sites instead of emitting an
        // OpFunctionCall. The GS-emul interpreter (SPIR-V CPU
        // executor at GeometryShaderEmulator.cpp `isSupportedGsOpcode`)
        // does not support OpFunctionCall (opcode 57), so a static
        // FIRST_IMPL_NAME like `four()` only worked when glslang
        // happened to inline it across stages. Once we emit a real
        // dispatch shape (`if (sel) four(); else five();`) glslang
        // keeps the OpFunctionCall and the emul rejects the GS. To
        // preserve GS-emul compatibility we inline impl body text
        // directly at the dispatch site.
        std::unordered_map<std::string, std::string> implBody;
        // Subroutine type-prototype names (e.g. the `T` in
        // `subroutine void T();`) — emit a dummy `int T;` after
        // stripping so glslang's reserved-identifier validator
        // catches `subroutine void namespace(…);` style tests.
        std::vector<std::string> subTypeNames;
        // First pass: scan for subroutine type + impl + uniform.
        std::size_t p = 0;
        auto isIdent = [](unsigned char c) {
            return std::isalnum(c) || c == '_';
        };
        auto skipWs = [&](std::size_t& pp) {
            while (pp < in.size() && std::isspace(static_cast<unsigned char>(in[pp]))) ++pp;
        };
        auto readWord = [&](std::size_t& pp) -> std::string {
            skipWs(pp);
            std::size_t s = pp;
            while (pp < in.size() && isIdent(static_cast<unsigned char>(in[pp]))) ++pp;
            return in.substr(s, pp - s);
        };
        auto readTypeWithArraySuffix = [&](std::size_t& pp) -> std::string {
            std::string typeName = readWord(pp);
            if (typeName.empty()) return typeName;
            std::size_t q = pp;
            skipWs(q);
            while (q < in.size() && in[q] == '[') {
                const std::size_t bracketStart = q;
                int bd = 1;
                ++q;
                while (q < in.size() && bd > 0) {
                    if (in[q] == '[') ++bd;
                    else if (in[q] == ']') --bd;
                    ++q;
                }
                if (bd != 0) break;
                typeName.append(in, bracketStart, q - bracketStart);
                pp = q;
                skipWs(q);
            }
            return typeName;
        };
        const std::string inMasked = appgl::maskGlslComments(in);
        // layout(location|index) on subroutines comes from GL_ARB_explicit_uniform_location
        // (core in GLSL 4.30): scan the directives of the comment-masked source.
        const bool explicitUniformLocationAvailable = [&]() {
            std::size_t lineStart = 0;
            while (lineStart < inMasked.size()) {
                std::size_t lineEnd = inMasked.find('\n', lineStart);
                if (lineEnd == std::string::npos) lineEnd = inMasked.size();
                std::istringstream line(inMasked.substr(lineStart, lineEnd - lineStart));
                std::string directive;
                line >> directive;
                if (directive == "#version") {
                    int version = 0;
                    if ((line >> version) && version >= 430) return true;
                } else if (directive == "#extension") {
                    std::string rest, token;
                    while (line >> token) rest += token + " ";
                    if (rest.find("GL_ARB_explicit_uniform_location") != std::string::npos &&
                        rest.find("disable") == std::string::npos) {
                        return true;
                    }
                }
                lineStart = lineEnd + 1;
            }
            return false;
        }();
        const std::string kw = "subroutine";
        // GLSL `subroutine` is a keyword only at declaration position.
        // CTS `CommonBugs.CommonBug_ReservedNames` plants it as a
        // function-parameter name (`void foo(int subroutine) { ... }`)
        // and expects the compile to fail. Our rewrite used to strip
        // `subroutine → next `;`` blindly which deleted the closing
        // paren, function body, and whatever followed — breaking the
        // spec-mandated reserved-keyword check. Guard: `subroutine`
        // only counts as a keyword when the previous non-whitespace
        // character is a statement boundary (`;`, `{`, `}`, or start-
        // of-file). In argument lists, after `(`, after `,`, etc., it
        // is an identifier use that glslang will correctly reject.
        // Walks the comment-masked copy: // and /* */ comments read as whitespace, so a
        // block comment on the line before a declaration no longer hides it.
        auto isDeclPos = [&](std::size_t pos) {
            // A `subroutine` / `layout` word inside a comment is prose, not a declaration.
            if (pos < in.size() && inMasked[pos] != in[pos]) return false;
            std::size_t q = pos;
            while (q > 0) {
                while (q > 0) {
                    unsigned char c = static_cast<unsigned char>(inMasked[q - 1]);
                    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                        --q;
                    } else {
                        break;
                    }
                }
                if (q == 0) break;

                std::size_t lineStart = q;
                while (lineStart > 0 &&
                       inMasked[lineStart - 1] != '\n' &&
                       inMasked[lineStart - 1] != '\r') {
                    --lineStart;
                }
                std::size_t first = lineStart;
                while (first < q && (inMasked[first] == ' ' || inMasked[first] == '\t')) {
                    ++first;
                }
                if (first < q && inMasked[first] == '#') {
                    q = lineStart;
                    continue;
                }

                unsigned char c = static_cast<unsigned char>(inMasked[q - 1]);
                return c == ';' || c == '{' || c == '}';
            }
            return true;  // start of source
        };
        SubroutineLayoutConstants layoutConstants;
        auto parseLayoutInteger = [&](const std::string& content, const char* key, GLint& value) {
            const std::string keyStr = key;
            std::size_t keyPos = content.find(keyStr);
            while (keyPos != std::string::npos) {
                const bool lb = (keyPos == 0) ||
                    !isIdent(static_cast<unsigned char>(content[keyPos - 1]));
                const std::size_t keyEnd = keyPos + keyStr.size();
                const bool rb = (keyEnd == content.size()) ||
                    !isIdent(static_cast<unsigned char>(content[keyEnd]));
                if (lb && rb) break;
                keyPos = content.find(keyStr, keyEnd);
            }
            if (keyPos == std::string::npos) return true;
            const std::size_t eq = content.find('=', keyPos + keyStr.size());
            if (eq == std::string::npos) return false;
            std::size_t nb = eq + 1;
            while (nb < content.size() && std::isspace(static_cast<unsigned char>(content[nb]))) ++nb;
            long long folded = 0;
            if (foldSubroutineLayoutValue(content, nb, in, layoutConstants, folded)) {
                value = static_cast<GLint>(folded);
                return true;
            }
            if (nb >= content.size() || !std::isdigit(static_cast<unsigned char>(content[nb]))) {
                return false;
            }
            std::size_t ne = nb;
            if (ne + 1 < content.size() && content[ne] == '0' &&
                (content[ne + 1] == 'x' || content[ne + 1] == 'X')) {
                ne += 2;
                const std::size_t hexStart = ne;
                while (ne < content.size() && std::isxdigit(static_cast<unsigned char>(content[ne]))) ++ne;
                if (ne == hexStart) return false;
            } else {
                while (ne < content.size() && std::isdigit(static_cast<unsigned char>(content[ne]))) ++ne;
            }
            value = static_cast<GLint>(std::strtol(content.substr(nb, ne - nb).c_str(), nullptr, 0));
            return true;
        };
        auto layoutBeforeSubroutine = [&](std::size_t subPos,
                                          std::size_t& layoutStart,
                                          std::size_t& openParen,
                                          std::size_t& closeParen) {
            std::size_t back = subPos;
            while (back > 0 && std::isspace(static_cast<unsigned char>(in[back - 1]))) --back;
            if (back == 0 || in[back - 1] != ')') return false;
            int pd = 1;
            std::size_t bp = back - 1;
            while (bp > 0 && pd > 0) {
                --bp;
                if (in[bp] == ')') ++pd;
                else if (in[bp] == '(') --pd;
            }
            if (pd != 0) return false;
            std::size_t lp = bp;
            while (lp > 0 && std::isspace(static_cast<unsigned char>(in[lp - 1]))) --lp;
            if (lp < 6 || in.compare(lp - 6, 6, "layout") != 0) return false;
            layoutStart = lp - 6;
            if (layoutStart > 0 &&
                isIdent(static_cast<unsigned char>(in[layoutStart - 1]))) {
                return false;
            }
            if (!isDeclPos(layoutStart)) return false;
            openParen = bp;
            closeParen = back - 1;
            return true;
        };
        auto layoutQualifierIsNumeric = [&](std::size_t subPos) {
            std::size_t layoutStart = 0;
            std::size_t openParen = 0;
            std::size_t closeParen = 0;
            if (!layoutBeforeSubroutine(subPos, layoutStart, openParen, closeParen)) {
                return false;
            }
            const std::string content = in.substr(openParen + 1, closeParen - openParen - 1);
            GLint ignored = -1;
            return parseLayoutInteger(content, "location", ignored) &&
                   parseLayoutInteger(content, "index", ignored);
        };
        auto isSubroutineDeclPos = [&](std::size_t subPos) {
            if (subPos < in.size() && inMasked[subPos] != in[subPos]) return false;
            if (isDeclPos(subPos)) return true;
            return layoutQualifierIsNumeric(subPos);
        };
        auto layoutAt = [&](std::size_t layoutStart, std::size_t& subPos) {
            const std::string layoutKw = "layout";
            if (layoutStart + layoutKw.size() > in.size() ||
                in.compare(layoutStart, layoutKw.size(), layoutKw) != 0) {
                return false;
            }
            const bool lb = (layoutStart == 0) ||
                !isIdent(static_cast<unsigned char>(in[layoutStart - 1]));
            const bool rb = (layoutStart + layoutKw.size() < in.size()) &&
                !isIdent(static_cast<unsigned char>(in[layoutStart + layoutKw.size()]));
            if (!lb || !rb || !isDeclPos(layoutStart)) return false;
            std::size_t q = layoutStart + layoutKw.size();
            skipWs(q);
            if (q >= in.size() || in[q] != '(') return false;
            int pd = 1;
            const std::size_t openParen = q;
            ++q;
            while (q < in.size() && pd > 0) {
                if (in[q] == '(') ++pd;
                else if (in[q] == ')') --pd;
                ++q;
            }
            if (pd != 0) return false;
            const std::size_t closeParen = q - 1;
            std::size_t after = q;
            skipWs(after);
            if (after + kw.size() > in.size() ||
                in.compare(after, kw.size(), kw) != 0) {
                return false;
            }
            const bool subRb = (after + kw.size() < in.size()) &&
                !isIdent(static_cast<unsigned char>(in[after + kw.size()]));
            if (!subRb) return false;
            const std::string content = in.substr(openParen + 1, closeParen - openParen - 1);
            GLint ignored = -1;
            if (!parseLayoutInteger(content, "location", ignored) ||
                !parseLayoutInteger(content, "index", ignored)) {
                return false;
            }
            subPos = after;
            return true;
        };
        while ((p = in.find(kw, p)) != std::string::npos) {
            const bool lb = (p == 0) || !isIdent(static_cast<unsigned char>(in[p-1]));
            const bool rb = (p + kw.size() < in.size()) && !isIdent(static_cast<unsigned char>(in[p+kw.size()]));
            if (!lb || !rb || !isSubroutineDeclPos(p)) { p += kw.size(); continue; }
            std::size_t q = p + kw.size();
            skipWs(q);
            {
                std::size_t layoutStart = 0;
                std::size_t openParen = 0;
                std::size_t closeParen = 0;
                if (layoutBeforeSubroutine(p, layoutStart, openParen, closeParen)) {
                    const std::string content = in.substr(openParen + 1, closeParen - openParen - 1);
                    auto hasKey = [&](const char* key) {
                        const std::string k = key;
                        std::size_t at = content.find(k);
                        while (at != std::string::npos) {
                            const bool klb = at == 0 || !isIdent(static_cast<unsigned char>(content[at - 1]));
                            const bool krb = at + k.size() >= content.size() ||
                                !isIdent(static_cast<unsigned char>(content[at + k.size()]));
                            if (klb && krb) return true;
                            at = content.find(k, at + k.size());
                        }
                        return false;
                    };
                    const bool isFunction = q < in.size() && in[q] == '(';
                    if ((hasKey("location") || hasKey("index")) && !explicitUniformLocationAvailable) {
                        subroutineValidationError =
                            "ERROR: layout(location/index) on a subroutine requires GL_ARB_explicit_uniform_location.";
                        return in;
                    }
                    if (isFunction && hasKey("location")) {
                        subroutineValidationError =
                            "ERROR: a location qualifier is not allowed on a subroutine function.";
                        return in;
                    }
                    if (!isFunction && hasKey("index")) {
                        subroutineValidationError =
                            "ERROR: an index qualifier is not allowed on a subroutine uniform.";
                        return in;
                    }
                    // GLSL 4.60 section 4.4.4: an index is in the range 0 to the implementation's maximum number of
                    // subroutines minus one, and a location is not negative either. A folded value below zero is
                    // refused here, as the front end refuses a negative literal value.
                    for (const char* key : {"index", "location"}) {
                        GLint layoutValue = 0;
                        if (hasKey(key) && parseLayoutInteger(content, key, layoutValue) && layoutValue < 0) {
                            subroutineValidationError =
                                std::string("ERROR: '") + key + "' : a layout value cannot be negative.";
                            return in;
                        }
                    }
                }
            }
            if (q < in.size() && in[q] == '(') {
                // Impl: subroutine(TYPE,...) RETTYPE FN(...)
                ++q;
                std::vector<std::string> typeList;
                // type_name_list: TYPE_NAME (',' TYPE_NAME)* — every entry an identifier naming a
                // subroutine type declared earlier; comments inside the list read as whitespace.
                auto skipWsC = [&](std::size_t& pp) {
                    while (pp < in.size() &&
                           std::isspace(static_cast<unsigned char>(inMasked[pp]))) {
                        ++pp;
                    }
                };
                skipWsC(q);
                while (q < in.size() && in[q] != ')') {
                    std::string t = readWord(q);
                    skipWsC(q);
                    if (t.empty() || q >= in.size() || (in[q] != ',' && in[q] != ')')) {
                        subroutineValidationError =
                            "ERROR: a subroutine function's type list must name subroutine types.";
                        return in;
                    }
                    if (typeReturn.find(t) == typeReturn.end()) {
                        subroutineValidationError =
                            "ERROR: '" + t + "' is not a declared subroutine type.";
                        return in;
                    }
                    typeList.push_back(std::move(t));
                    if (in[q] == ',') {
                        ++q;
                        skipWsC(q);
                    }
                }
                if (typeList.empty()) {
                    subroutineValidationError =
                        "ERROR: a subroutine function's type list cannot be empty.";
                    return in;
                }
                if (q < in.size()) ++q;  // skip ')'
                std::string retType = readTypeWithArraySuffix(q);
                std::string fnName = readWord(q);
                if (!fnName.empty()) {
                    for (const auto& t : typeList) {
                        typeToImpls[t].push_back(fnName);
                    }
                }
                // Sprint 17 Day 7+ Bank-Group-C: capture impl body
                // text for v1 inline dispatch. Walk past `(params)`
                // then capture matched `{body}`.
                skipWs(q);
                if (q < in.size() && in[q] == '(') {
                    const std::size_t paramsStart = q;
                    int pd2 = 1;
                    ++q;
                    while (q < in.size() && pd2 > 0) {
                        if (in[q] == '(') ++pd2;
                        else if (in[q] == ')') --pd2;
                        ++q;
                    }
                    {
                        // A function associated with subroutine types must be a definition.
                        std::size_t afterParams = q;
                        while (afterParams < in.size() &&
                               std::isspace(static_cast<unsigned char>(inMasked[afterParams]))) {
                            ++afterParams;
                        }
                        if (afterParams < in.size() && in[afterParams] == ';') {
                            subroutineValidationError =
                                "ERROR: a function with a subroutine type must be a definition, not a prototype.";
                            return in;
                        }
                    }
                    if (!fnName.empty() && !retType.empty() && q <= in.size()) {
                        const std::string rawParams =
                            in.substr(paramsStart, q - paramsStart);
                        implToPrototype[fnName] =
                            retType + " " + fnName + rawParams + ";";
                        implSignatures.push_back(
                            ImplSignature{fnName, retType, rawParams, typeList});
                    }
                }
                skipWs(q);
                if (q < in.size() && in[q] == '{' && !fnName.empty()) {
                    const std::size_t bodyStart = q + 1;
                    int bd = 1;
                    ++q;
                    while (q < in.size() && bd > 0) {
                        if (in[q] == '{') ++bd;
                        else if (in[q] == '}') --bd;
                        if (bd > 0) ++q;
                    }
                    const std::size_t bodyEnd = q;
                    implBody[fnName] = in.substr(bodyStart, bodyEnd - bodyStart);
                    if (q < in.size()) ++q;  // past `}`
                }
                p = q;
                continue;
            }
            std::string next = readTypeWithArraySuffix(q);
            if (next == "uniform") {
                std::string typeName = readWord(q);
                std::string uniName = readWord(q);
                if (!uniName.empty() && !typeName.empty()) {
                    uniformToType[uniName] = typeName;
                    std::vector<int> dims;
                    std::size_t dimPos = q;
                    skipWs(dimPos);
                    while (dimPos < in.size() && in[dimPos] == '[') {
                        ++dimPos;
                        skipWs(dimPos);
                        const std::size_t nStart = dimPos;
                        while (dimPos < in.size() &&
                               std::isdigit(static_cast<unsigned char>(in[dimPos]))) {
                            ++dimPos;
                        }
                        int dim = 1;
                        if (dimPos > nStart) {
                            dim = std::atoi(in.substr(nStart, dimPos - nStart).c_str());
                            if (dim < 1) dim = 1;
                        }
                        dims.push_back(dim);
                        skipWs(dimPos);
                        if (dimPos < in.size() && in[dimPos] == ']') ++dimPos;
                        skipWs(dimPos);
                    }
                    subUniformInfo[uniName] = SubUniformInfo{typeName, std::move(dims)};
                    q = dimPos;
                }
                p = q;
                continue;
            }
            // Subroutine type prototype: `subroutine RETTYPE NAME (…);`.
            // `next` was the return type; the next word is the type
            // name (the subroutine-type identifier). Collect it so
            // the rewritten source preserves the reserved-keyword
            // check on the type name too.
            std::string typeProtoName = readWord(q);
            if (!typeProtoName.empty()) {
                subTypeNames.push_back(typeProtoName);
                // Sprint 17 Day 7+ Bank-Group-C v1 dispatch: capture
                // return type + raw param text from `(...)` to
                // detect v1-eligibility (void-return + no-params).
                typeReturn[typeProtoName] = next;
                skipWs(q);
                std::size_t paramsStart = q;
                if (q >= in.size() || in[q] != '(') {
                    // `subroutine int x;` is none of the three allowed uses: a subroutine type
                    // declaration, a subroutine uniform, or a subroutine function definition.
                    subroutineValidationError =
                        "ERROR: 'subroutine' may only qualify a subroutine type declaration, a subroutine uniform, "
                        "or a function definition.";
                    return in;
                }
                if (q < in.size() && in[q] == '(') {
                    int pd = 1;
                    ++q;
                    while (q < in.size() && pd > 0) {
                        if (in[q] == '(') ++pd;
                        else if (in[q] == ')') --pd;
                        ++q;
                    }
                    typeParams[typeProtoName] =
                        in.substr(paramsStart, q - paramsStart);
                }
            }
            p = q;
        }
        // Resolve each uniform to its first compatible impl.
        for (auto& kv : uniformToType) {
            auto it = typeToImpls.find(kv.second);
            if (it != typeToImpls.end() && !it->second.empty()) {
                uniformToImpl[kv.first] = it->second.front();
            }
        }
        // Sprint 17 Day 7+ Bank-Group-C: compute v1-eligibility per
        // subroutine uniform. v1 covers void-return parameterless
        // subroutines (covers CTS viewport_index_subroutine). Other
        // shapes fall back to static FIRST_IMPL_NAME at call sites.
        // Additionally require ALL impls of the subroutine type to
        // have captured `{body}` text — v1 inlines bodies at the call
        // site to avoid OpFunctionCall (unsupported by GS-emul).
        std::unordered_map<std::string, bool> uniformIsV1Eligible;
        for (const auto& kv : uniformToType) {
            const std::string& tname = kv.second;
            auto retIt = typeReturn.find(tname);
            auto parIt = typeParams.find(tname);
            if (retIt == typeReturn.end() || parIt == typeParams.end()) continue;
            const std::string& ret = retIt->second;
            // Strip whitespace from params for comparison.
            std::string p = parIt->second;
            p.erase(std::remove_if(p.begin(), p.end(),
                [](unsigned char c) { return std::isspace(c); }), p.end());
            const bool voidRet = (ret == "void");
            const bool noParams = (p == "()" || p == "(void)");
            // All impls must have captured body for inline dispatch.
            bool allBodiesCaptured = true;
            auto tiIt = typeToImpls.find(tname);
            if (tiIt == typeToImpls.end() || tiIt->second.empty()) {
                allBodiesCaptured = false;
            } else {
                for (const auto& impl : tiIt->second) {
                    if (implBody.find(impl) == implBody.end()) {
                        allBodiesCaptured = false;
                        break;
                    }
                }
            }
            uniformIsV1Eligible[kv.first] = voidRet && noParams && allBodiesCaptured;
        }
        // Collect unique subroutine-uniform names so we can append a
        // dummy `int <NAME>;` declaration for each, preserving the
        // GLSL reserved-identifier check. CTS
        // `CommonBugs.CommonBug_ReservedNames` expects compile to
        // fail when a subroutine uniform name is a reserved
        // keyword (`namespace`, `using`, …).  If we simply comment
        // out the subroutine line, glslang never sees the reserved
        // name and accepts the program — regression. The dummy
        // declaration pushes the name through glslang's identifier
        // validator.
        std::vector<std::string> subUniNames;
        {
            std::unordered_set<std::string> seenNames;
            for (const auto& kv : uniformToType) {
                if (seenNames.insert(kv.first).second) {
                    subUniNames.push_back(kv.first);
                }
            }
        }
        auto trimCopy = [](std::string s) {
            auto notSpace = [](unsigned char c) { return !std::isspace(c); };
            s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
            s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
            return s;
        };
        auto elementCountForDims = [](const std::vector<int>& dims) {
            int count = 1;
            for (int dim : dims) count *= std::max(1, dim);
            return count;
        };
        auto dispatchKeyForElement = [](const std::string& name, int elem, int elemCount) {
            if (elemCount <= 1) return name;
            return name + "_" + std::to_string(elem);
        };
        auto helperNameForKey = [](const std::string& key) {
            return "_appgl_call_" + key;
        };
        auto dynamicHelperNameForUniform = [](const std::string& name) {
            return "_appgl_call_" + name + "_dynamic";
        };
        auto splitParamList = [&](const std::string& rawParams) {
            std::vector<std::string> params;
            if (rawParams.size() < 2 || rawParams.front() != '(' || rawParams.back() != ')') {
                return params;
            }
            std::string body = trimCopy(rawParams.substr(1, rawParams.size() - 2));
            if (body.empty() || body == "void") return params;
            std::size_t start = 0;
            int depth = 0;
            auto consumeParam = [&](std::size_t begin, std::size_t end) {
                std::string param = trimCopy(body.substr(begin, end - begin));
                if (!param.empty()) params.push_back(std::move(param));
            };
            for (std::size_t idx = 0; idx <= body.size(); ++idx) {
                if (idx == body.size() || (body[idx] == ',' && depth == 0)) {
                    consumeParam(start, idx);
                    start = idx + 1;
                    continue;
                }
                if (body[idx] == '(' || body[idx] == '[') ++depth;
                else if ((body[idx] == ')' || body[idx] == ']') && depth > 0) --depth;
            }
            return params;
        };
        auto stripLeadingParamQualifiers = [&](std::string text) {
            text = trimCopy(std::move(text));
            bool changed = true;
            while (changed) {
                changed = false;
                std::size_t p = 0;
                while (p < text.size() && isIdent(static_cast<unsigned char>(text[p]))) ++p;
                const std::string token = text.substr(0, p);
                if (token == "const" || token == "in" || token == "out" ||
                    token == "inout" || token == "highp" ||
                    token == "mediump" || token == "lowp") {
                    text = trimCopy(text.substr(p));
                    changed = true;
                }
            }
            return text;
        };
        auto normalizeParamList = [&](const std::string& rawParams,
                                      std::vector<std::string>* outNames = nullptr) {
            std::vector<std::string> params = splitParamList(rawParams);
            if (params.empty()) {
                return std::string("(void)");
            }
            std::string normalized = "(";
            for (std::size_t idx = 0; idx < params.size(); ++idx) {
                std::string param = params[idx];
                std::string nameProbe = param;
                while (!nameProbe.empty() && nameProbe.back() == ']') {
                    const std::size_t open = nameProbe.rfind('[');
                    if (open == std::string::npos) break;
                    nameProbe = trimCopy(nameProbe.substr(0, open));
                }
                std::size_t p = nameProbe.size();
                while (p > 0 && !isIdent(static_cast<unsigned char>(nameProbe[p - 1]))) --p;
                std::size_t e = p;
                while (p > 0 && isIdent(static_cast<unsigned char>(nameProbe[p - 1]))) --p;
                std::string name;
                bool hasExplicitName = false;
                if (e > p) {
                    name = nameProbe.substr(p, e - p);
                    const std::string before =
                        stripLeadingParamQualifiers(nameProbe.substr(0, p));
                    hasExplicitName = !before.empty();
                }
                if (!hasExplicitName) {
                    name = "_appgl_arg" + std::to_string(idx);
                    param += " ";
                    param += name;
                }
                if (outNames != nullptr) outNames->push_back(name);
                if (idx > 0) normalized += ", ";
                normalized += param;
            }
            normalized += ")";
            return normalized;
        };
        auto parseParamNames = [&](const std::string& rawParams) {
            std::vector<std::string> names;
            normalizeParamList(rawParams, &names);
            return names;
        };
        auto canonicalTypeSignature = [&](std::string type) {
            type = trimCopy(std::move(type));
            type.erase(std::remove_if(type.begin(), type.end(),
                [](unsigned char c) { return std::isspace(c); }), type.end());
            return type;
        };
        auto canonicalParamSignature = [&](const std::string& rawParams) {
            std::vector<std::string> params = splitParamList(rawParams);
            if (params.empty()) {
                return std::string("(void)");
            }
            std::string normalized = "(";
            for (std::size_t idx = 0; idx < params.size(); ++idx) {
                std::string param = trimCopy(params[idx]);
                std::string arraySuffix;
                while (!param.empty() && param.back() == ']') {
                    const std::size_t open = param.rfind('[');
                    if (open == std::string::npos) break;
                    arraySuffix.insert(0, param.substr(open));
                    param = trimCopy(param.substr(0, open));
                }
                std::size_t p = param.size();
                while (p > 0 && !isIdent(static_cast<unsigned char>(param[p - 1]))) --p;
                std::size_t e = p;
                while (p > 0 && isIdent(static_cast<unsigned char>(param[p - 1]))) --p;
                bool hasExplicitName = false;
                if (e > p) {
                    const std::string before =
                        stripLeadingParamQualifiers(param.substr(0, p));
                    hasExplicitName = !before.empty();
                }
                if (hasExplicitName) {
                    param = trimCopy(param.substr(0, p));
                }
                if (!arraySuffix.empty()) {
                    param += arraySuffix;
                }
                param.erase(std::remove_if(param.begin(), param.end(),
                    [](unsigned char c) { return std::isspace(c); }), param.end());
                if (idx > 0) normalized += ",";
                normalized += param;
            }
            normalized += ")";
            return normalized;
        };
        {
            // A program fails to link if a shader has two or more functions with the same name
            // and at least one of them is associated with a subroutine type: count the
            // declarations/definitions of each subroutine function name on the comment-masked
            // source (an identifier token that is not a statement keyword, then the name, then '(').
            static const std::unordered_set<std::string> kStatementWords = {
                "return", "else", "case", "default", "if", "while", "for", "do", "switch", "discard"};
            std::unordered_set<std::string> checked;
            for (const auto& impl : implSignatures) {
                if (!checked.insert(impl.name).second) continue;
                int declarations = 0;
                std::size_t at = 0;
                while ((at = inMasked.find(impl.name, at)) != std::string::npos) {
                    const std::size_t end = at + impl.name.size();
                    const bool lb = at == 0 || !isIdent(static_cast<unsigned char>(inMasked[at - 1]));
                    const bool rb = end >= inMasked.size() || !isIdent(static_cast<unsigned char>(inMasked[end]));
                    std::size_t after = end;
                    while (after < inMasked.size() && std::isspace(static_cast<unsigned char>(inMasked[after]))) ++after;
                    if (lb && rb && after < inMasked.size() && inMasked[after] == '(') {
                        std::size_t back = at;
                        while (back > 0 && std::isspace(static_cast<unsigned char>(inMasked[back - 1]))) --back;
                        std::size_t wordEnd = back;
                        while (back > 0 && isIdent(static_cast<unsigned char>(inMasked[back - 1]))) --back;
                        if (wordEnd > back) {
                            const std::string before = inMasked.substr(back, wordEnd - back);
                            if (kStatementWords.find(before) == kStatementWords.end()) ++declarations;
                        }
                    }
                    at = end;
                }
                if (declarations > 1) {
                    subroutineValidationError =
                        "ERROR: subroutine function '" + impl.name + "' cannot be overloaded.";
                    return in;
                }
            }
        }
        for (const auto& impl : implSignatures) {
            const std::string implReturn = canonicalTypeSignature(impl.retType);
            const std::string implParams = canonicalParamSignature(impl.params);
            for (const auto& typeName : impl.typeNames) {
                auto retIt = typeReturn.find(typeName);
                auto parIt = typeParams.find(typeName);
                if (retIt == typeReturn.end() || parIt == typeParams.end()) {
                    continue;
                }
                if (implReturn != canonicalTypeSignature(retIt->second) ||
                    implParams != canonicalParamSignature(parIt->second)) {
                    subroutineValidationError =
                        "ERROR: subroutine implementation '" + impl.name +
                        "' is not compatible with subroutine type '" +
                        typeName + "'.";
                    return in;
                }
            }
        }
        struct DispatchHelperSpec {
            std::string uniformName;
            std::string key;
            std::string typeName;
            std::string retType;
            std::string params;
            std::vector<std::string> impls;
        };
        struct DynamicDispatchHelperSpec {
            std::string uniformName;
            std::string typeName;
            std::string retType;
            std::string params;
            int elemCount = 1;
        };
        std::vector<DispatchHelperSpec> dispatchHelperSpecs;
        std::vector<DynamicDispatchHelperSpec> dynamicDispatchHelperSpecs;
        std::unordered_map<std::string, std::string> dispatchHelperByKey;
        std::unordered_map<std::string, std::string> dynamicDispatchHelperByUniform;
        std::unordered_map<std::string, int> subUniformElementCount;
        std::unordered_set<std::string> dispatchHelperUniformNames;
        for (const auto& name : subUniNames) {
            auto infoIt = subUniformInfo.find(name);
            auto typeIt = uniformToType.find(name);
            if (typeIt == uniformToType.end()) continue;
            const std::string& typeName = typeIt->second;
            auto retIt = typeReturn.find(typeName);
            auto parIt = typeParams.find(typeName);
            auto implIt = typeToImpls.find(typeName);
            if (retIt == typeReturn.end() || parIt == typeParams.end() ||
                implIt == typeToImpls.end() || implIt->second.empty()) {
                continue;
            }
            std::vector<int> dims;
            if (infoIt != subUniformInfo.end()) dims = infoIt->second.dims;
            const int elemCount = elementCountForDims(dims);
            subUniformElementCount[name] = elemCount;
            dispatchHelperUniformNames.insert(name);
            for (int elem = 0; elem < elemCount; ++elem) {
                const std::string key = dispatchKeyForElement(name, elem, elemCount);
                dispatchHelperByKey[key] = helperNameForKey(key);
                dispatchHelperSpecs.push_back(
                    DispatchHelperSpec{name, key, typeName, retIt->second, parIt->second, implIt->second});
            }
            if (!dims.empty() && elemCount > 1) {
                dynamicDispatchHelperByUniform[name] = dynamicHelperNameForUniform(name);
                dynamicDispatchHelperSpecs.push_back(
                    DynamicDispatchHelperSpec{name, typeName, retIt->second, parIt->second, elemCount});
            }
        }

        // Second pass: rewrite.
        std::string out;
        out.reserve(in.size() + 64);
        auto rewriteSubroutineDeclAt = [&](std::size_t subPos, std::size_t& nextPos) {
            std::size_t q = subPos + kw.size();
            skipWs(q);
            if (q < in.size() && in[q] == '(') {
                int pd = 1;
                ++q;
                while (q < in.size() && pd > 0) {
                    if (in[q] == '(') ++pd;
                    else if (in[q] == ')') --pd;
                    ++q;
                }
                nextPos = q;
                return true;
            }
            const std::size_t semi = in.find(';', q);
            if (semi != std::string::npos) {
                nextPos = semi + 1;
                return true;
            }
            nextPos = q;
            return true;
        };
        std::size_t i = 0;
        while (i < in.size()) {
            std::size_t layoutSubPos = 0;
            if (layoutAt(i, layoutSubPos)) {
                if (rewriteSubroutineDeclAt(layoutSubPos, i)) {
                    continue;
                }
            }
            // Find `subroutine` word at this position?
            if (i + kw.size() <= in.size() && in.compare(i, kw.size(), kw) == 0) {
                const bool lb = (i == 0) || !isIdent(static_cast<unsigned char>(in[i-1]));
                const bool rb = (i + kw.size() < in.size()) && !isIdent(static_cast<unsigned char>(in[i+kw.size()]));
                if (lb && rb && isSubroutineDeclPos(i)) {
                    if (rewriteSubroutineDeclAt(i, i)) {
                        continue;
                    }
                    continue;
                }
            }
            // Rewrite call sites for subroutine uniform names.
            if (isIdent(static_cast<unsigned char>(in[i]))) {
                std::size_t s = i;
                while (s < in.size() && isIdent(static_cast<unsigned char>(in[s]))) ++s;
                std::string word = in.substr(i, s - i);
                if (inMasked[i] == in[i] &&
                    std::find(subTypeNames.begin(), subTypeNames.end(), word) != subTypeNames.end()) {
                    std::size_t callParen = s;
                    while (callParen < in.size() && std::isspace(static_cast<unsigned char>(inMasked[callParen]))) ++callParen;
                    if (callParen < in.size() && in[callParen] == '(') {
                        subroutineValidationError =
                            "ERROR: subroutine type name '" + word + "' cannot be called; call a subroutine uniform.";
                        return in;
                    }
                }
                // Consider as a subroutine-uniform call site only
                // when followed by a '(' (possibly after whitespace)
                // OR `[subscript](`. Array subroutine uniforms like
                // `subroutine uniform b_t b[3]` get called as
                // `b[0]()`, `b[1]()`, etc. — all elements share the
                // same subroutine type so all rewrite to the same
                // impl.
                std::size_t t = s;
                skipWs(t);
                // Walk past one or more `[...]` segments if present
                // (including multidimensional subroutine uniforms).
                std::size_t afterSubscript = t;
                std::vector<int> callIndices;
                std::vector<std::string> callIndexTexts;
                bool constIndices = true;
                while (afterSubscript < in.size() && in[afterSubscript] == '[') {
                    const std::size_t contentStart = afterSubscript + 1;
                    int bd = 1;
                    std::size_t q = contentStart;
                    while (q < in.size() && bd > 0) {
                        if (in[q] == '[') ++bd;
                        else if (in[q] == ']') --bd;
                        if (bd > 0) ++q;
                    }
                    if (q >= in.size()) {
                        constIndices = false;
                        afterSubscript = q;
                        break;
                    }
                    std::string idxText = trimCopy(in.substr(contentStart, q - contentStart));
                    callIndexTexts.push_back(idxText);
                    if (idxText.empty()) {
                        constIndices = false;
                    } else {
                        int idxVal = 0;
                        for (char c : idxText) {
                            if (c < '0' || c > '9') {
                                constIndices = false;
                                break;
                            }
                            idxVal = idxVal * 10 + (c - '0');
                        }
                        if (constIndices) callIndices.push_back(idxVal);
                    }
                    afterSubscript = q + 1;
                    skipWs(afterSubscript);
                }
                std::size_t tt = afterSubscript;
                skipWs(tt);
                auto it = uniformToImpl.find(word);
                if (it != uniformToImpl.end() &&
                    tt < in.size() && in[tt] == '.' &&
                    tt + 9 <= in.size() &&
                    in.compare(tt + 1, 8, "length()") == 0) {
                    int length = 1;
                    auto infoIt = subUniformInfo.find(word);
                    if (infoIt != subUniformInfo.end() && !infoIt->second.dims.empty()) {
                        const std::size_t depth = callIndexTexts.size();
                        if (depth < infoIt->second.dims.size()) {
                            length = std::max(1, infoIt->second.dims[depth]);
                        }
                    } else {
                        auto countIt = subUniformElementCount.find(word);
                        length = countIt != subUniformElementCount.end()
                            ? countIt->second : 1;
                    }
                    out.append(std::to_string(length));
                    out.push_back('u');
                    i = tt + 9;
                    continue;
                }
                if (it != uniformToImpl.end() && tt < in.size() && in[tt] == '(') {
                    std::string dispatchKey = word;
                    auto infoIt = subUniformInfo.find(word);
                    if (infoIt != subUniformInfo.end() && !infoIt->second.dims.empty()) {
                        const auto& dims = infoIt->second.dims;
                        const int elemCount = elementCountForDims(dims);
                        bool flattened = constIndices && callIndices.size() == dims.size();
                        int flat = 0;
                        if (flattened) {
                            for (std::size_t k = 0; k < dims.size(); ++k) {
                                if (callIndices[k] < 0 || callIndices[k] >= dims[k]) {
                                    flattened = false;
                                    break;
                                }
                                flat = flat * dims[k] + callIndices[k];
                            }
                        }
                        if (flattened) {
                            dispatchKey = dispatchKeyForElement(word, flat, elemCount);
                        }
                    }
                    auto helperIt = dispatchHelperByKey.find(dispatchKey);
                    if (helperIt != dispatchHelperByKey.end()) {
                        out.append(helperIt->second);
                        i = afterSubscript;
                        continue;
                    }
                    auto dynHelperIt = dynamicDispatchHelperByUniform.find(word);
                    if (dynHelperIt != dynamicDispatchHelperByUniform.end() &&
                        tt < in.size() && in[tt] == '(') {
                        std::string flatIndexExpr;
                        auto infoIt = subUniformInfo.find(word);
                        if (infoIt != subUniformInfo.end() &&
                            callIndexTexts.size() == infoIt->second.dims.size()) {
                            for (std::size_t dimIdx = 0;
                                 dimIdx < callIndexTexts.size();
                                 ++dimIdx) {
                                if (callIndexTexts[dimIdx].empty()) {
                                    flatIndexExpr.clear();
                                    break;
                                }
                                const std::string term =
                                    "uint(" + callIndexTexts[dimIdx] + ")";
                                if (flatIndexExpr.empty()) {
                                    flatIndexExpr = term;
                                } else {
                                    flatIndexExpr = "(" + flatIndexExpr + " * " +
                                        std::to_string(std::max(1, infoIt->second.dims[dimIdx])) +
                                        "u + " + term + ")";
                                }
                            }
                        }
                        if (flatIndexExpr.empty()) {
                            out.append(it->second);
                            i = afterSubscript;
                            continue;
                        }
                        std::vector<std::string> paramNames;
                        auto typeNameIt = uniformToType.find(word);
                        if (typeNameIt != uniformToType.end()) {
                            auto paramIt = typeParams.find(typeNameIt->second);
                            if (paramIt != typeParams.end()) {
                                paramNames = parseParamNames(paramIt->second);
                            }
                        }
                        out.append(dynHelperIt->second);
                        out.append("(");
                        out.append(flatIndexExpr);
                        if (!paramNames.empty()) {
                            out.append(", ");
                        }
                        i = tt + 1;  // consume original '('; keep args and closing ')'
                        continue;
                    }
                    // Sprint 17 Day 7+ Bank-Group-C: v1-eligible (void
                    // return, no params) + statement-position call site
                    // → emit inline if-else dispatch chain consuming
                    // `(args);`. Otherwise fall back to static
                    // FIRST_IMPL_NAME emission and let `(args)` flow
                    // naturally (current behavior).
                    auto v1It = uniformIsV1Eligible.find(word);
                    if (v1It != uniformIsV1Eligible.end() && v1It->second) {
                        // Walk past matched `(args)`.
                        std::size_t q = tt + 1;
                        int pd = 1;
                        while (q < in.size() && pd > 0) {
                            if (in[q] == '(') ++pd;
                            else if (in[q] == ')') --pd;
                            ++q;
                        }
                        // Statement-position check: next non-ws must
                        // be `;`. If not, fall back to static.
                        std::size_t r = q;
                        while (r < in.size() &&
                               std::isspace(static_cast<unsigned char>(in[r]))) ++r;
                        if (r < in.size() && in[r] == ';') {
                            // Consume `;` too.
                            std::size_t consumeEnd = r + 1;
                            // Look up impls for this uniform.
                            auto utIt = uniformToType.find(word);
                            std::vector<std::string> impls;
                            if (utIt != uniformToType.end()) {
                                auto tiIt = typeToImpls.find(utIt->second);
                                if (tiIt != typeToImpls.end()) impls = tiIt->second;
                            }
                            if (impls.empty()) {
                                // No impls — degenerate; fall through to static.
                                out.append(it->second);
                                i = afterSubscript;
                                continue;
                            }
                            // Sprint 17 Day 7+ Bank-Group-C: emit
                            // INLINE body text per branch (not
                            // function calls) — avoids OpFunctionCall
                            // which the GS-emul interpreter rejects.
                            // v1-eligibility above guarantees every
                            // impl has captured body text.
                            auto bodyOf = [&](const std::string& nm) -> const std::string& {
                                auto bIt = implBody.find(nm);
                                static const std::string kEmpty;
                                return bIt == implBody.end() ? kEmpty : bIt->second;
                            };
                            if (impls.size() == 1) {
                                out.append("{");
                                out.append(bodyOf(impls[0]));
                                out.append("}");
                            } else {
                                out.append("if (_appgl_sub_");
                                out.append(word);
                                out.append(" == 0u) {");
                                out.append(bodyOf(impls[0]));
                                out.append("}");
                                for (std::size_t k = 1; k + 1 < impls.size(); ++k) {
                                    out.append(" else if (_appgl_sub_");
                                    out.append(word);
                                    out.append(" == ");
                                    out.append(std::to_string(k));
                                    out.append("u) {");
                                    out.append(bodyOf(impls[k]));
                                    out.append("}");
                                }
                                out.append(" else {");
                                out.append(bodyOf(impls.back()));
                                out.append("}");
                            }
                            i = consumeEnd;
                            continue;
                        }
                        // Not statement-position: fall through to static.
                    }
                    // Skip the identifier + optional [subscript]
                    // entirely and emit the impl name. The call's
                    // `(...)` then follows naturally.
                    out.append(it->second);
                    i = afterSubscript;
                    continue;
                }
                out.append(word);
                i = s;
                continue;
            }
            out.push_back(in[i]);
            ++i;
        }
        // Append a plain `int <NAME>;` declaration for each
        // stripped subroutine uniform so glslang's reserved-
        // identifier validator still sees the name verbatim.
        // Otherwise `subroutine uniform T namespace;` would slip
        // through silently (keyword-level stripped), regressing
        // CTS `CommonBugs.CommonBug_ReservedNames` which checks
        // that each reserved word triggers a compile error.
        if (!subUniNames.empty() || !subTypeNames.empty()) {
            out.append("\n// appgl: reserved-name validation stubs\n");
            for (const auto& n : subUniNames) {
                out.append("int ");
                out.append(n);
                out.append(";\n");
            }
            std::unordered_set<std::string> seenTypes;
            for (const auto& n : subTypeNames) {
                if (!seenTypes.insert(n).second) continue;
                // Don't re-emit if it's also a uniform name.
                if (std::find(subUniNames.begin(), subUniNames.end(), n) != subUniNames.end()) continue;
                out.append("int ");
                out.append(n);
                out.append(";\n");
            }
        }
        // Sprint 17 Day 7+ Bank-Group-C: emit synthetic dispatch
        // uniforms for v1-eligible subroutine uniforms. The link-time
        // `processSubroutineDispatchUniforms` lambda walks every
        // stage's `_DefaultUniforms` reflection for these, registers
        // their default-block locations into
        // `subroutineDispatchUniformLocations`, and
        // `glUniformSubroutinesuiv` writes the selected subroutine
        // index into `_appgl_sub_<UNI>`. The inline if-else chain
        // emitted at call sites then branches to the selected impl.
        //
        // CRITICAL: the synthetic uniform declarations must precede
        // `main()` in lexical order — call sites in `main()` reference
        // `_appgl_sub_<UNI>` and GLSL requires identifier declaration
        // before use even at global scope (glslang's parser is single-
        // pass on globals). Inject the header right after the
        // `#version`/`#extension` block at the top of the rewritten
        // output rather than appending at the end.
        std::string synthHeader;
        if (!implToPrototype.empty()) {
            synthHeader = "// appgl: subroutine implementation prototypes\n";
            std::vector<std::string> protoNames;
            protoNames.reserve(implToPrototype.size());
            for (const auto& kv : implToPrototype) protoNames.push_back(kv.first);
            std::sort(protoNames.begin(), protoNames.end());
            for (const auto& name : protoNames) {
                synthHeader += implToPrototype[name];
                synthHeader += "\n";
            }
        }
        if (!dispatchHelperSpecs.empty()) {
            if (synthHeader.empty()) {
                synthHeader = "// appgl: subroutine dynamic-dispatch helpers\n";
            } else {
                synthHeader += "// appgl: subroutine dynamic-dispatch helpers\n";
            }
            std::sort(dispatchHelperSpecs.begin(), dispatchHelperSpecs.end(),
                [](const DispatchHelperSpec& a, const DispatchHelperSpec& b) {
                    return a.key < b.key;
                });
            for (const auto& spec : dispatchHelperSpecs) {
                synthHeader += "uniform uint _appgl_sub_";
                synthHeader += spec.key;
                synthHeader += ";\n";
            }
            for (const auto& spec : dispatchHelperSpecs) {
                std::vector<std::string> paramNames;
                const std::string normalizedParams =
                    normalizeParamList(spec.params, &paramNames);
                std::string args;
                for (std::size_t pi = 0; pi < paramNames.size(); ++pi) {
                    if (pi > 0) args += ", ";
                    args += paramNames[pi];
                }
                synthHeader += spec.retType;
                synthHeader += " ";
                synthHeader += helperNameForKey(spec.key);
                synthHeader += normalizedParams;
                synthHeader += " {\n";
                const bool voidReturn = (spec.retType == "void");
                if (spec.impls.size() == 1) {
                    if (voidReturn) {
                        synthHeader += "    ";
                        synthHeader += spec.impls.front();
                        synthHeader += "(";
                        synthHeader += args;
                        synthHeader += ");\n";
                        synthHeader += "    return;\n";
                    } else {
                        synthHeader += "    return ";
                        synthHeader += spec.impls.front();
                        synthHeader += "(";
                        synthHeader += args;
                        synthHeader += ");\n";
                    }
                } else if (voidReturn) {
                    for (std::size_t k = 0; k < spec.impls.size(); ++k) {
                        if (k == 0) {
                            synthHeader += "    if (_appgl_sub_";
                            synthHeader += spec.key;
                            synthHeader += " == 0u) { ";
                        } else if (k + 1 < spec.impls.size()) {
                            synthHeader += "    else if (_appgl_sub_";
                            synthHeader += spec.key;
                            synthHeader += " == ";
                            synthHeader += std::to_string(k);
                            synthHeader += "u) { ";
                        } else {
                            synthHeader += "    else { ";
                        }
                        synthHeader += spec.impls[k];
                        synthHeader += "(";
                        synthHeader += args;
                        synthHeader += "); return; }\n";
                    }
                } else {
                    for (std::size_t k = 0; k < spec.impls.size(); ++k) {
                        if (k == 0) {
                            synthHeader += "    if (_appgl_sub_";
                            synthHeader += spec.key;
                            synthHeader += " == 0u) return ";
                        } else if (k + 1 < spec.impls.size()) {
                            synthHeader += "    else if (_appgl_sub_";
                            synthHeader += spec.key;
                            synthHeader += " == ";
                            synthHeader += std::to_string(k);
                            synthHeader += "u) return ";
                        } else {
                            synthHeader += "    else return ";
                        }
                        synthHeader += spec.impls[k];
                        synthHeader += "(";
                        synthHeader += args;
                        synthHeader += ");\n";
                    }
                }
                synthHeader += "}\n";
            }
        }
        if (!dynamicDispatchHelperSpecs.empty()) {
            if (synthHeader.empty()) {
                synthHeader = "// appgl: subroutine dynamic-index helpers\n";
            } else {
                synthHeader += "// appgl: subroutine dynamic-index helpers\n";
            }
            std::sort(dynamicDispatchHelperSpecs.begin(), dynamicDispatchHelperSpecs.end(),
                [](const DynamicDispatchHelperSpec& a, const DynamicDispatchHelperSpec& b) {
                    return a.uniformName < b.uniformName;
                });
            auto paramsWithDispatchIndex = [&](const std::string& rawParams) {
                std::vector<std::string> ignoredNames;
                const std::string normalizedParams =
                    normalizeParamList(rawParams, &ignoredNames);
                if (normalizedParams == "(void)" || normalizedParams == "()") {
                    return std::string("(uint _appgl_idx)");
                }
                std::string body = normalizedParams.substr(1, normalizedParams.size() - 2);
                return std::string("(uint _appgl_idx, ") + body + ")";
            };
            for (const auto& spec : dynamicDispatchHelperSpecs) {
                const std::vector<std::string> paramNames = parseParamNames(spec.params);
                std::string args;
                for (std::size_t pi = 0; pi < paramNames.size(); ++pi) {
                    if (pi > 0) args += ", ";
                    args += paramNames[pi];
                }
                synthHeader += spec.retType;
                synthHeader += " ";
                synthHeader += dynamicHelperNameForUniform(spec.uniformName);
                synthHeader += paramsWithDispatchIndex(spec.params);
                synthHeader += " {\n";
                const bool voidReturn = (spec.retType == "void");
                for (int elem = 0; elem < spec.elemCount; ++elem) {
                    const std::string key =
                        dispatchKeyForElement(spec.uniformName, elem, spec.elemCount);
                    if (voidReturn) {
                        if (elem == 0) {
                            synthHeader += "    if (_appgl_idx == 0u) { ";
                        } else if (elem + 1 < spec.elemCount) {
                            synthHeader += "    else if (_appgl_idx == ";
                            synthHeader += std::to_string(elem);
                            synthHeader += "u) { ";
                        } else {
                            synthHeader += "    else { ";
                        }
                        synthHeader += helperNameForKey(key);
                        synthHeader += "(";
                        synthHeader += args;
                        synthHeader += "); return; }\n";
                    } else {
                        if (elem == 0) {
                            synthHeader += "    if (_appgl_idx == 0u) return ";
                        } else if (elem + 1 < spec.elemCount) {
                            synthHeader += "    else if (_appgl_idx == ";
                            synthHeader += std::to_string(elem);
                            synthHeader += "u) return ";
                        } else {
                            synthHeader += "    else return ";
                        }
                        synthHeader += helperNameForKey(key);
                        synthHeader += "(";
                        synthHeader += args;
                        synthHeader += ");\n";
                    }
                }
                synthHeader += "}\n";
            }
        }
        for (const auto& n : subUniNames) {
            if (dispatchHelperUniformNames.count(n) != 0) continue;
            auto it = uniformIsV1Eligible.find(n);
            if (it == uniformIsV1Eligible.end() || !it->second) continue;
            if (synthHeader.empty()) {
                synthHeader = "// appgl: subroutine dynamic-dispatch uniforms (v1)\n";
            } else if (synthHeader.find("subroutine dynamic-dispatch uniforms") == std::string::npos) {
                synthHeader += "// appgl: subroutine dynamic-dispatch uniforms (v1)\n";
            }
            synthHeader += "uniform uint _appgl_sub_";
            synthHeader += n;
            synthHeader += ";\n";
        }
        if (!synthHeader.empty()) {
            // Find injection point: end of last contiguous `#version`/
            // `#extension`/`#pragma` line at the top of `out`. Skip
            // initial whitespace, then scan forward across consecutive
            // preprocessor-directive lines so the synthesized header
            // lands AFTER all extension enables (e.g.
            // GL_ARB_geometry_shader4 / viewport_array) but BEFORE any
            // user declarations. Struct-typed subroutine signatures
            // need the user struct visible before our generated
            // prototypes/helpers.
            // Scan a comment-masked copy of `out` (same offsets): `//` and `/* */`
            // comments interleaved with the directives read as blank lines, so the
            // header lands after every directive even when the source opens with a
            // comment block (every Piglit source starts with `// [config]`).
            const std::string outMasked = appgl::maskGlslComments(out);
            std::size_t injectAt = 0;
            for (;;) {
                while (injectAt < outMasked.size() &&
                       std::isspace(static_cast<unsigned char>(outMasked[injectAt]))) {
                    ++injectAt;
                }
                if (injectAt >= outMasked.size() || outMasked[injectAt] != '#') {
                    break;
                }
                const std::size_t lineEnd = outMasked.find('\n', injectAt);
                if (lineEnd == std::string::npos) {
                    injectAt = outMasked.size();
                    break;
                }
                injectAt = lineEnd + 1;
            }
            auto atWord = [&](std::size_t pos, const char* word) {
                const std::size_t len = std::strlen(word);
                if (pos + len > outMasked.size() || outMasked.compare(pos, len, word) != 0) {
                    return false;
                }
                const bool left = (pos == 0) ||
                    !isIdent(static_cast<unsigned char>(outMasked[pos - 1]));
                const bool right = (pos + len == outMasked.size()) ||
                    !isIdent(static_cast<unsigned char>(outMasked[pos + len]));
                return left && right;
            };
            auto skipWsFrom = [&](std::size_t& pos) {
                while (pos < outMasked.size() &&
                       std::isspace(static_cast<unsigned char>(outMasked[pos]))) {
                    ++pos;
                }
            };
            bool advancedDecl = true;
            while (advancedDecl) {
                advancedDecl = false;
                skipWsFrom(injectAt);
                if (atWord(injectAt, "precision")) {
                    const std::size_t semi = outMasked.find(';', injectAt);
                    if (semi != std::string::npos) {
                        injectAt = semi + 1;
                        advancedDecl = true;
                    }
                } else if (atWord(injectAt, "struct")) {
                    const std::size_t brace = outMasked.find('{', injectAt);
                    if (brace != std::string::npos) {
                        int depth = 1;
                        std::size_t p = brace + 1;
                        while (p < outMasked.size() && depth > 0) {
                            if (outMasked[p] == '{') ++depth;
                            else if (outMasked[p] == '}') --depth;
                            ++p;
                        }
                        if (depth == 0) {
                            const std::size_t semi = outMasked.find(';', p);
                            if (semi != std::string::npos) {
                                injectAt = semi + 1;
                                advancedDecl = true;
                            }
                        }
                    }
                }
            }
            out.insert(injectAt, synthHeader);
        }
        return out;
    };
    // Apply to the compat-rewritten source.
    const std::string& subroutineRewriteInput =
        rewrite.didRewrite ? rewrite.source : *compatRewriteSource;
    std::string afterSubRewrite = rewriteSubroutinesForSpirv(subroutineRewriteInput);
    if (!subroutineValidationError.empty()) {
        object->compileLog = subroutineValidationError;
        object->compiled = false;
        object->spirv.clear();
        Runtime::shared().recordShaderTranslation({
            shaderTag, "compile", sourceHash, "", "", object->compileLog, "", false
        });
        return true;
    }
    const bool didSubRewrite = afterSubRewrite != subroutineRewriteInput;
    if (didSubRewrite) {
        object->subroutineRewrittenSource = afterSubRewrite;
    } else {
        object->subroutineRewrittenSource.clear();
    }
    const std::string& baseCompileSource =
        didSubRewrite ? afterSubRewrite : subroutineRewriteInput;
    std::string afterDrawIDRewrite =
        rewriteShaderDrawParametersForSpirv(baseCompileSource, object->stage);
    const std::string& sourceAfterDrawIDRewrite =
        (afterDrawIDRewrite != baseCompileSource)
            ? afterDrawIDRewrite
            : baseCompileSource;
    std::string afterUnsizedUniformArrayRewrite =
        rewriteUnsizedUniformArrayInitializersForSpirv(sourceAfterDrawIDRewrite);
    const std::string& sourceAfterUnsizedUniformArrayRewrite =
        (afterUnsizedUniformArrayRewrite != sourceAfterDrawIDRewrite)
            ? afterUnsizedUniformArrayRewrite
            : sourceAfterDrawIDRewrite;
    std::string afterImageSamplesRewrite =
        rewriteImageSamplesForSpirv(sourceAfterUnsizedUniformArrayRewrite);
    const std::string& sourceAfterImageSamplesRewrite =
        (afterImageSamplesRewrite != sourceAfterUnsizedUniformArrayRewrite)
            ? afterImageSamplesRewrite
            : sourceAfterUnsizedUniformArrayRewrite;
    const std::string& compileSource = sourceAfterImageSamplesRewrite;
    std::string afterVertexInputAliasRewrite;
    // Tess-eval sources without a primitive-mode layout are compiled from an
    // injected copy; it must go through the common compile below so a
    // link-only diagnostic reaches the same-stage escape hatch.
    std::string tessEvalGlslangCompileSource;
    const std::string* glslangCompileSource = &compileSource;
    if (object->stage == GL_VERTEX_SHADER) {
        afterVertexInputAliasRewrite =
            rewriteDuplicateVertexInputLocationsForSpirv(compileSource);
        if (afterVertexInputAliasRewrite != compileSource) {
            glslangCompileSource = &afterVertexInputAliasRewrite;
        }
    }

    // GLSL texture lookup bias arguments are fragment-stage only. Glslang's
    // relaxed Vulkan path accepts some GL_EXT_texture_shadow_lod shadow-sampler
    // overloads in vertex shaders, so reject the source here before reflection.
    {
        std::string validationError;
        if (!validateTextureLookupBiasStageRestrictions(
                compileSource, object->stage, validationError)) {
            object->compileLog = std::move(validationError);
            object->compiled = false;
            object->spirv.clear();
            Runtime::shared().recordShaderTranslation({
                shaderTag, "compile", sourceHash, "", "", object->compileLog, "", false
            });
            return true;
        }
    }

    if (object->stage == GL_GEOMETRY_SHADER) {
        GLint maxVertexStreams = 4;
        GLint maxGeometryShaderInvocations = 32;
        if (impl_->capabilities != nullptr) {
            GLint queriedMaxVertexStreams = 0;
            if (impl_->capabilities->queryInteger(
                    GL_MAX_VERTEX_STREAMS, &queriedMaxVertexStreams) &&
                queriedMaxVertexStreams > 0) {
                maxVertexStreams = queriedMaxVertexStreams;
            }
            GLint queriedMaxGeometryShaderInvocations = 0;
            if (impl_->capabilities->queryInteger(
                    GL_MAX_GEOMETRY_SHADER_INVOCATIONS,
                    &queriedMaxGeometryShaderInvocations) &&
                queriedMaxGeometryShaderInvocations > 0) {
                maxGeometryShaderInvocations =
                    queriedMaxGeometryShaderInvocations;
            }
        }
        maxVertexStreams = std::max<GLint>(maxVertexStreams, 4);
        maxGeometryShaderInvocations =
            std::max<GLint>(maxGeometryShaderInvocations, 32);
        std::string validationError;
        if (!validateGeometryShaderGpu5CompileLimits(
                compileSource,
                maxVertexStreams,
                maxGeometryShaderInvocations,
                validationError)) {
            object->compileLog = std::move(validationError);
            object->compiled = false;
            object->spirv.clear();
            Runtime::shared().recordShaderTranslation({
                shaderTag, "compile", sourceHash, "", "", object->compileLog, "", false
            });
            return true;
        }
    }

    // 2. Lightweight scanner pass. Still needed for declared attribute inputs
    //    so the vertex-input binding path (glBindAttribLocation /
    //    layout(location=...)) can be resolved without going through
    //    SPIRV-Cross reflection. The scanner's uniform output is now
    //    secondary — link time pulls UBO members from SPIR-V reflection
    //    directly so interface blocks are visible even though the scanner
    //    ignores them.
    GLSLReflectionResult reflection = reflectGLSL(compileSource, object->stage);
    const bool sourceUsesEsProfile = glslSourceUsesEsProfile(compileSource);
    if (sourceUsesEsProfile) {
        for (auto& decl : reflection.uniforms) {
            decl.declaredInEsProfile = true;
        }
    }
    // The link's cross-stage qualifier rules depend on the version the
    // source DECLARED, which the compat promotion above has rewritten;
    // read it from the original text (110 when none is declared).
    {
        auto declaredGlslVersion = [](std::string_view src) -> GLint {
            const std::size_t at = src.find("#version");
            if (at == std::string_view::npos) {
                return 110;
            }
            std::size_t pos = at + 8;
            while (pos < src.size() &&
                   std::isspace(static_cast<unsigned char>(src[pos]))) {
                ++pos;
            }
            GLint value = 0;
            while (pos < src.size() &&
                   std::isdigit(static_cast<unsigned char>(src[pos]))) {
                value = value * 10 + (src[pos] - '0');
                ++pos;
            }
            return value > 0 ? value : 110;
        };
        // GL_ARB_shading_language_420pack brings the 4.20 language rules,
        // including the relaxed invariant matching, to an earlier version.
        auto enables420pack = [](std::string_view src) -> bool {
            std::size_t at = 0;
            while ((at = src.find("#extension", at)) != std::string_view::npos) {
                const std::size_t eol = src.find('\n', at);
                const std::string_view line =
                    src.substr(at, (eol == std::string_view::npos ? src.size() : eol) - at);
                if (line.find("GL_ARB_shading_language_420pack") != std::string_view::npos &&
                    line.find("disable") == std::string_view::npos) {
                    return true;
                }
                at += 10;
            }
            return false;
        };
        GLint originalGlslVersion = declaredGlslVersion(object->source);
        if (originalGlslVersion < 420 && enables420pack(object->source)) {
            originalGlslVersion = 420;
        }
        for (auto& decl : reflection.inputs) {
            decl.glslVersion = originalGlslVersion;
            decl.declaredInEsProfile = sourceUsesEsProfile;
        }
        for (auto& decl : reflection.outputs) {
            decl.glslVersion = originalGlslVersion;
            decl.declaredInEsProfile = sourceUsesEsProfile;
        }
    }

    // Reverse-map compat shader renames so GL queries report original names.
    // The shader source uses `_appgl_sampler` (so glslang accepts it), but
    // the GL API must expose the original `sampler` name to applications.
    if (rewrite.didRewrite) {
        auto reverseRename = [](std::string& s) {
            const std::string from = "_appgl_sampler";
            const std::string to = "sampler";
            std::string::size_type pos = 0;
            while ((pos = s.find(from, pos)) != std::string::npos) {
                s.replace(pos, from.size(), to);
                pos += to.size();
            }
        };
        for (auto& decl : reflection.uniforms) {
            reverseRename(decl.name);
        }
        for (auto& decl : reflection.inputs) {
            reverseRename(decl.name);
        }
        for (auto& decl : reflection.outputs) {
            reverseRename(decl.name);
        }
    }

    // GL 4.6 §4.3.9: `atomic_uint` uniforms may not be declared
    // as an unsized array. CTS
    // `shader_atomic_counters.negative-unsized-array` plants
    // `uniform atomic_uint arr[];` in a fragment shader and
    // expects COMPILE_STATUS = FALSE. Glslang accepts the
    // declaration (perhaps treating it as a runtime-sized
    // "last-member" array), so we reject it here before the
    // glslang pass.
    for (const auto& decl : reflection.uniforms) {
        if (decl.type == GL_UNSIGNED_INT_ATOMIC_COUNTER &&
            decl.isArray && decl.arraySize <= 0) {
            object->compileLog =
                "ERROR: atomic_uint uniform '" + decl.name +
                "' cannot be declared as an unsized array (GL 4.6 §4.3.9).";
            object->compiled = false;
            object->spirv.clear();
            Runtime::shared().recordShaderTranslation({
                shaderTag, "compile", "", "", "", object->compileLog, "", false
            });
            return true;  // entry point completed; compile
                         // verdict visible via getShaderiv(COMPILE_STATUS).
        }
    }

    // GL 4.6 §4.4.6: an atomic counter whose declared offset range exceeds
    // GL_MAX_ATOMIC_COUNTER_BUFFER_SIZE is a compile-time error. Glslang only
    // reaches this path now that we inject the atomic-counter extensions.
    if (compileSource.find("atomic_uint") != std::string::npos) {
        GLint maxAtomicCounterBufferSize = 0;
        if (impl_->capabilities != nullptr) {
            impl_->capabilities->queryInteger(
                GL_MAX_ATOMIC_COUNTER_BUFFER_SIZE,
                &maxAtomicCounterBufferSize);
        }
        if (maxAtomicCounterBufferSize > 0) {
            const std::string stripped =
                stripGlslCommentsForAppglValidation(compileSource);
            const auto defines = parseGlslIntegerDefines(stripped);
            std::size_t p = 0;
            while ((p = stripped.find("atomic_uint", p)) != std::string::npos) {
                if (!tokenAt(stripped, p, "atomic_uint")) {
                    p += 11;
                    continue;
                }
                std::size_t declStart = p;
                while (declStart > 0 && stripped[declStart - 1] != ';' &&
                       stripped[declStart - 1] != '}') {
                    --declStart;
                }
                const std::size_t semi = stripped.find(';', p);
                if (semi == std::string::npos) break;
                const std::string prefix =
                    stripped.substr(declStart, p - declStart);
                int layoutOffset = 0;
                if (parseLayoutIntegerQualifier(
                        prefix, "offset", defines, layoutOffset)) {
                    int arraySize = 1;
                    std::size_t namePos = p + 11;
                    (void)readGlslIdent(stripped, namePos);
                    skipGlslWs(stripped, namePos);
                    if (namePos < semi && stripped[namePos] == '[') {
                        const std::size_t close =
                            stripped.find(']', namePos + 1);
                        if (close != std::string::npos && close < semi) {
                            int parsedArraySize = 1;
                            if (parseGlslIntegerExpression(
                                    std::string_view(stripped).substr(
                                        namePos + 1, close - namePos - 1),
                                    defines,
                                    parsedArraySize) &&
                                parsedArraySize > 0) {
                                arraySize = parsedArraySize;
                            }
                        }
                    }
                    const long long endByte =
                        static_cast<long long>(layoutOffset) +
                        4ll * static_cast<long long>(arraySize);
                    if (endByte > maxAtomicCounterBufferSize) {
                        object->compileLog =
                            "ERROR: atomic_uint layout range exceeds "
                            "GL_MAX_ATOMIC_COUNTER_BUFFER_SIZE.";
                        object->compiled = false;
                        object->spirv.clear();
                        Runtime::shared().recordShaderTranslation({
                            shaderTag, "compile", sourceHash, "", "",
                            object->compileLog, "", false
                        });
                        return true;
                    }
                }
                p = semi + 1;
            }
        }
    }

    // GLSL 4.60 section 3.3: token pasting (##) is the only number sign based operator. The front end under the
    // relaxed Vulkan rules takes a '#' before a macro parameter as stringification, so a source whose processed
    // #define holds one in its replacement list is refused here. The conditionals operate as in C++ (a #define in a
    // group a false conditional skips is never processed), and comments are not part of a directive:
    // glslSourceUsesStringification reads the text that way.
    if (glslSourceUsesStringification(object->source)) {
        object->compileLog =
            "ERROR: GLSL does not allow the `#` preprocessing "
            "operator in macro replacement lists (GLSL 4.60 section 3.3).";
        object->compiled = false;
        object->spirv.clear();
        Runtime::shared().recordShaderTranslation({
            shaderTag, "compile", "", "", "", object->compileLog, "", false
        });
        return true;
    }

    object->declaredUniforms = std::move(reflection.uniforms);
    object->declaredInputs = std::move(reflection.inputs);
    object->declaredOutputs = std::move(reflection.outputs);
    object->declaredStructLeafDefaults = std::move(reflection.structUniformLeafDefaults);
    object->declaredStructOpaqueLeaves = std::move(reflection.structUniformOpaqueLeaves);
    object->declaredAggregateInputs = std::move(reflection.aggregateInputs);
    object->declaredAggregateOutputs = std::move(reflection.aggregateOutputs);

    // 3. Real glslang compile. This is the authoritative verdict that
    //    glGetShaderiv(GL_COMPILE_STATUS) and glGetShaderInfoLog now
    //    surface to the engine — the scanner result above only shapes the
    //    explicit-location metadata, not the compile status.
    //
    //    Version 330 matches what linkProgram used to pass in the old
    //    "compile at link time" path. Engines that target 4.x cores still
    //    use #version 330 / 410 / 460 in their source headers; glslang
    //    respects the in-source directive, so the integer passed here is
    //    only the fallback when the source has no #version line.

    // 3a. Pre-glslang validation: GLSL 4.60 §4.1.8 forbids all qualifiers
    //     except precision (highp/mediump/lowp) on struct members.
    //     Glslang under Vulkan-relaxed rules silently accepts some
    //     forbidden qualifiers (layout(shared), shared, coherent, ...).
    //     We enforce the rule ourselves so
    //     `shaders.negative.non_precision_qualifiers_in_struct_members`
    //     sees the compile-time failure it expects.
    {
        std::string validationError;
        if (!validateStructMemberQualifiers(compileSource, validationError)) {
            object->compileLog = std::move(validationError);
            Runtime::shared().recordShaderTranslation({
                shaderTag, "compile", sourceHash, "", "", object->compileLog, "", false
            });
            return false;
        }
    }

    {
        GLint maxSsboBindings = 0;
        if (impl_->capabilities != nullptr) {
            impl_->capabilities->queryInteger(
                GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS, &maxSsboBindings);
        }
        std::string validationError;
        if (!validateShaderStorageBufferBindings(
                compileSource, maxSsboBindings, validationError)) {
            object->compileLog = std::move(validationError);
            object->compiled = false;
            object->spirv.clear();
            Runtime::shared().recordShaderTranslation({
                shaderTag, "compile", sourceHash, "", "", object->compileLog, "", false
            });
            return true;
        }
    }

    {
        GLint maxUboBindings = 0;
        if (impl_->capabilities != nullptr) {
            impl_->capabilities->queryInteger(
                GL_MAX_UNIFORM_BUFFER_BINDINGS, &maxUboBindings);
        }
        std::string validationError;
        if (!validateUniformBlockBindings(
                compileSource, maxUboBindings, validationError)) {
            object->compileLog = std::move(validationError);
            object->compiled = false;
            object->spirv.clear();
            Runtime::shared().recordShaderTranslation({
                shaderTag, "compile", sourceHash, "", "", object->compileLog, "", false
            });
            return true;
        }
    }

    {
        GLint maxTextureUnits = 0;
        if (impl_->capabilities != nullptr) {
            impl_->capabilities->queryInteger(
                GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &maxTextureUnits);
        }
        std::string validationError;
        if (!validateSamplerBindingRanges(
                compileSource, maxTextureUnits, validationError)) {
            object->compileLog = std::move(validationError);
            object->compiled = false;
            object->spirv.clear();
            Runtime::shared().recordShaderTranslation({
                shaderTag, "compile", sourceHash, "", "", object->compileLog, "", false
            });
            return true;
        }
    }

    // 3a-bis. Layout-qualifier declaration form. glslang's GLSL front end
    //     accepts `layout(a) layout(b) out …` and `layout(a=1, a=2) out …`
    //     at every version; both are compile-time errors below
    //     GL_ARB_shading_language_420pack / GLSL 4.20 and
    //     GL_ARB_enhanced_layouts / GLSL 4.40 respectively.
    {
        const LayoutQualifierFormResult layoutForm =
            validateLayoutQualifierDeclarationForm(compileSource);
        if (!layoutForm.ok) {
            object->compileLog = layoutForm.error;
            object->compiled = false;
            object->spirv.clear();
            Runtime::shared().recordShaderTranslation({
                shaderTag, "compile", sourceHash, "", "", object->compileLog, "", false
            });
            return true;
        }
    }

    // 3b. Tess-eval primitive-mode injection: GL 4.6 §11.2.3 requires
    //     tess-eval shaders to declare `layout(triangles/quads/isolines)
    //     in;` — but the rule is a LINK-time check, not compile-time.
    //     Glslang's per-shader `TProgram::link` raises it anyway during
    //     our compileGLSL pipeline, which would surface as a compile
    //     error and flunk CTS
    //     `tessellation_shader.compilation_and_linking_errors.
    //     te_lacking_primitive_mode_declaration`.
    //
    //     If the user's tess-eval source lacks the directive, inject a
    //     default `layout(triangles) in;` into the glslang-visible
    //     `compileSource` (NOT `object->source`, which stays as the
    //     user's unmodified text). Compile then succeeds. At real link
    //     time, `linkProgram` inspects `tessEvalShader->source`
    //     (original) and fails the link with the spec-correct error.
    if (object->stage == GL_TESS_EVALUATION_SHADER) {
        auto stripComments = [](const std::string& in) {
            std::string out;
            out.reserve(in.size());
            for (std::size_t i = 0; i < in.size(); ) {
                if (i + 1 < in.size() && in[i] == '/' && in[i + 1] == '/') {
                    while (i < in.size() && in[i] != '\n') { ++i; }
                } else if (i + 1 < in.size() && in[i] == '/' && in[i + 1] == '*') {
                    i += 2;
                    while (i + 1 < in.size() && !(in[i] == '*' && in[i + 1] == '/')) ++i;
                    if (i + 1 < in.size()) i += 2;
                } else {
                    out.push_back(in[i]);
                    ++i;
                }
            }
            return out;
        };
        const std::string clean = stripComments(compileSource);
        auto findPrimMode = [&](const std::string& tok) -> bool {
            std::size_t pos = 0;
            while (pos < clean.size()) {
                std::size_t lp = clean.find("layout", pos);
                if (lp == std::string::npos) return false;
                bool leftOk = (lp == 0) ||
                    !(std::isalnum(static_cast<unsigned char>(clean[lp - 1])) ||
                      clean[lp - 1] == '_');
                bool rightOk = (lp + 6 >= clean.size()) ||
                    !(std::isalnum(static_cast<unsigned char>(clean[lp + 6])) ||
                      clean[lp + 6] == '_');
                if (!leftOk || !rightOk) { pos = lp + 1; continue; }
                std::size_t op = clean.find('(', lp);
                if (op == std::string::npos) return false;
                std::size_t cp = clean.find(')', op);
                if (cp == std::string::npos) return false;
                std::string inner = clean.substr(op + 1, cp - op - 1);
                std::size_t tp = inner.find(tok);
                while (tp != std::string::npos) {
                    bool lOk = (tp == 0) ||
                        !(std::isalnum(static_cast<unsigned char>(inner[tp - 1])) ||
                          inner[tp - 1] == '_');
                    bool rOk = (tp + tok.size() >= inner.size()) ||
                        !(std::isalnum(static_cast<unsigned char>(inner[tp + tok.size()])) ||
                          inner[tp + tok.size()] == '_');
                    if (lOk && rOk) return true;
                    tp = inner.find(tok, tp + 1);
                }
                pos = cp + 1;
            }
            return false;
        };
        const bool hasPrimMode = findPrimMode("triangles") ||
                                 findPrimMode("quads") ||
                                 findPrimMode("isolines");
        if (!hasPrimMode) {
            // Inject after the `#version` line so the directive is
            // placed in a legal spot (GLSL requires `#version` to
            // precede all non-preprocessor tokens).
            std::string injected = compileSource;
            std::size_t insertAt = 0;
            std::size_t vp = injected.find("#version");
            if (vp != std::string::npos) {
                std::size_t eol = injected.find('\n', vp);
                insertAt = (eol == std::string::npos)
                    ? injected.size() : eol + 1;
            }
            injected.insert(insertAt, "layout(triangles) in;\n");
            // Hand the injected copy to the common compile (the geometry
            // block below does the same). Compiling it here through a private
            // translator returned before the same-stage escape hatch, so a
            // tess-eval source with no entry point -- legal at compile time --
            // reported compiled = false.
            tessEvalGlslangCompileSource = std::move(injected);
            glslangCompileSource = &tessEvalGlslangCompileSource;
        }
    }

    ShaderTranslator translator;
    impl_->namedStringResolver.tree = &impl_->namedStrings;
    translator.setIncludeEnvironment(&impl_->namedStringResolver, object->includeSearchPaths);
    std::string compileLog;
    std::string geometryGlslangCompileSource;
    // 3c. Geometry-stage layout injection — the same manoeuvre as the
    //     tess-eval block above (3b), for the same reason. GL 4.6
    //     §11.3.4.1 and GLSL 1.50 §4.3.8.1/§4.3.8.2 put a geometry
    //     shader's input primitive, output primitive and `max_vertices`
    //     declarations on the PROGRAM: "at least one" compilation unit
    //     must carry each. A unit that carries none is well-formed at
    //     `glCompileShader` and may only be rejected by
    //     `glLinkProgram`. glslang cannot express that split — the
    //     `TProgram::link()` inside `compileGLSL` (which
    //     `GlslangToSpv` requires, since it consumes the linked
    //     intermediate) runs `TIntermediate::finalCheck` and raises all
    //     three as compile errors.
    //
    //     The superseded helper pair
    //     (`geometryShaderSourceHasOutputLayoutForGlslang` /
    //     `injectDefaultGeometryOutputLayoutForGlslang`) covered only
    //     the OUTPUT half, and conflated "has an output primitive" with
    //     "has max_vertices" — so a source with `layout(points) out;`
    //     and no `max_vertices` was reported as already-covered and
    //     still failed to compile.
    //
    //     `object->source` stays as the user's unmodified text, so
    //     `linkProgram` can still apply the spec-correct link-time
    //     rejection to it.
    if (object->stage == GL_GEOMETRY_SHADER) {
        geometryGlslangCompileSource =
            injectMissingGeometryStageLayoutsForGlslang(compileSource);
        if (geometryGlslangCompileSource != compileSource) {
            glslangCompileSource = &geometryGlslangCompileSource;
        }
    }
    if (std::getenv("APPGL_TRACE_GLSLANG") != nullptr) {
        std::fprintf(stderr, "[appgl-common-compile] shader=%u stage=0x%04x injected=%d\n",
            shader, object->stage, glslangCompileSource != &compileSource ? 1 : 0);
    }
    // The version the source declares, read from the text as the application
    // handed it over: the compatibility rewrite above may have lifted it.
    std::vector<UniformInitialValue> foldedInitialValues;
    std::vector<std::uint32_t> spirv =
        translator.compileGLSL(*glslangCompileSource, object->stage, 330, &compileLog,
                               glslDeclaredSourceVersion(object->source), &foldedInitialValues);
    // GLSL 4.60 section 4.3.5: a uniform's link-time initial value is the
    // value of its initializer, a constant expression of any form. The front
    // end folded it; its value takes the place of what the declaration scan
    // read from the source text (applyUniformInitialValues).
    applyUniformInitialValues(object->declaredUniforms, object->declaredStructLeafDefaults,
                              foldedInitialValues, std::getenv("APPGL_TRACE_GLSLANG") != nullptr);

    object->compileLog = std::move(compileLog);
    if (spirv.empty()) {
        // The entry-point acceptances keep their whole-log match (unchanged).
        // Location overlap, location-alias type mismatch and a location range
        // past the stage's limit are link-time errors in GL (the front end
        // raises them per shader); deferring them makes the link re-compile
        // the stage and refuse there, which is what separable and
        // enhanced-layouts sources expect. They defer only when every error
        // the front end raised is one of them: a compile with a real error
        // beside one of them still refuses here.
        const bool onlyLinkTimeLocationErrors = [&]() {
            const std::string& log = object->compileLog;
            bool sawLocationError = false;
            for (size_t pos = 0; pos < log.size();) {
                size_t end = log.find('\n', pos);
                if (end == std::string::npos) end = log.size();
                const std::string line = log.substr(pos, end - pos);
                pos = end + 1;
                if (line.find("ERROR") == std::string::npos) continue;
                if (line.find("compilation errors") != std::string::npos) continue;
                if (line.find("overlapping use of location") == std::string::npos &&
                    line.find("the aliases sharing the location") == std::string::npos &&
                    line.find("exceeds the stage's location limit") == std::string::npos) {
                    return false;
                }
                sawLocationError = true;
            }
            return sawLocationError;
        }();
        // The number of vertices of an output patch belongs to the program:
        // at least one tessellation control shader object declares it, every
        // declaration agrees, and a program none of whose objects declares it
        // fails to link (GL 4.6 sections 7.3 and 11.2.1); the declaration is
        // not required in every object (GLSL 4.60 section 4.4.2). The front
        // end links the one object it compiles and applies the rule to that
        // object alone. When the rule is the only error, the shader compiles;
        // the program's same-stage link compiles every tessellation control
        // object together and applies the rule to all of them.
        const bool onlyProgramPatchVerticesError =
            object->stage == GL_TESS_CONTROL_SHADER && [&]() {
                const std::string& log = object->compileLog;
                bool sawPatchVertices = false;
                for (size_t pos = 0; pos < log.size();) {
                    size_t end = log.find('\n', pos);
                    if (end == std::string::npos) end = log.size();
                    const std::string line = log.substr(pos, end - pos);
                    pos = end + 1;
                    if (line.find("ERROR") == std::string::npos) continue;
                    if (line.find("compilation errors") != std::string::npos) continue;
                    if (line.find("At least one shader must specify an output "
                                  "layout(vertices=...)") == std::string::npos) {
                        return false;
                    }
                    sawPatchVertices = true;
                }
                return sawPatchVertices;
            }();
        // A member of a shader storage block other than the last is sized
        // before it is indexed with an expression that is not a constant
        // (GLSL 4.60 section 4.1.9); no other shader of the program can size
        // it, since a block is not redeclared. A shader that indexes such a
        // member before it is sized is refused when the program is linked:
        // the front end raises the refusal per shader with its own message,
        // and the link compiles the stage again and refuses there (or its
        // rule for an unsized member that nothing sizes does first). It
        // defers only when every error the front end raised is that one.
        const bool onlyStorageMemberIndexErrors = [&]() {
            const std::string& log = object->compileLog;
            bool sawMemberIndex = false;
            for (size_t pos = 0; pos < log.size();) {
                size_t end = log.find('\n', pos);
                if (end == std::string::npos) end = log.size();
                const std::string line = log.substr(pos, end - pos);
                pos = end + 1;
                if (line.find("ERROR") == std::string::npos) continue;
                if (line.find("compilation errors") != std::string::npos ||
                    line.find("compilation terminated") != std::string::npos) {
                    continue;
                }
                if (line.find("a shader storage block member other than the "
                              "last is indexed with a variable before it is "
                              "sized") == std::string::npos) {
                    return false;
                }
                sawMemberIndex = true;
            }
            return sawMemberIndex;
        }();
        const bool sameStageLinkOnlyDiagnostic =
            object->compileLog.find("Missing entry point") != std::string::npos ||
            object->compileLog.find("Each stage requires one entry point") != std::string::npos ||
            object->compileLog.find("No function definition") != std::string::npos ||
            onlyLinkTimeLocationErrors ||
            onlyProgramPatchVerticesError ||
            onlyStorageMemberIndexErrors;
        const bool graphicSameStageLinkOnlyFailure =
            sameStageLinkOnlyDiagnostic &&
            (object->stage == GL_VERTEX_SHADER ||
             object->stage == GL_TESS_CONTROL_SHADER ||
             object->stage == GL_TESS_EVALUATION_SHADER ||
             object->stage == GL_GEOMETRY_SHADER ||
             object->stage == GL_FRAGMENT_SHADER);
        const bool computeSameStageLinkOnlyFailure =
            sameStageLinkOnlyDiagnostic && object->stage == GL_COMPUTE_SHADER;
        if (graphicSameStageLinkOnlyFailure) {
            if (std::getenv("APPGL_TRACE_GLSLANG") != nullptr) {
                std::fprintf(stderr, "[appgl-same-stage-link-only] accept shader=%u stage=0x%04x\n",
                    shader, object->stage);
            }
            object->compiled = true;
            object->compileLog.clear();
            object->spirv.clear();
            Runtime::shared().recordShaderTranslation({
                shaderTag, "compile", sourceHash, "", "", "", "", true
            });
            return true;
        }
        if (computeSameStageLinkOnlyFailure) {
            object->compiled = true;
            object->compileLog.clear();
            object->spirv.clear();
            Runtime::shared().recordShaderTranslation({
                shaderTag, "compile", sourceHash, "", "", "", "", true
            });
            return true;
        }
        // Glslang failed. compileLog contains the real diagnostic text,
        // which getShaderInfoLog will now return verbatim. Push the failure
        // to the diagnostic ring as a compile-stage record so BAR sees the
        // glslang log directly without having to wait for a downstream
        // glLinkProgram lift. (Pre-Group-4d the only path was via
        // linkProgram's "attached shader is not compiled" branch, which
        // could not survive the eager-erase shader lifetime bug — see
        // GLObjectStore.h::GLShaderObject for the full story.)
        Runtime::shared().recordShaderTranslation({
            shaderTag, "compile", sourceHash, "", "", object->compileLog, "", false
        });
        return false;
    }

    object->spirv = std::move(spirv);
    object->compiled = true;
    // GL 4.6 chapter 19 (and ARB_compute_shader) gives
    // MAX_COMPUTE_WORK_GROUP_INVOCATIONS as the maximum number of
    // invocations in one workgroup, the product of its three sizes. The
    // front end checks each size against MAX_COMPUTE_WORK_GROUP_SIZE only. A
    // compute shader whose declared workgroup holds more invocations than
    // that maximum fails to compile, as a size over its dimension's maximum
    // does (GLSL 4.60 section 4.4.1.4).
    if (object->stage == GL_COMPUTE_SHADER && impl_->capabilities != nullptr) {
        GLint maxWorkGroupInvocations = 0;
        if (impl_->capabilities->queryInteger(
                GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS,
                &maxWorkGroupInvocations) &&
            maxWorkGroupInvocations > 0) {
            const ComputeExecutionModes modes = extractComputeModes(
                object->spirv.data(), object->spirv.size());
            const std::uint64_t invocations =
                static_cast<std::uint64_t>(modes.localSizeX) *
                modes.localSizeY * modes.localSizeZ;
            if (invocations >
                static_cast<std::uint64_t>(maxWorkGroupInvocations)) {
                object->compileLog =
                    "ERROR: the workgroup size " +
                    std::to_string(modes.localSizeX) + " x " +
                    std::to_string(modes.localSizeY) + " x " +
                    std::to_string(modes.localSizeZ) + " is " +
                    std::to_string(invocations) +
                    " invocations; GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS is " +
                    std::to_string(maxWorkGroupInvocations) + "\n";
                object->compiled = false;
                object->spirv.clear();
                Runtime::shared().recordShaderTranslation({
                    shaderTag, "compile", sourceHash, "", "", object->compileLog, "", false
                });
                return true;
            }
        }
    }
    // GLSL 4.60 section 7.1 (and ARB_cull_distance): "It is a compile-time or
    // link-time error for the set of shaders forming a program to have the
    // sum of the sizes of the gl_ClipDistance and gl_CullDistance arrays to
    // be larger than gl_MaxCombinedClipAndCullDistances". The front end holds
    // each array to its own limit only. A shader whose input or output
    // arrays hold more elements together than
    // MAX_COMBINED_CLIP_AND_CULL_DISTANCES fails to compile. The clip
    // distances the compatibility rewrite writes for the user clip planes of
    // a shader that writes none of its own are not the shader's and are not
    // counted. The module is read only when the source names
    // gl_CullDistance: without it the clip distances alone are held to
    // MAX_CLIP_DISTANCES, which is not above the combined limit here.
    if (object->stage != GL_COMPUTE_SHADER && impl_->capabilities != nullptr &&
        object->source.find("gl_CullDistance") != std::string::npos) {
        GLint maxCombinedClipAndCull = 0;
        if (impl_->capabilities->queryInteger(
                GL_MAX_COMBINED_CLIP_AND_CULL_DISTANCES,
                &maxCombinedClipAndCull) &&
            maxCombinedClipAndCull > 0) {
            const ClipCullDistanceCounts distances =
                translator.reflectClipCullDistances(
                    object->spirv.data(), object->spirv.size());
            const std::uint32_t outputClip =
                rewrite.legacy.synthesizesLegacyClipPlanes
                    ? 0u : distances.outputClip;
            const bool inputsOver =
                static_cast<std::uint64_t>(distances.inputClip) +
                    distances.inputCull >
                static_cast<std::uint64_t>(maxCombinedClipAndCull);
            const bool outputsOver =
                static_cast<std::uint64_t>(outputClip) + distances.outputCull >
                static_cast<std::uint64_t>(maxCombinedClipAndCull);
            if (distances.valid && (inputsOver || outputsOver)) {
                const std::uint32_t clip =
                    outputsOver ? outputClip : distances.inputClip;
                const std::uint32_t cull =
                    outputsOver ? distances.outputCull : distances.inputCull;
                object->compileLog =
                    std::string("ERROR: the ") +
                    (outputsOver ? "output" : "input") +
                    " gl_ClipDistance and gl_CullDistance arrays hold " +
                    std::to_string(clip) + " + " + std::to_string(cull) +
                    " elements; GL_MAX_COMBINED_CLIP_AND_CULL_DISTANCES is " +
                    std::to_string(maxCombinedClipAndCull) + "\n";
                object->compiled = false;
                object->spirv.clear();
                Runtime::shared().recordShaderTranslation({
                    shaderTag, "compile", sourceHash, "", "", object->compileLog, "", false
                });
                return true;
            }
        }
    }
    // A uniform array whose declared size the source scan could not read (a
    // constant expression, a macro, another array's length, or an implicit
    // size) takes the outermost length the compiled module carries for it.
    {
        const std::vector<std::uint32_t>& words = object->spirv;
        auto moduleUniformArrayLength = [&words](const std::string& name) -> GLint {
            if (words.size() < 5 || name.empty()) return 0;
            std::unordered_map<std::uint32_t, std::string> names;
            std::unordered_map<std::uint64_t, std::string> memberNames;
            std::unordered_map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>> arrays;
            std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> structs;
            std::unordered_map<std::uint32_t, std::uint32_t> pointers;
            std::unordered_map<std::uint32_t, std::uint32_t> constants;
            std::vector<std::pair<std::uint32_t, std::uint32_t>> uniformVariables;
            auto readString = [&words](std::size_t first, std::size_t end) {
                std::string text;
                for (std::size_t w = first; w < end; ++w) {
                    for (int b = 0; b < 4; ++b) {
                        const char c = static_cast<char>((words[w] >> (8 * b)) & 0xffu);
                        if (c == '\0') return text;
                        text.push_back(c);
                    }
                }
                return text;
            };
            for (std::size_t i = 5; i < words.size();) {
                const std::uint32_t count = words[i] >> 16;
                const std::uint32_t op = words[i] & 0xffffu;
                if (count == 0 || i + count > words.size()) break;
                switch (op) {
                    case 5:   // OpName
                        if (count >= 3) names[words[i + 1]] = readString(i + 2, i + count);
                        break;
                    case 6:   // OpMemberName
                        if (count >= 4) {
                            memberNames[(static_cast<std::uint64_t>(words[i + 1]) << 32) | words[i + 2]] =
                                readString(i + 3, i + count);
                        }
                        break;
                    case 28:  // OpTypeArray
                        if (count >= 4) arrays[words[i + 1]] = {words[i + 2], words[i + 3]};
                        break;
                    case 30:  // OpTypeStruct
                        if (count >= 2) {
                            structs[words[i + 1]].assign(words.begin() + static_cast<std::ptrdiff_t>(i + 2),
                                                         words.begin() + static_cast<std::ptrdiff_t>(i + count));
                        }
                        break;
                    case 32:  // OpTypePointer
                        if (count >= 4) pointers[words[i + 1]] = words[i + 3];
                        break;
                    case 43:  // OpConstant
                        if (count >= 4) constants[words[i + 2]] = words[i + 3];
                        break;
                    case 59:  // OpVariable: Uniform (2) or UniformConstant (0) storage
                        if (count >= 4 && (words[i + 3] == 2u || words[i + 3] == 0u)) {
                            uniformVariables.push_back({words[i + 2], words[i + 1]});
                        }
                        break;
                    default:
                        break;
                }
                i += count;
            }
            auto lengthOf = [&](std::uint32_t typeId) -> GLint {
                const auto array = arrays.find(typeId);
                if (array == arrays.end()) return 0;
                const auto length = constants.find(array->second.second);
                return length != constants.end() && length->second > 0u &&
                       length->second < 0x7fffffffu
                    ? static_cast<GLint>(length->second) : 0;
            };
            for (const auto& variable : uniformVariables) {
                const auto pointee = pointers.find(variable.second);
                if (pointee == pointers.end()) continue;
                const auto variableName = names.find(variable.first);
                if (variableName != names.end() && variableName->second == name) {
                    if (const GLint length = lengthOf(pointee->second)) return length;
                }
                const auto members = structs.find(pointee->second);
                if (members == structs.end()) continue;
                for (std::uint32_t m = 0; m < members->second.size(); ++m) {
                    const auto memberName = memberNames.find(
                        (static_cast<std::uint64_t>(pointee->second) << 32) | m);
                    if (memberName != memberNames.end() && memberName->second == name) {
                        if (const GLint length = lengthOf(members->second[m])) return length;
                    }
                }
            }
            return 0;
        };
        for (auto& declaration : object->declaredUniforms) {
            if (!declaration.isArray || declaration.arraySize > 0) continue;
            const GLint length = moduleUniformArrayLength(declaration.name);
            if (length <= 0) continue;
            declaration.arraySize = length;
            if (!declaration.arrayDimensions.empty() && declaration.arrayDimensions[0] <= 0) {
                declaration.arrayDimensions[0] = length;
            }
        }
    }
    // Push a positive compile-stage record. mslPreview is intentionally
    // empty here — MSL transpilation runs at link time, not compile time —
    // but the presence of the record (with success=true and a stable
    // sourceHash) is enough for BAR-side observation to confirm the compat
    // rewriter / glslang pipeline ran end-to-end on this shader.
    Runtime::shared().recordShaderTranslation({
        shaderTag, "compile", sourceHash, "", "", "", "", true
    });
    return true;
}

// ---------------------------------------------------------------------------
// ARB_shading_language_include
// ---------------------------------------------------------------------------
#ifndef GL_SHADER_INCLUDE_ARB
#define GL_SHADER_INCLUDE_ARB 0x8DAE
#endif
#ifndef GL_NAMED_STRING_LENGTH_ARB
#define GL_NAMED_STRING_LENGTH_ARB 0x8DE9
#endif
#ifndef GL_NAMED_STRING_TYPE_ARB
#define GL_NAMED_STRING_TYPE_ARB 0x8DEA
#endif

namespace {

std::string namedStringArgument(const GLchar* text, GLint length) {
    const char* chars = reinterpret_cast<const char*>(text);
    return length < 0 ? std::string(chars) : std::string(chars, static_cast<std::size_t>(length));
}

// "A path is invalid if: <path> contains any characters not listed in
// Section 3.1 "Character Set", or the double quote character, or angled
// brackets, or any white space characters other than the space character;
// <path> has consecutive forward slashes; <path> ends with a forward slash;
// or <path> contains no characters." Tree paths are absolute.
bool namedStringPathIsValid(const std::string& path) {
    if (path.empty() || path.front() != '/' || path.back() == '/') return false;
    if (path.find("//") != std::string::npos) return false;
    static const std::string punctuation = "_./+-*%[](){}^|&~=!:;,? ";
    for (unsigned char c : path) {
        if (std::isalnum(c)) continue;
        if (punctuation.find(static_cast<char>(c)) != std::string::npos) continue;
        return false;
    }
    return true;
}

// The tree location a path names: "/"-separated tokens with "." and ".."
// resolved (the translator's includer canonicalises the same way).
std::string canonicalNamedStringPath(const std::string& path) {
    std::vector<std::string> tokens;
    std::string token;
    auto flush = [&]() {
        if (token.empty() || token == ".") {
        } else if (token == "..") {
            if (!tokens.empty()) tokens.pop_back();
        } else {
            tokens.push_back(token);
        }
        token.clear();
    };
    for (char c : path) {
        if (c == '/') flush(); else token.push_back(c);
    }
    flush();
    std::string out;
    for (const auto& t : tokens) { out.push_back('/'); out += t; }
    return out.empty() ? std::string("/") : out;
}

}  // namespace

void GLContext::namedStringARB(GLenum type, GLint namelen, const GLchar* name,
                               GLint stringlen, const GLchar* string) {
    // The piglit api test expects INVALID_VALUE for a wrong <type>.
    if (type != GL_SHADER_INCLUDE_ARB || name == nullptr || string == nullptr) {
        pushError(GL_INVALID_VALUE);
        return;
    }
    const std::string path = namedStringArgument(name, namelen);
    if (!namedStringPathIsValid(path)) {
        pushError(GL_INVALID_VALUE);
        return;
    }
    impl_->namedStrings[canonicalNamedStringPath(path)] = namedStringArgument(string, stringlen);
}

void GLContext::deleteNamedStringARB(GLint namelen, const GLchar* name) {
    if (name == nullptr) {
        pushError(GL_INVALID_VALUE);
        return;
    }
    const std::string path = namedStringArgument(name, namelen);
    if (!namedStringPathIsValid(path)) {
        pushError(GL_INVALID_VALUE);
        return;
    }
    if (impl_->namedStrings.erase(canonicalNamedStringPath(path)) == 0) {
        pushError(GL_INVALID_OPERATION);
    }
}

bool GLContext::compileShaderIncludeARB(GLuint shader, GLsizei count,
                                        const GLchar* const* path, const GLint* length) {
    if (immediateModeActiveCompat()) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    GLShaderObject* object = impl_->objects->shaders().get(shader);
    if (object == nullptr) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (count < 0 || (count > 0 && path == nullptr)) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    std::vector<std::string> searchPaths;
    searchPaths.reserve(static_cast<std::size_t>(count));
    for (GLsizei i = 0; i < count; ++i) {
        if (path[i] == nullptr) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
        const std::string searchPath = namedStringArgument(path[i], length != nullptr ? length[i] : -1);
        if (!namedStringPathIsValid(searchPath)) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
        searchPaths.push_back(canonicalNamedStringPath(searchPath));
    }
    object->includeSearchPaths = std::move(searchPaths);
    return compileShader(shader, /*clearIncludeSearchPaths=*/false);
}

GLboolean GLContext::isNamedStringARB(GLint namelen, const GLchar* name) const {
    if (name == nullptr) return GL_FALSE;
    const std::string path = namedStringArgument(name, namelen);
    if (!namedStringPathIsValid(path)) return GL_FALSE;
    return impl_->namedStrings.count(canonicalNamedStringPath(path)) != 0 ? GL_TRUE : GL_FALSE;
}

void GLContext::getNamedStringARB(GLint namelen, const GLchar* name, GLsizei bufSize,
                                  GLint* stringlen, GLchar* string) {
    if (name == nullptr || bufSize < 0) {
        pushError(GL_INVALID_VALUE);
        return;
    }
    const std::string path = namedStringArgument(name, namelen);
    if (!namedStringPathIsValid(path)) {
        pushError(GL_INVALID_VALUE);
        return;
    }
    const auto it = impl_->namedStrings.find(canonicalNamedStringPath(path));
    if (it == impl_->namedStrings.end()) {
        pushError(GL_INVALID_OPERATION);
        return;
    }
    const std::size_t available = bufSize > 0 ? static_cast<std::size_t>(bufSize - 1) : 0;
    const std::size_t copied = std::min(available, it->second.size());
    if (string != nullptr && bufSize > 0) {
        std::memcpy(string, it->second.data(), copied);
        string[copied] = 0;
    }
    if (stringlen != nullptr) *stringlen = static_cast<GLint>(copied);
}

void GLContext::getNamedStringivARB(GLint namelen, const GLchar* name, GLenum pname, GLint* params) {
    if (name == nullptr) {
        pushError(GL_INVALID_VALUE);
        return;
    }
    const std::string path = namedStringArgument(name, namelen);
    if (!namedStringPathIsValid(path)) {
        pushError(GL_INVALID_VALUE);
        return;
    }
    const auto it = impl_->namedStrings.find(canonicalNamedStringPath(path));
    if (it == impl_->namedStrings.end()) {
        pushError(GL_INVALID_OPERATION);
        return;
    }
    switch (pname) {
    case GL_NAMED_STRING_LENGTH_ARB:
        // "the length of the named string, including a null terminator"
        if (params != nullptr) *params = static_cast<GLint>(it->second.size() + 1);
        return;
    case GL_NAMED_STRING_TYPE_ARB:
        if (params != nullptr) *params = GL_SHADER_INCLUDE_ARB;
        return;
    default:
        pushError(GL_INVALID_ENUM);
        return;
    }
}
