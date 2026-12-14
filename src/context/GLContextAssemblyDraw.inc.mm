// This file is textually included by GLContext.mm. Do not compile it directly.
// The draw route of ARB_vertex_program and ARB_fragment_program. With a
// program mode enabled, no GLSL program in use and no program pipeline bound,
// a drawing command runs the bound programs: each is lowered to GLSL when its
// string loads (GLContextAssemblyPrograms.inc.mm), and the draw links the two
// stages into one GLSL program of the context's program table, at a name of
// the implementation's own range, and draws it as the current program for
// the length of the command. A stage whose mode is disabled is the
// fixed-function stage, written here as GLSL from the current fixed-function
// state. The program's parameters (environment, local, state and constant
// array elements) are computed on the CPU and loaded into the stage's
// parameter array before each command.

namespace {

// BEGIN the stage texts

using namespace assembly_tokens;

// Fixed-function tokens the core header does not carry.
constexpr GLenum kFfLighting = 0x0B50;
constexpr GLenum kFfLight0 = 0x4000;
constexpr GLenum kFfColorMaterial = 0x0B57;
constexpr GLenum kFfNormalize = 0x0BA1;
constexpr GLenum kFfRescaleNormal = 0x803A;
constexpr GLenum kFfFog = 0x0B60;
constexpr GLenum kFfColorSum = 0x8458;
constexpr GLenum kFfTextureGenS = 0x0C60;
constexpr GLenum kFfEyeLinear = 0x2400;
constexpr GLenum kFfObjectLinear = 0x2401;
constexpr GLenum kFfSphereMap = 0x2402;
constexpr GLenum kFfNormalMap = 0x8511;
constexpr GLenum kFfReflectionMap = 0x8512;
constexpr GLenum kFfExp = 0x0800;
constexpr GLenum kFfExp2 = 0x0801;
constexpr GLenum kFfFogCoordinate = 0x8451;      // FOG_COORD (FOG_COORD_SRC)
constexpr GLenum kFfEyePlane = 0x2502;           // EYE_PLANE (FOG_DISTANCE_MODE_NV)
constexpr GLenum kFfEyeRadial = 0x855B;          // EYE_RADIAL_NV
constexpr GLenum kFfAmbient = 0x1200;
constexpr GLenum kFfDiffuse = 0x1201;
constexpr GLenum kFfSpecular = 0x1202;
constexpr GLenum kFfEmission = 0x1600;
constexpr GLenum kFfAmbientAndDiffuse = 0x1602;
constexpr GLenum kFfClipPlane0 = 0x3000;

// The names of the draw route's programs start at kAssemblyInternalNameBase
// (AssemblyProgramObjects.h).
constexpr std::size_t kAssemblyDrawPairLimit = 64;

// The vertex stage of a vertex program: the lowered text with its main
// renamed and a main that runs it. A program that reads no position still
// takes its vertices from the vertex array (or generic array zero), which
// the draw feeds to gl_Vertex: the never-taken branch keeps that input in
// the stage's interface. A position-invariant program is clipped by the
// enabled client clip planes as fixed-function processing would be (the
// vertex program text, section 2.11); the planes are disabled for any
// other program, whose stage writes no clip vertex.
std::string assemblyVertexStageText(const AssemblyProgramObject& vp, bool clipVertex,
                                    const std::string& lowered) {
    std::string text = lowered;
    const std::string mainLine = "void main()";
    const std::size_t at = text.find(mainLine);
    if (at == std::string::npos || text.find(mainLine, at + 1) != std::string::npos) {
        return std::string();
    }
    text.replace(at, mainLine.size(), "void appgl_asm_vertex_main()");
    const std::uint64_t read = vp.program.attributesRead;
    const bool readsPosition =
        (read & (std::uint64_t{1} << assembly::kVertexPosition)) != 0 ||
        (read & (std::uint64_t{1} << assembly::kGenericAttributeBase)) != 0;
    text += "\n";
    if (!readsPosition) {
        text += "uniform int appgl_asm_keep_vertex;\n";
    }
    text += "void main()\n{\n    appgl_asm_vertex_main();\n";
    if (clipVertex && vp.program.positionInvariant) {
        text += "    gl_ClipVertex = gl_ModelViewMatrix * gl_Vertex;\n";
    }
    if (!readsPosition) {
        text += "    if (appgl_asm_keep_vertex != 0) {\n        gl_Position = gl_Vertex;\n    }\n";
    }
    text += "}\n";
    return text;
}

// The fixed-function stages written as GLSL: pure functions of the state
// handed in (the members below gather it from the context).
struct AssemblyFixedVertexState {
    bool clip = false;              // a client clip plane is enabled
    bool lighting = false;
    bool normalize = false;
    bool rescale = false;
    bool colorMaterial = false;
    GLenum colorMaterialMode = 0;
    GLenum colorMaterialFace = 0;
    bool twoSide = false;
    bool localViewer = false;       // LIGHT_MODEL_LOCAL_VIEWER
    unsigned int lightMask = 0;     // bit i: LIGHTi enabled
    std::array<unsigned int, 8> texGenMask{};  // per unit, bit c: TEXTURE_GEN_S + c enabled
    std::array<std::array<GLenum, 4>, 8> texGenMode{};
    std::uint64_t attributesRead = 0;          // the fragment program's attributes
    GLenum fogCoordSource = 0;                 // FOG_COORD_SRC
    GLenum fogDistanceMode = 0;                // FOG_DISTANCE_MODE_NV
};

struct AssemblyFixedFragmentState {
    bool colorSum = false;
    bool fog = false;
    GLenum fogMode = 0;
};

// The fixed-function vertex stage for a fragment program drawn without a
// vertex program: the transform, the colours (lit when lighting is enabled),
// the texture coordinates the fragment program reads with their generation
// and texture matrices, the fog coordinate (the eye-space depth) and the
// clip vertex. The key names every state the text depends on.
std::string assemblyFixedVertexGlsl(const AssemblyFixedVertexState& s, std::string& key) {
    std::string body;
    std::string declarations;
    key = "ffv";
    body += "    vec4 eye = gl_ModelViewMatrix * gl_Vertex;\n";
    body += "    gl_Position = ftransform();\n";
    if (s.clip) {
        body += "    gl_ClipVertex = eye;\n";
        key += ":clip";
    }
    const bool lighting = s.lighting;
    const bool normalize = s.normalize;
    const bool rescale = s.rescale;
    const std::uint64_t read = s.attributesRead;
    bool needNormal = lighting;
    for (int unit = 0; unit < 8; ++unit) {
        if ((read & (std::uint64_t{1} << (assembly::kFragmentTexCoordBase + unit))) == 0) {
            continue;
        }
        for (GLenum c = 0; c < 4; ++c) {
            if ((s.texGenMask[static_cast<std::size_t>(unit)] & (1u << c)) != 0) {
                const GLenum mode = s.texGenMode[static_cast<std::size_t>(unit)][c];
                needNormal = needNormal || mode == kFfSphereMap || mode == kFfNormalMap ||
                             mode == kFfReflectionMap;
            }
        }
    }
    if (needNormal) {
        body += "    vec3 n = gl_NormalMatrix * gl_Normal;\n";
        if (normalize) {
            body += "    n = normalize(n);\n";
        } else if (rescale) {
            body += "    n = n * gl_NormalScale;\n";
        }
        key += normalize ? ":nn" : (rescale ? ":nr" : ":n");
    }
    if (!lighting) {
        body += "    gl_FrontColor = gl_Color;\n    gl_BackColor = gl_Color;\n";
        body += "    gl_FrontSecondaryColor = gl_SecondaryColor;\n";
        body += "    gl_BackSecondaryColor = gl_SecondaryColor;\n";
    } else {
        // The lighting equation of the compatibility profile (section 12.2.1
        // of the GL 4.6 compatibility text) per enabled light, its half
        // vector h_i (equation 12.3) taken towards the eye at (0, 0, 0) in
        // eye coordinates with a local viewer and towards (0, 0, 1)
        // otherwise; the colour material's tracked property is the current
        // colour.
        const bool colorMaterial = s.colorMaterial;
        const GLenum cmMode = s.colorMaterialMode;
        const GLenum cmFace = s.colorMaterialFace;
        const bool twoSide = s.twoSide;
        const char* const toEye = s.localViewer
            ? "normalize(-eye.xyz / eye.w)"
            : "vec3(0.0, 0.0, 1.0)";
        key += ":lit";
        key += twoSide ? ":2s" : ":1s";
        if (s.localViewer) {
            key += ":lv";
        }
        if (colorMaterial) {
            key += ":cm" + std::to_string(cmMode) + "." + std::to_string(cmFace);
        }
        auto faceText = [&](bool back) {
            const char* mat = back ? "gl_BackMaterial" : "gl_FrontMaterial";
            const char* prod = back ? "gl_BackLightProduct" : "gl_FrontLightProduct";
            const bool tracks = colorMaterial &&
                (cmFace == GL_FRONT_AND_BACK || cmFace == (back ? GL_BACK : GL_FRONT));
            auto tracked = [&](GLenum property) {
                return tracks && (cmMode == property ||
                                  (cmMode == kFfAmbientAndDiffuse &&
                                   (property == kFfAmbient || property == kFfDiffuse)));
            };
            const std::string ambientMaterial = tracked(kFfAmbient) ? "gl_Color" : std::string(mat) + ".ambient";
            const std::string diffuseMaterial = tracked(kFfDiffuse) ? "gl_Color" : std::string(mat) + ".diffuse";
            const std::string specularMaterial = tracked(kFfSpecular) ? "gl_Color" : std::string(mat) + ".specular";
            const std::string emissionMaterial = tracked(kFfEmission) ? "gl_Color" : std::string(mat) + ".emission";
            const bool productsHold = !tracked(kFfAmbient) && !tracked(kFfDiffuse) && !tracked(kFfSpecular);
            const char* sign = back ? "-" : "";
            std::string t;
            t += "    {\n";
            t += "        vec3 nf = " + std::string(sign) + "n;\n";
            t += "        vec4 c = vec4(" + emissionMaterial + ".rgb + " + ambientMaterial +
                 ".rgb * gl_LightModel.ambient.rgb, " + diffuseMaterial + ".a);\n";
            for (int light = 0; light < 8; ++light) {
                if ((s.lightMask & (1u << light)) == 0) {
                    continue;
                }
                const std::string L = "gl_LightSource[" + std::to_string(light) + "]";
                const std::string i = std::to_string(light);
                t += "        {\n";
                t += "            vec4 p = " + L + ".position;\n";
                t += "            vec3 l;\n            float att = 1.0;\n";
                t += "            if (p.w != 0.0) {\n";
                t += "                vec3 d = p.xyz / p.w - eye.xyz / eye.w;\n";
                t += "                float dist = length(d);\n";
                t += "                l = d / dist;\n";
                t += "                att = 1.0 / (" + L + ".constantAttenuation + " + L +
                     ".linearAttenuation * dist + " + L + ".quadraticAttenuation * dist * dist);\n";
                t += "            } else {\n                l = normalize(p.xyz);\n            }\n";
                t += "            if (" + L + ".spotCutoff != 180.0) {\n";
                t += "                float sd = dot(-l, normalize(" + L + ".spotDirection));\n";
                t += "                att *= sd >= " + L + ".spotCosCutoff ? pow(max(sd, 0.0), " + L +
                     ".spotExponent) : 0.0;\n";
                t += "            }\n";
                t += "            float nl = max(dot(nf, l), 0.0);\n";
                t += std::string("            vec3 h = normalize(l + ") + toEye + ");\n";
                t += "            float nh = max(dot(nf, h), 0.0);\n";
                t += "            float sp = nl > 0.0 && nh > 0.0 ? pow(nh, " + std::string(mat) + ".shininess) : 0.0;\n";
                if (productsHold) {
                    t += "            c.rgb += att * (" + std::string(prod) + "[" + i + "].ambient.rgb + nl * " +
                         prod + "[" + i + "].diffuse.rgb + sp * " + prod + "[" + i + "].specular.rgb);\n";
                } else {
                    t += "            c.rgb += att * (" + L + ".ambient.rgb * " + ambientMaterial + ".rgb + nl * " +
                         L + ".diffuse.rgb * " + diffuseMaterial + ".rgb + sp * " + L + ".specular.rgb * " +
                         specularMaterial + ".rgb);\n";
                }
                t += "        }\n";
                key += ":l" + i;
            }
            t += std::string("        ") + (back ? "gl_BackColor" : "gl_FrontColor") + " = c;\n";
            t += "    }\n";
            return t;
        };
        body += faceText(false);
        if (twoSide) {
            body += faceText(true);
        } else {
            body += "    gl_BackColor = gl_FrontColor;\n";
        }
        body += "    gl_FrontSecondaryColor = vec4(0.0);\n    gl_BackSecondaryColor = vec4(0.0);\n";
    }
    for (int unit = 0; unit < 8; ++unit) {
        if ((read & (std::uint64_t{1} << (assembly::kFragmentTexCoordBase + unit))) == 0) {
            continue;
        }
        const std::string u = std::to_string(unit);
        body += "    {\n        vec4 tc = gl_MultiTexCoord" + u + ";\n";
        key += ":t" + u;
        static const char* kCoord[4] = {"s", "t", "p", "q"};
        static const char* kPlane[4] = {"S", "T", "R", "Q"};
        for (GLenum c = 0; c < 4; ++c) {
            if ((s.texGenMask[static_cast<std::size_t>(unit)] & (1u << c)) == 0) {
                continue;
            }
            const GLenum mode = s.texGenMode[static_cast<std::size_t>(unit)][c];
            key += std::string(".") + kCoord[c] + std::to_string(mode);
            std::string expr;
            switch (mode) {
                case kFfObjectLinear:
                    expr = std::string("dot(gl_ObjectPlane") + kPlane[c] + "[" + u + "], gl_Vertex)";
                    break;
                case kFfEyeLinear:
                    expr = std::string("dot(gl_EyePlane") + kPlane[c] + "[" + u + "], eye)";
                    break;
                case kFfSphereMap:
                    if (c < 2) {
                        expr = std::string("(r.") + (c == 0 ? "x" : "y") + " / m + 0.5)";
                    }
                    break;
                case kFfReflectionMap:
                    if (c < 3) {
                        expr = std::string("r.") + (c == 0 ? "x" : (c == 1 ? "y" : "z"));
                    }
                    break;
                case kFfNormalMap:
                    if (c < 3) {
                        expr = std::string("ne.") + (c == 0 ? "x" : (c == 1 ? "y" : "z"));
                    }
                    break;
                default:
                    break;
            }
            if (expr.empty()) {
                continue;
            }
            if (mode == kFfSphereMap || mode == kFfReflectionMap || mode == kFfNormalMap) {
                if (body.find("        vec3 ne = normalize(n);\n", body.rfind("vec4 tc")) == std::string::npos) {
                    body += "        vec3 ne = normalize(n);\n";
                    body += "        vec3 r = reflect(normalize(eye.xyz), ne);\n";
                    body += "        float m = 2.0 * sqrt(r.x * r.x + r.y * r.y + (r.z + 1.0) * (r.z + 1.0));\n";
                }
            }
            body += std::string("        tc.") + kCoord[c] + " = " + expr + ";\n";
        }
        body += "        gl_TexCoord[" + u + "] = gl_TextureMatrix[" + u + "] * tc;\n    }\n";
    }
    // GL 4.6 compatibility section 16.4: the fog coordinate c is the vertex's
    // fog coordinate when FOG_COORD_SRC is FOG_COORD, else its distance from
    // the eye, which NV_fog_distance's FOG_DISTANCE_MODE_NV computes as the
    // Euclidean distance (EYE_RADIAL_NV), the signed distance from the eye
    // plane ze (EYE_PLANE) or its absolute value (EYE_PLANE_ABSOLUTE_NV, the
    // initial mode).
    if (s.fogCoordSource == kFfFogCoordinate) {
        body += "    gl_FogFragCoord = gl_FogCoord;\n";
        key += ":fc";
    } else if (s.fogDistanceMode == kFfEyeRadial) {
        body += "    gl_FogFragCoord = length(eye.xyz);\n";
        key += ":fr";
    } else if (s.fogDistanceMode == kFfEyePlane) {
        body += "    gl_FogFragCoord = eye.z;\n";
        key += ":fp";
    } else {
        body += "    gl_FogFragCoord = abs(eye.z);\n";
    }
    return "#version 120\n" + declarations + "void main()\n{\n" + body + "}\n";
}

// The fixed-function fragment stage for a vertex program drawn without a
// fragment program: the primary colour, the colour sum and fog. While the
// fragment colour clamp is in effect (the clamp uniform nonzero) the colour
// sum's result is clamped (GL 4.6 compatibility section 16.3), and the colour,
// the fog colour and the fog's result are clamped (section 16.4).
std::string assemblyFixedFragmentGlsl(const AssemblyFixedFragmentState& s, std::string& key) {
    const std::string clampOn = std::string("(") + assembly::kColorClampUniform + " != 0)";
    std::string body = "    vec4 c = gl_Color;\n";
    key = "fff";
    if (s.colorSum) {
        body += "    c.rgb += gl_SecondaryColor.rgb;\n";
        key += ":sum";
    }
    body += "    if " + clampOn + " {\n        c = clamp(c, 0.0, 1.0);\n    }\n";
    if (s.fog) {
        key += ":fog" + std::to_string(s.fogMode);
        body += "    float z = gl_FogFragCoord;\n";
        if (s.fogMode == kFfExp) {
            body += "    float f = exp(-gl_Fog.density * z);\n";
        } else if (s.fogMode == kFfExp2) {
            body += "    float f = exp(-(gl_Fog.density * z) * (gl_Fog.density * z));\n";
        } else {
            body += "    float f = (gl_Fog.end - z) * gl_Fog.scale;\n";
        }
        body += "    vec3 fogColor = " + clampOn + " ? clamp(gl_Fog.color.rgb, 0.0, 1.0) : gl_Fog.color.rgb;\n";
        body += "    c.rgb = mix(fogColor, c.rgb, clamp(f, 0.0, 1.0));\n";
        body += "    if " + clampOn + " {\n        c = clamp(c, 0.0, 1.0);\n    }\n";
    }
    return "#version 120\nuniform int " + std::string(assembly::kColorClampUniform) + ";\nvoid main()\n{\n" + body +
           "    gl_FragColor = c;\n}\n";
}
// END the stage texts

std::array<float, 4> assemblyMatrixRow(const Matrix4& m, int row) {
    // Column-major storage: element (row, column) at column * 4 + row.
    return {m.m[static_cast<std::size_t>(0 * 4 + row)], m.m[static_cast<std::size_t>(1 * 4 + row)],
            m.m[static_cast<std::size_t>(2 * 4 + row)], m.m[static_cast<std::size_t>(3 * 4 + row)]};
}

Matrix4 assemblyTranspose(const Matrix4& m) {
    Matrix4 t;
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            t.m[static_cast<std::size_t>(row * 4 + column)] = m.m[static_cast<std::size_t>(column * 4 + row)];
        }
    }
    return t;
}

