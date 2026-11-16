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
SPIRV_CROSS_PIN="e4d6fc88a927abe26a57bc77e09567dee289caef"

GLSLANG_REPO="${APPGL_GLSLANG_REPO:-https://github.com/KhronosGroup/glslang.git}"
GLSLANG_PIN="dcf1aaa6fd7dc2081f17aa0a4f1590a76473d961"
# Fork tip that reproduces the gated tree: GLSLANG_PIN plus every patch in
# GLSLANG_PATCHES. Fetched directly once the fork remote is attached.
GLSLANG_FORK_PIN="5a7eae692a5ac8523efab15635ff4ae80e052ee3"

# The two dependencies are handled the SAME way now: each is a fork branch whose
# tip commit IS the record. third_party/patches/ is DERIVED from those branches
# (git format-patch / git diff), regenerated at reconcile, and published later --
# it is documentation, never the source of truth. Hand-maintained patch files
# drifted badly: 19 of 28 spirv-cross files no longer matched the fork, and the
# glslang digests below were stale in 2 of 4 entries while missing 2 changed
# files entirely, so a clean fetch produced a DIFFERENT tree from the one every
# conformance number in this campaign was measured against.
#
#   SPIRV-Cross  fork feederbrian/SPIRV-Cross, branch appgl-int64 (off appgl-block-member-location)
#                (off appgl-fp64-exact-transport) at SPIRV_CROSS_PIN. History is
#                NON-LINEAR (contains an upstream merge), so the numbered
#                per-commit patches are topic documentation and do NOT replay in
#                isolation; the artifact that provably reproduces the tree is
#                spirv-cross-ALL-vs-upstream.diff.
#
#   glslang      fork branch appgl-main at GLSLANG_FORK_PIN, a linear series on
#                base GLSLANG_PIN, one numbered patch per fork commit. The
#                patches replay onto the base and reproduce the fork tip byte for
#                byte; GLSLANG_EXPECT holds that tip's digests.
#                ⚠ THE FORK REMOTE IS NOT YET ATTACHED. Until it is, this script
#                fetches Khronos at the base pin and applies every patch below.

