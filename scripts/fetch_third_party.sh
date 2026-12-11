#!/usr/bin/env bash
#
# fetch_third_party.sh — populate third_party/ at the pinned revisions.
#
# AppGL does not vendor its third-party dependencies into this repository; it
# fetches them at exact pinned commits. This script is the only supported way to
# populate third_party/, and the pins below are the ones the build is known to
# work against.
#
# Idempotent: re-running against an already-correct tree is a no-op.

set -euo pipefail

# ---------------------------------------------------------------------------
# Pins. Change these deliberately — a build against different revisions has not
# been tested and should not be assumed equivalent.
# ---------------------------------------------------------------------------

SPIRV_CROSS_REPO="${APPGL_SPIRV_CROSS_REPO:-https://github.com/feederbrian/SPIRV-Cross.git}"
# Bumped 2026-08-25 from 601164c1 (2026-05-22). The old pin had drifted 88 commits
# behind the tree that actually built every binary in the campaign, so a clean
# checkout reproduced none of the recorded LC_UUIDs — and, worse, bisect harnesses
# that symlink one shared third_party into every worktree held all in-window
# SPIRV-Cross commits CONSTANT and could not attribute to them. Two CTS cases had
# to be called "controls" during the integer-readback bisect for exactly that
# reason; one was later proved to be a SPIRV-Cross change by rolling the tree back.
# Bumped again 2026-08-25 from ad09a1aa to pick up the fract() helper fix. ad09a1aa
# rewrote appgl_df64_trunc into a multi-line body, which dissolved the text anchor the
# runtime used to splice in fract(double); every module calling fract on a double then
# failed to compile. 34d53392 emits the overloads from the helper block instead.
# ⚠ NEITHER ad09a1aa NOR 34d53392 IS PUSHED. origin/appgl-main is still at 822796d3,
# so a clean fetch of this pin fails until both are pushed to the fork. Recorded here
# rather than pinning to something older that no measurement in this campaign used.
# Bumped 2026-08-31 from 34d53392 (4 commits behind) at the reconcile that landed
# the df64 distance/length/abs overloads. The old pin is reachable on
# origin/appgl-main, so fetch_pinned SUCCEEDED against it and produced a tree four
# commits short with no error to show for it — the silent shape, not the loud one.
# ⚠ THIS PIN IS ONLY VALID ONCE origin/appgl-fp64-exact-transport HAS BEEN PUSHED.
# The commit is currently local-only; until the fork branch is on the remote,
# fetch_pinned will fail with "commit not found", which is the correct loud failure.
# The fork branch was rewritten on 2026-08-31 to normalise authorship before its
# first publication, so this revision supersedes the pre-rewrite 572043c6.
# Bumped 2026-09-03 from 30604c8a, which the fork had passed twice without this line
# moving: 46cbb610 (the df64 surface series, 2026-08-31) and e275e30f (the multisample
# image-atomic sidecar, 2026-09-03). Both regenerated the patch series; neither
# re-pointed the pin, so patches/ described one tree and a clean fetch would have
# produced another. The configure-time check in CMakeLists.txt did not fire because
# nothing reconfigured between the advances; it now re-runs when the fork HEAD moves.
# ⚠ Still local-only: valid once origin/appgl-fp64-exact-transport is pushed at it.
# Both fork histories were rewritten on 2026-09-03 to the runtime's authorship
# convention (trees unchanged); every earlier revision named here is superseded.
# Bumped 2026-09-12 from abbd16ec: a block member's own Location restarts the running
# location in both interface-block member paths (explicit member locations were ignored
# after the first member). Branch appgl-block-member-location until folded in at reconcile.
# The pin has moved with every fork advance since (each bump is one commit that changes
# only the line below); the fork branch's log between two pins is the record of what a
# bump selected. The notes above are history, not a description of the current pin.
SPIRV_CROSS_PIN="980a7363fed053b846c5f35f603a205208e7fdd8"

GLSLANG_REPO="${APPGL_GLSLANG_REPO:-https://github.com/KhronosGroup/glslang.git}"
GLSLANG_PIN="5d525ee305af66b9e2434178358b9d7f789cfd6f"
# Fork tip that reproduces the gated tree: GLSLANG_PIN plus every patch in
# GLSLANG_PATCHES. Fetched directly once the fork remote is attached.
GLSLANG_FORK_PIN="26394a1980675c1db2d2eecc6196125a769678aa"

