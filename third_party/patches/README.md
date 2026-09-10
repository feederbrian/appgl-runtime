# Third-Party Patches — DERIVED, do not hand-edit

Regenerated from the vendored fork branches. These files are a publication and
provenance artifact, not the source of truth and not a place to author changes.

    glslang-####-<topic>.patch          git format-patch dcf1aaa..appgl-main
    glslang-ALL-vs-pinned.diff          git diff dcf1aaa..appgl-main
    spirv-cross-####-<topic>.patch      git format-patch upstream/main..HEAD
    spirv-cross-ALL-vs-upstream.diff    git diff 9c3c8e2cefdd..HEAD   (the fork's merge-base with upstream; see below)

## Which artifact actually replays

`glslang` history is linear, so its 25 numbered patches replay in order onto the base
and were verified to reproduce the fork tree exactly (identical tree object).

`SPIRV-Cross` history is NOT linear -- it contains an upstream merge, and
`format-patch` omits merge commits. Its 34 numbered patches are topic documentation
and will fail partway if replayed in isolation. The artifact that provably reproduces
that tree is `spirv-cross-ALL-vs-upstream.diff`, verified to yield the identical tree
object. Linearizing would require rebasing the fork onto upstream, which rewrites
published fork history and has not been done.

## The SPIRV-Cross baseline is a pinned commit, not `upstream/main`

The fork branched from upstream at `9c3c8e2cefdd` and has not merged upstream since. `upstream/main`
is a moving remote-tracking ref: a routine fetch advances it past commits the fork never took,
and `git diff upstream/main..HEAD` then embeds REVERSE diffs of those commits (test-corpus
files the fork never touched) into an artifact that only replays against whatever
`upstream/main` happened to be that day. Diff against the merge-base: it is an ancestor of
HEAD, so the artifact is exactly the fork's own changes and replays against a commit that is
written down. Verify after every regeneration: apply the diff to a worktree at the baseline
and compare `git write-tree` with `git rev-parse HEAD^{tree}` on the fork -- they must match.
If the fork ever merges upstream, recompute `git merge-base upstream/main HEAD` and update this
line and the recipe above.

## Regenerating

Re-run the two format-patch / diff commands above after any fork change, keeping the
numeric prefixes -- they carry apply order, and stripping them silently scrambles an
interdependent series.