GLSLANG_PATCHES=(
    "glslang-0001-constant-fold-comparisons-matrices-hyperbolics.patch"
    "glslang-0002-cull-distance-builtin-constants-and-gl_NumSamples-un.patch"
    "glslang-0003-desktop-builtin-override-precision.patch"
    "glslang-0004-determinant-inverse-desktop-140-gate.patch"
    "glslang-0005-flat-qualification-block-members.patch"
    "glslang-0006-preprocessor-defined-sees-predefined-macros.patch"
    "glslang-0007-shader-texture-image-samples-version-gate.patch"
    "glslang-0008-vulkanrelaxed-binding-range-check.patch"
    "glslang-0009-Let-the-GL-implementation-decide-extension-support-a.patch"
    "glslang-0010-Reject-a-vector-or-matrix-constant-as-an-array-size.patch"
    "glslang-0011-Give-frexp-and-ldexp-their-own-extension-gate.patch"
    "glslang-0012-Preprocessor-accept-an-empty-argument-to-a-one-param.patch"
    "glslang-0013-Declare-imageSize-for-desktop-image-types-from-GLSL-.patch"
    "glslang-0014-Register-GL_ARB_shader_precision.patch"
    "glslang-0015-Declare-and-fold-the-trinary-min-max-built-ins-where.patch"
    "glslang-0016-Register-GL_MESA_shader_integer_functions-and-admit-.patch"
    "glslang-0017-Register-GL_AMD_conservative_depth-beside-the-ARB-ex.patch"
    "glslang-0018-Register-GL_ARB_fragment_layer_viewport.patch"
    "glslang-0019-Declare-the-ARB-atomic-counter-functions-from-GLSL-4.patch"
    "glslang-0020-Let-extension-gated-features-accept-a-profile-less-d.patch"
    "glslang-0021-Declare-the-transform-feedback-limits-from-GLSL-1.40.patch"
    "glslang-0022-Enforce-the-enhanced-layouts-block-rules-under-relax.patch"
    "glslang-0023-Give-an-array-of-dvec3-the-per-element-location-spli.patch"
    "glslang-0024-Reach-four-extension-features-from-the-versions-thei.patch"
    "glslang-0025-Stop-binding-gl_NumSamples-to-the-SampleMask-built-i.patch"
    "glslang-0026-Judge-gl_FragCoord-redeclarations-by-what-each-unit-.patch"
    "glslang-0027-Accept-line-continuation-at-every-desktop-GLSL-versi.patch"
    "glslang-0028-Store-a-float-constant-at-single-precision.patch"
    "glslang-0029-Hoist-an-opaque-struct-member-reached-through-arrays.patch"
    "glslang-0030-Check-built-in-block-redeclarations-and-fit-geometry.patch"
    "glslang-0031-Report-a-block-named-like-a-function-instead-of-cras.patch"
    "glslang-0032-Resolve-a-body-less-prototype-s-call-against-the-oth.patch"
    "glslang-0033-Resolve-calls-across-units-only-when-several-units-w.patch"
    "glslang-0034-Require-sized-block-arrays-and-refuse-deprecated-mem.patch"
    "glslang-0035-Accept-64-bit-integers-below-GLSL-4.50-and-fold-them.patch"
    "glslang-0036-Give-wide-64-bit-integer-vectors-two-locations.patch"
    "glslang-0037-Accept-invariant-on-non-vertex-pipeline-inputs-below.patch"
    "glslang-0038-Lay-explicitly-packed-blocks-out-again-after-link-ti.patch"
    "glslang-0039-Register-GL_AMD_texture_texture4-and-declare-texture.patch"
    "glslang-0040-Declare-ballot-built-ins-from-GLSL-1.50-relax-the-su.patch"
    "glslang-0041-Reject-stage-inputs-and-outputs-whose-locations-pass.patch"
    "glslang-0042-Refuse-offset-and-align-on-blocks-left-at-the-initia.patch"
    "glslang-0043-Size-a-relaxed-rules-uniform-array-from-its-initiali.patch"
    "glslang-0044-Keep-SPIR-V-1.0-for-mesh-shader-fragment-shaders-und.patch"
    "glslang-0045-Let-per-primitive-fragment-inputs-omit-the-flat-qual.patch"
    "glslang-0046-Declare-gl_ViewID_OVR-in-mesh-shaders.patch"
    "glslang-0047-Index-arrays-of-images-under-ARB_shader_image_load_s.patch"
    "glslang-0048-Accept-block-locations-under-separable-shaders-pair-.patch"
    "glslang-0049-Accept-storage-buffer-memory-qualifiers-and-length-b.patch"
    "glslang-0050-Declare-the-noise-functions-under-the-relaxed-Vulkan.patch"
    "glslang-0051-Keep-an-element-of-a-sampler-array-parameter-under-r.patch"
    "glslang-0052-Match-image-arguments-by-type-not-format-under-relax.patch"
    "glslang-0053-Fold-sequences-of-constants-in-const-initializers-be.patch"
    "glslang-0054-Keep-identifiers-longer-than-the-token-buffer-under-.patch"
    "glslang-0055-Report-a-location-too-large-to-hold-as-a-link-time-e.patch"
    "glslang-0056-Take-textureOffset-on-sampler2DArrayShadow-without-b.patch"
    "glslang-0057-Compare-a-gl_FragCoord-redeclaration-with-what-the-f.patch"
    "glslang-0058-Accept-an-extra-semicolon-at-global-scope-at-every-d.patch"
    "glslang-0059-Declare-the-atomic-memory-functions-below-GLSL-4.00-.patch"
    "glslang-0060-Let-dead-code-below-GLSL-4.30-call-a-function-withou.patch"
    "glslang-0061-End-a-do-while-body-s-scope-before-the-while-test.patch"
    "glslang-0062-Evaluate-a-converted-out-argument-s-index-at-the-cal.patch"
    "glslang-0063-Assign-a-whole-output-block-from-the-same-block-unde.patch"
    "glslang-0064-Refuse-an-array-redeclared-smaller-than-an-index-alr.patch"
    "glslang-0065-Refuse-a-geometry-input-index-past-the-size-a-later-.patch"
    "glslang-0066-Allow-auxiliary-storage-qualifiers-only-on-in-and-ou.patch"
    "glslang-0067-Refuse-a-struct-holding-a-sampler-as-out-parameter-o.patch"
    "glslang-0068-Refuse-a-matrix-initializer-list-column-of-the-wrong.patch"
    "glslang-0069-Check-the-operand-of-unary-plus-as-negate-checks-its.patch"
    "glslang-0070-Refuse-a-precise-redeclaration-of-an-enclosing-varia.patch"
    "glslang-0071-Make-subroutine-a-keyword-where-the-extension-is-tur.patch"
    "glslang-0072-Reserve-the-gl_-prefix-for-structure-names-too.patch"
    "glslang-0073-Refuse-fragment-layout-qualifiers-on-a-function-para.patch"
    "glslang-0074-Refuse-two-primitive-types-in-one-layout-declaration.patch"
    "glslang-0075-Refuse-a-num_views-declaration-that-changes-the-valu.patch"
    "glslang-0076-Check-a-uniform-s-initializer-before-the-relaxed-rem.patch"
    "glslang-0077-Keep-the-atomic-counter-rules-under-the-relaxed-unif.patch"
    "glslang-0078-Pass-atomic-counters-to-atomic_uint-parameters-under.patch"
    "glslang-0079-Take-the-declared-version-for-the-sampler-array-inde.patch"
    "glslang-0080-Accept-binding-and-offset-in-a-default-uniform-decla.patch"
    "glslang-0081-Accept-a-variable-compute-workgroup-size-and-gl_Loca.patch"
    "glslang-0082-Size-control-outputs-at-link-when-a-unit-declares-no.patch"
    "glslang-0083-Keep-the-GLSL-1.10-conversion-rules-for-a-source-dec.patch"
    "glslang-0084-Keep-separate-variable-and-function-names-for-a-1.10.patch"
    "glslang-0085-Accept-a-structure-defined-in-a-structure-in-a-1.10-.patch"
    "glslang-0086-Let-a-1.10-source-use-lowp-highp-and-matNxM-words-as.patch"
    "glslang-0087-Refuse-an-implicitly-converted-return-value-below-GL.patch"
    "glslang-0088-Refuse-a-case-label-of-the-other-signedness-without-.patch"
    "glslang-0089-Refuse-a-layout-qualifier-on-an-attribute-or-varying.patch"
    "glslang-0090-Accept-a-structure-defined-with-a-vertex-input-quali.patch"
    "glslang-0091-Fold-fma-packDouble2x32-and-unpackDouble2x32-on-cons.patch"
    "glslang-0092-Keep-the-value-of-a-subnormal-floating-point-literal.patch"
    "glslang-0093-Name-the-storage-block-member-indexed-before-it-is-s.patch"
    "glslang-0094-Honour-and-lower-GL_ARB_bindless_texture-on-the-rela.patch"
    "glslang-0095-Register-the-float-atomic-extensions-and-declare-the.patch"
    "glslang-0096-Check-a-derivative-group-s-workgroup-size-on-the-who.patch"
    "glslang-0097-Keep-a-uniform-s-folded-initializer-for-the-client.patch"
    "glslang-0098-Read-the-framebuffer-in-fragment-shaders-on-the-rela.patch"
)

