# AppGL Third-Party Sources

These source drops are vendored under `appgl-runtime/third_party/` so the runtime build remains app-bundled and user-space only. They are not shipping artifacts by themselves.

| Dependency | Upstream | Pinned commit | License |
| --- | --- | --- | --- |
| `glslang` | fork branch `appgl-main` (base: `https://github.com/KhronosGroup/glslang`) | base `dcf1aaa6fd7dc2081f17aa0a4f1590a76473d961`, fork tip `99bebb84616d32814fbadeb371a53296ba7621d5` | BSD-style Khronos license, see `glslang/LICENSE.txt` |
| `SPIRV-Cross` | fork `https://github.com/feederbrian/SPIRV-Cross`, branch `appgl-fp64-exact-transport` | `34d5339289e30a6d618e3b3c6624a6d0794c32c0` (30 AppGL commits above upstream) | Apache-2.0 or MIT, see `SPIRV-Cross/LICENSE` and `SPIRV-Cross/LICENSES/` |
| `stb_image` / `stb_image_write` | `https://github.com/nothings/stb` | `28d546d5eb77d4585506a20480f4de2e706dff4c` | MIT or public domain, see license footer in each header |

`APPGL_VENDOR_THIRD_PARTY=ON` adds `glslang` and `SPIRV-Cross` to the CMake graph for shader pipeline development. The default configure path keeps that option off so the bootstrap runtime and gauntlet stay quick while the translator integration is still being wired.

## Vendoring model

`stb_image*` is committed directly into this directory as plain headers — it is a single-file library and adds negligible footprint.

`glslang` and `SPIRV-Cross` are **optional** source drops, NOT tracked in the runtime
git repository so the shippable dylib and public history stay compact. Each is a
**fork branch whose tip commit is the record**; `third_party/patches/` is DERIVED from
those branches and regenerated at reconcile.

Do not hand-edit a file in `patches/`. Doing so created the exact failure this model
removes: 19 of 28 `spirv-cross-*.patch` files stopped matching the fork, and the
glslang digest list went stale in 2 of 4 entries while omitting 2 changed files, so a
clean fetch produced a different tree from the one every conformance number was
measured against.

If a change is needed, branch the fork, build against it, and fold it in at reconcile.
`glslang`'s fork remote is not attached yet, so its branch is currently local-only.

Converting these to formal git submodules is revisited in Phase B when the translator path is wired into the Xcode framework target.

