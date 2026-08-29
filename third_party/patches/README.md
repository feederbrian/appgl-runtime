# Third-Party Patches — DERIVED, do not hand-edit

Regenerated from the vendored fork branches. These files are a publication and
provenance artifact, not the source of truth and not a place to author changes.

    glslang-####-<topic>.patch          git format-patch dcf1aaa..appgl-main
    glslang-ALL-vs-pinned.diff          git diff dcf1aaa..appgl-main
    spirv-cross-####-<topic>.patch      git format-patch upstream/main..HEAD
    spirv-cross-ALL-vs-upstream.diff    git diff upstream/main..HEAD

## Which artifact actually replays

`glslang` history is linear, so its 8 numbered patches replay in order onto the base
and were verified to reproduce the fork tree exactly (identical tree object).

`SPIRV-Cross` history is NOT linear -- it contains an upstream merge, and
`format-patch` omits merge commits. Its 30 numbered patches are topic documentation
and will fail partway if replayed in isolation. The artifact that provably reproduces
that tree is `spirv-cross-ALL-vs-upstream.diff`, verified to yield the identical tree
object. Linearizing would require rebasing the fork onto upstream, which rewrites
published fork history and has not been done.

## Regenerating

Re-run the two format-patch / diff commands above after any fork change, keeping the
numeric prefixes -- they carry apply order, and stripping them silently scrambles an
interdependent series.