# The two dependencies are handled the SAME way now: each is a fork branch whose
# tip commit IS the record. third_party/patches/ is DERIVED from those branches
# (git format-patch / git diff), regenerated at reconcile, and published later --
# it is documentation, never the source of truth. Hand-maintained patch files
# drifted badly: 19 of 28 spirv-cross files no longer matched the fork, and the
# glslang digests below were stale in 2 of 4 entries while missing 2 changed
# files entirely, so a clean fetch produced a DIFFERENT tree from the one every
# conformance number in this campaign was measured against.
#
#   SPIRV-Cross  fork feederbrian/SPIRV-Cross, branch appgl-main
#                at SPIRV_CROSS_PIN. History is
#                linear on the fork's merge-base with upstream: one numbered
#                patch per fork commit. The numbered patches replay in order onto
#                that base and reproduce the tree, as spirv-cross-ALL-vs-upstream.diff
#                does in one step.
#
#   glslang      fork branch appgl-main at GLSLANG_FORK_PIN, a linear series on
#                base GLSLANG_PIN, one numbered patch per fork commit. The
#                patches replay onto the base and reproduce the fork tip byte for
#                byte; GLSLANG_EXPECT holds that tip's digests.
#                ⚠ THE FORK REMOTE IS NOT YET ATTACHED. Until it is, this script
#                fetches Khronos at the base pin and applies every patch below.