// The fragment program shadow text (its section 3.11.6, the texture
// instruction set) leaves the result of a lookup through a SHADOW1D, SHADOW2D
// or SHADOWRECT target undefined when the texture object's internal format
// is not DEPTH_COMPONENT. Such a lookup returns what the plain target
// returns, the filtered texel without a comparison, as other
// implementations of the extension do. The units of the program's shadow
// targets whose bound texture holds an image of another format, bit n for
// unit n; a unit without a texture or an image keeps the shadow lookup (an
// incomplete texture reads (0, 0, 0, 1) through either target). Read at
// every draw: the bound textures and their formats are the draw's.
std::uint64_t assemblyPlainShadowUnits(const assembly::Program& program, const GLStateTracker& state,
                                       GLObjectStore& objects) {
    std::uint64_t units = 0;
    for (const assembly::TextureUse& use : program.textures) {
        GLenum target = 0;
        switch (use.target) {
            case assembly::TextureTarget::Shadow1D: target = GL_TEXTURE_1D; break;
            case assembly::TextureTarget::Shadow2D: target = GL_TEXTURE_2D; break;
            case assembly::TextureTarget::ShadowRect: target = GL_TEXTURE_RECTANGLE; break;
            default: break;
        }
        if (target == 0 || use.unit < 0 || use.unit >= 64) {
            continue;
        }
        const GLuint name = state.boundTextureOnUnit(static_cast<GLuint>(use.unit), target);
        const GLTextureObject* texture = name != 0 ? objects.textures().get(name) : nullptr;
        if (texture != nullptr && texture->desc.internalFormat != 0 &&
            !isDepthFormat(texture->desc.internalFormat)) {
            units |= std::uint64_t{1} << use.unit;
        }
    }
    return units;
}