# sha256 of every file the fork changes between GLSLANG_PIN and GLSLANG_FORK_PIN, at
# the fork tip. Verified after the patches apply; the list must stay complete (a file
# missing from it is a file a wrong tree may differ in unnoticed).
GLSLANG_EXPECT=(
    "SPIRV/GlslangToSpv.cpp                                fbafc81cd2ba57d7be8249d77023d0663aec1045c800d8e47c66da4d849f7fea"
    "glslang/Include/BaseTypes.h                           bf8a2c6859ff017be76a070219141c92ccdd04c77b13d3e9ef4d6296bdceaea8"
    "glslang/Include/Types.h                               d341863da52ca72e8e78043fa9d1fb23a93b4666c8cda88784791cb6bf8c14d5"
    "glslang/MachineIndependent/Constant.cpp               b2ae55ae737ae1c902a5f215f7a2d7d403d0a11f1066ee4ab8b8d34bb018fb2d"
    "glslang/MachineIndependent/Initialize.cpp             918687a94d5eff0c781366d5defb166c91b262f26156d4916022e40c11e2c8fd"
    "glslang/MachineIndependent/Initialize.h               9d7c933e3749b44f20bf2ae9c6317558e7aab73c2cd45374acc0410493d4f274"
    "glslang/MachineIndependent/Intermediate.cpp           1698617c48058195977dec106d7accb2f71ce21ad4a3ef192f33667a64b4c5dd"
    "glslang/MachineIndependent/ParseContextBase.cpp       6c57494d045fbc01baa3f4553a07c6cb616d5ef1ee274ab2966c78c36c9aec85"
    "glslang/MachineIndependent/ParseHelper.cpp            ccc137dfba29524830cbeeb2a3e2877ebae46cb600d20bd8edd03418255b5da7"
    "glslang/MachineIndependent/ParseHelper.h              2085caec26f06f41306e36f33ee881aab8b0f05176a1c4960f3ff2f11303e21e"
    "glslang/MachineIndependent/Scan.cpp                   ade5ac39bac8ae366aa729c016e48f80cba69c5d704bcabe681ea5fec0dd6c81"
    "glslang/MachineIndependent/ScanContext.h              4076d18be80ad243e0ecbb351835a00c6c77885cc18dcff1b88f693aa008d5eb"
    "glslang/MachineIndependent/ShaderLang.cpp             90088f8312034978a79149749261623e30fb269371403134951d592c8590a7a4"
    "glslang/MachineIndependent/SymbolTable.h              a74e053d78c6182c355b51a07b6faf93d2e9e849f06d6af06cc6170057f7e4c1"
    "glslang/MachineIndependent/Versions.cpp               abb2d4a9804867e4d118afe1802b037d8232c34fbcb8c8d9debfacfe409061b6"
    "glslang/MachineIndependent/Versions.h                 8eabb9abc328fcc5d6f3693755f4caed40d7fa99039428f4b0b088f054ff5650"
    "glslang/MachineIndependent/glslang.y                  142bf2b8783dcdcf1c155f4e860aefaeb862aa34e4b070b2279a37a766db28e4"
    "glslang/MachineIndependent/glslang_tab.cpp            546af91225451b6c70dc68ca2630db38ec0872581cc750ade643979bbec18282"
    "glslang/MachineIndependent/linkValidate.cpp           446e88a3397275e43828a70f16d131c2d05cbdc0aa47cdd4f1021b272353ca78"
    "glslang/MachineIndependent/localintermediate.h        6b9b118beb47c20099e760232bececc06bcbd759d72df03fb1f35078e28b4d5d"
    "glslang/MachineIndependent/parseVersions.h            187888793548a33448a05d93cbb85ecb9315827310da226c222a42da3ad8eb42"
    "glslang/MachineIndependent/preprocessor/Pp.cpp        ca9bfa022ea27a553e1de9a05b63397101702396833024a98916327d747cb8c2"
    "glslang/MachineIndependent/preprocessor/PpScanner.cpp 4d9db3220cfc847f50e6381fcaae16388ca408625af6648969591020c5ce891a"
    "glslang/Public/ShaderLang.h                           be458fede759f806556cdee543c8afc9a9082ccfce954ec2808f5a4654ce6e1d"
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