GLSLANG_PATCHES=(
    "glslang-0001-Keep-the-GL-version-rules-for-location-on-the-relaxe.patch"
    "glslang-0002-Keep-the-rectangle-sampler-and-image-types-on-the-re.patch"
    "glslang-0003-Ignore-an-unknown-STDGL-pragma-on-the-relaxed-client.patch"
    "glslang-0004-constant-fold-comparisons-matrices-hyperbolics.patch"
    "glslang-0005-cull-distance-builtin-constants-and-gl_NumSamples-un.patch"
    "glslang-0006-desktop-builtin-override-precision.patch"
    "glslang-0007-determinant-inverse-desktop-140-gate.patch"
    "glslang-0008-flat-qualification-block-members.patch"
    "glslang-0009-preprocessor-defined-sees-predefined-macros.patch"
    "glslang-0010-shader-texture-image-samples-version-gate.patch"
    "glslang-0011-vulkanrelaxed-binding-range-check.patch"
    "glslang-0012-Let-the-GL-implementation-decide-extension-support-a.patch"
    "glslang-0013-Reject-a-vector-or-matrix-constant-as-an-array-size.patch"
    "glslang-0014-Give-frexp-and-ldexp-their-own-extension-gate.patch"
    "glslang-0015-Preprocessor-accept-an-empty-argument-to-a-one-param.patch"
    "glslang-0016-Declare-imageSize-for-desktop-image-types-from-GLSL-.patch"
    "glslang-0017-Register-GL_ARB_shader_precision.patch"
    "glslang-0018-Declare-and-fold-the-trinary-min-max-built-ins-where.patch"
    "glslang-0019-Register-GL_MESA_shader_integer_functions-and-admit-.patch"
    "glslang-0020-Register-GL_AMD_conservative_depth-beside-the-ARB-ex.patch"
    "glslang-0021-Register-GL_ARB_fragment_layer_viewport.patch"
    "glslang-0022-Declare-the-ARB-atomic-counter-functions-from-GLSL-4.patch"
    "glslang-0023-Let-extension-gated-features-accept-a-profile-less-d.patch"
    "glslang-0024-Declare-the-transform-feedback-limits-from-GLSL-1.40.patch"
    "glslang-0025-Enforce-the-enhanced-layouts-block-rules-under-relax.patch"
    "glslang-0026-Give-an-array-of-dvec3-the-per-element-location-spli.patch"
    "glslang-0027-Reach-four-extension-features-from-the-versions-thei.patch"
    "glslang-0028-Stop-binding-gl_NumSamples-to-the-SampleMask-built-i.patch"
    "glslang-0029-Judge-gl_FragCoord-redeclarations-by-what-each-unit-.patch"
    "glslang-0030-Accept-line-continuation-at-every-desktop-GLSL-versi.patch"
    "glslang-0031-Store-a-float-constant-at-single-precision.patch"
    "glslang-0032-Hoist-an-opaque-struct-member-reached-through-arrays.patch"
    "glslang-0033-Check-built-in-block-redeclarations-and-fit-geometry.patch"
    "glslang-0034-Report-a-block-named-like-a-function-instead-of-cras.patch"
    "glslang-0035-Resolve-a-body-less-prototype-s-call-against-the-oth.patch"
    "glslang-0036-Resolve-calls-across-units-only-when-several-units-w.patch"
    "glslang-0037-Require-sized-block-arrays-and-refuse-deprecated-mem.patch"
    "glslang-0038-Accept-64-bit-integers-below-GLSL-4.50-and-fold-them.patch"
    "glslang-0039-Give-wide-64-bit-integer-vectors-two-locations.patch"
    "glslang-0040-Accept-invariant-on-non-vertex-pipeline-inputs-below.patch"
    "glslang-0041-Lay-explicitly-packed-blocks-out-again-after-link-ti.patch"
    "glslang-0042-Register-GL_AMD_texture_texture4-and-declare-texture.patch"
    "glslang-0043-Declare-ballot-built-ins-from-GLSL-1.50-relax-the-su.patch"
    "glslang-0044-Reject-stage-inputs-and-outputs-whose-locations-pass.patch"
    "glslang-0045-Refuse-offset-and-align-on-blocks-left-at-the-initia.patch"
    "glslang-0046-Size-a-relaxed-rules-uniform-array-from-its-initiali.patch"
    "glslang-0047-Keep-SPIR-V-1.0-for-mesh-shader-fragment-shaders-und.patch"
    "glslang-0048-Let-per-primitive-fragment-inputs-omit-the-flat-qual.patch"
    "glslang-0049-Declare-gl_ViewID_OVR-in-mesh-shaders.patch"
    "glslang-0050-Index-arrays-of-images-under-ARB_shader_image_load_s.patch"
    "glslang-0051-Accept-block-locations-under-separable-shaders-pair-.patch"
    "glslang-0052-Accept-storage-buffer-memory-qualifiers-and-length-b.patch"
    "glslang-0053-Declare-the-noise-functions-under-the-relaxed-Vulkan.patch"
    "glslang-0054-Keep-an-element-of-a-sampler-array-parameter-under-r.patch"
    "glslang-0055-Match-image-arguments-by-type-not-format-under-relax.patch"
    "glslang-0056-Fold-sequences-of-constants-in-const-initializers-be.patch"
    "glslang-0057-Keep-identifiers-longer-than-the-token-buffer-under-.patch"
    "glslang-0058-Report-a-location-too-large-to-hold-as-a-link-time-e.patch"
    "glslang-0059-Take-textureOffset-on-sampler2DArrayShadow-without-b.patch"
    "glslang-0060-Compare-a-gl_FragCoord-redeclaration-with-what-the-f.patch"
    "glslang-0061-Accept-an-extra-semicolon-at-global-scope-at-every-d.patch"
    "glslang-0062-Declare-the-atomic-memory-functions-below-GLSL-4.00-.patch"
    "glslang-0063-Let-dead-code-below-GLSL-4.30-call-a-function-withou.patch"
    "glslang-0064-End-a-do-while-body-s-scope-before-the-while-test.patch"
    "glslang-0065-Evaluate-a-converted-out-argument-s-index-at-the-cal.patch"
    "glslang-0066-Assign-a-whole-output-block-from-the-same-block-unde.patch"
    "glslang-0067-Refuse-an-array-redeclared-smaller-than-an-index-alr.patch"
    "glslang-0068-Refuse-a-geometry-input-index-past-the-size-a-later-.patch"
    "glslang-0069-Allow-auxiliary-storage-qualifiers-only-on-in-and-ou.patch"
    "glslang-0070-Refuse-a-struct-holding-a-sampler-as-out-parameter-o.patch"
    "glslang-0071-Refuse-a-matrix-initializer-list-column-of-the-wrong.patch"
    "glslang-0072-Check-the-operand-of-unary-plus-as-negate-checks-its.patch"
    "glslang-0073-Refuse-a-precise-redeclaration-of-an-enclosing-varia.patch"
    "glslang-0074-Make-subroutine-a-keyword-where-the-extension-is-tur.patch"
    "glslang-0075-Reserve-the-gl_-prefix-for-structure-names-too.patch"
    "glslang-0076-Refuse-fragment-layout-qualifiers-on-a-function-para.patch"
    "glslang-0077-Refuse-two-primitive-types-in-one-layout-declaration.patch"
    "glslang-0078-Refuse-a-num_views-declaration-that-changes-the-valu.patch"
    "glslang-0079-Check-a-uniform-s-initializer-before-the-relaxed-rem.patch"
    "glslang-0080-Keep-the-atomic-counter-rules-under-the-relaxed-unif.patch"
    "glslang-0081-Pass-atomic-counters-to-atomic_uint-parameters-under.patch"
    "glslang-0082-Take-the-declared-version-for-the-sampler-array-inde.patch"
    "glslang-0083-Accept-binding-and-offset-in-a-default-uniform-decla.patch"
    "glslang-0084-Accept-a-variable-compute-workgroup-size-and-gl_Loca.patch"
    "glslang-0085-Size-control-outputs-at-link-when-a-unit-declares-no.patch"
    "glslang-0086-Keep-the-GLSL-1.10-conversion-rules-for-a-source-dec.patch"
    "glslang-0087-Keep-separate-variable-and-function-names-for-a-1.10.patch"
    "glslang-0088-Accept-a-structure-defined-in-a-structure-in-a-1.10-.patch"
    "glslang-0089-Let-a-1.10-source-use-lowp-highp-and-matNxM-words-as.patch"
    "glslang-0090-Refuse-an-implicitly-converted-return-value-below-GL.patch"
    "glslang-0091-Refuse-a-case-label-of-the-other-signedness-without-.patch"
    "glslang-0092-Refuse-a-layout-qualifier-on-an-attribute-or-varying.patch"
    "glslang-0093-Accept-a-structure-defined-with-a-vertex-input-quali.patch"
    "glslang-0094-Fold-fma-packDouble2x32-and-unpackDouble2x32-on-cons.patch"
    "glslang-0095-Keep-the-value-of-a-subnormal-floating-point-literal.patch"
    "glslang-0096-Name-the-storage-block-member-indexed-before-it-is-s.patch"
    "glslang-0097-Honour-and-lower-GL_ARB_bindless_texture-on-the-rela.patch"
    "glslang-0098-Register-the-float-atomic-extensions-and-declare-the.patch"
    "glslang-0099-Check-a-derivative-group-s-workgroup-size-on-the-who.patch"
    "glslang-0100-Keep-a-uniform-s-folded-initializer-for-the-client.patch"
    "glslang-0101-Read-the-framebuffer-in-fragment-shaders-on-the-rela.patch"
    "glslang-0102-Take-upstream-s-rules-for-bindless-out-parameters-an.patch"
    "glslang-0103-Declare-GL_NV_viewport_array2-s-outputs-at-every-GLS.patch"
    "glslang-0104-Accept-shared-on-a-storage-block-member-with-64-bit-.patch"
    "glslang-0105-Accept-a-structure-defined-in-a-uniform-block-below-.patch"
    "glslang-0106-Accept-GL_EXT_shader_image_load_store-in-desktop-sou.patch"
    "glslang-0107-Declare-the-fragment-gl_Layer-and-gl_ViewportIndex-f.patch"
    "glslang-0108-Accept-the-GL_INTEL_conservative_rasterization-fragm.patch"
)