// A program's lowered text for a draw: the text its string loaded with, or,
// for units that read a texture without a depth format through a shadow
// target, the program lowered again with those units as plain targets.
std::string assemblyLoweredText(const AssemblyProgramObject& object, std::uint64_t plainShadowUnits) {
    if (plainShadowUnits == 0) {
        return object.lowered.glsl;
    }
    assembly::LowerOptions options;
    options.plainShadowUnits = plainShadowUnits;
    const assembly::LoweredProgram lowered = assembly::lowerToGlsl(object.program, options);
    return lowered.ok ? lowered.glsl : object.lowered.glsl;
}

}  // namespace

std::string GLContext::assemblyFixedFunctionVertexText(std::uint64_t attributesRead, std::string& key) {
    GLStateTracker& st = *impl_->state;
    AssemblyFixedVertexState s;
    for (GLenum plane = 0; plane < 8; ++plane) {
        s.clip = s.clip || st.isEnabled(kFfClipPlane0 + plane);
    }
    s.lighting = st.isEnabled(kFfLighting);
    s.normalize = st.isEnabled(kFfNormalize);
    s.rescale = st.isEnabled(kFfRescaleNormal);
    s.colorMaterial = st.isEnabled(kFfColorMaterial);
    s.colorMaterialMode = impl_->material.colorMaterialMode;
    s.colorMaterialFace = impl_->material.colorMaterialFace;
    s.twoSide = impl_->lighting.twoSide;
    s.localViewer = impl_->lighting.localViewer;
    for (unsigned int light = 0; light < 8; ++light) {
        if (st.isEnabled(kFfLight0 + light)) {
            s.lightMask |= 1u << light;
        }
    }
    for (std::size_t unit = 0; unit < 8; ++unit) {
        for (GLenum c = 0; c < 4; ++c) {
            if (st.isTextureEnableIndexed(kFfTextureGenS + c, static_cast<GLuint>(unit))) {
                s.texGenMask[unit] |= 1u << c;
            }
            s.texGenMode[unit][c] = impl_->texGenUnits[unit][c].mode;
        }
    }
    s.attributesRead = attributesRead;
    s.fogCoordSource = impl_->fog.coordSource;
    s.fogDistanceMode = impl_->fog.distanceMode;
    return assemblyFixedVertexGlsl(s, key);
}

