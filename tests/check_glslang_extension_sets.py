#!/usr/bin/env python3
"""The two extension tables must see each other, mechanically.

1. The generator's glslang-known list is real (>= 200 names, contains a known ARB name).
2. Every `#extension` name AppGL's preamble builder injects is in the exempt list the
   derivation uses -- a name missing here makes glslang refuse AppGL's own preamble on
   every shader, so this check has both arms: the lists must be EQUAL as sets.
3. The preamble is built in exactly one place: one literal of the fragment sample directive.
6. ES-profile sources get none of the desktop preamble directives, only the #define of each name of
   reading the framebuffer the extension list holds, and the setters give them only the names of that
   one list the extension list does not hold (glslang's table answers for the rest); every front-end
   shader compiled under the relaxed rules gets the sets.
5. The implemented-but-unadvertised list (user directives honoured until advertised) names only
   extensions glslang registers and none the preamble already injects.
4. The compat rewriter still strips GL_ARB_cull_distance and bumps the version: glslang declares
   gl_CullDistance only from 4.50, and the extension is exempt from refusal anyway.
"""
from __future__ import annotations
import importlib.util
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GEN = ROOT / "tools" / "gen_from_registry" / "generate_from_registry.py"
ST = ROOT / "src" / "shader" / "ShaderTranslator.cpp"
CSR = ROOT / "src" / "shader" / "CompatShaderRewrite.cpp"

def load_generator():
    spec = importlib.util.spec_from_file_location("appgl_registry_generator", GEN)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module

def report(name: str, passed: bool, detail: str = "") -> bool:
    print(f"{'PASS' if passed else 'FAIL'}\t{name}" + (f"\tdetail={detail}" if detail else ""))
    return passed