# sha256 of every file the fork changes between GLSLANG_PIN and GLSLANG_FORK_PIN, at
# the fork tip. Verified after the patches apply; the list must stay complete (a file
# missing from it is a file a wrong tree may differ in unnoticed).
GLSLANG_EXPECT=(
    "SPIRV/GlslangToSpv.cpp                                83dd6ce2d60fa6a4cf67f4efa57f760071e616294ac05c1d9f2795c0093ad24a"
    "glslang/Include/BaseTypes.h                           c27e638e2f78885ea058593615c4dc7ab684438758b3c52abb3901cf52f721b7"
    "glslang/Include/Types.h                               a4d25ad7802983bd073204d4a1ae3a94ecdd8dbf7c93744178c027d0b2dbca2e"
    "glslang/Include/intermediate.h                        675e81d2dcfbf19de1f95346f9dd25132af36e1f8b106f897295b80492ca4c74"
    "glslang/MachineIndependent/Constant.cpp               a57f80831b869cb2d724ab62e589fdb212ec7f8ed9821397bb89174802841911"
    "glslang/MachineIndependent/Initialize.cpp             3c675ccab6b644f67f8a5385ad64d66e0fd9679e80b8f6c9a0c82f0d9965fe0a"
    "glslang/MachineIndependent/Initialize.h               a139ad6e89a96a76e2b82dbe9cd85d1f862a2333fe0a3bc73d3a8a8ad889ddfa"
    "glslang/MachineIndependent/Intermediate.cpp           7f7467efd6a29082870f1cac4dee1c634a2cee8aac67c3d535f61d2c3b6bd5a9"
    "glslang/MachineIndependent/ParseContextBase.cpp       28f0e63b32456f1fdcc5a9dcfdf34870c0f0d54005e080b387f7e4f78eacadf0"
    "glslang/MachineIndependent/ParseHelper.cpp            ee090762fb09a1aec42b699140303bf202bdb4472ff5bb9fbd47aa2c87bedfe2"
    "glslang/MachineIndependent/ParseHelper.h              cd37651c7738232fafc8deda9b0effc1eed8276745a221d9329b9ba7afbf44de"
    "glslang/MachineIndependent/Scan.cpp                   890a8654e00d9f6336634245997a68bde274142b0abec4566b1ab05dbe4e0d2e"
    "glslang/MachineIndependent/ScanContext.h              4076d18be80ad243e0ecbb351835a00c6c77885cc18dcff1b88f693aa008d5eb"
    "glslang/MachineIndependent/ShaderLang.cpp             b1db0dfa4c256e4d36817afd112c8954b3bfb268fe22bac1e8b27a2b71f8a9d5"
    "glslang/MachineIndependent/SymbolTable.h              1816bbfe1d134ef4b840b3c02dcbaa7daa4bd47e5e40d859c014e2496bf5f1c6"
    "glslang/MachineIndependent/Versions.cpp               16affda2f39a6dda0ba1da5a15fb4199f2e08430d208aa3bf182205af48119a9"
    "glslang/MachineIndependent/Versions.h                 60e80b14020803b2d997d76ad0e03af011e6ea8bf57e8a466ede3a4d0a6e9939"
    "glslang/MachineIndependent/glslang.y                  880e6e2731e279908f7939b16d04310b43348adf6556fde0e1a832ec4d3d3baf"
    "glslang/MachineIndependent/glslang_tab.cpp            c160e81ea47d2d34d2b90f7527cf6d79f39b793e2208b70b98de4e629c4c1304"
    "glslang/MachineIndependent/intermOut.cpp              b6914124b5c9237ced3f8ca6777fce21680c548b2c80a1398386c5c10ab68cb3"
    "glslang/MachineIndependent/linkValidate.cpp           f872c5ca73146a22dc7941f19d277ed9bfbe1388d721295e4e43891da16b6b23"
    "glslang/MachineIndependent/localintermediate.h        bc3495f8ff22d9bb69720538b1951107c5be42a10be834e36a021e8c4fe0689a"
    "glslang/MachineIndependent/parseVersions.h            649dc83d1a2bb6fba3f11c0507019fb184361307065ed31f97c2ac5f780bf982"
    "glslang/MachineIndependent/preprocessor/Pp.cpp        5b5aa6c01b5845de93dce51f36d85b46d48f82fc87bbea4f29102a08a7a9e603"
    "glslang/MachineIndependent/preprocessor/PpScanner.cpp 7a142bf1e0816e367e2e849dfe6badc1a593e28e396dac682d426ddd859a6f7a"
    "glslang/Public/ShaderLang.h                           90a09721ad6b18510533eeaa98135dbf154f0d97ed77e9269135824ff497acd1"
)