// Texturing is not part of the fixed-function fragment stage written for a
// vertex program: an enabled texture target draws untextured (a note on
// stderr names the first such draw).
std::string GLContext::assemblyFixedFunctionFragmentText(std::string& key) {
    GLStateTracker& st = *impl_->state;
    AssemblyFixedFragmentState s;
    s.colorSum = st.isEnabled(kFfColorSum);
    s.fog = st.isEnabled(kFfFog);
    s.fogMode = impl_->fog.mode;
    if (!impl_->assemblyTextureNoteGiven) {
        static const GLenum kTargets[] = {GL_TEXTURE_1D, GL_TEXTURE_2D, GL_TEXTURE_3D,
                                          GL_TEXTURE_CUBE_MAP, GL_TEXTURE_RECTANGLE};
        for (GLuint unit = 0; unit < 8 && !impl_->assemblyTextureNoteGiven; ++unit) {
            for (GLenum target : kTargets) {
                if (st.isTextureEnableIndexed(target, unit)) {
                    std::fprintf(stderr,
                                 "[APPGL assembly-fixed-function] a vertex program is drawn with the "
                                 "fixed-function fragment stage and texture unit %u enabled: the "
                                 "stage does not texture\n", unit);
                    impl_->assemblyTextureNoteGiven = true;
                    break;
                }
            }
        }
    }
    return assemblyFixedFragmentGlsl(s, key);
}

// The four values a state binding of the program texts names (the binding
// tables of section 2.14.3.2 of the vertex program text and 3.11.3.2 of the
// fragment program text), from the context's state when the draw is made.
std::array<float, 4> GLContext::evaluateAssemblyState(const assembly::StateBinding& b) {
    using assembly::StateItem;
    const auto& material = b.face == 0 ? impl_->material.front : impl_->material.back;
    const std::size_t lightIndex = static_cast<std::size_t>(std::clamp(b.index, 0, 7));
    const auto& light = impl_->lighting.lights[lightIndex];
    auto v4 = [](const float* v) { return std::array<float, 4>{v[0], v[1], v[2], v[3]}; };
    switch (b.item) {
        case StateItem::MaterialAmbient: return v4(material.ambient);
        case StateItem::MaterialDiffuse: return v4(material.diffuse);
        case StateItem::MaterialSpecular: return v4(material.specular);
        case StateItem::MaterialEmission: return v4(material.emission);
        case StateItem::MaterialShininess: return {material.shininess, 0.0f, 0.0f, 1.0f};
        case StateItem::LightAmbient: return v4(light.ambient);
        case StateItem::LightDiffuse: return v4(light.diffuse);
        case StateItem::LightSpecular: return v4(light.specular);
        case StateItem::LightPosition: return v4(light.position);
        case StateItem::LightAttenuation:
            return {light.constantAttenuation, light.linearAttenuation, light.quadraticAttenuation,
                    light.spotExponent};
        case StateItem::LightSpotDirection:
            return {light.spotDirection[0], light.spotDirection[1], light.spotDirection[2],
                    std::cos(light.spotCutoff * 3.14159265358979323846f / 180.0f)};
        case StateItem::LightHalf: {
            // h_inf = || P + (0, 0, 1) ||, P the normalized vector from the eye
            // to the eye-space light position.
            float p[3] = {light.position[0], light.position[1], light.position[2]};
            float len = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
            if (len > 0.0f) {
                p[0] /= len; p[1] /= len; p[2] /= len;
            }
            p[2] += 1.0f;
            len = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
            if (len > 0.0f) {
                p[0] /= len; p[1] /= len; p[2] /= len;
            }
            return {p[0], p[1], p[2], 1.0f};
        }
        case StateItem::LightModelAmbient: return v4(impl_->lighting.modelAmbient);
        case StateItem::LightModelSceneColor: {
            const float* a = impl_->lighting.modelAmbient;
            return {a[0] * material.ambient[0] + material.emission[0],
                    a[1] * material.ambient[1] + material.emission[1],
                    a[2] * material.ambient[2] + material.emission[2], material.diffuse[3]};
        }
        case StateItem::LightProductAmbient:
            return {light.ambient[0] * material.ambient[0], light.ambient[1] * material.ambient[1],
                    light.ambient[2] * material.ambient[2], material.ambient[3]};
        case StateItem::LightProductDiffuse:
            return {light.diffuse[0] * material.diffuse[0], light.diffuse[1] * material.diffuse[1],
                    light.diffuse[2] * material.diffuse[2], material.diffuse[3]};
        case StateItem::LightProductSpecular:
            return {light.specular[0] * material.specular[0], light.specular[1] * material.specular[1],
                    light.specular[2] * material.specular[2], material.specular[3]};
        case StateItem::TexGenEye:
        case StateItem::TexGenObject: {
            const std::size_t unit = static_cast<std::size_t>(std::clamp(b.index, 0, 7));
            const auto& gen = impl_->texGenUnits[unit][std::min<std::size_t>(b.coord, 3)];
            return v4(b.item == StateItem::TexGenEye ? gen.eyePlane : gen.objectPlane);
        }
        case StateItem::FogColor: return v4(impl_->fog.color);
        case StateItem::FogParams: {
            const float range = impl_->fog.end - impl_->fog.start;
            return {impl_->fog.density, impl_->fog.start, impl_->fog.end,
                    range != 0.0f ? 1.0f / range : 0.0f};
        }
        case StateItem::ClipPlane: {
            const auto& plane = impl_->clipPlanes[static_cast<std::size_t>(std::clamp(b.index, 0, 7))];
            return {static_cast<float>(plane[0]), static_cast<float>(plane[1]),
                    static_cast<float>(plane[2]), static_cast<float>(plane[3])};
        }
        case StateItem::PointSize:
            return {impl_->state->rasterState().pointSize, impl_->pointParams.sizeMin,
                    impl_->pointParams.sizeMax, impl_->pointParams.fadeThresholdSize};
        case StateItem::PointAttenuation:
            return {impl_->pointParams.distanceAttenuation[0], impl_->pointParams.distanceAttenuation[1],
                    impl_->pointParams.distanceAttenuation[2], 1.0f};
        case StateItem::TexEnvColor:
            return v4(impl_->texEnvUnits[static_cast<std::size_t>(std::clamp(b.index, 0, 7))].color);
        case StateItem::DepthRange: {
            const GLdouble nearValue = impl_->state->depthRange().nearValue;
            const GLdouble farValue = impl_->state->depthRange().farValue;
            return {static_cast<float>(nearValue), static_cast<float>(farValue),
                    static_cast<float>(farValue - nearValue), 1.0f};
        }
        case StateItem::MatrixRow: {
            const MatrixStateMirror& mirror = impl_->matrixState;
            Matrix4 m = Matrix4::identity();
            switch (b.matrix) {
                case assembly::MatrixName::ModelView: m = mirror.modelView(); break;
                case assembly::MatrixName::Projection: m = mirror.projection(); break;
                case assembly::MatrixName::ModelViewProjection: m = mirror.modelViewProjection(); break;
                case assembly::MatrixName::Texture:
                    m = mirror.textureMatrix(static_cast<unsigned int>(std::max(b.index, 0)));
                    break;
                case assembly::MatrixName::Program:
                    m = mirror.programMatrix(static_cast<unsigned int>(std::max(b.index, 0)));
                    break;
                case assembly::MatrixName::Palette:
                    break;
            }
            switch (b.modifier) {
                case assembly::MatrixModifier::Inverse: m = m.inverse(); break;
                case assembly::MatrixModifier::Transpose: m = assemblyTranspose(m); break;
                case assembly::MatrixModifier::InverseTranspose: m = assemblyTranspose(m.inverse()); break;
                case assembly::MatrixModifier::None: break;
            }
            return assemblyMatrixRow(m, std::clamp<int>(b.coord, 0, 3));
        }
    }
    return {0.0f, 0.0f, 0.0f, 0.0f};
}

GLuint GLContext::allocateAssemblyInternalName() {
    GLuint name = std::max(impl_->assembly.nextInternalName, kAssemblyInternalNameBase);
    while (impl_->objects->shaders().contains(name) || impl_->objects->programs().contains(name)) {
        ++name;
    }
    impl_->assembly.nextInternalName = name + 1;
    return name;
}

void GLContext::releaseAssemblyDrawPair(AssemblyDrawPair& pair) {
    if (pair.program != 0) {
        (void)deleteProgram(pair.program);
    }
    if (pair.vertexShader != 0) {
        (void)deleteShader(pair.vertexShader);
    }
    if (pair.fragmentShader != 0) {
        (void)deleteShader(pair.fragmentShader);
    }
    pair = AssemblyDrawPair{};
}

