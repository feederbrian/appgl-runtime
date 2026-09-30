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
SPIRV_CROSS_PIN="4410d5d2f727944fdf969a57e46a51c9772ad9b5"

GLSLANG_REPO="${APPGL_GLSLANG_REPO:-https://github.com/KhronosGroup/glslang.git}"
GLSLANG_PIN="dcf1aaa6fd7dc2081f17aa0a4f1590a76473d961"
# Fork tip that reproduces the gated tree: GLSLANG_PIN plus every patch in
# GLSLANG_PATCHES. Fetched directly once the fork remote is attached.
GLSLANG_FORK_PIN="ede564c431344497fd02661f79f807ad3abf610b"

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
)

# sha256 of every file the fork changes between GLSLANG_PIN and GLSLANG_FORK_PIN, at
# the fork tip. Verified after the patches apply; the list must stay complete (a file
# missing from it is a file a wrong tree may differ in unnoticed).
GLSLANG_EXPECT=(
    "glslang/Include/Types.h                        a049172fcf59cdec2e6a9dd38dd7d65c1f43f274f93d8729191ceec2ddefe7a1"
    "glslang/MachineIndependent/Constant.cpp        e41398442e22d1a8f9dccd7701a02fa8330758f63080e86118220f09de356675"
    "glslang/MachineIndependent/Initialize.cpp      eac25699e9bb4e2b784c4a64fb32be7d1bbe50b1b60be5fed4e74b7fd3cd336c"
    "glslang/MachineIndependent/Intermediate.cpp    7f92a61563e835baa73dfafb569ff551af2193e01ef4abba6450223445a50a9d"
    "glslang/MachineIndependent/ParseHelper.cpp     0bf87118011cd645541310412b6adf7f8b42b32a3b74fa2c2833ed21a2e7b1ac"
    "glslang/MachineIndependent/ParseHelper.h       0f4687523482948841d0e4b1485b4db00992a9f8898a3744ab4eba8c7c7933a9"
    "glslang/MachineIndependent/ShaderLang.cpp      0527d374e16189976e5a225d82f8c734c748d028e133c1ecf446442b99bd7095"
    "glslang/MachineIndependent/Versions.cpp        96f86603211772524bbbe4965f90db62d3ebb625ae2f20345435071732c32cf0"
    "glslang/MachineIndependent/Versions.h          0ab0278a7da623631c4214f4894c6b3952d1bb14f52d8b618e01cc5850d75dae"
    "glslang/MachineIndependent/linkValidate.cpp    d510e2965b675272591e560f58cf2d731ebe53df5aa21e748dfdba549aeeb17b"
    "glslang/MachineIndependent/localintermediate.h 2850ae3d3120ca8fba40ca6195a3df4f35b52731cdfa997e92469c066049a51b"
    "glslang/MachineIndependent/preprocessor/Pp.cpp ca9bfa022ea27a553e1de9a05b63397101702396833024a98916327d747cb8c2"
    "glslang/Public/ShaderLang.h                    c1e1acc0a3f2f0124791e656ea5a7c539cf1260f5163128ae98dd8ac58b86002"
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