# ---------------------------------------------------------------------------

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"
THIRD_PARTY="${REPO_ROOT}/third_party"

log()  { printf '  %s\n' "$*"; }
fail() { printf 'ERROR: %s\n' "$*" >&2; exit 1; }

command -v git >/dev/null 2>&1 || fail "git not found on PATH"

# fetch_pinned <name> <repo-url> <commit-sha>
#
# Fetches exactly one commit into a bare-ish working clone at third_party/<name>.
# Uses a targeted fetch rather than a full clone so history is not downloaded.
fetch_pinned() {
    local name="$1" url="$2" pin="$3"
    local dest="${THIRD_PARTY}/${name}"

    if [ -e "${dest}" ] && [ ! -d "${dest}/.git" ]; then
        fail "${dest} exists but is not a git checkout. Remove it and re-run."
    fi

    if [ -d "${dest}/.git" ]; then
        local have
        have="$(git -C "${dest}" rev-parse HEAD 2>/dev/null || echo none)"
        if [ "${have}" = "${pin}" ]; then
            log "${name}: already at ${pin:0:12} — nothing to do"
            return 0
        fi
        log "${name}: at ${have:0:12}, want ${pin:0:12} — updating"
    else
        log "${name}: fetching ${pin:0:12}"
        mkdir -p "${dest}"
        git -C "${dest}" init --quiet
        git -C "${dest}" remote add origin "${url}"
    fi

    # Some servers refuse to serve an arbitrary SHA directly. Try the cheap path
    # first, then fall back to fetching the default branch and checking out.
    if ! git -C "${dest}" fetch --quiet --depth 1 origin "${pin}" 2>/dev/null; then
        log "${name}: server refused single-commit fetch, falling back to full fetch"
        git -C "${dest}" fetch --quiet origin
    fi

    git -C "${dest}" checkout --quiet --detach "${pin}" \
        || fail "${name}: commit ${pin} not found in ${url}"

    # Verify rather than assume: a checkout that silently landed elsewhere is
    # exactly the failure this script exists to prevent.
    local got
    got="$(git -C "${dest}" rev-parse HEAD)"
    [ "${got}" = "${pin}" ] || fail "${name}: expected ${pin}, got ${got}"

    log "${name}: verified at ${pin:0:12}"
}