// The GLSL program of one combination of stages, built on its first draw.
// The internal compile and link are not GL commands of the application: an
// error they record is taken back.
AssemblyDrawPair* GLContext::assemblyDrawPair(const AssemblyProgramObject* vp,
                                              const AssemblyProgramObject* fp,
                                              const atifs::FragmentDraw* ati) {
    AssemblyProgramContextState& assembly = impl_->assembly;
    bool clip = false;
    for (GLenum plane = 0; plane < 8; ++plane) {
        clip = clip || impl_->state->isEnabled(kFfClipPlane0 + plane);
    }
    // The units whose shadow lookups read a texture without a depth format
    // at this draw select a lowering of their own, cached beside the
    // program's own: a program whose shadow units all hold depth textures
    // keeps its key and its text.
    const std::uint64_t vertexPlainShadow =
        vp != nullptr ? assemblyPlainShadowUnits(vp->program, *impl_->state, *impl_->objects) : 0;
    const std::uint64_t fragmentPlainShadow =
        fp != nullptr ? assemblyPlainShadowUnits(fp->program, *impl_->state, *impl_->objects) : 0;
    std::string vertexKey;
    std::string vertexText;
    if (vp != nullptr) {
        vertexKey = "v" + std::to_string(vp->generation) + (clip && vp->program.positionInvariant ? "c" : "");
        if (vertexPlainShadow != 0) {
            vertexKey += "p" + std::to_string(vertexPlainShadow);
        }
    } else {
        // The fixed-function vertex stage writes the texture coordinates the
        // fragment stage reads: a fragment program's attributes, or the sets
        // an ATI_fragment_shader shader routes.
        std::uint64_t attributesRead = 0;
        if (fp != nullptr) {
            attributesRead = fp->program.attributesRead;
        } else if (ati != nullptr && ati->shader != nullptr) {
            const std::uint8_t sets = atifs::coordinateSetsRead(*ati->shader);
            for (int set = 0; set < atifs::kCoordinateSets; ++set) {
                if ((sets & (1u << set)) != 0) {
                    attributesRead |= std::uint64_t{1} << (assembly::kFragmentTexCoordBase + set);
                }
            }
        }
        vertexText = assemblyFixedFunctionVertexText(attributesRead, vertexKey);
    }
    std::string fragmentKey;
    std::string fragmentText;
    if (fp != nullptr) {
        fragmentKey = "f" + std::to_string(fp->generation);
        if (fragmentPlainShadow != 0) {
            fragmentKey += "p" + std::to_string(fragmentPlainShadow);
        }
    } else if (ati != nullptr && ati->shader != nullptr) {
        fragmentKey = atifs::drawKey(*ati);
    } else {
        fragmentText = assemblyFixedFunctionFragmentText(fragmentKey);
    }
    const std::string key = vertexKey + "|" + fragmentKey;
    auto found = assembly.drawPairs.find(key);
    if (found != assembly.drawPairs.end()) {
        found->second.lastUse = ++assembly.drawUseCounter;
        return &found->second;
    }
    if (assembly.drawPairs.size() >= kAssemblyDrawPairLimit) {
        auto oldest = assembly.drawPairs.begin();
        for (auto it = assembly.drawPairs.begin(); it != assembly.drawPairs.end(); ++it) {
            if (it->second.lastUse < oldest->second.lastUse) {
                oldest = it;
            }
        }
        releaseAssemblyDrawPair(oldest->second);
        assembly.drawPairs.erase(oldest);
    }
    if (vp != nullptr) {
        vertexText = assemblyVertexStageText(*vp, clip, assemblyLoweredText(*vp, vertexPlainShadow));
    }
    if (fp != nullptr) {
        fragmentText = assemblyLoweredText(*fp, fragmentPlainShadow);
    } else if (ati != nullptr && ati->shader != nullptr) {
        fragmentText = atifs::fragmentShaderText(*ati);
    }
    AssemblyDrawPair& pair = assembly.drawPairs[key];
    pair.lastUse = ++assembly.drawUseCounter;
    pair.vertexPlainShadowUnits = vertexPlainShadow;
    pair.fragmentPlainShadowUnits = fragmentPlainShadow;
    const bool errorBefore = !impl_->errors.empty();
    if (!vertexText.empty() && !fragmentText.empty()) {
        auto compile = [&](GLenum stage, const std::string& text) -> GLuint {
            const GLuint name = allocateAssemblyInternalName();
            GLShaderObject* shader = impl_->objects->shaders().insertAt(name);
            if (shader == nullptr) {
                return 0;
            }
            shader->stage = stage;
            const GLchar* source = text.c_str();
            (void)shaderSource(name, 1, &source, nullptr);
            (void)compileShader(name);
            return name;
        };
        pair.vertexShader = compile(GL_VERTEX_SHADER, vertexText);
        pair.fragmentShader = compile(GL_FRAGMENT_SHADER, fragmentText);
        pair.program = allocateAssemblyInternalName();
        (void)impl_->objects->programs().insertAt(pair.program);
        (void)attachShader(pair.program, pair.vertexShader);
        (void)attachShader(pair.program, pair.fragmentShader);
        if (vp != nullptr) {
            for (std::size_t i = 0; i < vp->lowered.genericAttributes.size() &&
                                    i < vp->lowered.genericAttributeNames.size(); ++i) {
                (void)bindAttribLocation(pair.program, static_cast<GLuint>(vp->lowered.genericAttributes[i]),
                                         vp->lowered.genericAttributeNames[i].c_str());
            }
        }
        (void)linkProgram(pair.program);
        const GLProgramObject* linked = impl_->objects->programs().get(pair.program);
        pair.built = linked != nullptr && linked->linked;
        if (!pair.built && linked != nullptr) {
            pair.failure = linked->linkLog;
        }
    } else {
        pair.failure = "a stage text could not be formed";
    }
    if (pair.built) {
        auto arrayOf = [&](const std::string& name, GLint& location, GLint& count) {
            location = -1;
            count = 0;
            if (name.empty()) {
                return;
            }
            location = getUniformLocation(pair.program, name.c_str());
            const GLProgramObject* program = impl_->objects->programs().get(pair.program);
            if (location < 0 || program == nullptr) {
                location = -1;
                return;
            }
            for (const auto& uniform : program->uniforms) {
                if (uniform.name == name || uniform.name == name + "[0]") {
                    count = uniform.arraySize;
                    break;
                }
            }
        };
        if (vp != nullptr) {
            arrayOf(vp->lowered.parameterUniform, pair.vertexParameterLocation, pair.vertexParameterCount);
            // A vertex program's texture lookups (NV_vertex_program3) read the
            // texture image unit each names, as a fragment program's do.
            for (const assembly::LoweredSampler& sampler : vp->lowered.samplers) {
                const GLint location = getUniformLocation(pair.program, sampler.uniformName.c_str());
                if (location >= 0) {
                    const GLint unit = sampler.unit;
                    (void)setUniformScalarVectorForProgram(pair.program, location, UniformElementType::Int,
                                                           1, 1, &unit);
                }
            }
        }
        if (fp != nullptr) {
            arrayOf(fp->lowered.parameterUniform, pair.fragmentParameterLocation, pair.fragmentParameterCount);
            for (const assembly::LoweredSampler& sampler : fp->lowered.samplers) {
                const GLint location = getUniformLocation(pair.program, sampler.uniformName.c_str());
                if (location >= 0) {
                    const GLint unit = sampler.unit;
                    (void)setUniformScalarVectorForProgram(pair.program, location, UniformElementType::Int,
                                                           1, 1, &unit);
                }
            }
        }
        // An ATI_fragment_shader shader's constants and the samplers of the
        // units its SampleMapATI instructions read (register n: unit n).
        if (fp == nullptr && ati != nullptr && ati->shader != nullptr) {
            arrayOf(atifs::kConstantUniform, pair.fragmentParameterLocation, pair.fragmentParameterCount);
            const std::uint8_t sampled = atifs::sampledRegisters(*ati->shader);
            for (int reg = 0; reg < atifs::kRegisters; ++reg) {
                if ((sampled & (1u << reg)) == 0 || ati->inputs.targets[static_cast<std::size_t>(reg)] == 0) {
                    continue;
                }
                const GLint location = getUniformLocation(pair.program, atifs::samplerUniform(reg).c_str());
                if (location >= 0) {
                    const GLint unit = reg;
                    (void)setUniformScalarVectorForProgram(pair.program, location, UniformElementType::Int,
                                                           1, 1, &unit);
                }
            }
        }
        // Every fragment stage, a program's, an ATI_fragment_shader shader's
        // and the fixed-function one, declares the colour clamp.
        pair.colorClampLocation = getUniformLocation(pair.program, assembly::kColorClampUniform);
    }
    if (!errorBefore) {
        impl_->errors.clear();
    }
    return &pair;
}