def main() -> int:
    ok = True
    gen = load_generator()
    header = gen.generate_glslang_known_extensions_header()
    names = re.findall(r'^\s+"(GL_\w+)",$', header, re.M)
    ok &= report("known-list-nonvacuous", len(names) >= 200 and "GL_ARB_gpu_shader_int64" in names, f"{len(names)} names")

    src = ST.read_text()
    m = re.search(r'appglPreambleInjectedExtensions\(\)\s*\{.*?static const std::vector<std::string> names = \{(.*?)\};', src, re.S)
    exempt = set(re.findall(r'"(GL_\w+)"', m.group(1))) if m else set()
    body = re.search(r'std::string appglGlslangPreamble\(.*?\n\}\n', src, re.S)
    injected = set(re.findall(r'#extension (GL_\w+) : enable', body.group(0))) if body else set()
    ok &= report("exempt-equals-injected", bool(exempt) and exempt == injected,
                 f"exempt-only={sorted(exempt - injected)} injected-only={sorted(injected - exempt)}")
    m2 = re.search(r'appglImplementedUnadvertisedExtensions\(\)\s*\{.*?static const std::vector<std::string> names = \{(.*?)\};', src, re.S)
    lenient = set(re.findall(r'"(GL_\w+)"', m2.group(1))) if m2 else set()
    ok &= report("implemented-unadvertised-known-and-distinct", bool(lenient) and lenient <= set(names) and not (lenient & exempt),
                 f"lenient={len(lenient)} unknown-to-glslang={sorted(lenient - set(names))} also-injected={sorted(lenient & exempt)}")
    # The known-without-macro lists (the second for names defined from a declared version on) must name
    # extensions glslang registers whose macro its desktop preamble does NOT define; the positive control
    # proves the preamble parse sees the macros it does.
    # A define made only under `if (spvVersion.spv == 0)` is absent when SPIR-V is generated, which the
    # runtime always does, so it does not count as defined (GL_ARB_bindless_texture).
    m3 = re.search(r'appglGlslangKnownWithoutMacro\(\)\s*\{.*?static const std::vector<std::string> names = \{(.*?)\};', src, re.S)
    gap = set(re.findall(r'"(GL_\w+)"', m3.group(1))) if m3 else set()
    m4 = re.search(r'appglGlslangKnownWithoutMacroFromVersion\(\)\s*\{.*?static const std::vector<AppGLMacroFromVersion> names = \{(.*?)\};', src, re.S)
    gap_from_version = set(re.findall(r'\{"(GL_\w+)", \d+\}', m4.group(1))) if m4 else set()
    gap |= gap_from_version
    versions_cpp = (ROOT / "third_party" / "glslang" / "glslang" / "MachineIndependent" / "Versions.cpp").read_text()
    desktop = versions_cpp[versions_cpp.find("} else { // !isEsProfile()"):]
    desktop = desktop[:desktop.find("if (spvVersion.vulkan")] if "if (spvVersion.vulkan" in desktop else desktop
    non_spirv_only = r'if \(spvVersion\.spv == 0\) \{.*?\}'
    non_spirv_macros = set(re.findall(r'#define (GL_\w+) 1', "".join(re.findall(non_spirv_only, desktop, re.S))))
    preamble_macros = set(re.findall(r'#define (GL_\w+) 1', re.sub(non_spirv_only, "", desktop, flags=re.S)))
    ok &= report("known-without-macro-list-correct",
                 bool(gap) and gap <= set(names) and not (gap & preamble_macros) and "GL_ARB_shader_atomic_counters" in preamble_macros,
                 f"gap={sorted(gap)} from-version={sorted(gap_from_version)} unknown-to-glslang={sorted(gap - set(names))} already-defined={sorted(gap & preamble_macros)} preamble-macros={len(preamble_macros)} non-spirv-only={sorted(non_spirv_macros)}")
    # The ES branch of the preamble is the framebuffer-fetch builder alone, which writes only #define
    # lines; it and the ES setter's list iterate the one list of names.
    es_builder = re.search(r'const std::string& appglEsPreambleDirectives\(\)\s*\{(.*?)\n\}\n', src, re.S)
    es_directives = re.findall(r'"#(\w+) ', es_builder.group(1)) if es_builder else []
    bypass_preamble = ("appglSourceIsEsProfile(source)\n        ? appglEsPreambleDirectives()" in src
                       and es_directives == ["define"]
                       and src.count("for (const char* name : kEsFramebufferFetchExtensions)") == 2)
    # The ES branch of the setters sets only appglEsUnadvertisedExtensions() and returns before the
    # desktop sets; the call sites are the front-end shaders compiled under the relaxed rules.
    setter = re.search(r'void appglApplyExtensionSets\(.*?\n\}\n', src, re.S)
    es_branch = re.search(r'if \(appglSourceIsEsProfile\(source\)\) \{(.*?)\n    \}', setter.group(0), re.S) if setter else None
    es_code = re.sub(r'//[^\n]*', "", es_branch.group(1)).split() if es_branch else []
    bypass_setters = es_code == ["shader.setAppGLUnadvertisedExtensions(appglEsUnadvertisedExtensions());", "return;"]
    call_sites = src.count("appglApplyExtensionSets(") - 1
    relaxed_shaders = src.count("setEnvInputVulkanRulesRelaxed()")
    ok &= report("es-profile-answered-by-glslang", bypass_preamble and bypass_setters and call_sites > 0 and call_sites == relaxed_shaders,
                 f"preamble bypass {bypass_preamble} (ES directives {es_directives}), setter bypass {bypass_setters}, call sites {call_sites}, relaxed front-end shaders {relaxed_shaders}")
    ok &= report("single-preamble-builder", src.count("#extension GL_ARB_sample_shading : enable") == 1,
                 f"literal count {src.count('#extension GL_ARB_sample_shading : enable')}")
    # glslang declares gl_CullDistance only from GLSL 4.50, so a shader that requires the
    # extension below that compiles only through the rewriter's strip-and-bump; the strip
    # stays until the fork gates the built-in on the extension (32 CTS cull_distance cases).
    ok &= report("cull-distance-strip-kept", '"GL_ARB_cull_distance",' in CSR.read_text())
    return 0 if ok else 1

if __name__ == "__main__":
    sys.exit(main())