# apply_glslang_patches
#
# Applies the AppGL changes onto the clean upstream checkout, then verifies the
# result against known digests. Idempotent: if the tree already matches, it does
# nothing. Verification is the point — a patch that applies with fuzz produces a
# tree that is neither upstream nor ours, and silently building it is worse than
# failing here.
apply_glslang_patches() {
    local dest="${THIRD_PARTY}/glslang"
    local patches="${THIRD_PARTY}/patches"

    if verify_glslang; then
        log "glslang: patches already applied and verified"
        return 0
    fi

    for p in "${GLSLANG_PATCHES[@]}"; do
        [ -f "${patches}/${p}" ] || fail "missing patch ${patches}/${p}"
        if git -C "${dest}" apply --check "${patches}/${p}" 2>/dev/null; then
            git -C "${dest}" apply "${patches}/${p}" || fail "glslang: ${p} failed to apply"
            log "glslang: applied ${p}"
        else
            fail "glslang: ${p} does not apply cleanly to the pinned revision"
        fi
    done

    verify_glslang || fail "glslang: patches applied but the result does not match expected digests"
    log "glslang: patched tree verified against expected digests"
}

# verify_glslang — true only if every patched file matches its expected sha256.
verify_glslang() {
    local dest="${THIRD_PARTY}/glslang" entry rel want got
    for entry in "${GLSLANG_EXPECT[@]}"; do
        rel="${entry%% *}"
        want="${entry##* }"
        [ -f "${dest}/${rel}" ] || return 1
        got=$(shasum -a 256 "${dest}/${rel}" 2>/dev/null | cut -d' ' -f1)
        [ "${got}" = "${want}" ] || return 1
    done
    return 0
}

main() {
    [ -d "${REPO_ROOT}/src" ] \
        || fail "cannot locate repository root (no src/ above ${SCRIPT_DIR})"

    mkdir -p "${THIRD_PARTY}"

    echo "Fetching AppGL third-party dependencies into ${THIRD_PARTY}"
    fetch_pinned "SPIRV-Cross" "${SPIRV_CROSS_REPO}" "${SPIRV_CROSS_PIN}"
    fetch_pinned "glslang"     "${GLSLANG_REPO}"     "${GLSLANG_PIN}"
    apply_glslang_patches
    echo "Done. All dependencies verified at their pinned revisions."
}

main "$@"