// The parameter array of one stage: every binding with a slot, from the
// environment and local parameters, the state and the constants of arrays.
void GLContext::loadAssemblyParameters(GLuint program, GLint location, GLint count,
                                       const AssemblyProgramObject& object) {
    if (location < 0 || count <= 0) {
        return;
    }
    AssemblyProgramTarget* target = assemblyTarget(object.target);
    if (target == nullptr) {
        return;
    }
    std::vector<float> values(static_cast<std::size_t>(count) * 4u, 0.0f);
    for (const assembly::Parameter& parameter : object.program.parameters) {
        if (parameter.uniformSlot < 0 || parameter.uniformSlot >= count) {
            continue;
        }
        std::array<float, 4> v{0.0f, 0.0f, 0.0f, 0.0f};
        switch (parameter.kind) {
            case assembly::ParameterKind::Constant:
                v = parameter.value;
                break;
            case assembly::ParameterKind::Environment:
                if (parameter.index >= 0 && static_cast<std::size_t>(parameter.index) < target->env.size()) {
                    v = target->env[static_cast<std::size_t>(parameter.index)];
                }
                break;
            case assembly::ParameterKind::Local:
                if (parameter.index >= 0 && static_cast<std::size_t>(parameter.index) < object.locals.size()) {
                    v = object.locals[static_cast<std::size_t>(parameter.index)];
                }
                break;
            case assembly::ParameterKind::State:
                v = evaluateAssemblyState(parameter.state);
                break;
        }
        std::memcpy(&values[static_cast<std::size_t>(parameter.uniformSlot) * 4u], v.data(), sizeof(float) * 4u);
    }
    (void)setUniformScalarVectorForProgram(program, location, UniformElementType::Float, 4, count, values.data());
}

// Either text (section 2.14.4 of the vertex program text, 3.11.4 of the
// fragment program text): with a program mode enabled and the bound program
// object of its target holding no valid program, Begin, RasterPos and every
// command that implicitly calls Begin generate INVALID_OPERATION. A GLSL
// program in use, or a bound program pipeline, overrides the program mode of
// each stage it has a shader for (the mode's value does not change: the
// ARB_vertex_shader and ARB_fragment_shader texts); a mode enabled for a
// stage it has no shader for would run that stage (mixing the two kinds is
// allowed), so its program is still checked. Returns false after recording
// the error. assemblyDraws: a mode is enabled and no GLSL program is in use,
// so the bound programs draw; vp and fp: the objects of the enabled modes.
bool GLContext::checkAssemblyProgramModes(const char* command, const AssemblyProgramObject*& vp,
                                          const AssemblyProgramObject*& fp, bool& assemblyDraws) {
    vp = nullptr;
    fp = nullptr;
    assemblyDraws = false;
    const bool vertexMode = assemblyProgramTargetSupported(kVertexProgram) &&
                            impl_->state->isEnabled(kVertexProgram);
    const bool fragmentMode = assemblyProgramTargetSupported(kFragmentProgram) &&
                              impl_->state->isEnabled(kFragmentProgram);
    if (!vertexMode && !fragmentMode) {
        return true;
    }
    vp = vertexMode ? assemblyBoundObject(kVertexProgram) : nullptr;
    fp = fragmentMode ? assemblyBoundObject(kFragmentProgram) : nullptr;
    bool checkVertex = vertexMode;
    bool checkFragment = fragmentMode;
    const GLuint glslName = impl_->state->currentProgram();
    const GLuint pipelineName = impl_->state->currentProgramPipeline();
    const bool glsl = glslName != 0 || pipelineName != 0;
    if (glsl) {
        bool hasVertex = false;
        bool hasFragment = false;
        if (glslName != 0) {
            if (const GLProgramObject* program = impl_->objects->programs().get(glslName)) {
                for (GLuint shaderName : program->attachedShaders) {
                    const GLShaderObject* shader = impl_->objects->shaders().get(shaderName);
                    hasVertex = hasVertex || (shader != nullptr && shader->stage == GL_VERTEX_SHADER);
                    hasFragment = hasFragment || (shader != nullptr && shader->stage == GL_FRAGMENT_SHADER);
                }
            }
        } else if (const GLProgramPipelineObject* pipeline =
                       impl_->objects->programPipelines().get(pipelineName)) {
            hasVertex = pipeline->vertexProgram != 0;
            hasFragment = pipeline->fragmentProgram != 0;
        }
        checkVertex = vertexMode && !hasVertex;
        checkFragment = fragmentMode && !hasFragment;
    }
    if ((checkVertex && (vp == nullptr || !vp->valid)) || (checkFragment && (fp == nullptr || !fp->valid))) {
        pushError(GL_INVALID_OPERATION, command,
                  glsl ? "a program mode is enabled for a stage the GLSL program does not have, "
                         "and its bound program object holds no valid program"
                       : "a program mode is enabled and its bound program object holds no valid program");
        return false;
    }
    // NV_vertex_program3 section 2.14.4: a texture image unit the vertex
    // program reads with one texture target and the fragment program with
    // another is INVALID_OPERATION at Begin, RasterPos and every command that
    // implicitly calls Begin. A shadow target reads its plain target's
    // texture.
    if (checkVertex && checkFragment && vp != nullptr && fp != nullptr) {
        auto textureTarget = [](assembly::TextureTarget t) {
            switch (t) {
                case assembly::TextureTarget::Shadow1D: return assembly::TextureTarget::Tex1D;
                case assembly::TextureTarget::Shadow2D: return assembly::TextureTarget::Tex2D;
                case assembly::TextureTarget::ShadowRect: return assembly::TextureTarget::Rect;
                default: return t;
            }
        };
        for (const assembly::TextureUse& v : vp->program.textures) {
            for (const assembly::TextureUse& f : fp->program.textures) {
                if (v.unit == f.unit && textureTarget(v.target) != textureTarget(f.target)) {
                    pushError(GL_INVALID_OPERATION, command,
                              "the vertex and fragment programs read one texture image unit with two targets");
                    return false;
                }
            }
        }
    }
    assemblyDraws = !glsl;
    return true;
}

bool GLContext::beginAssemblyDrawScope(const char* command, bool& swapped, bool& outermost) {
    swapped = false;
    outermost = impl_->assembly.drawScopeDepth++ == 0;
    if (!outermost) {
        return true;
    }
    // A display list under construction records the command; the check is
    // made when the list executes it.
    if (displayListCompiling() && !impl_->displayLists.compileAndExecute) {
        return true;
    }
    const AssemblyProgramObject* vp = nullptr;
    const AssemblyProgramObject* fp = nullptr;
    bool assemblyDraws = false;
    if (!checkAssemblyProgramModes(command, vp, fp, assemblyDraws)) {
        return false;
    }
    // ATI_fragment_shader: with FRAGMENT_SHADER_ATI enabled and no fragment
    // program, GLSL program or program pipeline taking the fragment stage,
    // the bound valid shader draws in place of the texture environment
    // (its section 3.8.11), after the vertex program of an enabled vertex
    // program mode or the fixed-function vertex stage.
    atifs::FragmentDraw atiDraw;
    const bool atiDraws = atiFragmentShaderDraw(fp, atiDraw);
    // With a GLSL program in use the draw runs the GLSL program alone: a
    // GLSL stage beside an assembly stage is not drawn as a mix.
    if (!assemblyDraws && !atiDraws) {
        return true;
    }
    AssemblyDrawPair* pair = assemblyDrawPair(vp, fp, atiDraws ? &atiDraw : nullptr);
    if (pair == nullptr || !pair->built) {
        if (pair != nullptr && !pair->refusalReported) {
            pair->refusalReported = true;
            std::fprintf(stderr, "[APPGL assembly-draw-refused] %s: the programs do not link: %s\n",
                         command, pair->failure.c_str());
        }
        return false;
    }
    const bool errorBefore = !impl_->errors.empty();
    if (vp != nullptr) {
        loadAssemblyParameters(pair->program, pair->vertexParameterLocation, pair->vertexParameterCount, *vp);
    }
    if (fp != nullptr) {
        loadAssemblyParameters(pair->program, pair->fragmentParameterLocation, pair->fragmentParameterCount, *fp);
    } else if (atiDraws) {
        loadAtiFragmentShaderConstants(pair->program, pair->fragmentParameterLocation,
                                       pair->fragmentParameterCount, *atiDraw.shader);
    }
    // The fragment colour clamp in effect for this draw: CLAMP_FRAGMENT_COLOR
    // TRUE, or FIXED_ONLY with every enabled colour buffer fixed-point (GL 4.6
    // compatibility section 18.1.1).
    const GLint clampColor = impl_->fragmentColorClampActive() ? 1 : 0;
    if (pair->colorClampLocation >= 0) {
        (void)setUniformScalarVectorForProgram(pair->program, pair->colorClampLocation, UniformElementType::Int, 1, 1,
                                               &clampColor);
    }
    if (!errorBefore) {
        impl_->errors.clear();
    }
    if (std::getenv("APPGL_TRACE_ASSEMBLY_DRAW") != nullptr) {
        std::fprintf(stderr, "[APPGL assembly-draw] %s program=%u vertex=%s fragment=%s clamp=%d "
                     "plain-shadow-units=0x%llx/0x%llx\n", command,
                     pair->program, vp != nullptr ? "program" : "fixed-function",
                     fp != nullptr ? "program" : (atiDraws ? "ati-fragment-shader" : "fixed-function"), clampColor,
                     static_cast<unsigned long long>(pair->vertexPlainShadowUnits),
                     static_cast<unsigned long long>(pair->fragmentPlainShadowUnits));
    }
    // While the stage bindings of GL_EXT_separate_shader_objects decide the
    // draw, the pair is that draw's program in their place.
    if (impl_->state->extDrawBindingsActive()) {
        impl_->state->setExtDrawProgram(pair->program);
    } else {
        impl_->state->useProgram(pair->program);
    }
    swapped = true;
    return true;
}

void GLContext::endAssemblyDrawScope(bool swapped, bool outermost) {
    (void)outermost;
    if (swapped) {
        if (impl_->state->extDrawBindingsActive()) {
            impl_->state->setExtDrawProgram(0);
        } else {
            impl_->state->useProgram(0);
        }
    }
    if (impl_->assembly.drawScopeDepth > 0) {
        --impl_->assembly.drawScopeDepth;
    }
}

GLContext::AssemblyDrawScope::AssemblyDrawScope(GLContext& context, const char* command)
    : context_(context) {
    proceed_ = context_.beginAssemblyDrawScope(command, swapped_, outermost_);
}

GLContext::AssemblyDrawScope::~AssemblyDrawScope() {
    context_.endAssemblyDrawScope(swapped_, outermost_);
}

// RasterPos: the error of either program mode (checkAssemblyProgramModes).
// The raster position itself is the fixed-function one: a vertex program
// does not transform it.
bool GLContext::assemblyRasterPosAllowed() {
    const AssemblyProgramObject* vp = nullptr;
    const AssemblyProgramObject* fp = nullptr;
    bool assemblyDraws = false;
    return checkAssemblyProgramModes("glRasterPos", vp, fp, assemblyDraws);
}

// GL 4.6 compatibility section 14.7: "If a vertex shader is active, this
// vertex shader is executed using the x, y, z, and w coordinates as the
// object coordinates of the vertex": the vertex shader of the GLSL program in
// use, the vertex program of the bound program pipeline, or the program of an
// enabled vertex program mode (through the assembly route's program pair).
// The stage runs once on the CPU interpreter, every other attribute at its
// current value; its clip coordinates are clipped as a point (the view volume
// of section 13.7, and each enabled client clip plane by gl_ClipDistance or
// gl_ClipVertex), projected and taken through the viewport, and its colours,
// texture coordinates of units 0 to 7 become the raster position's associated
// data (an output the stage does not declare keeps the current value). A
// clipped point clears the valid bit and leaves the rest unchanged. Returns
// false when no vertex stage is active or the interpreter cannot run it (a
// line names the stop); the caller then takes the fixed-function path.
bool GLContext::rasterPosThroughVertexStage(float x, float y, float z, float w) {
    GLProgramObject* program = nullptr;
    bool assemblyPair = false;
    const GLuint glslName = impl_->state->currentProgram();
    const GLuint pipelineName = impl_->state->currentProgramPipeline();
    const bool errorBefore = !impl_->errors.empty();
    if (glslName != 0) {
        program = impl_->objects->programs().get(glslName);
    } else if (pipelineName != 0) {
        if (const GLProgramPipelineObject* pipeline =
                impl_->objects->programPipelines().get(pipelineName)) {
            if (pipeline->vertexProgram != 0) {
                program = impl_->objects->programs().get(pipeline->vertexProgram);
            }
        }
    } else {
        const AssemblyProgramObject* vp = nullptr;
        const AssemblyProgramObject* fp = nullptr;
        bool assemblyDraws = false;
        if (!checkAssemblyProgramModes("glRasterPos", vp, fp, assemblyDraws) ||
            !assemblyDraws || vp == nullptr) {
            return false;
        }
        AssemblyDrawPair* pair = assemblyDrawPair(vp, fp);
        if (pair == nullptr || !pair->built) {
            return false;
        }
        loadAssemblyParameters(pair->program, pair->vertexParameterLocation,
                               pair->vertexParameterCount, *vp);
        program = impl_->objects->programs().get(pair->program);
        assemblyPair = true;
    }
    if (!errorBefore) {
        impl_->errors.clear();
    }
    if (program == nullptr || !program->linked || program->vertexSpirv.empty()) {
        return false;
    }
    // A program whose vertex stage the link synthesized for fixed-function
    // processing has no vertex shader of the application's: the
    // fixed-function transformation applies.
    if (!assemblyPair &&
        (program->applicationStageBits() & GL_VERTEX_SHADER_BIT) == 0) {
        return false;
    }
    // The matrices, the colour clamp and the clip planes the stage reads, as
    // the emulated draws push them before their stages run.
    {
        std::uint8_t clipMask = 0;
        for (unsigned int i = 0; i < impl_->clipPlanes.size(); ++i) {
            if (impl_->state->isEnabled(GL_CLIP_PLANE0 + i)) {
                clipMask |= static_cast<std::uint8_t>(1u << i);
            }
        }
        if (pushSynthesizedMatrixUniforms(
                *program, impl_->matrixState,
                impl_->state->isEnabled(GL_VERTEX_PROGRAM_TWO_SIDE),
                impl_->vertexColorClampActive(),
                0, 0, 0, nullptr, nullptr, nullptr, 1.0f, 0.0f, 1.0f,
                &impl_->clipPlanes, clipMask)) {
            program->markUniformsDirty();
        }
    }
    // One vertex: generic attribute 0 and the vertex input take x, y, z and
    // w; every other attribute its current value (sections 10.2 and 14.7).
    GLVertexArrayObject vertexArray;
    impl_->objects->initializeVertexArray(vertexArray);
    const std::size_t slots = std::min<std::size_t>(
        vertexArray.attributes.size(), impl_->kMaxImmediateDoubleAttribs);
    for (std::size_t i = 0; i < slots; ++i) {
        GLVertexAttributeState& attr = vertexArray.attributes[i];
        attr.enabled = false;
        attr.immediateKind = impl_->immediateAttribKinds[i];
        for (int c = 0; c < 4; ++c) {
            attr.immediateDouble[c] = impl_->immediateDoubleAttribs[i][c];
            attr.immediateInt[c] = impl_->immediateIntAttribs[i][c];
            attr.immediateUInt[c] = impl_->immediateUIntAttribs[i][c];
        }
    }
    auto setCurrent = [&](std::size_t location, const float* value) {
        if (location >= vertexArray.attributes.size()) return;
        GLVertexAttributeState& attr = vertexArray.attributes[location];
        attr.enabled = false;
        attr.immediateKind = GLVertexAttributeState::ImmediateKind::Float;
        for (int c = 0; c < 4; ++c) {
            attr.immediateDouble[c] = static_cast<GLdouble>(value[c]);
        }
    };
    const float position[4] = {x, y, z, w};
    setCurrent(0, position);
    const float normal[4] = {impl_->lighting.currentNormal[0],
                             impl_->lighting.currentNormal[1],
                             impl_->lighting.currentNormal[2], 1.0f};
    const float fogCoord[4] = {impl_->fixedFunctionCurrentFogCoord, 0.0f, 0.0f, 1.0f};
    for (const auto& input : program->vertexReflection.vertexInputs) {
        std::string_view name(input.name);
        if (!name.empty() && name.front() == '_') {
            name.remove_prefix(1);
        }
        const std::size_t location = input.sourceLocation;
        if (name == "appgl_Vertex") {
            setCurrent(location, position);
        } else if (name == "appgl_Color") {
            setCurrent(location, impl_->immediate.currentColor);
        } else if (name == "appgl_SecondaryColor") {
            setCurrent(location, impl_->fixedFunctionCurrentSecondaryColor);
        } else if (name == "appgl_Normal") {
            setCurrent(location, normal);
        } else if (name == "appgl_FogCoord") {
            setCurrent(location, fogCoord);
        } else if (name.size() == 20 &&
                   name.substr(0, 19) == "appgl_MultiTexCoord" &&
                   name[19] >= '0' && name[19] <= '7') {
            const std::size_t unit = static_cast<std::size_t>(name[19] - '0');
            setCurrent(location, impl_->fixedFunctionCurrentTexcoords[unit].data());
        }
    }
    const auto sampledTextures = impl_->buildSampledTextureMap(
        program->vertexSpirv, &program->vertexReflection, *program);
    const auto storageImages = impl_->buildStorageImageMap(
        program->vertexSpirv, &program->vertexReflection, *program);
    appgl::RasterPosVertex vertex;
    std::string diagnostic;
    std::uint32_t stopOpcode = 0;
    if (!appgl::runVertexStageForRasterPos(
            *program, vertexArray, *impl_->objects, *impl_->state,
            sampledTextures.empty() ? nullptr : &sampledTextures,
            storageImages.empty() ? nullptr : &storageImages,
            vertex, &diagnostic, &stopOpcode)) {
        appgl::reportInterpreterStop("raster-position", "vertex", stopOpcode,
                                     diagnostic, "fixed-function-transform");
        return false;
    }
    if (!vertex.pendingImageWrites.empty()) {
        std::vector<GLuint> touchedTextures;
        impl_->flushPendingImageWritesForStage(
            vertex.pendingImageWrites, &program->vertexReflection,
            program->vertexSpirv, *program, GL_VERTEX_SHADER, &touchedTextures);
        impl_->markCpuInterpreterImageWrites(touchedTextures);
    }
    // Clipped as a point (section 13.7): the view volume
    // -wc <= xc, yc <= wc and zmin <= zc <= wc, zmin = -wc under the
    // NEGATIVE_ONE_TO_ONE clip depth mode and 0 under ZERO_TO_ONE, then each
    // enabled client clip plane.
    // GL_NV_viewport_swizzle: viewport 0's swizzle comes first.
    float swizzledClip[4] = {vertex.clip[0], vertex.clip[1], vertex.clip[2],
                             vertex.clip[3]};
    impl_->swizzleClipCoordinates(swizzledClip, 0);
    const float* clip = swizzledClip;
    const bool zeroToOne = impl_->state->clipDepthMode() == GL_ZERO_TO_ONE;
    bool culled = clip[3] == 0.0f ||
                  !std::isfinite(clip[0]) || !std::isfinite(clip[1]) ||
                  !std::isfinite(clip[2]) || !std::isfinite(clip[3]);
    for (int k = 0; k < 3 && !culled; ++k) {
        const float low = (k == 2 && zeroToOne) ? 0.0f : -clip[3];
        culled = clip[k] < low || clip[k] > clip[3];
    }
    for (unsigned int i = 0; i < impl_->clipPlanes.size() && !culled; ++i) {
        if (!impl_->state->isEnabled(GL_CLIP_PLANE0 + i)) {
            continue;
        }
        if (i < vertex.clipDistance.size()) {
            culled = vertex.clipDistance[i] < 0.0f;
        } else if (vertex.hasClipVertex) {
            double distance = 0.0;
            for (int c = 0; c < 4; ++c) {
                distance += impl_->clipPlanes[i][static_cast<std::size_t>(c)] *
                            static_cast<double>(vertex.clipVertex[c]);
            }
            culled = distance < 0.0;
        }
    }
    if (culled) {
        impl_->fixedFunctionRasterPositionValid = false;
        return true;
    }
    const float invW = 1.0f / clip[3];
    const float ndcX = clip[0] * invW;
    const float ndcY = clip[1] * invW;
    const float ndcZ = clip[2] * invW;
    const auto& vp = impl_->state->viewport();
    const auto& dr = impl_->state->depthRange();
    const float windowX = static_cast<float>(vp.x) +
        (ndcX + 1.0f) * 0.5f * static_cast<float>(vp.width);
    const float windowY =
        appglClipControlWindowY(impl_->state->clipOrigin(), vp.y, vp.height, ndcY);
    // Section 13.8.1: zw = s zd + b by the clip depth mode.
    const float windowZ =
        static_cast<float>(dr.nearValue) +
        (zeroToOne ? ndcZ : (ndcZ + 1.0f) * 0.5f) *
            static_cast<float>(dr.farValue - dr.nearValue);
    impl_->fixedFunctionRasterX = appglRasterIntegerCoordinate(windowX);
    impl_->fixedFunctionRasterY = appglRasterIntegerCoordinate(windowY);
    impl_->fixedFunctionRasterZ = windowZ;
    impl_->fixedFunctionRasterPosition[0] = windowX;
    impl_->fixedFunctionRasterPosition[1] = windowY;
    impl_->fixedFunctionRasterPosition[2] = windowZ;
    impl_->fixedFunctionRasterPosition[3] = clip[3];
    std::memcpy(impl_->fixedFunctionRasterColor,
                vertex.hasColor ? vertex.color : impl_->immediate.currentColor,
                sizeof(impl_->fixedFunctionRasterColor));
    std::memcpy(impl_->fixedFunctionRasterSecondaryColor,
                vertex.hasSecondaryColor ? vertex.secondaryColor
                                         : impl_->fixedFunctionCurrentSecondaryColor,
                sizeof(impl_->fixedFunctionRasterSecondaryColor));
    for (std::size_t unit = 0; unit < impl_->fixedFunctionRasterTexcoords.size(); ++unit) {
        if (unit < vertex.texCoordUnits) {
            for (int c = 0; c < 4; ++c) {
                impl_->fixedFunctionRasterTexcoords[unit][static_cast<std::size_t>(c)] =
                    vertex.texCoords[unit][c];
            }
        } else {
            impl_->fixedFunctionRasterTexcoords[unit] =
                impl_->fixedFunctionCurrentTexcoords[unit];
        }
    }
    impl_->fixedFunctionRasterPositionValid = true;
    return true;
}
