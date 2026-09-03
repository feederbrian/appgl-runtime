# Conformance limits: case detail

One entry per wall, with the mechanism, the evidence behind the classification, the condition that would re-open it, and every affected test. The summary view is [conformance-limits.md](conformance-limits.md).

Measured 2026-09-01. Test names are Piglit labels; the suite is given per row group.

## Contents

**hardware-gated**

- [W01 — The device multisample ceiling of four samples](#w01-the-device-multisample-ceiling-of-four-samples) · 712 tests
- [W02 — Measured device-capability gaps other than sample count](#w02-measured-device-capability-gaps-other-than-sample-count) · 2 tests

**platform-gated**

- [W09 — Features with no expressible Metal counterpart](#w09-features-with-no-expressible-metal-counterpart) · 10 tests

**software-gated**

- [W03 — Tests that exclude themselves from a conformant implementation](#w03-tests-that-exclude-themselves-from-a-conformant-implementation) · 500 tests
- [W05 — Sixty-four-bit integers in AppGL's own 32-bit emulation paths](#w05-sixty-four-bit-integers-in-appgl-s-own-32-bit-emulation-paths) · 350 tests
- [W07 — Bindless samplers in the GLSL type system](#w07-bindless-samplers-in-the-glsl-type-system) · 50 tests
- [W10 — Abandoned vendor assembly and register-combiner profiles](#w10-abandoned-vendor-assembly-and-register-combiner-profiles) · 47 tests
- [W14 — Advertisement that is measurably net-negative](#w14-advertisement-that-is-measurably-net-negative) · 43 tests
- [W15 — Features absent from every layer of the stack](#w15-features-absent-from-every-layer-of-the-stack) · 22 tests

**combination**

- [W04 — Sixty-four-bit values across a Metal stage boundary](#w04-sixty-four-bit-values-across-a-metal-stage-boundary) · 280 tests
- [W19 — Bindless images over Tier 1 argument buffers](#w19-bindless-images-over-tier-1-argument-buffers) · 50 tests
- [W16 — Rasteriser coverage control Metal does not expose](#w16-rasteriser-coverage-control-metal-does-not-expose) · 10 tests
- [W12 — Compressed formats with no Metal pixel format](#w12-compressed-formats-with-no-metal-pixel-format) · 7 tests
- [W18 — Derivatives inside a Metal kernel function](#w18-derivatives-inside-a-metal-kernel-function) · 6 tests
- [W11 — Host-OS object interop with no macOS import path](#w11-host-os-object-interop-with-no-macos-import-path) · 2 tests
- [W06 — The numeric envelope of the double-float transport](#w06-the-numeric-envelope-of-the-double-float-transport) · 1 tests


---

# hardware-gated

The GPU silicon in this machine cannot do it. Measured against the device, not inferred from documentation.


## W01 — The device multisample ceiling of four samples

**Class:** hardware-gated  
**Gate:** [MTLDevice supportsTextureSampleCount:] answers YES for 1, 2 and 4 and NO for 6, 8, 16 and 32 on this Apple M1 Max (Apple7, Mac2, Metal 3). GL_MAX_SAMPLES and GL_MAX_INTEGER_SAMPLES are derived from that query, so a test asking for more than four samples self-skips inside the piglit binary before AppGL is reached.  
**Tests affected:** 712

This is the single largest permanent wall in the catalog and the only one whose cause is silicon. Apple documents sample-count support as device-queried with a floor of four, not a fixed platform value, so the correct statement is narrow and factual: on this part the queried set is {1, 2, 4}. It is not a Metal API limit and not a GL specification limit, and the same test list would behave differently on a part that answers YES to a higher count. AppGL derives GL_MAX_SAMPLES and GL_MAX_INTEGER_SAMPLES from the device query rather than from a constant, which is why the skip is honest: the implementation reports what the hardware has, and piglit's own [require] and runtime guards then decline to run.

The population reaches the catalog through four different reporting shapes, which is why a single facet does not find it. Four hundred and twenty-two rows carry the msaa-sample-count reason class directly. One hundred and forty-four print an explicit 'Sample count of N not supported' line against MAX_SAMPLES or MAX_INTEGER_SAMPLES. Seventy-two arrive as GLUT window-visual skips whose label ends in samples=6, 8, 16 or 32 — the remaining thirty-six of that family, at two and four samples, are a genuine and separately tracked software gap and are not part of this wall. The last seventy-four are absorbed inside extension families whose reason token names an unadvertised string, but whose test name requests a sample count above the ceiling: arb_sample_shading at thirty-four rows, the ARM depth/stencil framebuffer-fetch sweep at eight and sixteen samples, multisample-formats for three sRGB and packed-format families, the scaled-blit family, samples-identical, the alpha-to-coverage dither family, and two copy-image format sweeps invoked with --samples=8. Those seventy-four rows are assigned here rather than to their extension's entry because advertising the string would not move them: the hardware gate stands behind the software one and is the binding constraint.

Two of those seventy-four deserve naming because they correct the earlier reading. The arb_copy_image and nv_copy_image format sweeps at --samples=8 had been left undetermined on the grounds that the sweep's outcome after advertisement was unknown. Eight exceeds the measured ceiling, so the outcome is known: they cannot pass on this part. Their --samples=2 and --samples=4 siblings remain in the tractable extension entries, where they belong.

Nothing in AppGL, in the vendored forks, or in the Metal API moves this wall. The only thing that moves it is different silicon. Any future re-measurement must query the device rather than assume the ceiling, because the number is a device property that Apple explicitly documents as varying.

**Evidence**

- Measured on the development machine: supportsTextureSampleCount 1/2/4 = YES, 6/8/16/32 = NO; Apple7 = YES, Apple8/9 = NO; supports32BitMSAA = YES
- src/caps/GLCapabilities.mm — GL_MAX_SAMPLES and GL_MAX_INTEGER_SAMPLES are populated from the device query, not from a constant
- catalog reason classes: 422 rows msaa-sample-count (tokens 6/8/16/32 at 105/105/106/106), 144 rows with an explicit 'Sample count of N not supported' line, 108 GLUT window-visual rows of which 72 are above the ceiling
- specs/piglit/tests/spec/ext_framebuffer_multisample/ and tests/spec/arb_texture_multisample/ — the sample count is a literal argv value in every one of these test names

**Apple documentation**

- metal/improving-edge-rendering-quality-with-multisample-antialiasing-msaa.md:56
- metal/mtltexturedescriptor/sampleCount.md

**Re-opens when:** Re-open only on a part whose [MTLDevice supportsTextureSampleCount:] answers YES above four. Re-derive the population by re-running the device probe and re-deriving GL_MAX_SAMPLES from it; never by editing the ceiling.

<details>
<summary>All 712 affected tests</summary>


*Piglit OpenGL — 712*

```
spec@!opengl 1.1@depthstencil-default_fb-blit samples=16
spec@!opengl 1.1@depthstencil-default_fb-blit samples=32
spec@!opengl 1.1@depthstencil-default_fb-blit samples=6
spec@!opengl 1.1@depthstencil-default_fb-blit samples=8
spec@!opengl 1.1@depthstencil-default_fb-clear samples=16
spec@!opengl 1.1@depthstencil-default_fb-clear samples=32
spec@!opengl 1.1@depthstencil-default_fb-clear samples=6
spec@!opengl 1.1@depthstencil-default_fb-clear samples=8
spec@!opengl 1.1@depthstencil-default_fb-copypixels samples=16
spec@!opengl 1.1@depthstencil-default_fb-copypixels samples=32
spec@!opengl 1.1@depthstencil-default_fb-copypixels samples=6
spec@!opengl 1.1@depthstencil-default_fb-copypixels samples=8
spec@!opengl 1.1@depthstencil-default_fb-drawpixels-24_8 samples=16
spec@!opengl 1.1@depthstencil-default_fb-drawpixels-24_8 samples=32
spec@!opengl 1.1@depthstencil-default_fb-drawpixels-24_8 samples=6
spec@!opengl 1.1@depthstencil-default_fb-drawpixels-24_8 samples=8
spec@!opengl 1.1@depthstencil-default_fb-drawpixels-32f_24_8_rev samples=16
spec@!opengl 1.1@depthstencil-default_fb-drawpixels-32f_24_8_rev samples=32
spec@!opengl 1.1@depthstencil-default_fb-drawpixels-32f_24_8_rev samples=6
spec@!opengl 1.1@depthstencil-default_fb-drawpixels-32f_24_8_rev samples=8
spec@!opengl 1.1@depthstencil-default_fb-drawpixels-float-and-ushort samples=16
spec@!opengl 1.1@depthstencil-default_fb-drawpixels-float-and-ushort samples=32
spec@!opengl 1.1@depthstencil-default_fb-drawpixels-float-and-ushort samples=6
spec@!opengl 1.1@depthstencil-default_fb-drawpixels-float-and-ushort samples=8
spec@!opengl 1.1@depthstencil-default_fb-readpixels-24_8 samples=16
spec@!opengl 1.1@depthstencil-default_fb-readpixels-24_8 samples=32
spec@!opengl 1.1@depthstencil-default_fb-readpixels-24_8 samples=6
spec@!opengl 1.1@depthstencil-default_fb-readpixels-24_8 samples=8
spec@!opengl 1.1@depthstencil-default_fb-readpixels-32f_24_8_rev samples=16
spec@!opengl 1.1@depthstencil-default_fb-readpixels-32f_24_8_rev samples=32
spec@!opengl 1.1@depthstencil-default_fb-readpixels-32f_24_8_rev samples=6
spec@!opengl 1.1@depthstencil-default_fb-readpixels-32f_24_8_rev samples=8
spec@!opengl 1.1@depthstencil-default_fb-readpixels-float-and-ushort samples=16
spec@!opengl 1.1@depthstencil-default_fb-readpixels-float-and-ushort samples=32
spec@!opengl 1.1@depthstencil-default_fb-readpixels-float-and-ushort samples=6
spec@!opengl 1.1@depthstencil-default_fb-readpixels-float-and-ushort samples=8
spec@!opengl 1.1@draw-pixels samples=16
spec@!opengl 1.1@draw-pixels samples=32
spec@!opengl 1.1@draw-pixels samples=6
spec@!opengl 1.1@draw-pixels samples=8
spec@!opengl 1.1@read-front clear-front-first samples=16
spec@!opengl 1.1@read-front clear-front-first samples=32
spec@!opengl 1.1@read-front clear-front-first samples=6
spec@!opengl 1.1@read-front clear-front-first samples=8
spec@!opengl 1.1@read-front samples=16
spec@!opengl 1.1@read-front samples=32
spec@!opengl 1.1@read-front samples=6
spec@!opengl 1.1@read-front samples=8
spec@!opengl 1.2@copyteximage 3d samples=16
spec@!opengl 1.2@copyteximage 3d samples=32
spec@!opengl 1.2@copyteximage 3d samples=6
spec@!opengl 1.2@copyteximage 3d samples=8
spec@!opengl 1.4@copy-pixels samples=16
spec@!opengl 1.4@copy-pixels samples=32
spec@!opengl 1.4@copy-pixels samples=6
spec@!opengl 1.4@copy-pixels samples=8
spec@arb_copy_image@arb_copy_image-formats --samples=8
spec@arb_sample_shading@builtin-gl-num-samples 16
spec@arb_sample_shading@builtin-gl-num-samples 32
spec@arb_sample_shading@builtin-gl-num-samples 6
spec@arb_sample_shading@builtin-gl-num-samples 8
spec@arb_sample_shading@builtin-gl-sample-id 16
spec@arb_sample_shading@builtin-gl-sample-id 32
spec@arb_sample_shading@builtin-gl-sample-id 6
spec@arb_sample_shading@builtin-gl-sample-id 8
spec@arb_sample_shading@builtin-gl-sample-mask 16
spec@arb_sample_shading@builtin-gl-sample-mask 32
spec@arb_sample_shading@builtin-gl-sample-mask 6
spec@arb_sample_shading@builtin-gl-sample-mask 8
spec@arb_sample_shading@builtin-gl-sample-mask-simple 16
spec@arb_sample_shading@builtin-gl-sample-mask-simple 32
spec@arb_sample_shading@builtin-gl-sample-mask-simple 6
spec@arb_sample_shading@builtin-gl-sample-mask-simple 8
spec@arb_sample_shading@builtin-gl-sample-position 16
spec@arb_sample_shading@builtin-gl-sample-position 32
spec@arb_sample_shading@builtin-gl-sample-position 6
spec@arb_sample_shading@builtin-gl-sample-position 8
spec@arb_sample_shading@ignore-centroid-qualifier 16
spec@arb_sample_shading@ignore-centroid-qualifier 32
spec@arb_sample_shading@ignore-centroid-qualifier 6
spec@arb_sample_shading@ignore-centroid-qualifier 8
spec@arb_sample_shading@interpolate-at-sample-position 16
spec@arb_sample_shading@interpolate-at-sample-position 32
spec@arb_sample_shading@interpolate-at-sample-position 6
spec@arb_sample_shading@interpolate-at-sample-position 8
spec@arb_sample_shading@samplemask 16
spec@arb_sample_shading@samplemask 16 all
spec@arb_sample_shading@samplemask 32
spec@arb_sample_shading@samplemask 32 all
spec@arb_sample_shading@samplemask 6
spec@arb_sample_shading@samplemask 6 all
spec@arb_sample_shading@samplemask 8
spec@arb_sample_shading@samplemask 8 all
spec@arb_shader_texture_image_samples@texturesamples@fs-isampler2dms-16
spec@arb_shader_texture_image_samples@texturesamples@fs-isampler2dms-32
spec@arb_shader_texture_image_samples@texturesamples@fs-isampler2dms-6
spec@arb_shader_texture_image_samples@texturesamples@fs-isampler2dms-8
spec@arb_shader_texture_image_samples@texturesamples@fs-isampler2dmsarray-16
spec@arb_shader_texture_image_samples@texturesamples@fs-isampler2dmsarray-32
spec@arb_shader_texture_image_samples@texturesamples@fs-isampler2dmsarray-6
spec@arb_shader_texture_image_samples@texturesamples@fs-isampler2dmsarray-8
spec@arb_shader_texture_image_samples@texturesamples@fs-sampler2dms-16
spec@arb_shader_texture_image_samples@texturesamples@fs-sampler2dms-32
spec@arb_shader_texture_image_samples@texturesamples@fs-sampler2dms-6
spec@arb_shader_texture_image_samples@texturesamples@fs-sampler2dms-8
spec@arb_shader_texture_image_samples@texturesamples@fs-sampler2dmsarray-16
spec@arb_shader_texture_image_samples@texturesamples@fs-sampler2dmsarray-32
spec@arb_shader_texture_image_samples@texturesamples@fs-sampler2dmsarray-6
spec@arb_shader_texture_image_samples@texturesamples@fs-sampler2dmsarray-8
spec@arb_shader_texture_image_samples@texturesamples@fs-usampler2dms-16
spec@arb_shader_texture_image_samples@texturesamples@fs-usampler2dms-32
spec@arb_shader_texture_image_samples@texturesamples@fs-usampler2dms-6
spec@arb_shader_texture_image_samples@texturesamples@fs-usampler2dms-8
spec@arb_shader_texture_image_samples@texturesamples@fs-usampler2dmsarray-16
spec@arb_shader_texture_image_samples@texturesamples@fs-usampler2dmsarray-32
spec@arb_shader_texture_image_samples@texturesamples@fs-usampler2dmsarray-6
spec@arb_shader_texture_image_samples@texturesamples@fs-usampler2dmsarray-8
spec@arb_shader_texture_image_samples@texturesamples@gs-isampler2dms-16
spec@arb_shader_texture_image_samples@texturesamples@gs-isampler2dms-32
spec@arb_shader_texture_image_samples@texturesamples@gs-isampler2dms-6
spec@arb_shader_texture_image_samples@texturesamples@gs-isampler2dms-8
spec@arb_shader_texture_image_samples@texturesamples@gs-isampler2dmsarray-16
spec@arb_shader_texture_image_samples@texturesamples@gs-isampler2dmsarray-32
spec@arb_shader_texture_image_samples@texturesamples@gs-isampler2dmsarray-6
spec@arb_shader_texture_image_samples@texturesamples@gs-isampler2dmsarray-8
spec@arb_shader_texture_image_samples@texturesamples@gs-sampler2dms-16
spec@arb_shader_texture_image_samples@texturesamples@gs-sampler2dms-32
spec@arb_shader_texture_image_samples@texturesamples@gs-sampler2dms-6
spec@arb_shader_texture_image_samples@texturesamples@gs-sampler2dms-8
spec@arb_shader_texture_image_samples@texturesamples@gs-sampler2dmsarray-16
spec@arb_shader_texture_image_samples@texturesamples@gs-sampler2dmsarray-32
spec@arb_shader_texture_image_samples@texturesamples@gs-sampler2dmsarray-6
spec@arb_shader_texture_image_samples@texturesamples@gs-sampler2dmsarray-8
spec@arb_shader_texture_image_samples@texturesamples@gs-usampler2dms-16
spec@arb_shader_texture_image_samples@texturesamples@gs-usampler2dms-32
spec@arb_shader_texture_image_samples@texturesamples@gs-usampler2dms-6
spec@arb_shader_texture_image_samples@texturesamples@gs-usampler2dms-8
spec@arb_shader_texture_image_samples@texturesamples@gs-usampler2dmsarray-16
spec@arb_shader_texture_image_samples@texturesamples@gs-usampler2dmsarray-32
spec@arb_shader_texture_image_samples@texturesamples@gs-usampler2dmsarray-6
spec@arb_shader_texture_image_samples@texturesamples@gs-usampler2dmsarray-8
spec@arb_shader_texture_image_samples@texturesamples@vs-isampler2dms-16
spec@arb_shader_texture_image_samples@texturesamples@vs-isampler2dms-32
spec@arb_shader_texture_image_samples@texturesamples@vs-isampler2dms-6
spec@arb_shader_texture_image_samples@texturesamples@vs-isampler2dms-8
spec@arb_shader_texture_image_samples@texturesamples@vs-isampler2dmsarray-16
spec@arb_shader_texture_image_samples@texturesamples@vs-isampler2dmsarray-32
spec@arb_shader_texture_image_samples@texturesamples@vs-isampler2dmsarray-6
spec@arb_shader_texture_image_samples@texturesamples@vs-isampler2dmsarray-8
spec@arb_shader_texture_image_samples@texturesamples@vs-sampler2dms-16
spec@arb_shader_texture_image_samples@texturesamples@vs-sampler2dms-32
spec@arb_shader_texture_image_samples@texturesamples@vs-sampler2dms-6
spec@arb_shader_texture_image_samples@texturesamples@vs-sampler2dms-8
spec@arb_shader_texture_image_samples@texturesamples@vs-sampler2dmsarray-16
spec@arb_shader_texture_image_samples@texturesamples@vs-sampler2dmsarray-32
spec@arb_shader_texture_image_samples@texturesamples@vs-sampler2dmsarray-6
spec@arb_shader_texture_image_samples@texturesamples@vs-sampler2dmsarray-8
spec@arb_shader_texture_image_samples@texturesamples@vs-usampler2dms-16
spec@arb_shader_texture_image_samples@texturesamples@vs-usampler2dms-32
spec@arb_shader_texture_image_samples@texturesamples@vs-usampler2dms-6
spec@arb_shader_texture_image_samples@texturesamples@vs-usampler2dms-8
spec@arb_shader_texture_image_samples@texturesamples@vs-usampler2dmsarray-16
spec@arb_shader_texture_image_samples@texturesamples@vs-usampler2dmsarray-32
spec@arb_shader_texture_image_samples@texturesamples@vs-usampler2dmsarray-6
spec@arb_shader_texture_image_samples@texturesamples@vs-usampler2dmsarray-8
spec@arb_texture_cube_map@copyteximage cube samples=16
spec@arb_texture_cube_map@copyteximage cube samples=32
spec@arb_texture_cube_map@copyteximage cube samples=6
spec@arb_texture_cube_map@copyteximage cube samples=8
spec@arb_texture_float@multisample-formats 16 gl_arb_texture_float
spec@arb_texture_float@multisample-formats 32 gl_arb_texture_float
spec@arb_texture_float@multisample-formats 6 gl_arb_texture_float
spec@arb_texture_float@multisample-formats 8 gl_arb_texture_float
spec@arb_texture_multisample@arb_texture_multisample-texelfetch 16
spec@arb_texture_multisample@arb_texture_multisample-texelfetch 32
spec@arb_texture_multisample@arb_texture_multisample-texelfetch 6
spec@arb_texture_multisample@arb_texture_multisample-texelfetch 8
spec@arb_texture_multisample@fb-completeness@16
spec@arb_texture_multisample@fb-completeness@32
spec@arb_texture_multisample@fb-completeness@6
spec@arb_texture_multisample@fb-completeness@8
spec@arb_texture_multisample@sample-position@16
spec@arb_texture_multisample@sample-position@32
spec@arb_texture_multisample@sample-position@6
spec@arb_texture_multisample@sample-position@8
spec@arb_texture_multisample@texelfetch@16-fs-isampler2dms
spec@arb_texture_multisample@texelfetch@16-fs-isampler2dmsarray
spec@arb_texture_multisample@texelfetch@16-fs-sampler2dms
spec@arb_texture_multisample@texelfetch@16-fs-sampler2dmsarray
spec@arb_texture_multisample@texelfetch@16-fs-usampler2dms
spec@arb_texture_multisample@texelfetch@16-fs-usampler2dmsarray
spec@arb_texture_multisample@texelfetch@16-gs-isampler2dms
spec@arb_texture_multisample@texelfetch@16-gs-isampler2dmsarray
spec@arb_texture_multisample@texelfetch@16-gs-sampler2dms
spec@arb_texture_multisample@texelfetch@16-gs-sampler2dmsarray
spec@arb_texture_multisample@texelfetch@16-gs-usampler2dms
spec@arb_texture_multisample@texelfetch@16-gs-usampler2dmsarray
spec@arb_texture_multisample@texelfetch@16-vs-isampler2dms
spec@arb_texture_multisample@texelfetch@16-vs-isampler2dmsarray
spec@arb_texture_multisample@texelfetch@16-vs-sampler2dms
spec@arb_texture_multisample@texelfetch@16-vs-sampler2dmsarray
spec@arb_texture_multisample@texelfetch@16-vs-usampler2dms
spec@arb_texture_multisample@texelfetch@16-vs-usampler2dmsarray
spec@arb_texture_multisample@texelfetch@32-fs-isampler2dms
spec@arb_texture_multisample@texelfetch@32-fs-isampler2dmsarray
spec@arb_texture_multisample@texelfetch@32-fs-sampler2dms
spec@arb_texture_multisample@texelfetch@32-fs-sampler2dmsarray
spec@arb_texture_multisample@texelfetch@32-fs-usampler2dms
spec@arb_texture_multisample@texelfetch@32-fs-usampler2dmsarray
spec@arb_texture_multisample@texelfetch@32-gs-isampler2dms
spec@arb_texture_multisample@texelfetch@32-gs-isampler2dmsarray
spec@arb_texture_multisample@texelfetch@32-gs-sampler2dms
spec@arb_texture_multisample@texelfetch@32-gs-sampler2dmsarray
spec@arb_texture_multisample@texelfetch@32-gs-usampler2dms
spec@arb_texture_multisample@texelfetch@32-gs-usampler2dmsarray
spec@arb_texture_multisample@texelfetch@32-vs-isampler2dms
spec@arb_texture_multisample@texelfetch@32-vs-isampler2dmsarray
spec@arb_texture_multisample@texelfetch@32-vs-sampler2dms
spec@arb_texture_multisample@texelfetch@32-vs-sampler2dmsarray
spec@arb_texture_multisample@texelfetch@32-vs-usampler2dms
spec@arb_texture_multisample@texelfetch@32-vs-usampler2dmsarray
spec@arb_texture_multisample@texelfetch@6-fs-isampler2dms
spec@arb_texture_multisample@texelfetch@6-fs-isampler2dmsarray
spec@arb_texture_multisample@texelfetch@6-fs-sampler2dms
spec@arb_texture_multisample@texelfetch@6-fs-sampler2dmsarray
spec@arb_texture_multisample@texelfetch@6-fs-usampler2dms
spec@arb_texture_multisample@texelfetch@6-fs-usampler2dmsarray
spec@arb_texture_multisample@texelfetch@6-gs-isampler2dms
spec@arb_texture_multisample@texelfetch@6-gs-isampler2dmsarray
spec@arb_texture_multisample@texelfetch@6-gs-sampler2dms
spec@arb_texture_multisample@texelfetch@6-gs-sampler2dmsarray
spec@arb_texture_multisample@texelfetch@6-gs-usampler2dms
spec@arb_texture_multisample@texelfetch@6-gs-usampler2dmsarray
spec@arb_texture_multisample@texelfetch@6-vs-isampler2dms
spec@arb_texture_multisample@texelfetch@6-vs-isampler2dmsarray
spec@arb_texture_multisample@texelfetch@6-vs-sampler2dms
spec@arb_texture_multisample@texelfetch@6-vs-sampler2dmsarray
spec@arb_texture_multisample@texelfetch@6-vs-usampler2dms
spec@arb_texture_multisample@texelfetch@6-vs-usampler2dmsarray
spec@arb_texture_multisample@texelfetch@8-fs-isampler2dms
spec@arb_texture_multisample@texelfetch@8-fs-isampler2dmsarray
spec@arb_texture_multisample@texelfetch@8-fs-sampler2dms
spec@arb_texture_multisample@texelfetch@8-fs-sampler2dmsarray
spec@arb_texture_multisample@texelfetch@8-fs-usampler2dms
spec@arb_texture_multisample@texelfetch@8-fs-usampler2dmsarray
spec@arb_texture_multisample@texelfetch@8-gs-isampler2dms
spec@arb_texture_multisample@texelfetch@8-gs-isampler2dmsarray
spec@arb_texture_multisample@texelfetch@8-gs-sampler2dms
spec@arb_texture_multisample@texelfetch@8-gs-sampler2dmsarray
spec@arb_texture_multisample@texelfetch@8-gs-usampler2dms
spec@arb_texture_multisample@texelfetch@8-gs-usampler2dmsarray
spec@arb_texture_multisample@texelfetch@8-vs-isampler2dms
spec@arb_texture_multisample@texelfetch@8-vs-isampler2dmsarray
spec@arb_texture_multisample@texelfetch@8-vs-sampler2dms
spec@arb_texture_multisample@texelfetch@8-vs-sampler2dmsarray
spec@arb_texture_multisample@texelfetch@8-vs-usampler2dms
spec@arb_texture_multisample@texelfetch@8-vs-usampler2dmsarray
spec@arb_texture_rectangle@copyteximage rect samples=16
spec@arb_texture_rectangle@copyteximage rect samples=32
spec@arb_texture_rectangle@copyteximage rect samples=6
spec@arb_texture_rectangle@copyteximage rect samples=8
spec@arb_texture_rg@multisample-formats 16 gl_arb_texture_rg
spec@arb_texture_rg@multisample-formats 16 gl_arb_texture_rg-float
spec@arb_texture_rg@multisample-formats 16 gl_arb_texture_rg-int
spec@arb_texture_rg@multisample-formats 32 gl_arb_texture_rg
spec@arb_texture_rg@multisample-formats 32 gl_arb_texture_rg-float
spec@arb_texture_rg@multisample-formats 32 gl_arb_texture_rg-int
spec@arb_texture_rg@multisample-formats 6 gl_arb_texture_rg
spec@arb_texture_rg@multisample-formats 6 gl_arb_texture_rg-float
spec@arb_texture_rg@multisample-formats 6 gl_arb_texture_rg-int
spec@arb_texture_rg@multisample-formats 8 gl_arb_texture_rg
spec@arb_texture_rg@multisample-formats 8 gl_arb_texture_rg-float
spec@arb_texture_rg@multisample-formats 8 gl_arb_texture_rg-int
spec@arm_shader_framebuffer_fetch_depth_stencil@arm_shader_framebuffer_fetch_depth_stencil gl_depth24_stencil8 16
spec@arm_shader_framebuffer_fetch_depth_stencil@arm_shader_framebuffer_fetch_depth_stencil gl_depth24_stencil8 8
spec@arm_shader_framebuffer_fetch_depth_stencil@arm_shader_framebuffer_fetch_depth_stencil gl_depth32f_stencil8 16
spec@arm_shader_framebuffer_fetch_depth_stencil@arm_shader_framebuffer_fetch_depth_stencil gl_depth32f_stencil8 8
spec@arm_shader_framebuffer_fetch_depth_stencil@arm_shader_framebuffer_fetch_depth_stencil gl_depth_component16 16
spec@arm_shader_framebuffer_fetch_depth_stencil@arm_shader_framebuffer_fetch_depth_stencil gl_depth_component16 8
spec@arm_shader_framebuffer_fetch_depth_stencil@arm_shader_framebuffer_fetch_depth_stencil gl_depth_component24 16
spec@arm_shader_framebuffer_fetch_depth_stencil@arm_shader_framebuffer_fetch_depth_stencil gl_depth_component24 8
spec@arm_shader_framebuffer_fetch_depth_stencil@arm_shader_framebuffer_fetch_depth_stencil gl_depth_component32f 16
spec@arm_shader_framebuffer_fetch_depth_stencil@arm_shader_framebuffer_fetch_depth_stencil gl_depth_component32f 8
spec@arm_shader_framebuffer_fetch_depth_stencil@arm_shader_framebuffer_fetch_depth_stencil gl_stencil_index8 16
spec@arm_shader_framebuffer_fetch_depth_stencil@arm_shader_framebuffer_fetch_depth_stencil gl_stencil_index8 8
spec@ext_framebuffer_multisample@accuracy 16 color
spec@ext_framebuffer_multisample@accuracy 16 color depthstencil
spec@ext_framebuffer_multisample@accuracy 16 color depthstencil linear
spec@ext_framebuffer_multisample@accuracy 16 color linear
spec@ext_framebuffer_multisample@accuracy 16 color small
spec@ext_framebuffer_multisample@accuracy 16 color small depthstencil
spec@ext_framebuffer_multisample@accuracy 16 color small depthstencil linear
spec@ext_framebuffer_multisample@accuracy 16 color small linear
spec@ext_framebuffer_multisample@accuracy 16 depth_draw
spec@ext_framebuffer_multisample@accuracy 16 depth_draw depthstencil
spec@ext_framebuffer_multisample@accuracy 16 depth_draw small
spec@ext_framebuffer_multisample@accuracy 16 depth_draw small depthstencil
spec@ext_framebuffer_multisample@accuracy 16 depth_resolve
spec@ext_framebuffer_multisample@accuracy 16 depth_resolve depthstencil
spec@ext_framebuffer_multisample@accuracy 16 depth_resolve small
spec@ext_framebuffer_multisample@accuracy 16 depth_resolve small depthstencil
spec@ext_framebuffer_multisample@accuracy 16 srgb
spec@ext_framebuffer_multisample@accuracy 16 srgb depthstencil
spec@ext_framebuffer_multisample@accuracy 16 srgb depthstencil linear
spec@ext_framebuffer_multisample@accuracy 16 srgb linear
spec@ext_framebuffer_multisample@accuracy 16 srgb small
spec@ext_framebuffer_multisample@accuracy 16 srgb small depthstencil
spec@ext_framebuffer_multisample@accuracy 16 srgb small depthstencil linear
spec@ext_framebuffer_multisample@accuracy 16 srgb small linear
spec@ext_framebuffer_multisample@accuracy 16 stencil_draw
spec@ext_framebuffer_multisample@accuracy 16 stencil_draw depthstencil
spec@ext_framebuffer_multisample@accuracy 16 stencil_draw small
spec@ext_framebuffer_multisample@accuracy 16 stencil_draw small depthstencil
spec@ext_framebuffer_multisample@accuracy 16 stencil_resolve
spec@ext_framebuffer_multisample@accuracy 16 stencil_resolve depthstencil
spec@ext_framebuffer_multisample@accuracy 16 stencil_resolve small
spec@ext_framebuffer_multisample@accuracy 16 stencil_resolve small depthstencil
spec@ext_framebuffer_multisample@accuracy 32 color
spec@ext_framebuffer_multisample@accuracy 32 color depthstencil
spec@ext_framebuffer_multisample@accuracy 32 color depthstencil linear
spec@ext_framebuffer_multisample@accuracy 32 color linear
spec@ext_framebuffer_multisample@accuracy 32 color small
spec@ext_framebuffer_multisample@accuracy 32 color small depthstencil
spec@ext_framebuffer_multisample@accuracy 32 color small depthstencil linear
spec@ext_framebuffer_multisample@accuracy 32 color small linear
spec@ext_framebuffer_multisample@accuracy 32 depth_draw
spec@ext_framebuffer_multisample@accuracy 32 depth_draw depthstencil
spec@ext_framebuffer_multisample@accuracy 32 depth_draw small
spec@ext_framebuffer_multisample@accuracy 32 depth_draw small depthstencil
spec@ext_framebuffer_multisample@accuracy 32 depth_resolve
spec@ext_framebuffer_multisample@accuracy 32 depth_resolve depthstencil
spec@ext_framebuffer_multisample@accuracy 32 depth_resolve small
spec@ext_framebuffer_multisample@accuracy 32 depth_resolve small depthstencil
spec@ext_framebuffer_multisample@accuracy 32 srgb
spec@ext_framebuffer_multisample@accuracy 32 srgb depthstencil
spec@ext_framebuffer_multisample@accuracy 32 srgb depthstencil linear
spec@ext_framebuffer_multisample@accuracy 32 srgb linear
spec@ext_framebuffer_multisample@accuracy 32 srgb small
spec@ext_framebuffer_multisample@accuracy 32 srgb small depthstencil
spec@ext_framebuffer_multisample@accuracy 32 srgb small depthstencil linear
spec@ext_framebuffer_multisample@accuracy 32 srgb small linear
spec@ext_framebuffer_multisample@accuracy 32 stencil_draw
spec@ext_framebuffer_multisample@accuracy 32 stencil_draw depthstencil
spec@ext_framebuffer_multisample@accuracy 32 stencil_draw small
spec@ext_framebuffer_multisample@accuracy 32 stencil_draw small depthstencil
spec@ext_framebuffer_multisample@accuracy 32 stencil_resolve
spec@ext_framebuffer_multisample@accuracy 32 stencil_resolve depthstencil
spec@ext_framebuffer_multisample@accuracy 32 stencil_resolve small
spec@ext_framebuffer_multisample@accuracy 32 stencil_resolve small depthstencil
spec@ext_framebuffer_multisample@accuracy 6 color
spec@ext_framebuffer_multisample@accuracy 6 color depthstencil
spec@ext_framebuffer_multisample@accuracy 6 color depthstencil linear
spec@ext_framebuffer_multisample@accuracy 6 color linear
spec@ext_framebuffer_multisample@accuracy 6 color small
spec@ext_framebuffer_multisample@accuracy 6 color small depthstencil
spec@ext_framebuffer_multisample@accuracy 6 color small depthstencil linear
spec@ext_framebuffer_multisample@accuracy 6 color small linear
spec@ext_framebuffer_multisample@accuracy 6 depth_draw
spec@ext_framebuffer_multisample@accuracy 6 depth_draw depthstencil
spec@ext_framebuffer_multisample@accuracy 6 depth_draw small
spec@ext_framebuffer_multisample@accuracy 6 depth_draw small depthstencil
spec@ext_framebuffer_multisample@accuracy 6 depth_resolve
spec@ext_framebuffer_multisample@accuracy 6 depth_resolve depthstencil
spec@ext_framebuffer_multisample@accuracy 6 depth_resolve small
spec@ext_framebuffer_multisample@accuracy 6 depth_resolve small depthstencil
spec@ext_framebuffer_multisample@accuracy 6 srgb
spec@ext_framebuffer_multisample@accuracy 6 srgb depthstencil
spec@ext_framebuffer_multisample@accuracy 6 srgb depthstencil linear
spec@ext_framebuffer_multisample@accuracy 6 srgb linear
spec@ext_framebuffer_multisample@accuracy 6 srgb small
spec@ext_framebuffer_multisample@accuracy 6 srgb small depthstencil
spec@ext_framebuffer_multisample@accuracy 6 srgb small depthstencil linear
spec@ext_framebuffer_multisample@accuracy 6 srgb small linear
spec@ext_framebuffer_multisample@accuracy 6 stencil_draw
spec@ext_framebuffer_multisample@accuracy 6 stencil_draw depthstencil
spec@ext_framebuffer_multisample@accuracy 6 stencil_draw small
spec@ext_framebuffer_multisample@accuracy 6 stencil_draw small depthstencil
spec@ext_framebuffer_multisample@accuracy 6 stencil_resolve
spec@ext_framebuffer_multisample@accuracy 6 stencil_resolve depthstencil
spec@ext_framebuffer_multisample@accuracy 6 stencil_resolve small
spec@ext_framebuffer_multisample@accuracy 6 stencil_resolve small depthstencil
spec@ext_framebuffer_multisample@accuracy 8 color
spec@ext_framebuffer_multisample@accuracy 8 color depthstencil
spec@ext_framebuffer_multisample@accuracy 8 color depthstencil linear
spec@ext_framebuffer_multisample@accuracy 8 color linear
spec@ext_framebuffer_multisample@accuracy 8 color small
spec@ext_framebuffer_multisample@accuracy 8 color small depthstencil
spec@ext_framebuffer_multisample@accuracy 8 color small depthstencil linear
spec@ext_framebuffer_multisample@accuracy 8 color small linear
spec@ext_framebuffer_multisample@accuracy 8 depth_draw
spec@ext_framebuffer_multisample@accuracy 8 depth_draw depthstencil
spec@ext_framebuffer_multisample@accuracy 8 depth_draw small
spec@ext_framebuffer_multisample@accuracy 8 depth_draw small depthstencil
spec@ext_framebuffer_multisample@accuracy 8 depth_resolve
spec@ext_framebuffer_multisample@accuracy 8 depth_resolve depthstencil
spec@ext_framebuffer_multisample@accuracy 8 depth_resolve small
spec@ext_framebuffer_multisample@accuracy 8 depth_resolve small depthstencil
spec@ext_framebuffer_multisample@accuracy 8 srgb
spec@ext_framebuffer_multisample@accuracy 8 srgb depthstencil
spec@ext_framebuffer_multisample@accuracy 8 srgb depthstencil linear
spec@ext_framebuffer_multisample@accuracy 8 srgb linear
spec@ext_framebuffer_multisample@accuracy 8 srgb small
spec@ext_framebuffer_multisample@accuracy 8 srgb small depthstencil
spec@ext_framebuffer_multisample@accuracy 8 srgb small depthstencil linear
spec@ext_framebuffer_multisample@accuracy 8 srgb small linear
spec@ext_framebuffer_multisample@accuracy 8 stencil_draw
spec@ext_framebuffer_multisample@accuracy 8 stencil_draw depthstencil
spec@ext_framebuffer_multisample@accuracy 8 stencil_draw small
spec@ext_framebuffer_multisample@accuracy 8 stencil_draw small depthstencil
spec@ext_framebuffer_multisample@accuracy 8 stencil_resolve
spec@ext_framebuffer_multisample@accuracy 8 stencil_resolve depthstencil
spec@ext_framebuffer_multisample@accuracy 8 stencil_resolve small
spec@ext_framebuffer_multisample@accuracy 8 stencil_resolve small depthstencil
spec@ext_framebuffer_multisample@alpha-blending-after-rendering 16
spec@ext_framebuffer_multisample@alpha-blending-after-rendering 32
spec@ext_framebuffer_multisample@alpha-blending-after-rendering 6
spec@ext_framebuffer_multisample@alpha-blending-after-rendering 8
spec@ext_framebuffer_multisample@alpha-to-coverage-dual-src-blend 16
spec@ext_framebuffer_multisample@alpha-to-coverage-dual-src-blend 32
spec@ext_framebuffer_multisample@alpha-to-coverage-dual-src-blend 6
spec@ext_framebuffer_multisample@alpha-to-coverage-dual-src-blend 8
spec@ext_framebuffer_multisample@alpha-to-coverage-no-draw-buffer-zero 16
spec@ext_framebuffer_multisample@alpha-to-coverage-no-draw-buffer-zero 32
spec@ext_framebuffer_multisample@alpha-to-coverage-no-draw-buffer-zero 6
spec@ext_framebuffer_multisample@alpha-to-coverage-no-draw-buffer-zero 8
spec@ext_framebuffer_multisample@alpha-to-coverage-no-draw-buffer-zero-write 16
spec@ext_framebuffer_multisample@alpha-to-coverage-no-draw-buffer-zero-write 32
spec@ext_framebuffer_multisample@alpha-to-coverage-no-draw-buffer-zero-write 6
spec@ext_framebuffer_multisample@alpha-to-coverage-no-draw-buffer-zero-write 8
spec@ext_framebuffer_multisample@alpha-to-one-dual-src-blend 16
spec@ext_framebuffer_multisample@alpha-to-one-dual-src-blend 32
spec@ext_framebuffer_multisample@alpha-to-one-dual-src-blend 6
spec@ext_framebuffer_multisample@alpha-to-one-dual-src-blend 8
spec@ext_framebuffer_multisample@alpha-to-one-msaa-disabled 16
spec@ext_framebuffer_multisample@alpha-to-one-msaa-disabled 32
spec@ext_framebuffer_multisample@alpha-to-one-msaa-disabled 6
spec@ext_framebuffer_multisample@alpha-to-one-msaa-disabled 8
spec@ext_framebuffer_multisample@bitmap 16
spec@ext_framebuffer_multisample@bitmap 32
spec@ext_framebuffer_multisample@bitmap 6
spec@ext_framebuffer_multisample@bitmap 8
spec@ext_framebuffer_multisample@blit-flipped 16 x
spec@ext_framebuffer_multisample@blit-flipped 16 y
spec@ext_framebuffer_multisample@blit-flipped 32 x
spec@ext_framebuffer_multisample@blit-flipped 32 y
spec@ext_framebuffer_multisample@blit-flipped 6 x
spec@ext_framebuffer_multisample@blit-flipped 6 y
spec@ext_framebuffer_multisample@blit-flipped 8 x
spec@ext_framebuffer_multisample@blit-flipped 8 y
spec@ext_framebuffer_multisample@blit-multiple-render-targets 16
spec@ext_framebuffer_multisample@blit-multiple-render-targets 32
spec@ext_framebuffer_multisample@blit-multiple-render-targets 6
spec@ext_framebuffer_multisample@blit-multiple-render-targets 8
spec@ext_framebuffer_multisample@clear 16 color
spec@ext_framebuffer_multisample@clear 16 depth
spec@ext_framebuffer_multisample@clear 16 stencil
spec@ext_framebuffer_multisample@clear 32 color
spec@ext_framebuffer_multisample@clear 32 depth
spec@ext_framebuffer_multisample@clear 32 stencil
spec@ext_framebuffer_multisample@clear 6 color
spec@ext_framebuffer_multisample@clear 6 depth
spec@ext_framebuffer_multisample@clear 6 stencil
spec@ext_framebuffer_multisample@clear 8 color
spec@ext_framebuffer_multisample@clear 8 depth
spec@ext_framebuffer_multisample@clear 8 stencil
spec@ext_framebuffer_multisample@clip-and-scissor-blit 16 downsample
spec@ext_framebuffer_multisample@clip-and-scissor-blit 16 msaa
spec@ext_framebuffer_multisample@clip-and-scissor-blit 16 normal
spec@ext_framebuffer_multisample@clip-and-scissor-blit 16 upsample
spec@ext_framebuffer_multisample@clip-and-scissor-blit 32 downsample
spec@ext_framebuffer_multisample@clip-and-scissor-blit 32 msaa
spec@ext_framebuffer_multisample@clip-and-scissor-blit 32 normal
spec@ext_framebuffer_multisample@clip-and-scissor-blit 32 upsample
spec@ext_framebuffer_multisample@clip-and-scissor-blit 6 downsample
spec@ext_framebuffer_multisample@clip-and-scissor-blit 6 msaa
spec@ext_framebuffer_multisample@clip-and-scissor-blit 6 normal
spec@ext_framebuffer_multisample@clip-and-scissor-blit 6 upsample
spec@ext_framebuffer_multisample@clip-and-scissor-blit 8 downsample
spec@ext_framebuffer_multisample@clip-and-scissor-blit 8 msaa
spec@ext_framebuffer_multisample@clip-and-scissor-blit 8 normal
spec@ext_framebuffer_multisample@clip-and-scissor-blit 8 upsample
spec@ext_framebuffer_multisample@draw-buffers-alpha-to-coverage 16
spec@ext_framebuffer_multisample@draw-buffers-alpha-to-coverage 32
spec@ext_framebuffer_multisample@draw-buffers-alpha-to-coverage 6
spec@ext_framebuffer_multisample@draw-buffers-alpha-to-coverage 8
spec@ext_framebuffer_multisample@draw-buffers-alpha-to-one 16
spec@ext_framebuffer_multisample@draw-buffers-alpha-to-one 32
spec@ext_framebuffer_multisample@draw-buffers-alpha-to-one 6
spec@ext_framebuffer_multisample@draw-buffers-alpha-to-one 8
spec@ext_framebuffer_multisample@formats 16
spec@ext_framebuffer_multisample@formats 32
spec@ext_framebuffer_multisample@formats 6
spec@ext_framebuffer_multisample@formats 8
spec@ext_framebuffer_multisample@int-draw-buffers-alpha-to-coverage 16
spec@ext_framebuffer_multisample@int-draw-buffers-alpha-to-coverage 32
spec@ext_framebuffer_multisample@int-draw-buffers-alpha-to-coverage 6
spec@ext_framebuffer_multisample@int-draw-buffers-alpha-to-coverage 8
spec@ext_framebuffer_multisample@int-draw-buffers-alpha-to-one 16
spec@ext_framebuffer_multisample@int-draw-buffers-alpha-to-one 32
spec@ext_framebuffer_multisample@int-draw-buffers-alpha-to-one 6
spec@ext_framebuffer_multisample@int-draw-buffers-alpha-to-one 8
spec@ext_framebuffer_multisample@interpolation 16 centroid-deriv
spec@ext_framebuffer_multisample@interpolation 16 centroid-deriv-disabled
spec@ext_framebuffer_multisample@interpolation 16 centroid-disabled
spec@ext_framebuffer_multisample@interpolation 16 centroid-edges
spec@ext_framebuffer_multisample@interpolation 16 non-centroid-deriv
spec@ext_framebuffer_multisample@interpolation 16 non-centroid-deriv-disabled
spec@ext_framebuffer_multisample@interpolation 16 non-centroid-disabled
spec@ext_framebuffer_multisample@interpolation 32 centroid-deriv
spec@ext_framebuffer_multisample@interpolation 32 centroid-deriv-disabled
spec@ext_framebuffer_multisample@interpolation 32 centroid-disabled
spec@ext_framebuffer_multisample@interpolation 32 centroid-edges
spec@ext_framebuffer_multisample@interpolation 32 non-centroid-deriv
spec@ext_framebuffer_multisample@interpolation 32 non-centroid-deriv-disabled
spec@ext_framebuffer_multisample@interpolation 32 non-centroid-disabled
spec@ext_framebuffer_multisample@interpolation 6 centroid-deriv
spec@ext_framebuffer_multisample@interpolation 6 centroid-deriv-disabled
spec@ext_framebuffer_multisample@interpolation 6 centroid-disabled
spec@ext_framebuffer_multisample@interpolation 6 centroid-edges
spec@ext_framebuffer_multisample@interpolation 6 non-centroid-deriv
spec@ext_framebuffer_multisample@interpolation 6 non-centroid-deriv-disabled
spec@ext_framebuffer_multisample@interpolation 6 non-centroid-disabled
spec@ext_framebuffer_multisample@interpolation 8 centroid-deriv
spec@ext_framebuffer_multisample@interpolation 8 centroid-deriv-disabled
spec@ext_framebuffer_multisample@interpolation 8 centroid-disabled
spec@ext_framebuffer_multisample@interpolation 8 centroid-edges
spec@ext_framebuffer_multisample@interpolation 8 non-centroid-deriv
spec@ext_framebuffer_multisample@interpolation 8 non-centroid-deriv-disabled
spec@ext_framebuffer_multisample@interpolation 8 non-centroid-disabled
spec@ext_framebuffer_multisample@line-smooth 16
spec@ext_framebuffer_multisample@line-smooth 32
spec@ext_framebuffer_multisample@line-smooth 6
spec@ext_framebuffer_multisample@line-smooth 8
spec@ext_framebuffer_multisample@multisample-blit 16 color
spec@ext_framebuffer_multisample@multisample-blit 16 color linear
spec@ext_framebuffer_multisample@multisample-blit 16 depth
spec@ext_framebuffer_multisample@multisample-blit 16 stencil
spec@ext_framebuffer_multisample@multisample-blit 32 color
spec@ext_framebuffer_multisample@multisample-blit 32 color linear
spec@ext_framebuffer_multisample@multisample-blit 32 depth
spec@ext_framebuffer_multisample@multisample-blit 32 stencil
spec@ext_framebuffer_multisample@multisample-blit 6 color
spec@ext_framebuffer_multisample@multisample-blit 6 color linear
spec@ext_framebuffer_multisample@multisample-blit 6 depth
spec@ext_framebuffer_multisample@multisample-blit 6 stencil
spec@ext_framebuffer_multisample@multisample-blit 8 color
spec@ext_framebuffer_multisample@multisample-blit 8 color linear
spec@ext_framebuffer_multisample@multisample-blit 8 depth
spec@ext_framebuffer_multisample@multisample-blit 8 stencil
spec@ext_framebuffer_multisample@no-color 16 depth combined
spec@ext_framebuffer_multisample@no-color 16 depth separate
spec@ext_framebuffer_multisample@no-color 16 depth single
spec@ext_framebuffer_multisample@no-color 16 depth-computed combined
spec@ext_framebuffer_multisample@no-color 16 depth-computed separate
spec@ext_framebuffer_multisample@no-color 16 depth-computed single
spec@ext_framebuffer_multisample@no-color 16 stencil combined
spec@ext_framebuffer_multisample@no-color 16 stencil separate
spec@ext_framebuffer_multisample@no-color 16 stencil single
spec@ext_framebuffer_multisample@no-color 32 depth combined
spec@ext_framebuffer_multisample@no-color 32 depth separate
spec@ext_framebuffer_multisample@no-color 32 depth single
spec@ext_framebuffer_multisample@no-color 32 depth-computed combined
spec@ext_framebuffer_multisample@no-color 32 depth-computed separate
spec@ext_framebuffer_multisample@no-color 32 depth-computed single
spec@ext_framebuffer_multisample@no-color 32 stencil combined
spec@ext_framebuffer_multisample@no-color 32 stencil separate
spec@ext_framebuffer_multisample@no-color 32 stencil single
spec@ext_framebuffer_multisample@no-color 6 depth combined
spec@ext_framebuffer_multisample@no-color 6 depth separate
spec@ext_framebuffer_multisample@no-color 6 depth single
spec@ext_framebuffer_multisample@no-color 6 depth-computed combined
spec@ext_framebuffer_multisample@no-color 6 depth-computed separate
spec@ext_framebuffer_multisample@no-color 6 depth-computed single
spec@ext_framebuffer_multisample@no-color 6 stencil combined
spec@ext_framebuffer_multisample@no-color 6 stencil separate
spec@ext_framebuffer_multisample@no-color 6 stencil single
spec@ext_framebuffer_multisample@no-color 8 depth combined
spec@ext_framebuffer_multisample@no-color 8 depth separate
spec@ext_framebuffer_multisample@no-color 8 depth single
spec@ext_framebuffer_multisample@no-color 8 depth-computed combined
spec@ext_framebuffer_multisample@no-color 8 depth-computed separate
spec@ext_framebuffer_multisample@no-color 8 depth-computed single
spec@ext_framebuffer_multisample@no-color 8 stencil combined
spec@ext_framebuffer_multisample@no-color 8 stencil separate
spec@ext_framebuffer_multisample@no-color 8 stencil single
spec@ext_framebuffer_multisample@point-smooth 16
spec@ext_framebuffer_multisample@point-smooth 32
spec@ext_framebuffer_multisample@point-smooth 6
spec@ext_framebuffer_multisample@point-smooth 8
spec@ext_framebuffer_multisample@polygon-smooth 16
spec@ext_framebuffer_multisample@polygon-smooth 32
spec@ext_framebuffer_multisample@polygon-smooth 6
spec@ext_framebuffer_multisample@polygon-smooth 8
spec@ext_framebuffer_multisample@polygon-stipple 16
spec@ext_framebuffer_multisample@polygon-stipple 32
spec@ext_framebuffer_multisample@polygon-stipple 6
spec@ext_framebuffer_multisample@polygon-stipple 8
spec@ext_framebuffer_multisample@sample-alpha-to-coverage 16 color
spec@ext_framebuffer_multisample@sample-alpha-to-coverage 16 depth
spec@ext_framebuffer_multisample@sample-alpha-to-coverage 32 color
spec@ext_framebuffer_multisample@sample-alpha-to-coverage 32 depth
spec@ext_framebuffer_multisample@sample-alpha-to-coverage 6 color
spec@ext_framebuffer_multisample@sample-alpha-to-coverage 6 depth
spec@ext_framebuffer_multisample@sample-alpha-to-coverage 8 color
spec@ext_framebuffer_multisample@sample-alpha-to-coverage 8 depth
spec@ext_framebuffer_multisample@sample-alpha-to-one 16
spec@ext_framebuffer_multisample@sample-alpha-to-one 32
spec@ext_framebuffer_multisample@sample-alpha-to-one 6
spec@ext_framebuffer_multisample@sample-alpha-to-one 8
spec@ext_framebuffer_multisample@sample-coverage 16 inverted
spec@ext_framebuffer_multisample@sample-coverage 16 non-inverted
spec@ext_framebuffer_multisample@sample-coverage 32 inverted
spec@ext_framebuffer_multisample@sample-coverage 32 non-inverted
spec@ext_framebuffer_multisample@sample-coverage 6 inverted
spec@ext_framebuffer_multisample@sample-coverage 6 non-inverted
spec@ext_framebuffer_multisample@sample-coverage 8 inverted
spec@ext_framebuffer_multisample@sample-coverage 8 non-inverted
spec@ext_framebuffer_multisample@turn-on-off 16
spec@ext_framebuffer_multisample@turn-on-off 32
spec@ext_framebuffer_multisample@turn-on-off 6
spec@ext_framebuffer_multisample@turn-on-off 8
spec@ext_framebuffer_multisample@unaligned-blit 16 color downsample
spec@ext_framebuffer_multisample@unaligned-blit 16 color msaa
spec@ext_framebuffer_multisample@unaligned-blit 16 color upsample
spec@ext_framebuffer_multisample@unaligned-blit 16 depth downsample
spec@ext_framebuffer_multisample@unaligned-blit 16 depth msaa
spec@ext_framebuffer_multisample@unaligned-blit 16 depth upsample
spec@ext_framebuffer_multisample@unaligned-blit 16 stencil downsample
spec@ext_framebuffer_multisample@unaligned-blit 16 stencil msaa
spec@ext_framebuffer_multisample@unaligned-blit 16 stencil upsample
spec@ext_framebuffer_multisample@unaligned-blit 32 color downsample
spec@ext_framebuffer_multisample@unaligned-blit 32 color msaa
spec@ext_framebuffer_multisample@unaligned-blit 32 color upsample
spec@ext_framebuffer_multisample@unaligned-blit 32 depth downsample
spec@ext_framebuffer_multisample@unaligned-blit 32 depth msaa
spec@ext_framebuffer_multisample@unaligned-blit 32 depth upsample
spec@ext_framebuffer_multisample@unaligned-blit 32 stencil downsample
spec@ext_framebuffer_multisample@unaligned-blit 32 stencil msaa
spec@ext_framebuffer_multisample@unaligned-blit 32 stencil upsample
spec@ext_framebuffer_multisample@unaligned-blit 6 color downsample
spec@ext_framebuffer_multisample@unaligned-blit 6 color msaa
spec@ext_framebuffer_multisample@unaligned-blit 6 color upsample
spec@ext_framebuffer_multisample@unaligned-blit 6 depth downsample
spec@ext_framebuffer_multisample@unaligned-blit 6 depth msaa
spec@ext_framebuffer_multisample@unaligned-blit 6 depth upsample
spec@ext_framebuffer_multisample@unaligned-blit 6 stencil downsample
spec@ext_framebuffer_multisample@unaligned-blit 6 stencil msaa
spec@ext_framebuffer_multisample@unaligned-blit 6 stencil upsample
spec@ext_framebuffer_multisample@unaligned-blit 8 color downsample
spec@ext_framebuffer_multisample@unaligned-blit 8 color msaa
spec@ext_framebuffer_multisample@unaligned-blit 8 color upsample
spec@ext_framebuffer_multisample@unaligned-blit 8 depth downsample
spec@ext_framebuffer_multisample@unaligned-blit 8 depth msaa
spec@ext_framebuffer_multisample@unaligned-blit 8 depth upsample
spec@ext_framebuffer_multisample@unaligned-blit 8 stencil downsample
spec@ext_framebuffer_multisample@unaligned-blit 8 stencil msaa
spec@ext_framebuffer_multisample@unaligned-blit 8 stencil upsample
spec@ext_framebuffer_multisample@upsample 16 color
spec@ext_framebuffer_multisample@upsample 16 color linear
spec@ext_framebuffer_multisample@upsample 16 depth
spec@ext_framebuffer_multisample@upsample 16 stencil
spec@ext_framebuffer_multisample@upsample 32 color
spec@ext_framebuffer_multisample@upsample 32 color linear
spec@ext_framebuffer_multisample@upsample 32 depth
spec@ext_framebuffer_multisample@upsample 32 stencil
spec@ext_framebuffer_multisample@upsample 6 color
spec@ext_framebuffer_multisample@upsample 6 color linear
spec@ext_framebuffer_multisample@upsample 6 depth
spec@ext_framebuffer_multisample@upsample 6 stencil
spec@ext_framebuffer_multisample@upsample 8 color
spec@ext_framebuffer_multisample@upsample 8 color linear
spec@ext_framebuffer_multisample@upsample 8 depth
spec@ext_framebuffer_multisample@upsample 8 stencil
spec@ext_framebuffer_multisample_blit_scaled@blit-scaled samples=16
spec@ext_framebuffer_multisample_blit_scaled@blit-scaled samples=16 with gl_texture_2d_multisample_array
spec@ext_framebuffer_multisample_blit_scaled@blit-scaled samples=32
spec@ext_framebuffer_multisample_blit_scaled@blit-scaled samples=32 with gl_texture_2d_multisample_array
spec@ext_framebuffer_multisample_blit_scaled@blit-scaled samples=6
spec@ext_framebuffer_multisample_blit_scaled@blit-scaled samples=6 with gl_texture_2d_multisample_array
spec@ext_framebuffer_multisample_blit_scaled@blit-scaled samples=8
spec@ext_framebuffer_multisample_blit_scaled@blit-scaled samples=8 with gl_texture_2d_multisample_array
spec@ext_packed_float@multisample-formats 16 gl_ext_packed_float
spec@ext_packed_float@multisample-formats 32 gl_ext_packed_float
spec@ext_packed_float@multisample-formats 6 gl_ext_packed_float
spec@ext_packed_float@multisample-formats 8 gl_ext_packed_float
spec@ext_shader_samples_identical@ext_shader_samples_identical-simple-fs 16
spec@ext_shader_samples_identical@ext_shader_samples_identical-simple-fs 32
spec@ext_shader_samples_identical@ext_shader_samples_identical-simple-fs 6
spec@ext_shader_samples_identical@ext_shader_samples_identical-simple-fs 8
spec@ext_texture_array@copyteximage 1d_array samples=16
spec@ext_texture_array@copyteximage 1d_array samples=32
spec@ext_texture_array@copyteximage 1d_array samples=6
spec@ext_texture_array@copyteximage 1d_array samples=8
spec@ext_texture_array@copyteximage 2d_array samples=16
spec@ext_texture_array@copyteximage 2d_array samples=32
spec@ext_texture_array@copyteximage 2d_array samples=6
spec@ext_texture_array@copyteximage 2d_array samples=8
spec@ext_texture_integer@multisample-formats 16 gl_ext_texture_integer
spec@ext_texture_integer@multisample-formats 32 gl_ext_texture_integer
spec@ext_texture_integer@multisample-formats 6 gl_ext_texture_integer
spec@ext_texture_integer@multisample-formats 8 gl_ext_texture_integer
spec@ext_texture_snorm@multisample-formats 16 gl_ext_texture_snorm
spec@ext_texture_snorm@multisample-formats 32 gl_ext_texture_snorm
spec@ext_texture_snorm@multisample-formats 6 gl_ext_texture_snorm
spec@ext_texture_snorm@multisample-formats 8 gl_ext_texture_snorm
spec@ext_texture_srgb@multisample-formats 16 gl_ext_texture_srgb
spec@ext_texture_srgb@multisample-formats 32 gl_ext_texture_srgb
spec@ext_texture_srgb@multisample-formats 6 gl_ext_texture_srgb
spec@ext_texture_srgb@multisample-formats 8 gl_ext_texture_srgb
spec@nv_alpha_to_coverage_dither_control@nv_alpha_to_coverage_dither_control 16
spec@nv_alpha_to_coverage_dither_control@nv_alpha_to_coverage_dither_control 8
spec@nv_copy_image@nv_copy_image-formats --samples=8
```

</details>


## W02 — Measured device-capability gaps other than sample count

**Class:** hardware-gated  
**Gate:** Two rows whose gate was established by running a purpose-built probe on this GPU rather than by reading a capability table: depth-bounds testing is a documented Metal 26 API that this device does not implement, and the fixed-function ASTC sRGB decoder differs from the reference codec by one sRGB code.  
**Tests affected:** 2

These two rows are kept as their own wall because they are the only places in the catalog where a hardware verdict rests on a functional probe rather than on a capability query, and because each would otherwise be filed misleadingly. Depth-bounds testing looks available: macOS 26 added -[MTLRenderCommandEncoder setDepthTestMinBound:maxBound:], the host SDK carries it, and respondsToSelector answers YES. A functional probe shows the fragment surviving in every case where the stored depth lies outside the requested bounds, and the Metal validation layer names the reason outright. A capability check that stopped at respondsToSelector would have concluded the opposite, which is precisely the failure mode this project has learned to guard against.

The ASTC row is a precision wall, not an absence. AppGL hands ASTC sRGB blocks straight to Metal as a native compressed pixel format and contains no CPU ASTC decoder at all, so the decode happens inside the GPU's fixed-function decompressor with no application-visible control. The measured delta against the reference encoder is three parts in 255 at the probed texel, marginally outside piglit's eight-bit tolerance. The only software escape is to decompress every ASTC texture on the CPU to match the reference bit for bit, which defeats the format, breaks the compressed-image round trip, and would be a regression rather than a fix.

Both are small, and both are worth stating in a public document precisely because they are the kind of result a reader would otherwise assume to be a defect.

**Evidence**

- Functional probe on this GPU: with setDepthTestMinBound:maxBound: set, fragments survive in all six cases where the stored depth lies outside the bounds; under the Metal validation layer the assertion names the device as not supporting depth bounds testing
- src/caps/GLCapabilities.mm:754-767 — ASTC sRGB internal formats map straight to the native Metal ASTC sRGB pixel formats; no CPU ASTC decoder exists anywhere in the tree
- Measured probe output for the ASTC row: expected 0.980392, observed 0.992157 — a single sRGB code at the source

**Apple documentation**

- metal/mtlrendercommandencoder/setdepthtestminbound:maxbound:.md
- metal/mtlpixelformat/astc_4x4_srgb.md

**Re-opens when:** Re-run the depth-bounds probe under the Metal validation layer on the target GPU; re-open if the unsupported-device assertion stops firing and the functional cases discard as specified. For ASTC, re-open only if a per-texel dump shows the delta is not confined to edge and void-extent texels, or exceeds one sRGB code at the source.

<details>
<summary>All 2 affected tests</summary>


*Piglit OpenGL — 2*

```
spec@ext_depth_bounds_test@depth_bounds
spec@khr_texture_compression_astc@miptree-gl srgb-fp
```

</details>


---

# platform-gated

macOS, Metal, or the window system forbids it, independently of what the GPU could do.


## W09 — Features with no expressible Metal counterpart

**Class:** platform-gated  
**Gate:** Three features whose defining primitive is absent from the Metal API and the Metal Standard Library, established by enumerating the relevant Metal types and by compiling probes: a rectangle rasterisation fill mode, a shader clock, and a per-primitive viewport broadcast mask.  
**Tests affected:** 10

These three are grouped because they share one gate class and one shape: the feature is not missing from AppGL, it is missing from the platform, and the evidence in each case is an enumeration or a compile rather than an argument.

Metal exposes rasterisation fill mode only as a triangle fill mode whose complete member set is fill and lines. GL_FILL_RECTANGLE_NV is a third rasterisation mode in which a triangle is rasterised as its axis-aligned bounding rectangle. Six of the ten rows in that family exist specifically to verify that non-triangle primitives ignore the mode, which rules out a blanket geometry-expansion emulation as a substitute.

The Metal Standard Library exposes no clock, timestamp or cycle-counter function; the vendored SPIRV-Cross MSL backend has no read-clock lowering; and the only front-end-accepted candidate builtin compiles as MSL but fails pipeline creation, with a control kernel in the same probe source running correctly. There is no monotonic per-invocation clock for AppGL to route to.

Metal's documented model sends each primitive to exactly one viewport, selected by a scalar viewport-array-index output. The core feature of NV_viewport_array2 is a viewport mask that broadcasts one primitive to an arbitrary subset of viewports in a single pass, and a mask does not reduce to a scalar index. Only the four execution and linker rows of that family are here; its nine compile-only rows need nothing but the advertised string and sit in the tractable advertisement entry, which is the split this wall's predicate encodes.

**Evidence**

- Metal type enumeration: the triangle fill mode enumeration has exactly two members, fill and lines; no conservative or coverage-expansion rasterisation state exists on the render pipeline descriptor or the render command encoder
- Probe on this device: a kernel using the candidate cycle-counter builtin compiles as MSL and then fails pipeline creation, while the control kernel in the same source runs and reports advancing counters
- third_party/SPIRV-Cross/spirv_msl.cpp — zero read-clock lowerings and no viewport-mask builtin case; positive control, the fine-derivative opcode is present
- src/shader/GeometryShaderEmulator.cpp:13556-13577 — the existing per-primitive viewport routing writes a single scalar index to every vertex of a primitive, which is exactly the model a mask cannot fit

**Apple documentation**

- metal/MTLTriangleFillMode.md
- metal/mtlrendercommandencoder/setViewports(_:).md

**Re-opens when:** Re-open per feature: if a Metal release adds a third triangle fill mode member; if the Metal Standard Library gains a clock or timestamp intrinsic, verified by re-running the clock probe until it reports advancing counters like its control; or if Metal gains a per-primitive viewport mask output.

<details>
<summary>All 10 affected tests</summary>


*Piglit shader — 2*

```
spec@arb_shader_clock@execution@clock
spec@arb_shader_clock@execution@clock2x32
```

*Piglit glslparser — 8*

```
spec@arb_shader_clock@preprocessor@enabled-compat.frag
spec@arb_shader_clock@preprocessor@enabled-compat.vert
spec@arb_shader_clock@preprocessor@enabled-core.comp
spec@arb_shader_clock@preprocessor@enabled-core.frag
spec@arb_shader_clock@preprocessor@enabled-core.geom
spec@arb_shader_clock@preprocessor@enabled-core.tesc
spec@arb_shader_clock@preprocessor@enabled-core.tese
spec@arb_shader_clock@preprocessor@enabled-core.vert
```

</details>


---

# software-gated

Nothing physical is in the way. The machinery is absent, incomplete, or blocked by a design invariant inside AppGL or a vendored dependency.


## W03 — Tests that exclude themselves from a conformant implementation

**Class:** software-gated  
**Gate:** The gating software is the test suite, not the implementation. Five hundred rows are declined by piglit's own [require] evaluation, version guards, or self-contradictory configuration; in most of them the reason the test declines is that AppGL is conformant.  
**Tests affected:** 500

This wall exists to stop a large, structurally uninteresting population from being read as a deficiency. Its largest component is three hundred and ninety-two generated preprocessor tests of the form preprocessor@disabled-{defined,undefined}-{core,compat}.{vert,frag,geom,tesc,tese}, whose configuration carries a negated require of the form !GL_<extension>. A leading '!' routes to piglit's require-not-extension helper, which reports a printf-free skip; that silence is why these rows arrive with no reason text and had to be identified by label. Twenty-six extensions contribute, twenty at sixteen rows and six at twelve. Every one of them skips because AppGL advertises the extension. Advertising more extensions therefore enlarges this population, which is the toll that recurs throughout the tractable entries and is the reason several advertisement changes measure net-negative.

One hundred and one rows are the EXT_gpu_shader4 tex-miplevel-selection variants. The test binary fences these off whenever the reported GLSL version exceeds 1.20; AppGL reports 4.60, so the binary exits before printing anything. Admitting them would require claiming GLSL 1.20, which would fence off the entire GLSL 1.30-and-later corpus. That the binary genuinely runs is established by its siblings rather than by name similarity: the same binary's glsl-1.30 tex-miplevel-selection rows execute and produce real comparison output.

The remaining seven are individually small and individually permanent. The gl-3.1 draw-buffers-errors row retires itself at GL 4.0 and its designated GL 4.5 replacement was confirmed to have been selected and to pass. Two rows require GL_ARB_DRAW_BUFFERS in upper case, an upstream typo that no conformant implementation can satisfy. Two compute preprocessor rows carry a self-contradictory require line naming both the negated and the plain form of the same extension, so exactly one of the two always reports skip. One row declines because AppGL advertises the superseding multisample extension, and one is a negative-extension test for a buffer-object feature that is present.

The honest framing for a public document is that these five hundred rows should be excluded from any denominator used to describe implementation completeness. They are not evidence about AppGL at all.

**Evidence**

- specs/piglit/tests/util/piglit-util-gl.c:150-155 — the require-not-extension helper has no printf, unlike the require-extension helper two lines above it, which is why these rows carry no reason text
- specs/piglit/tests/glslparsertest/glslparsertest.c:557-563 — a leading '!' in argv routes to require-not-extension, walked in argv order, and only the first miss is reported
- specs/piglit/tests/texturing/tex-miplevel-selection.c:479-487 — the silent version fence for GLSL above 1.20, read at source
- specs/piglit/tests/spec/gl-3.1/draw-buffers-errors.c:79-85 — the silent version guard retiring the test at GL 4.0; the GL 4.5 replacement was confirmed selected and passing
- specs/piglit/build/generated_tests/spec/arb_compute_shader/preprocessor/disabled-{defined,undefined}-core.comp — require_extensions lists both !GL_ARB_compute_shader and GL_ARB_compute_shader

**Re-opens when:** Not re-openable as an implementation task. The only legitimate change is to the scored population: if the generated negated-require family is excluded from the profile, this wall shrinks by 393 rows and several advertisement decisions elsewhere flip from net-negative to net-positive.

<details>
<summary>All 500 affected tests</summary>


*Piglit OpenGL — 104*

```
spec@!opengl 3.1@draw-buffers-errors
spec@arb_texture_buffer_object@negative-unsupported
spec@ext_framebuffer_multisample@negative-max-samples
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texture() 1darray
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texture() 1darrayshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texture() 2darray
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texture() 2darrayshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texture() cubeshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texture(bias) 1darray
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texture(bias) 1darrayshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texture(bias) 2darray
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texture(bias) 2darrayshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texture(bias) cubeshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegrad 1d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegrad 1darray
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegrad 1darrayshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegrad 1dshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegrad 2d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegrad 2darray
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegrad 2darrayshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegrad 2drect
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegrad 2drectshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegrad 2dshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegrad 3d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegrad cube
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegrad cubearray
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegrad cubeshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegradoffset 1d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegradoffset 1darray
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegradoffset 1darrayshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegradoffset 1dshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegradoffset 2d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegradoffset 2darray
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegradoffset 2darrayshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegradoffset 2drect
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegradoffset 2drectshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegradoffset 2dshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturegradoffset 3d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturelod 1darray
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturelod 1darrayshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturelod 2darray
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturelodoffset 1d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturelodoffset 1darray
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturelodoffset 1darrayshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturelodoffset 1dshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturelodoffset 2d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturelodoffset 2darray
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturelodoffset 2dshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4texturelodoffset 3d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureoffset 1d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureoffset 1darray
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureoffset 1darrayshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureoffset 1dshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureoffset 2d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureoffset 2darray
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureoffset 2darrayshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureoffset 2drect
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureoffset 2drectshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureoffset 2dshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureoffset 3d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgrad 1d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgrad 1d_projvec4
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgrad 1dshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgrad 2d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgrad 2d_projvec4
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgrad 2drect
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgrad 2drect_projvec4
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgrad 2drectshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgrad 2dshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgrad 3d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgradoffset 1d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgradoffset 1d_projvec4
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgradoffset 1dshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgradoffset 2d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgradoffset 2d_projvec4
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgradoffset 2drect
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgradoffset 2drect_projvec4
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgradoffset 2drectshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgradoffset 2dshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojgradoffset 3d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojlodoffset 1d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojlodoffset 1d_projvec4
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojlodoffset 1dshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojlodoffset 2d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojlodoffset 2d_projvec4
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojlodoffset 2dshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojlodoffset 3d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojoffset 1d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojoffset 1d_projvec4
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojoffset 1dshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojoffset 2d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojoffset 2d_projvec4
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojoffset 2drect
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojoffset 2drect_projvec4
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojoffset 2drectshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojoffset 2dshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojoffset 3d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojoffset(bias) 1d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojoffset(bias) 1d_projvec4
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojoffset(bias) 1dshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojoffset(bias) 2d
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojoffset(bias) 2d_projvec4
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojoffset(bias) 2dshadow
spec@ext_gpu_shader4@tex-miplevel-selection gpu4textureprojoffset(bias) 3d
```

*Piglit shader — 2*

```
spec@glsl-1.10@preprocessor@extension-defined-test
spec@glsl-1.10@preprocessor@extension-if-1
```

*Piglit glslparser — 394*

```
spec@arb_arrays_of_arrays@preprocessor@disabled-defined-compat.frag
spec@arb_arrays_of_arrays@preprocessor@disabled-defined-compat.vert
spec@arb_arrays_of_arrays@preprocessor@disabled-defined-core.comp
spec@arb_arrays_of_arrays@preprocessor@disabled-defined-core.frag
spec@arb_arrays_of_arrays@preprocessor@disabled-defined-core.geom
spec@arb_arrays_of_arrays@preprocessor@disabled-defined-core.tesc
spec@arb_arrays_of_arrays@preprocessor@disabled-defined-core.tese
spec@arb_arrays_of_arrays@preprocessor@disabled-defined-core.vert
spec@arb_arrays_of_arrays@preprocessor@disabled-undefined-compat.frag
spec@arb_arrays_of_arrays@preprocessor@disabled-undefined-compat.vert
spec@arb_arrays_of_arrays@preprocessor@disabled-undefined-core.comp
spec@arb_arrays_of_arrays@preprocessor@disabled-undefined-core.frag
spec@arb_arrays_of_arrays@preprocessor@disabled-undefined-core.geom
spec@arb_arrays_of_arrays@preprocessor@disabled-undefined-core.tesc
spec@arb_arrays_of_arrays@preprocessor@disabled-undefined-core.tese
spec@arb_arrays_of_arrays@preprocessor@disabled-undefined-core.vert
spec@arb_compute_shader@preprocessor@disabled-defined-core.comp
spec@arb_compute_shader@preprocessor@disabled-undefined-core.comp
spec@arb_conservative_depth@preprocessor@disabled-defined-compat.frag
spec@arb_conservative_depth@preprocessor@disabled-defined-compat.vert
spec@arb_conservative_depth@preprocessor@disabled-defined-core.comp
spec@arb_conservative_depth@preprocessor@disabled-defined-core.frag
spec@arb_conservative_depth@preprocessor@disabled-defined-core.geom
spec@arb_conservative_depth@preprocessor@disabled-defined-core.tesc
spec@arb_conservative_depth@preprocessor@disabled-defined-core.tese
spec@arb_conservative_depth@preprocessor@disabled-defined-core.vert
spec@arb_conservative_depth@preprocessor@disabled-undefined-compat.frag
spec@arb_conservative_depth@preprocessor@disabled-undefined-compat.vert
spec@arb_conservative_depth@preprocessor@disabled-undefined-core.comp
spec@arb_conservative_depth@preprocessor@disabled-undefined-core.frag
spec@arb_conservative_depth@preprocessor@disabled-undefined-core.geom
spec@arb_conservative_depth@preprocessor@disabled-undefined-core.tesc
spec@arb_conservative_depth@preprocessor@disabled-undefined-core.tese
spec@arb_conservative_depth@preprocessor@disabled-undefined-core.vert
spec@arb_draw_instanced@preprocessor@disabled-defined-compat.frag
spec@arb_draw_instanced@preprocessor@disabled-defined-compat.vert
spec@arb_draw_instanced@preprocessor@disabled-defined-core.comp
spec@arb_draw_instanced@preprocessor@disabled-defined-core.frag
spec@arb_draw_instanced@preprocessor@disabled-defined-core.geom
spec@arb_draw_instanced@preprocessor@disabled-defined-core.tesc
spec@arb_draw_instanced@preprocessor@disabled-defined-core.tese
spec@arb_draw_instanced@preprocessor@disabled-defined-core.vert
spec@arb_draw_instanced@preprocessor@disabled-undefined-compat.frag
spec@arb_draw_instanced@preprocessor@disabled-undefined-compat.vert
spec@arb_draw_instanced@preprocessor@disabled-undefined-core.comp
spec@arb_draw_instanced@preprocessor@disabled-undefined-core.frag
spec@arb_draw_instanced@preprocessor@disabled-undefined-core.geom
spec@arb_draw_instanced@preprocessor@disabled-undefined-core.tesc
spec@arb_draw_instanced@preprocessor@disabled-undefined-core.tese
spec@arb_draw_instanced@preprocessor@disabled-undefined-core.vert
spec@arb_explicit_attrib_location@preprocessor@disabled-defined-compat.frag
spec@arb_explicit_attrib_location@preprocessor@disabled-defined-compat.vert
spec@arb_explicit_attrib_location@preprocessor@disabled-defined-core.comp
spec@arb_explicit_attrib_location@preprocessor@disabled-defined-core.frag
spec@arb_explicit_attrib_location@preprocessor@disabled-defined-core.geom
spec@arb_explicit_attrib_location@preprocessor@disabled-defined-core.tesc
spec@arb_explicit_attrib_location@preprocessor@disabled-defined-core.tese
spec@arb_explicit_attrib_location@preprocessor@disabled-defined-core.vert
spec@arb_explicit_attrib_location@preprocessor@disabled-undefined-compat.frag
spec@arb_explicit_attrib_location@preprocessor@disabled-undefined-compat.vert
spec@arb_explicit_attrib_location@preprocessor@disabled-undefined-core.comp
spec@arb_explicit_attrib_location@preprocessor@disabled-undefined-core.frag
spec@arb_explicit_attrib_location@preprocessor@disabled-undefined-core.geom
spec@arb_explicit_attrib_location@preprocessor@disabled-undefined-core.tesc
spec@arb_explicit_attrib_location@preprocessor@disabled-undefined-core.tese
spec@arb_explicit_attrib_location@preprocessor@disabled-undefined-core.vert
spec@arb_explicit_uniform_location@preprocessor@disabled-defined-compat.frag
spec@arb_explicit_uniform_location@preprocessor@disabled-defined-compat.vert
spec@arb_explicit_uniform_location@preprocessor@disabled-defined-core.comp
spec@arb_explicit_uniform_location@preprocessor@disabled-defined-core.frag
spec@arb_explicit_uniform_location@preprocessor@disabled-defined-core.geom
spec@arb_explicit_uniform_location@preprocessor@disabled-defined-core.tesc
spec@arb_explicit_uniform_location@preprocessor@disabled-defined-core.tese
spec@arb_explicit_uniform_location@preprocessor@disabled-defined-core.vert
spec@arb_explicit_uniform_location@preprocessor@disabled-undefined-compat.frag
spec@arb_explicit_uniform_location@preprocessor@disabled-undefined-compat.vert
spec@arb_explicit_uniform_location@preprocessor@disabled-undefined-core.comp
spec@arb_explicit_uniform_location@preprocessor@disabled-undefined-core.frag
spec@arb_explicit_uniform_location@preprocessor@disabled-undefined-core.geom
spec@arb_explicit_uniform_location@preprocessor@disabled-undefined-core.tesc
spec@arb_explicit_uniform_location@preprocessor@disabled-undefined-core.tese
spec@arb_explicit_uniform_location@preprocessor@disabled-undefined-core.vert
spec@arb_geometry_shader4@preprocessor@disabled-defined-compat.frag
spec@arb_geometry_shader4@preprocessor@disabled-defined-compat.vert
spec@arb_geometry_shader4@preprocessor@disabled-defined-core.comp
spec@arb_geometry_shader4@preprocessor@disabled-defined-core.frag
spec@arb_geometry_shader4@preprocessor@disabled-defined-core.geom
spec@arb_geometry_shader4@preprocessor@disabled-defined-core.tesc
spec@arb_geometry_shader4@preprocessor@disabled-defined-core.tese
spec@arb_geometry_shader4@preprocessor@disabled-defined-core.vert
spec@arb_geometry_shader4@preprocessor@disabled-undefined-compat.frag
spec@arb_geometry_shader4@preprocessor@disabled-undefined-compat.vert
spec@arb_geometry_shader4@preprocessor@disabled-undefined-core.comp
spec@arb_geometry_shader4@preprocessor@disabled-undefined-core.frag
spec@arb_geometry_shader4@preprocessor@disabled-undefined-core.geom
spec@arb_geometry_shader4@preprocessor@disabled-undefined-core.tesc
spec@arb_geometry_shader4@preprocessor@disabled-undefined-core.tese
spec@arb_geometry_shader4@preprocessor@disabled-undefined-core.vert
spec@arb_gpu_shader5@preprocessor@disabled-defined-core.comp
spec@arb_gpu_shader5@preprocessor@disabled-defined-core.frag
spec@arb_gpu_shader5@preprocessor@disabled-defined-core.geom
spec@arb_gpu_shader5@preprocessor@disabled-defined-core.tesc
spec@arb_gpu_shader5@preprocessor@disabled-defined-core.tese
spec@arb_gpu_shader5@preprocessor@disabled-defined-core.vert
spec@arb_gpu_shader5@preprocessor@disabled-undefined-core.comp
spec@arb_gpu_shader5@preprocessor@disabled-undefined-core.frag
spec@arb_gpu_shader5@preprocessor@disabled-undefined-core.geom
spec@arb_gpu_shader5@preprocessor@disabled-undefined-core.tesc
spec@arb_gpu_shader5@preprocessor@disabled-undefined-core.tese
spec@arb_gpu_shader5@preprocessor@disabled-undefined-core.vert
spec@arb_gpu_shader_fp64@preprocessor@disabled-defined-core.comp
spec@arb_gpu_shader_fp64@preprocessor@disabled-defined-core.frag
spec@arb_gpu_shader_fp64@preprocessor@disabled-defined-core.geom
spec@arb_gpu_shader_fp64@preprocessor@disabled-defined-core.tesc
spec@arb_gpu_shader_fp64@preprocessor@disabled-defined-core.tese
spec@arb_gpu_shader_fp64@preprocessor@disabled-defined-core.vert
spec@arb_gpu_shader_fp64@preprocessor@disabled-undefined-core.comp
spec@arb_gpu_shader_fp64@preprocessor@disabled-undefined-core.frag
spec@arb_gpu_shader_fp64@preprocessor@disabled-undefined-core.geom
spec@arb_gpu_shader_fp64@preprocessor@disabled-undefined-core.tesc
spec@arb_gpu_shader_fp64@preprocessor@disabled-undefined-core.tese
spec@arb_gpu_shader_fp64@preprocessor@disabled-undefined-core.vert
spec@arb_separate_shader_objects@preprocessor@disabled-defined-compat.frag
spec@arb_separate_shader_objects@preprocessor@disabled-defined-compat.vert
spec@arb_separate_shader_objects@preprocessor@disabled-defined-core.comp
spec@arb_separate_shader_objects@preprocessor@disabled-defined-core.frag
spec@arb_separate_shader_objects@preprocessor@disabled-defined-core.geom
spec@arb_separate_shader_objects@preprocessor@disabled-defined-core.tesc
spec@arb_separate_shader_objects@preprocessor@disabled-defined-core.tese
spec@arb_separate_shader_objects@preprocessor@disabled-defined-core.vert
spec@arb_separate_shader_objects@preprocessor@disabled-undefined-compat.frag
spec@arb_separate_shader_objects@preprocessor@disabled-undefined-compat.vert
spec@arb_separate_shader_objects@preprocessor@disabled-undefined-core.comp
spec@arb_separate_shader_objects@preprocessor@disabled-undefined-core.frag
spec@arb_separate_shader_objects@preprocessor@disabled-undefined-core.geom
spec@arb_separate_shader_objects@preprocessor@disabled-undefined-core.tesc
spec@arb_separate_shader_objects@preprocessor@disabled-undefined-core.tese
spec@arb_separate_shader_objects@preprocessor@disabled-undefined-core.vert
spec@arb_shader_draw_parameters@preprocessor@disabled-defined-core.comp
spec@arb_shader_draw_parameters@preprocessor@disabled-defined-core.frag
spec@arb_shader_draw_parameters@preprocessor@disabled-defined-core.geom
spec@arb_shader_draw_parameters@preprocessor@disabled-defined-core.tesc
spec@arb_shader_draw_parameters@preprocessor@disabled-defined-core.tese
spec@arb_shader_draw_parameters@preprocessor@disabled-defined-core.vert
spec@arb_shader_draw_parameters@preprocessor@disabled-undefined-core.comp
spec@arb_shader_draw_parameters@preprocessor@disabled-undefined-core.frag
spec@arb_shader_draw_parameters@preprocessor@disabled-undefined-core.geom
spec@arb_shader_draw_parameters@preprocessor@disabled-undefined-core.tesc
spec@arb_shader_draw_parameters@preprocessor@disabled-undefined-core.tese
spec@arb_shader_draw_parameters@preprocessor@disabled-undefined-core.vert
spec@arb_shader_storage_buffer_object@preprocessor@disabled-defined-compat.frag
spec@arb_shader_storage_buffer_object@preprocessor@disabled-defined-compat.vert
spec@arb_shader_storage_buffer_object@preprocessor@disabled-defined-core.comp
spec@arb_shader_storage_buffer_object@preprocessor@disabled-defined-core.frag
spec@arb_shader_storage_buffer_object@preprocessor@disabled-defined-core.geom
spec@arb_shader_storage_buffer_object@preprocessor@disabled-defined-core.tesc
spec@arb_shader_storage_buffer_object@preprocessor@disabled-defined-core.tese
spec@arb_shader_storage_buffer_object@preprocessor@disabled-defined-core.vert
spec@arb_shader_storage_buffer_object@preprocessor@disabled-undefined-compat.frag
spec@arb_shader_storage_buffer_object@preprocessor@disabled-undefined-compat.vert
spec@arb_shader_storage_buffer_object@preprocessor@disabled-undefined-core.comp
spec@arb_shader_storage_buffer_object@preprocessor@disabled-undefined-core.frag
spec@arb_shader_storage_buffer_object@preprocessor@disabled-undefined-core.geom
spec@arb_shader_storage_buffer_object@preprocessor@disabled-undefined-core.tesc
spec@arb_shader_storage_buffer_object@preprocessor@disabled-undefined-core.tese
spec@arb_shader_storage_buffer_object@preprocessor@disabled-undefined-core.vert
spec@arb_shader_subroutine@preprocessor@disabled-defined-core.comp
spec@arb_shader_subroutine@preprocessor@disabled-defined-core.frag
spec@arb_shader_subroutine@preprocessor@disabled-defined-core.geom
spec@arb_shader_subroutine@preprocessor@disabled-defined-core.tesc
spec@arb_shader_subroutine@preprocessor@disabled-defined-core.tese
spec@arb_shader_subroutine@preprocessor@disabled-defined-core.vert
spec@arb_shader_subroutine@preprocessor@disabled-undefined-core.comp
spec@arb_shader_subroutine@preprocessor@disabled-undefined-core.frag
spec@arb_shader_subroutine@preprocessor@disabled-undefined-core.geom
spec@arb_shader_subroutine@preprocessor@disabled-undefined-core.tesc
spec@arb_shader_subroutine@preprocessor@disabled-undefined-core.tese
spec@arb_shader_subroutine@preprocessor@disabled-undefined-core.vert
spec@arb_shader_texture_image_samples@preprocessor@disabled-defined-compat.frag
spec@arb_shader_texture_image_samples@preprocessor@disabled-defined-compat.vert
spec@arb_shader_texture_image_samples@preprocessor@disabled-defined-core.comp
spec@arb_shader_texture_image_samples@preprocessor@disabled-defined-core.frag
spec@arb_shader_texture_image_samples@preprocessor@disabled-defined-core.geom
spec@arb_shader_texture_image_samples@preprocessor@disabled-defined-core.tesc
spec@arb_shader_texture_image_samples@preprocessor@disabled-defined-core.tese
spec@arb_shader_texture_image_samples@preprocessor@disabled-defined-core.vert
spec@arb_shader_texture_image_samples@preprocessor@disabled-undefined-compat.frag
spec@arb_shader_texture_image_samples@preprocessor@disabled-undefined-compat.vert
spec@arb_shader_texture_image_samples@preprocessor@disabled-undefined-core.comp
spec@arb_shader_texture_image_samples@preprocessor@disabled-undefined-core.frag
spec@arb_shader_texture_image_samples@preprocessor@disabled-undefined-core.geom
spec@arb_shader_texture_image_samples@preprocessor@disabled-undefined-core.tesc
spec@arb_shader_texture_image_samples@preprocessor@disabled-undefined-core.tese
spec@arb_shader_texture_image_samples@preprocessor@disabled-undefined-core.vert
spec@arb_shading_language_420pack@preprocessor@disabled-defined-compat.frag
spec@arb_shading_language_420pack@preprocessor@disabled-defined-compat.vert
spec@arb_shading_language_420pack@preprocessor@disabled-defined-core.comp
spec@arb_shading_language_420pack@preprocessor@disabled-defined-core.frag
spec@arb_shading_language_420pack@preprocessor@disabled-defined-core.geom
spec@arb_shading_language_420pack@preprocessor@disabled-defined-core.tesc
spec@arb_shading_language_420pack@preprocessor@disabled-defined-core.tese
spec@arb_shading_language_420pack@preprocessor@disabled-defined-core.vert
spec@arb_shading_language_420pack@preprocessor@disabled-undefined-compat.frag
spec@arb_shading_language_420pack@preprocessor@disabled-undefined-compat.vert
spec@arb_shading_language_420pack@preprocessor@disabled-undefined-core.comp
spec@arb_shading_language_420pack@preprocessor@disabled-undefined-core.frag
spec@arb_shading_language_420pack@preprocessor@disabled-undefined-core.geom
spec@arb_shading_language_420pack@preprocessor@disabled-undefined-core.tesc
spec@arb_shading_language_420pack@preprocessor@disabled-undefined-core.tese
spec@arb_shading_language_420pack@preprocessor@disabled-undefined-core.vert
spec@arb_shading_language_packing@preprocessor@disabled-defined-compat.frag
spec@arb_shading_language_packing@preprocessor@disabled-defined-compat.vert
spec@arb_shading_language_packing@preprocessor@disabled-defined-core.comp
spec@arb_shading_language_packing@preprocessor@disabled-defined-core.frag
spec@arb_shading_language_packing@preprocessor@disabled-defined-core.geom
spec@arb_shading_language_packing@preprocessor@disabled-defined-core.tesc
spec@arb_shading_language_packing@preprocessor@disabled-defined-core.tese
spec@arb_shading_language_packing@preprocessor@disabled-defined-core.vert
spec@arb_shading_language_packing@preprocessor@disabled-undefined-compat.frag
spec@arb_shading_language_packing@preprocessor@disabled-undefined-compat.vert
spec@arb_shading_language_packing@preprocessor@disabled-undefined-core.comp
spec@arb_shading_language_packing@preprocessor@disabled-undefined-core.frag
spec@arb_shading_language_packing@preprocessor@disabled-undefined-core.geom
spec@arb_shading_language_packing@preprocessor@disabled-undefined-core.tesc
spec@arb_shading_language_packing@preprocessor@disabled-undefined-core.tese
spec@arb_shading_language_packing@preprocessor@disabled-undefined-core.vert
spec@arb_tessellation_shader@preprocessor@disabled-defined-core.comp
spec@arb_tessellation_shader@preprocessor@disabled-defined-core.frag
spec@arb_tessellation_shader@preprocessor@disabled-defined-core.geom
spec@arb_tessellation_shader@preprocessor@disabled-defined-core.tesc
spec@arb_tessellation_shader@preprocessor@disabled-defined-core.tese
spec@arb_tessellation_shader@preprocessor@disabled-defined-core.vert
spec@arb_tessellation_shader@preprocessor@disabled-undefined-core.comp
spec@arb_tessellation_shader@preprocessor@disabled-undefined-core.frag
spec@arb_tessellation_shader@preprocessor@disabled-undefined-core.geom
spec@arb_tessellation_shader@preprocessor@disabled-undefined-core.tesc
spec@arb_tessellation_shader@preprocessor@disabled-undefined-core.tese
spec@arb_tessellation_shader@preprocessor@disabled-undefined-core.vert
spec@arb_texture_cube_map_array@preprocessor@disabled-defined-compat.frag
spec@arb_texture_cube_map_array@preprocessor@disabled-defined-compat.vert
spec@arb_texture_cube_map_array@preprocessor@disabled-defined-core.comp
spec@arb_texture_cube_map_array@preprocessor@disabled-defined-core.frag
spec@arb_texture_cube_map_array@preprocessor@disabled-defined-core.geom
spec@arb_texture_cube_map_array@preprocessor@disabled-defined-core.tesc
spec@arb_texture_cube_map_array@preprocessor@disabled-defined-core.tese
spec@arb_texture_cube_map_array@preprocessor@disabled-defined-core.vert
spec@arb_texture_cube_map_array@preprocessor@disabled-undefined-compat.frag
spec@arb_texture_cube_map_array@preprocessor@disabled-undefined-compat.vert
spec@arb_texture_cube_map_array@preprocessor@disabled-undefined-core.comp
spec@arb_texture_cube_map_array@preprocessor@disabled-undefined-core.frag
spec@arb_texture_cube_map_array@preprocessor@disabled-undefined-core.geom
spec@arb_texture_cube_map_array@preprocessor@disabled-undefined-core.tesc
spec@arb_texture_cube_map_array@preprocessor@disabled-undefined-core.tese
spec@arb_texture_cube_map_array@preprocessor@disabled-undefined-core.vert
spec@arb_texture_gather@preprocessor@disabled-defined-compat.frag
spec@arb_texture_gather@preprocessor@disabled-defined-compat.vert
spec@arb_texture_gather@preprocessor@disabled-defined-core.comp
spec@arb_texture_gather@preprocessor@disabled-defined-core.frag
spec@arb_texture_gather@preprocessor@disabled-defined-core.geom
spec@arb_texture_gather@preprocessor@disabled-defined-core.tesc
spec@arb_texture_gather@preprocessor@disabled-defined-core.tese
spec@arb_texture_gather@preprocessor@disabled-defined-core.vert
spec@arb_texture_gather@preprocessor@disabled-undefined-compat.frag
spec@arb_texture_gather@preprocessor@disabled-undefined-compat.vert
spec@arb_texture_gather@preprocessor@disabled-undefined-core.comp
spec@arb_texture_gather@preprocessor@disabled-undefined-core.frag
spec@arb_texture_gather@preprocessor@disabled-undefined-core.geom
spec@arb_texture_gather@preprocessor@disabled-undefined-core.tesc
spec@arb_texture_gather@preprocessor@disabled-undefined-core.tese
spec@arb_texture_gather@preprocessor@disabled-undefined-core.vert
spec@arb_texture_multisample@preprocessor@disabled-defined-compat.frag
spec@arb_texture_multisample@preprocessor@disabled-defined-compat.vert
spec@arb_texture_multisample@preprocessor@disabled-defined-core.comp
spec@arb_texture_multisample@preprocessor@disabled-defined-core.frag
spec@arb_texture_multisample@preprocessor@disabled-defined-core.geom
spec@arb_texture_multisample@preprocessor@disabled-defined-core.tesc
spec@arb_texture_multisample@preprocessor@disabled-defined-core.tese
spec@arb_texture_multisample@preprocessor@disabled-defined-core.vert
spec@arb_texture_multisample@preprocessor@disabled-undefined-compat.frag
spec@arb_texture_multisample@preprocessor@disabled-undefined-compat.vert
spec@arb_texture_multisample@preprocessor@disabled-undefined-core.comp
spec@arb_texture_multisample@preprocessor@disabled-undefined-core.frag
spec@arb_texture_multisample@preprocessor@disabled-undefined-core.geom
spec@arb_texture_multisample@preprocessor@disabled-undefined-core.tesc
spec@arb_texture_multisample@preprocessor@disabled-undefined-core.tese
spec@arb_texture_multisample@preprocessor@disabled-undefined-core.vert
spec@arb_texture_query_levels@preprocessor@disabled-defined-compat.frag
spec@arb_texture_query_levels@preprocessor@disabled-defined-compat.vert
spec@arb_texture_query_levels@preprocessor@disabled-defined-core.comp
spec@arb_texture_query_levels@preprocessor@disabled-defined-core.frag
spec@arb_texture_query_levels@preprocessor@disabled-defined-core.geom
spec@arb_texture_query_levels@preprocessor@disabled-defined-core.tesc
spec@arb_texture_query_levels@preprocessor@disabled-defined-core.tese
spec@arb_texture_query_levels@preprocessor@disabled-defined-core.vert
spec@arb_texture_query_levels@preprocessor@disabled-undefined-compat.frag
spec@arb_texture_query_levels@preprocessor@disabled-undefined-compat.vert
spec@arb_texture_query_levels@preprocessor@disabled-undefined-core.comp
spec@arb_texture_query_levels@preprocessor@disabled-undefined-core.frag
spec@arb_texture_query_levels@preprocessor@disabled-undefined-core.geom
spec@arb_texture_query_levels@preprocessor@disabled-undefined-core.tesc
spec@arb_texture_query_levels@preprocessor@disabled-undefined-core.tese
spec@arb_texture_query_levels@preprocessor@disabled-undefined-core.vert
spec@arb_texture_query_lod@preprocessor@disabled-defined-compat.frag
spec@arb_texture_query_lod@preprocessor@disabled-defined-compat.vert
spec@arb_texture_query_lod@preprocessor@disabled-defined-core.comp
spec@arb_texture_query_lod@preprocessor@disabled-defined-core.frag
spec@arb_texture_query_lod@preprocessor@disabled-defined-core.geom
spec@arb_texture_query_lod@preprocessor@disabled-defined-core.tesc
spec@arb_texture_query_lod@preprocessor@disabled-defined-core.tese
spec@arb_texture_query_lod@preprocessor@disabled-defined-core.vert
spec@arb_texture_query_lod@preprocessor@disabled-undefined-compat.frag
spec@arb_texture_query_lod@preprocessor@disabled-undefined-compat.vert
spec@arb_texture_query_lod@preprocessor@disabled-undefined-core.comp
spec@arb_texture_query_lod@preprocessor@disabled-undefined-core.frag
spec@arb_texture_query_lod@preprocessor@disabled-undefined-core.geom
spec@arb_texture_query_lod@preprocessor@disabled-undefined-core.tesc
spec@arb_texture_query_lod@preprocessor@disabled-undefined-core.tese
spec@arb_texture_query_lod@preprocessor@disabled-undefined-core.vert
spec@arb_texture_rectangle@preprocessor@disabled-defined-compat.frag
spec@arb_texture_rectangle@preprocessor@disabled-defined-compat.vert
spec@arb_texture_rectangle@preprocessor@disabled-defined-core.comp
spec@arb_texture_rectangle@preprocessor@disabled-defined-core.frag
spec@arb_texture_rectangle@preprocessor@disabled-defined-core.geom
spec@arb_texture_rectangle@preprocessor@disabled-defined-core.tesc
spec@arb_texture_rectangle@preprocessor@disabled-defined-core.tese
spec@arb_texture_rectangle@preprocessor@disabled-defined-core.vert
spec@arb_texture_rectangle@preprocessor@disabled-undefined-compat.frag
spec@arb_texture_rectangle@preprocessor@disabled-undefined-compat.vert
spec@arb_texture_rectangle@preprocessor@disabled-undefined-core.comp
spec@arb_texture_rectangle@preprocessor@disabled-undefined-core.frag
spec@arb_texture_rectangle@preprocessor@disabled-undefined-core.geom
spec@arb_texture_rectangle@preprocessor@disabled-undefined-core.tesc
spec@arb_texture_rectangle@preprocessor@disabled-undefined-core.tese
spec@arb_texture_rectangle@preprocessor@disabled-undefined-core.vert
spec@arb_uniform_buffer_object@preprocessor@disabled-defined-compat.frag
spec@arb_uniform_buffer_object@preprocessor@disabled-defined-compat.vert
spec@arb_uniform_buffer_object@preprocessor@disabled-defined-core.comp
spec@arb_uniform_buffer_object@preprocessor@disabled-defined-core.frag
spec@arb_uniform_buffer_object@preprocessor@disabled-defined-core.geom
spec@arb_uniform_buffer_object@preprocessor@disabled-defined-core.tesc
spec@arb_uniform_buffer_object@preprocessor@disabled-defined-core.tese
spec@arb_uniform_buffer_object@preprocessor@disabled-defined-core.vert
spec@arb_uniform_buffer_object@preprocessor@disabled-undefined-compat.frag
spec@arb_uniform_buffer_object@preprocessor@disabled-undefined-compat.vert
spec@arb_uniform_buffer_object@preprocessor@disabled-undefined-core.comp
spec@arb_uniform_buffer_object@preprocessor@disabled-undefined-core.frag
spec@arb_uniform_buffer_object@preprocessor@disabled-undefined-core.geom
spec@arb_uniform_buffer_object@preprocessor@disabled-undefined-core.tesc
spec@arb_uniform_buffer_object@preprocessor@disabled-undefined-core.tese
spec@arb_uniform_buffer_object@preprocessor@disabled-undefined-core.vert
spec@arb_vertex_attrib_64bit@preprocessor@disabled-defined-core.comp
spec@arb_vertex_attrib_64bit@preprocessor@disabled-defined-core.frag
spec@arb_vertex_attrib_64bit@preprocessor@disabled-defined-core.geom
spec@arb_vertex_attrib_64bit@preprocessor@disabled-defined-core.tesc
spec@arb_vertex_attrib_64bit@preprocessor@disabled-defined-core.tese
spec@arb_vertex_attrib_64bit@preprocessor@disabled-defined-core.vert
spec@arb_vertex_attrib_64bit@preprocessor@disabled-undefined-core.comp
spec@arb_vertex_attrib_64bit@preprocessor@disabled-undefined-core.frag
spec@arb_vertex_attrib_64bit@preprocessor@disabled-undefined-core.geom
spec@arb_vertex_attrib_64bit@preprocessor@disabled-undefined-core.tesc
spec@arb_vertex_attrib_64bit@preprocessor@disabled-undefined-core.tese
spec@arb_vertex_attrib_64bit@preprocessor@disabled-undefined-core.vert
spec@arb_viewport_array@preprocessor@disabled-defined-compat.frag
spec@arb_viewport_array@preprocessor@disabled-defined-compat.vert
spec@arb_viewport_array@preprocessor@disabled-defined-core.comp
spec@arb_viewport_array@preprocessor@disabled-defined-core.frag
spec@arb_viewport_array@preprocessor@disabled-defined-core.geom
spec@arb_viewport_array@preprocessor@disabled-defined-core.tesc
spec@arb_viewport_array@preprocessor@disabled-defined-core.tese
spec@arb_viewport_array@preprocessor@disabled-defined-core.vert
spec@arb_viewport_array@preprocessor@disabled-undefined-compat.frag
spec@arb_viewport_array@preprocessor@disabled-undefined-compat.vert
spec@arb_viewport_array@preprocessor@disabled-undefined-core.comp
spec@arb_viewport_array@preprocessor@disabled-undefined-core.frag
spec@arb_viewport_array@preprocessor@disabled-undefined-core.geom
spec@arb_viewport_array@preprocessor@disabled-undefined-core.tesc
spec@arb_viewport_array@preprocessor@disabled-undefined-core.tese
spec@arb_viewport_array@preprocessor@disabled-undefined-core.vert
spec@ext_texture_array@preprocessor@disabled-defined-compat.frag
spec@ext_texture_array@preprocessor@disabled-defined-compat.vert
spec@ext_texture_array@preprocessor@disabled-defined-core.comp
spec@ext_texture_array@preprocessor@disabled-defined-core.frag
spec@ext_texture_array@preprocessor@disabled-defined-core.geom
spec@ext_texture_array@preprocessor@disabled-defined-core.tesc
spec@ext_texture_array@preprocessor@disabled-defined-core.tese
spec@ext_texture_array@preprocessor@disabled-defined-core.vert
spec@ext_texture_array@preprocessor@disabled-undefined-compat.frag
spec@ext_texture_array@preprocessor@disabled-undefined-compat.vert
spec@ext_texture_array@preprocessor@disabled-undefined-core.comp
spec@ext_texture_array@preprocessor@disabled-undefined-core.frag
spec@ext_texture_array@preprocessor@disabled-undefined-core.geom
spec@ext_texture_array@preprocessor@disabled-undefined-core.tesc
spec@ext_texture_array@preprocessor@disabled-undefined-core.tese
spec@ext_texture_array@preprocessor@disabled-undefined-core.vert
```

</details>


## W05 — Sixty-four-bit integers in AppGL's own 32-bit emulation paths

**Class:** software-gated  
**Gate:** Three AppGL-owned value models are 32-bit by construction: the CPU SPIR-V interpreter's value type carries float, double, int32 and bool with no 64-bit integer kind; the emulated double-float conversion helpers are 32-bit in both directions; and the vendored builtin sets for two vendor extensions are implemented only at 32-bit width.  
**Tests affected:** 350

Metal has no geometry stage, so AppGL routes geometry work to one of two tiers: a Metal mesh-shader tier and a CPU SPIR-V interpreter. Three hundred and fifty of these rows are geometry-stage integer-64 work, and both tiers decline them for independent reasons. The mesh tier is guarded by an environment switch that is default-off, so the whole block is unreachable in a stock build; the earlier reading attributed the demotion to a stage_in vertex shader, and that is not what the code does at this commit — a stage_in pipeline error sets a descriptor flag and leaves the mesh link viable, exactly as the tessellation path does. The interpreter that actually runs these shaders has a value type with no 64-bit integer kind at all, so the work would be a new lane in the interpreter's value model, not a routing change.

Thirty-two rows are double-to-integer-64 and integer-64-to-double conversions in the fragment and vertex stages. These compile; they cannot compute. The emulated double carrier's conversion helpers are 32-bit in both directions, so the conversion silently loses the range the test is measuring. They were previously counted as recovered by the double-float emulation flag and are carved out here because that reading was wrong.

The remaining twenty-two rows require a second vendor extension whose builtins exist in the vendored front end only at 32-bit width — twenty integer-function rows and two ballot rows. Advertising the integer-64 string alone moves them skip-to-skip.

The whole wall is software, all of it inside code the project owns, and the reopen condition is concrete rather than aspirational: promoting the mesh geometry tier to default-on already admits all two hundred and sixty-two geometry built-in rows on the shape gate as written, and a 64-bit integer lane in the interpreter's value type would be reusable across every other geometry and tessellation cluster. The reason it is a wall and not a backlog item is the size of the value-model change and the fact that a dedicated 64-bit float lane already exists in the interpreter as the precedent for exactly how much work that is.

**Evidence**

- src/shader/ShaderInterpreter.h:28-45 — the interpreter value type is float[4], double[4], int32_t[4], bool; the kind enumeration has no Int64 or UInt64
- src/context/GLContextShaderLink.inc.mm:8749-8750 — the mesh geometry tier is guarded by a default-off environment switch, and :8961 is the block it guards
- src/context/GLContextShaderLink.inc.mm:9139-9141 — a stage_in pipeline error sets a descriptor flag and does NOT demote the mesh link; :9147 is the real demotion and :9204-9207 the fall to the CPU interpreter
- src/shader/GeometryShaderEmulator.cpp:1379, 2076, 2144-2152 — the dedicated 64-bit float lane, the precedent for the work and its size
- Population derived by label: 262 geometry built-in rows plus 88 geometry conversion rows equals the 350 of the research reading exactly; 32 double-conversion rows on the shader leg; 22 second-extension rows

**Apple documentation**

- metal/adjusting-the-level-of-detail-using-metal-mesh-shaders.md

**Re-opens when:** Re-open when the mesh geometry tier is promoted to default-on — the shape gate already admits all 262 geometry built-in rows — or when the interpreter value type gains a 64-bit integer lane for any other reason. Do not re-open on the withdrawn claim that the mesh tier demotes on a stage_in vertex shader; it does not.

<details>
<summary>All 350 affected tests</summary>


*Piglit shader — 350*

```
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-abs-i64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-abs-i64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-abs-i64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-abs-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-clamp-i64vec2-i64vec2-i64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-clamp-i64vec2-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-clamp-i64vec3-i64vec3-i64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-clamp-i64vec3-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-clamp-i64vec4-i64vec4-i64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-clamp-i64vec4-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-clamp-int64_t-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-max-i64vec2-i64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-max-i64vec2-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-max-i64vec3-i64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-max-i64vec3-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-max-i64vec4-i64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-max-i64vec4-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-max-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-max-u64vec2-u64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-max-u64vec2-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-max-u64vec3-u64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-max-u64vec3-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-max-u64vec4-u64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-max-u64vec4-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-max-uint64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-min-i64vec2-i64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-min-i64vec2-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-min-i64vec3-i64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-min-i64vec3-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-min-i64vec4-i64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-min-i64vec4-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-min-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-min-u64vec2-u64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-min-u64vec2-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-min-u64vec3-u64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-min-u64vec3-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-min-u64vec4-u64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-min-u64vec4-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-min-uint64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-mix-i64vec2-i64vec2-bvec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-mix-i64vec3-i64vec3-bvec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-mix-i64vec4-i64vec4-bvec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-mix-int64_t-int64_t-bool
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-i64vec2-i64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-i64vec2-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-i64vec3-i64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-i64vec3-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-i64vec4-i64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-i64vec4-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-int64_t-i64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-int64_t-i64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-int64_t-i64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-u64vec2-u64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-u64vec2-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-u64vec3-u64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-u64vec3-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-u64vec4-u64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-u64vec4-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-uint64_t-u64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-uint64_t-u64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-uint64_t-u64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-add-uint64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-bitand-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-bitand-uint64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-bitor-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-bitor-uint64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-bitxor-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-bitxor-uint64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-i64vec2-i64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-i64vec2-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-i64vec3-i64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-i64vec3-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-i64vec4-i64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-i64vec4-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-int64_t-i64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-int64_t-i64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-int64_t-i64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-u64vec2-u64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-u64vec2-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-u64vec3-u64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-u64vec3-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-u64vec4-u64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-u64vec4-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-uint64_t-u64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-uint64_t-u64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-uint64_t-u64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-div-uint64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-eq-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-eq-int64_t-int64_t-using-if
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-eq-uint64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-eq-uint64_t-uint64_t-using-if
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-ge-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-ge-int64_t-int64_t-using-if
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-ge-uint64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-ge-uint64_t-uint64_t-using-if
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-gt-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-gt-int64_t-int64_t-using-if
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-gt-uint64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-gt-uint64_t-uint64_t-using-if
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-le-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-le-int64_t-int64_t-using-if
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-le-uint64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-le-uint64_t-uint64_t-using-if
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-i64vec2-i64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-i64vec2-int
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-i64vec2-ivec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-i64vec2-u64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-i64vec2-uint
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-i64vec2-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-i64vec2-uvec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-i64vec3-int
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-i64vec3-ivec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-i64vec3-u64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-i64vec3-uint
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-i64vec3-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-i64vec3-uvec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-i64vec4-int
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-i64vec4-ivec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-i64vec4-u64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-i64vec4-uint
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-i64vec4-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-i64vec4-uvec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-int64_t-int
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-int64_t-uint
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-int64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-u64vec2-i64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-u64vec2-int
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-u64vec2-ivec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-u64vec2-u64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-u64vec2-uint
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-u64vec2-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-u64vec2-uvec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-u64vec3-int
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-u64vec3-ivec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-u64vec3-u64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-u64vec3-uint
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-u64vec3-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-u64vec3-uvec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-u64vec4-int
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-u64vec4-ivec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-u64vec4-u64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-u64vec4-uint
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-u64vec4-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-u64vec4-uvec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-uint64_t-int
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-uint64_t-uint
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lshift-uint64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lt-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lt-int64_t-int64_t-using-if
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lt-uint64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-lt-uint64_t-uint64_t-using-if
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mod-i64vec3-i64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mod-i64vec3-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mod-i64vec4-i64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mod-i64vec4-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mod-int64_t-i64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mod-int64_t-i64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mod-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mod-u64vec2-u64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mod-u64vec2-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mod-u64vec3-u64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mod-u64vec3-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mod-u64vec4-u64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mod-u64vec4-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mod-uint64_t-u64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mod-uint64_t-u64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mod-uint64_t-u64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mod-uint64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-i64vec2-i64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-i64vec2-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-i64vec3-i64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-i64vec3-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-i64vec4-i64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-i64vec4-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-int64_t-i64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-int64_t-i64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-int64_t-i64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-u64vec2-u64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-u64vec2-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-u64vec3-u64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-u64vec3-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-u64vec4-u64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-u64vec4-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-uint64_t-u64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-uint64_t-u64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-uint64_t-u64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-mult-uint64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-ne-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-ne-int64_t-int64_t-using-if
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-ne-uint64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-ne-uint64_t-uint64_t-using-if
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-i64vec2-i64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-i64vec2-int
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-i64vec2-ivec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-i64vec2-u64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-i64vec2-uint
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-i64vec2-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-i64vec2-uvec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-i64vec3-int
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-i64vec3-ivec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-i64vec3-u64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-i64vec3-uint
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-i64vec3-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-i64vec3-uvec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-i64vec4-int
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-i64vec4-ivec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-i64vec4-u64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-i64vec4-uint
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-i64vec4-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-i64vec4-uvec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-int64_t-int
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-int64_t-uint
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-int64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-u64vec2-i64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-u64vec2-int
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-u64vec2-ivec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-u64vec2-u64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-u64vec2-uint
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-u64vec2-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-u64vec2-uvec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-u64vec3-int
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-u64vec3-ivec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-u64vec3-u64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-u64vec3-uint
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-u64vec3-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-u64vec3-uvec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-u64vec4-int
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-u64vec4-ivec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-u64vec4-u64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-u64vec4-uint
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-u64vec4-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-u64vec4-uvec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-uint64_t-int
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-uint64_t-uint
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-rshift-uint64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-i64vec2-i64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-i64vec2-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-i64vec3-i64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-i64vec3-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-i64vec4-i64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-i64vec4-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-int64_t-i64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-int64_t-i64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-int64_t-i64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-int64_t-int64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-u64vec2-u64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-u64vec2-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-u64vec3-u64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-u64vec3-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-u64vec4-u64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-u64vec4-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-uint64_t-u64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-uint64_t-u64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-uint64_t-u64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-op-sub-uint64_t-uint64_t
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-sign-i64vec2
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-sign-i64vec3
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-sign-i64vec4
spec@arb_gpu_shader_int64@execution@built-in-functions@gs-sign-int64_t
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-bool-int64_t
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-bool-uint64_t
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-bvec2-i64vec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-bvec2-u64vec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-bvec3-i64vec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-bvec3-u64vec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-bvec4-i64vec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-bvec4-u64vec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-double-int64_t
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-double-uint64_t
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-dvec2-i64vec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-dvec2-u64vec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-dvec3-i64vec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-dvec3-u64vec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-dvec4-i64vec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-dvec4-u64vec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-float-int64_t
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-float-uint64_t
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-i64vec2-bvec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-i64vec2-ivec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-i64vec2-uvec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-i64vec2-vec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-i64vec3-bvec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-i64vec3-ivec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-i64vec3-uvec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-i64vec3-vec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-i64vec4-bvec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-i64vec4-ivec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-i64vec4-uvec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-i64vec4-vec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-int64_t-bool
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-int64_t-float
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-int64_t-int
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-int64_t-uint
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-u64vec2-bvec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-u64vec2-i64vec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-u64vec2-ivec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-u64vec2-uvec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-u64vec2-vec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-u64vec3-bvec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-u64vec3-i64vec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-u64vec3-ivec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-u64vec3-uvec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-u64vec3-vec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-u64vec4-bvec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-u64vec4-i64vec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-u64vec4-ivec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-u64vec4-uvec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-u64vec4-vec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-uint-int64_t
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-uint64_t-bool
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-uint64_t-float
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-uint64_t-int
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-uint64_t-int64_t
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-uint64_t-uint
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-uvec2-i64vec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-uvec3-i64vec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-uvec4-i64vec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-vec2-i64vec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-vec2-u64vec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-vec3-i64vec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-vec3-u64vec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-vec4-i64vec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-explicit-vec4-u64vec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-i64vec2-dvec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-i64vec2-u64vec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-i64vec3-dvec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-i64vec3-u64vec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-i64vec4-dvec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-i64vec4-u64vec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-int-int64_t
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-int-uint64_t
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-int64_t-double
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-int64_t-uint64_t
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-ivec2-i64vec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-ivec2-u64vec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-ivec3-i64vec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-ivec3-u64vec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-ivec4-i64vec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-ivec4-u64vec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-u64vec2-dvec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-u64vec3-dvec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-u64vec4-dvec4
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-uint-uint64_t
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-uint64_t-double
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-uvec2-u64vec2
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-uvec3-u64vec3
spec@arb_gpu_shader_int64@execution@conversion@geom-conversion-implicit-uvec4-u64vec4
```

</details>


## W07 — Bindless samplers in the GLSL type system

**Class:** software-gated  
**Gate:** AppGL's only GLSL-to-MSL path is glslang to SPIR-V to SPIRV-Cross, and every translator entry point sets a SPIR-V target. The vendored glslang registers this extension in its SPIR-V-unsupported list and hard-errors on the directive whenever a SPIR-V version is set; the SPIR-V opcodes for bindless handles exist in both forks' headers and have zero uses in any backend.  
**Tests affected:** 50

The earlier reading of this family said the SPIR-V encoding for bindless handles does not exist. It does: the capability and the three conversion opcodes are present in both forks' generated headers. What does not exist is any producer or consumer for them. The front end registers the extension name in a list of extensions not permitted when generating SPIR-V and emits an explicit error on the directive; the backend has zero uses of the conversion opcodes, against a positive control of seventy-four argument-buffer references in the same file. So the wall is two fork-level absences stacked, not an encoding gap.

This matters for how the wall reopens. It is not enough for upstream glslang to remove the name from its unsupported list — that alone would turn a clean error into a silent miscompile. The reopen condition is a real lowering in the SPIR-V generator backed by a real consumption in the MSL backend, and both should be checked by grepping for the conversion opcodes on each fork update rather than by reading release notes.

The sampler half is separated from the image half because they have different gate classes, and merging them would misreport fifty rows. The sampler rows need only the translator chain; nothing about this device constrains them. Three further rows that exercise the sampler type through border colour, conversions and uniform plumbing are included here on the same reasoning. Six rows of the family — the handle table, residency bookkeeping, limits, legality and the 64-bit attribute API — touch no GLSL sampler type at all and are tractable CPU-side work; they are deliberately not in this wall.

**Evidence**

- third_party/glslang/glslang/MachineIndependent/Versions.cpp:423-424 — the extension is pushed onto the SPIR-V-unsupported list
- third_party/glslang/glslang/MachineIndependent/Versions.cpp:1203-1208 — when a SPIR-V version is set, the directive errors with 'not allowed when using generating SPIR-V codes'
- third_party/glslang/SPIRV/spirv.hpp11:1202, :2173, :2177, :2179 — the bindless capability and the three conversion opcodes exist; third_party/SPIRV-Cross/spirv.hpp:1271, :2299, :2303, :2305 mirror them
- third_party/SPIRV-Cross — zero uses of the conversion opcodes in any backend; positive control, 74 argument-buffer references in the MSL backend
- src/shader/ShaderTranslator.cpp:9144, :9286-9287, :9386-9387, :9398 — every entry point sets a SPIR-V target, so the front-end refusal is unconditional for AppGL

**Apple documentation**

- metal/indexing-argument-buffers.md

**Re-opens when:** Re-open only when upstream glslang removes the extension from its SPIR-V-unsupported list AND backs it with a real SPIR-V lowering, and SPIRV-Cross's MSL backend gains consumption of the conversion opcodes. Re-check on every fork update by grepping the unsupported list and the opcode names, which have zero uses today.

<details>
<summary>All 50 affected tests</summary>


*Piglit OpenGL — 3*

```
spec@arb_bindless_texture@conversions
spec@arb_bindless_texture@limit
spec@arb_bindless_texture@uniform
```

*Piglit shader — 17*

```
spec@arb_bindless_texture@execution@samplers@basic-arithmetic-uvec2-texture2d
spec@arb_bindless_texture@execution@samplers@basic-texture2d
spec@arb_bindless_texture@execution@samplers@basic-texture2d-function-params
spec@arb_bindless_texture@execution@samplers@basic-texture2d-local-var-function-params
spec@arb_bindless_texture@execution@samplers@basic-ubo-binding-as-local-param-texture2d
spec@arb_bindless_texture@execution@samplers@basic-ubo-binding-as-local-struct-param-texture2d
spec@arb_bindless_texture@execution@samplers@basic-ubo-binding-texture2d
spec@arb_bindless_texture@execution@samplers@basic-ubo-texture2d
spec@arb_bindless_texture@execution@samplers@explicit-texture-binding
spec@arb_bindless_texture@execution@samplers@fs-const-index-three-dimensions
spec@arb_bindless_texture@execution@samplers@fs-struct-non-const-index
spec@arb_bindless_texture@execution@samplers@sampler-in-struct
spec@arb_bindless_texture@execution@samplers@sampler-vertex-attrib-input-output
spec@arb_bindless_texture@execution@samplers@sampler-vertex-uniform-input-output
spec@arb_bindless_texture@execution@samplers@ubo-binding-samplers-conflict
spec@arb_bindless_texture@execution@samplers@ubo-named-block
spec@arb_bindless_texture@linker@global_bindless_sampler_and_bound_sampler
```

*Piglit glslparser — 30*

```
spec@arb_bindless_texture@compiler@samplers@arith-bound-sampler-texture2d.frag
spec@arb_bindless_texture@compiler@samplers@arith-expr.vert
spec@arb_bindless_texture@compiler@samplers@arrays-of-struct.frag
spec@arb_bindless_texture@compiler@samplers@bindless-global-and-bound-global.vert
spec@arb_bindless_texture@compiler@samplers@bindless-global.vert
spec@arb_bindless_texture@compiler@samplers@bindless-local.vert
spec@arb_bindless_texture@compiler@samplers@bindless-nonuniform.vert
spec@arb_bindless_texture@compiler@samplers@bound-global.vert
spec@arb_bindless_texture@compiler@samplers@bound-local.vert
spec@arb_bindless_texture@compiler@samplers@bound-nonuniform.vert
spec@arb_bindless_texture@compiler@samplers@direct-use-sampler-constructor.frag
spec@arb_bindless_texture@compiler@samplers@explicit-conversions.vert
spec@arb_bindless_texture@compiler@samplers@flat-input.frag
spec@arb_bindless_texture@compiler@samplers@func-call-uvec2-texture2d.frag
spec@arb_bindless_texture@compiler@samplers@implicit-conversions.vert
spec@arb_bindless_texture@compiler@samplers@indexing.vert
spec@arb_bindless_texture@compiler@samplers@inout-non-matching-type.frag
spec@arb_bindless_texture@compiler@samplers@inout-struct.frag
spec@arb_bindless_texture@compiler@samplers@inout.frag
spec@arb_bindless_texture@compiler@samplers@input.frag
spec@arb_bindless_texture@compiler@samplers@input.vert
spec@arb_bindless_texture@compiler@samplers@interface-block.vert
spec@arb_bindless_texture@compiler@samplers@out-struct.frag
spec@arb_bindless_texture@compiler@samplers@out.frag
spec@arb_bindless_texture@compiler@samplers@output.frag
spec@arb_bindless_texture@compiler@samplers@output.vert
spec@arb_bindless_texture@compiler@samplers@return-struct.frag
spec@arb_bindless_texture@compiler@samplers@struct-inside-uniform-block.frag
spec@arb_bindless_texture@compiler@samplers@temporary.vert
spec@arb_bindless_texture@compiler@samplers@uniform-block-initializer.frag
```

</details>


## W10 — Abandoned vendor assembly and register-combiner profiles

**Class:** software-gated  
**Gate:** Four pre-shader-era programmable interfaces with zero API surface in the runtime and, for three of them, zero declared commands or enumerants in the registry at all. Nothing physical blocks any of them; each would need a complete front end, an instruction representation and a code generator built for a handful of rows.  
**Tests affected:** 47

This wall is deliberately distinguished from the tractable ARB assembly entry, and the distinction is the point. The core ARB vertex and fragment assembly languages are a real, buildable subsystem with a large row count behind them; they are tractable at very large effort. What is here is the tail that sits on top of that subsystem or beside it: the NV assembler profiles, the ARB fragment-program shadow profile, the ATI register-combiner API and the ATI draw-buffers extension that is itself gated on ARB assembly programs.

The NV profiles and the shadow profile are pure grammar-and-semantics extensions declaring zero commands and zero enumerants. They add opcodes and options on top of a core assembler that does not exist yet, so they cannot be reached until that assembler lands and are additive tail work afterwards. The ATI register-combiner API is a different shape entirely: twelve entry points, a shader-object model, an instruction representation and a code generator, all absent, for twenty-four rows. Its operations lower trivially to MSL arithmetic, so there is no technical obstacle at all — the wall is cost against benefit, and that is how it should be stated in public rather than dressed up as a limitation.

This is the wall most likely to be re-opened by an application need rather than by a conformance number. If a real target is measured calling any of these entry points, the arithmetic changes.

**Evidence**

- Registry: the NV vertex-program profiles and the ARB fragment-program shadow profile each declare zero commands and zero enumerants — they are pure profile strings
- src/extensions/ExtensionRegistry.mm and src/extensions/ExtensionAdvertising.mm — none of the profile strings is present
- Zero occurrences of the ARB assembly program magic or the assembly language identifiers across src and third_party
- Catalog: 24 rows on the ATI fragment-shader string, 8 on the fragment-program shadow string, 3 on ATI draw buffers, and 12 rows in the NV assembler profile families

**Re-opens when:** Re-open per sub-block and only after the core assembler exists: the NV profiles need vertex texturing opcodes, branching and the address stack; the shadow profile is downstream of ARB fragment program. Re-open the register-combiner API only if a live application target is measured calling one of its entry points.

<details>
<summary>All 47 affected tests</summary>


*Piglit OpenGL — 39*

```
spec@ati_draw_buffers@arbfp-no-index
spec@ati_draw_buffers@arbfp-no-option
spec@ati_draw_buffers@ati_draw_buffers-arbfp
spec@ati_fragment_shader@ati_fragment_shader-api-alphafirst
spec@ati_fragment_shader@ati_fragment_shader-api-gen
spec@ati_fragment_shader@ati_fragment_shader-error01-genzero
spec@ati_fragment_shader@ati_fragment_shader-error02-inside
spec@ati_fragment_shader@ati_fragment_shader-error03-outside
spec@ati_fragment_shader@ati_fragment_shader-error04-endshader
spec@ati_fragment_shader@ati_fragment_shader-error05-passes
spec@ati_fragment_shader@ati_fragment_shader-error06-regswizzle
spec@ati_fragment_shader@ati_fragment_shader-error07-instcount
spec@ati_fragment_shader@ati_fragment_shader-error08-secondary
spec@ati_fragment_shader@ati_fragment_shader-error09-allconst
spec@ati_fragment_shader@ati_fragment_shader-error10-dotx
spec@ati_fragment_shader@ati_fragment_shader-error11-invaliddst
spec@ati_fragment_shader@ati_fragment_shader-error12-invalidsrc
spec@ati_fragment_shader@ati_fragment_shader-error13-invalidarg
spec@ati_fragment_shader@ati_fragment_shader-error14-invalidmod
spec@ati_fragment_shader@ati_fragment_shader-render-constants
spec@ati_fragment_shader@ati_fragment_shader-render-default
spec@ati_fragment_shader@ati_fragment_shader-render-fog
spec@ati_fragment_shader@ati_fragment_shader-render-notexture
spec@ati_fragment_shader@ati_fragment_shader-render-ops
spec@ati_fragment_shader@ati_fragment_shader-render-precedence
spec@ati_fragment_shader@ati_fragment_shader-render-sources
spec@ati_fragment_shader@ati_fragment_shader-render-textargets
spec@nv_fragment_program_option@fp-abs-02
spec@nv_fragment_program_option@fp-condition_codes-01
spec@nv_fragment_program_option@fp-rfl
spec@nv_fragment_program_option@fp-set-02
spec@nv_fragment_program_option@fp-unpack-01
spec@nv_vertex_program2_option@vp-address-03
spec@nv_vertex_program2_option@vp-address-05
spec@nv_vertex_program2_option@vp-address-06
spec@nv_vertex_program2_option@vp-clipdistance-01
spec@nv_vertex_program2_option@vp-clipdistance-02
spec@nv_vertex_program2_option@vp-clipdistance-03
spec@nv_vertex_program2_option@vp-clipdistance-04
```

*Piglit shader — 8*

```
spec@arb_fragment_program_shadow@masked
spec@arb_fragment_program_shadow@tex-shadow1d
spec@arb_fragment_program_shadow@tex-shadow2d
spec@arb_fragment_program_shadow@tex-shadow2dnotdepth
spec@arb_fragment_program_shadow@tex-shadow2drect
spec@arb_fragment_program_shadow@txp-shadow1d
spec@arb_fragment_program_shadow@txp-shadow2d
spec@arb_fragment_program_shadow@txp-shadow2drect
```

</details>


## W14 — Advertisement that is measurably net-negative

**Class:** software-gated  
**Gate:** Nothing physical or architectural. In each case the change is understood and implementable, and it was measured to lose more passing rows than it gains — either through the generated negated-require family, or because the extension name is load-bearing for shaders AppGL itself emits and for hundreds of currently-passing rows.  
**Tests affected:** 43

This is the wall that most deserves to be stated plainly in public, because it is the one a reader is most likely to mistake for an implementation gap. Every row here is behind a change the project knows how to make. The reason none of them is scheduled is arithmetic.

Two AMD vertex-stage extensions are the clearest case. The capability already ships under a different, advertised extension string, and Apple documents the underlying vertex-stage selection as available on this GPU family. The obstacle is that the vendored front end has no knowledge of the AMD tokens and declares the relevant builtin only from a later GLSL version than the tests use; fixing that and advertising the names would admit a handful of rows while the generated negated-require family, which currently passes, would begin to skip. The measured net is negative for both.

The twenty-two preprocessor rows are the sharpest case and correct an earlier, more general conclusion. Four extension names cannot be moved into the front end's SPIR-V-unsupported list, and the reason is name-specific rather than structural. One of them appears in over eight hundred currently-passing shaders, all of them using the identical guard line; erroring on the directive would break every one. The other three are injected into real shaders by AppGL's own translator preamble — the fragment sample preamble unconditionally, and the atomic-counter pair whenever a shader uses atomic counters, which is how the conformance suite's atomic-counter cases pass. The error would fire on AppGL's own generated text. The sixty-two sibling rows for eleven other extension names are tractable by exactly the mechanism these four resist, and they sit in the tractable bucket.

The remaining rows are a compatibility extension whose advertisement is technically feasible and measurably net-negative for the same reason. A change here is a policy decision about which population the project is optimising, not an engineering one — and it would flip the moment the generated negated-require family stopped being scored.

**Evidence**

- Row-by-row measurement of the affected disabled and enabled preprocessor families, comparing rows gained against rows lost, rather than counting rows gained alone
- One of the four load-bearing names appears in over 800 currently-passing shaders, every occurrence being the identical guard line combining it with another advertised extension and a version test
- AppGL's translator preamble injects three of the four names into emitted shaders — the fragment sample preamble unconditionally, the atomic-counter pair on demand
- src/extensions/ExtensionRegistry.mm and src/extensions/ExtensionAdvertising.mm — the AMD vertex-stage tokens are absent while the equivalent ARB string is advertised and its rows pass

**Apple documentation**

- metal/rendering-to-multiple-texture-slices-in-a-draw-command.md

**Re-opens when:** Re-open if the generated negated-require preprocessor family is dropped from the scored profile or stops passing, which flips the arithmetic positive for the extension-string members; or if an application, not a conformance row, needs one of these specific spellings.

<details>
<summary>All 43 affected tests</summary>


*Piglit OpenGL — 6*

```
spec@amd_vertex_shader_layer@amd_vertex_shader_layer-layered-2d-texture-render
spec@amd_vertex_shader_layer@amd_vertex_shader_layer-layered-depth-texture-render
spec@amd_vertex_shader_viewport_index@amd_vertex_shader_viewport_index-render
spec@arb_bindless_texture@border-color
spec@ext_shader_samples_identical@ext_shader_samples_identical-simple-fs 2
spec@ext_shader_samples_identical@ext_shader_samples_identical-simple-fs 4
```

*Piglit glslparser — 37*

```
spec@amd_vertex_shader_layer@compiler@vs-redeclares-pervertex-out-layer.vert
spec@amd_vertex_shader_layer@preprocessor@enabled-compat.frag
spec@amd_vertex_shader_layer@preprocessor@enabled-compat.vert
spec@amd_vertex_shader_layer@preprocessor@enabled-core.comp
spec@amd_vertex_shader_layer@preprocessor@enabled-core.frag
spec@amd_vertex_shader_layer@preprocessor@enabled-core.geom
spec@amd_vertex_shader_layer@preprocessor@enabled-core.tesc
spec@amd_vertex_shader_layer@preprocessor@enabled-core.tese
spec@amd_vertex_shader_layer@preprocessor@enabled-core.vert
spec@amd_vertex_shader_viewport_index@compiler@vs-redeclares-pervertex-out-viewport-index-compat.vert
spec@amd_vertex_shader_viewport_index@compiler@vs-redeclares-pervertex-out-viewport-index.vert
spec@amd_vertex_shader_viewport_index@preprocessor@enabled-compat.frag
spec@amd_vertex_shader_viewport_index@preprocessor@enabled-compat.vert
spec@amd_vertex_shader_viewport_index@preprocessor@enabled-core.comp
spec@amd_vertex_shader_viewport_index@preprocessor@enabled-core.frag
spec@amd_vertex_shader_viewport_index@preprocessor@enabled-core.geom
spec@amd_vertex_shader_viewport_index@preprocessor@enabled-core.tesc
spec@amd_vertex_shader_viewport_index@preprocessor@enabled-core.tese
spec@amd_vertex_shader_viewport_index@preprocessor@enabled-core.vert
spec@arb_es3_1_compatibility@preprocessor@enabled-core.comp
spec@arb_es3_1_compatibility@preprocessor@enabled-core.frag
spec@arb_es3_1_compatibility@preprocessor@enabled-core.geom
spec@arb_es3_1_compatibility@preprocessor@enabled-core.tesc
spec@arb_es3_1_compatibility@preprocessor@enabled-core.tese
spec@arb_es3_1_compatibility@preprocessor@enabled-core.vert
spec@ext_shader_samples_identical@glsl-1.10@compiler@all-functions.frag
spec@ext_shader_samples_identical@glsl-1.10@compiler@all-functions.vert
spec@ext_shader_samples_identical@glsl-1.50@compiler@all-functions.frag
spec@ext_shader_samples_identical@glsl-1.50@compiler@all-functions.geom
spec@ext_shader_samples_identical@glsl-1.50@compiler@all-functions.vert
spec@ext_shader_samples_identical@preprocessor@enabled-compat.frag
spec@ext_shader_samples_identical@preprocessor@enabled-compat.vert
spec@ext_shader_samples_identical@preprocessor@enabled-core.frag
spec@ext_shader_samples_identical@preprocessor@enabled-core.geom
spec@ext_shader_samples_identical@preprocessor@enabled-core.tesc
spec@ext_shader_samples_identical@preprocessor@enabled-core.tese
spec@ext_shader_samples_identical@preprocessor@enabled-core.vert
```

</details>


## W15 — Features absent from every layer of the stack

**Class:** software-gated  
**Gate:** For each of these six extensions there is no entry point in the runtime, no builtin or qualifier in the vendored front end, and no lowering in the vendored MSL backend. Several also carry a stacked dependency on another gated extension. No hardware or platform obstacle was found for any of them.  
**Tests affected:** 22

This wall groups the extensions whose only common property is that nothing anywhere implements them and the work is stacked several deep. It is filed as a wall rather than as backlog because in each case the effort is very large relative to the rows, and because in several the work cannot even begin until a different gated extension has landed.

The samples-identical extension is the most instructive member. A probe compiled the exact per-sample comparison loop in MSL, and the extension's own specification permits a conservative always-false answer, so there is no technical obstacle at all. The obstacles are that the front end has no such builtin, there is no core SPIR-V opcode for it — the reference implementation lowers it inside its own compiler — and the negated-require family charges a toll of thirteen passing rows against the fifteen this would win. That combination is what keeps it here.

Variable compute group size is four absences deep: no entry point, no front-end qualifier, and two prerequisite extensions that are themselves gated. Metal takes threads-per-threadgroup as a dispatch-time argument, so a runtime-chosen local size is actually the natural Metal shape and strictly easier to express than the GLSL compile-time layout it replaces — which is worth saying, because it means this reopens cleanly once its prerequisites land. Pinned memory is similar: Metal has the exact primitive, a no-copy buffer over a page-aligned client pointer, and unified memory makes shared storage natural; what is missing is the GL object model around it. Window rectangles, half-float vertex data and the image-function atomics complete the set.

The honest summary is that none of these is blocked. All of them are unscheduled, and the reopen conditions are stated so that a future reader can tell the difference.

**Evidence**

- Probe on this device compiled the per-sample comparison loop in MSL, confirming no platform obstacle for the samples-identical family
- third_party/glslang — no builtin for the samples-identical function and no qualifier for variable compute group size; positive controls present for neighbouring features
- No core SPIR-V opcode exists for the samples-identical operation; the reference implementation lowers it inside its own compiler
- The GL object models for pinned memory, window rectangles and half-float vertex data have zero entry points in the runtime
- Measured toll: the negated-require family charges 13 passing rows against the samples-identical advertisement

**Apple documentation**

- metal/MTLDevice/makeBuffer(bytesNoCopy:length:options:deallocator:).md

**Re-opens when:** Re-open per member. Samples-identical: only if upstream glslang gains the builtin, making the fork change a rebase rather than an invention, or if the negated-require rows leave the scored population. Variable compute group size: only after compute shader and atomic counters are both advertised and green, then re-derive the population. Pinned memory: if a no-copy client-storage buffer path is built for any other reason.

<details>
<summary>All 22 affected tests</summary>


*Piglit OpenGL — 14*

```
spec@amd_pinned_memory@decrement-offset
spec@amd_pinned_memory@increment-offset
spec@amd_pinned_memory@map-buffer decrement-offset
spec@amd_pinned_memory@map-buffer increment-offset
spec@amd_pinned_memory@map-buffer offset=0
spec@amd_pinned_memory@offset=0
spec@arb_compute_variable_group_size@errors
spec@arb_compute_variable_group_size@local-size
spec@arb_compute_variable_group_size@minmax
spec@ext_shader_image_load_store@image_functions
spec@ext_window_rectangles@dlist
spec@ext_window_rectangles@errors
spec@ext_window_rectangles@render
spec@nv_half_float@attribs-half-float
```

*Piglit shader — 2*

```
spec@arb_compute_variable_group_size@execution@basic-local-size
spec@arb_compute_variable_group_size@execution@fixed-local-size
```

*Piglit glslparser — 6*

```
spec@arb_compute_variable_group_size@compiler@do_nothing.comp
spec@arb_compute_variable_group_size@compiler@gl_localgroupsizearb_illegal_use.comp
spec@arb_compute_variable_group_size@compiler@gl_localgroupsizearb_layout.comp
spec@arb_compute_variable_group_size@compiler@mixed_fixed_variable_local_work_size.comp
spec@arb_compute_variable_group_size@compiler@mixed_variable_fixed_local_work_size.comp
spec@ext_shader_samples_identical@preprocessor@enabled-core.comp
```

</details>


---

# combination

More than one wall applies; each is named in the entry.


## W04 — Sixty-four-bit values across a Metal stage boundary

**Class:** combination  
**Gate:** Platform half, re-measured and permanent: a 64-bit integer in a vertex return struct is rejected with "invalid return type 'VOut' for vertex function", and the matching fragment struct with "type 'VOut' is not valid for attribute 'stage_in'"; with a flat qualifier it additionally rejects the type for that attribute. Identical at every language level from macos-metal2.2 through metal4.0, so it is a type-system rule and not a version gate. Software half: AppGL's stage transport rewriter only handles the double-float carrier, not a general 64-bit stage field.  
**Tests affected:** 280

This is the cleanest platform wall in the catalog, and it was established by compiling rather than by reading. Three distinct diagnostics reject the construct, they reproduce identically at five language levels including the newest, and the vertex-format enumeration corroborates them: fifty-eight vertex formats are listed and none is 64-bit, while the char, short, int, float and half families are all present as a positive control. Sixty-four-bit types are perfectly legal as Metal buffer and structure data types, which is why this is a stage-interface rule specifically and not a claim that Metal lacks the type.

The software half is what makes this a combination rather than a pure platform wall, and it is also the route by which the wall could eventually be dismantled. A bypass exists and was measured: packing the value into a pair of 32-bit unsigned integers and reinterpreting on the far side compiles at all five language levels. AppGL already runs exactly this shape for emulated doubles — the stage-structure rewriter recognises the double-float carrier and rewrites the fields around it — but the rewriter early-returns unless the structure body contains that specific carrier type. Generalising it from one named carrier to any 64-bit stage field is the fix, and it is a real fix in AppGL's own code; it is filed as a wall rather than as tractable work because the effort is very large, nothing downstream currently depends on it, and the platform half means the naive route will never open.

The two hundred and eighty rows are the complete vs-out-fs-in interface sweep of the int64 extension, and they are separated from the rest of that extension by a single unambiguous label segment, which is why the predicate is one rule.

**Evidence**

- Measured on this device: a 64-bit integer in a vertex return struct and the matching fragment stage_in structure are rejected at macos-metal2.2, macos-metal2.3, metal3.0, metal3.2 and metal4.0, with three distinct diagnostics
- Measured on this device: the two-32-bit-word packing bypass compiles clean at all five language levels
- src/shader/ShaderTranslator.cpp:926-1000 — the stage-structure rewriter early-returns unless the structure body contains the double-float carrier; :1142 and :1249 are its entry points
- Metal vertex format enumeration: 58 formats, none 64-bit; positive control, the int, short and char families are all present

**Apple documentation**

- metal/mtldatatype/long.md
- metal/mtlvertexformat.md

**Re-opens when:** Re-open when the stage transport is generalised from the double-float carrier to any 64-bit stage field for an unrelated reason, or if a future Metal revision admits 64-bit types in a stage_out structure — verify by recompiling the stage-io probe, which is rejected at every level up to metal4.0 today.

<details>
<summary>All 280 affected tests</summary>


*Piglit shader — 280*

```
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float-and-float-and-float-and-i64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float-and-float-and-float-and-i64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float-and-float-and-float-and-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float-and-float-and-float-and-u64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float-and-float-and-float-and-u64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float-and-float-and-float-and-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float-and-i64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float-and-i64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float-and-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float-and-int64_t@3@2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float-and-u64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float-and-u64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float-and-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float-and-uint64_t@3@2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float@2-and-i64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float@2-and-i64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float@2-and-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float@2-and-u64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float@2-and-u64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float@2-and-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float@3-and-i64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float@3-and-i64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float@3-and-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float@3-and-u64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float@3-and-u64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float@3-and-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float@4-and-i64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float@4-and-i64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float@4-and-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float@4-and-u64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float@4-and-u64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-float@4-and-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-i64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-i64vec2@3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-i64vec2@4
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-i64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-i64vec3@2@2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-i64vec3@3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-i64vec3@4
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-int64_t@3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-int64_t@3@2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-int64_t@4
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-float-float-i64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-float-float-i64vec2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-float-float-i64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-float-float-i64vec3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-float-float-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-float-float-int64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-float-float-u64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-float-float-u64vec2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-float-float-u64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-float-float-u64vec3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-float-float-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-float-float-uint64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-i64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-i64vec2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-i64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-i64vec3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-int64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-int64_t@3@2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-int64_t@3@2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-u64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-u64vec2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-u64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-u64vec3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-uint64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-uint64_t@3@2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float-uint64_t@3@2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@2-i64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@2-i64vec2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@2-i64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@2-i64vec3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@2-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@2-int64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@2-u64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@2-u64vec2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@2-u64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@2-u64vec3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@2-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@2-uint64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@3-i64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@3-i64vec2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@3-i64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@3-i64vec3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@3-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@3-int64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@3-u64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@3-u64vec2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@3-u64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@3-u64vec3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@3-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@3-uint64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@4-i64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@4-i64vec2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@4-i64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@4-i64vec3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@4-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@4-int64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@4-u64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@4-u64vec2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@4-u64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@4-u64vec3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@4-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-float@4-uint64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-i64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-i64vec2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-i64vec2@3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-i64vec2@3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-i64vec2@4
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-i64vec2@4-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-i64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-i64vec3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-i64vec3@2@2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-i64vec3@2@2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-i64vec3@3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-i64vec3@3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-i64vec3@4
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-i64vec3@4-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-int64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-int64_t@3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-int64_t@3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-int64_t@3@2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-int64_t@3@2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-int64_t@4
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-int64_t@4-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2-i64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2-i64vec2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2-i64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2-i64vec3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2-int64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2-u64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2-u64vec2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2-u64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2-u64vec3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2-uint64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2-s3@2-float-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2-s3@2-float-int64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2-s3@2-float-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2-s3@2-float-uint64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2-s3@2-vec3-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2-s3@2-vec3-int64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2-s3@2-vec3-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2-s3@2-vec3-uint64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2@2-float-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2@2-float-int64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2@2-float-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2@2-float-uint64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2@2-vec2-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2@2-vec2-int64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2@2-vec2-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2@2-vec2-uint64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2@2-vec3-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2@2-vec3-int64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2@2-vec3-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@2@2-vec3-uint64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@3-i64vec2-float
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@3-i64vec2-float-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@3-i64vec3-float
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@3-i64vec3-float-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@3-int64_t-float
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@3-int64_t-float-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@3-u64vec2-float
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@3-u64vec2-float-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@3-u64vec3-float
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@3-u64vec3-float-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@3-uint64_t-float
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-s2@3-uint64_t-float-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-u64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-u64vec2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-u64vec2@3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-u64vec2@3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-u64vec2@4
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-u64vec2@4-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-u64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-u64vec3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-u64vec3@2@2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-u64vec3@2@2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-u64vec3@3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-u64vec3@3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-u64vec3@4
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-u64vec3@4-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-uint64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-uint64_t@3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-uint64_t@3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-uint64_t@3@2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-uint64_t@3@2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-uint64_t@4
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-uint64_t@4-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec2-i64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec2-i64vec2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec2-i64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec2-i64vec3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec2-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec2-int64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec2-int64_t@3@2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec2-int64_t@3@2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec2-u64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec2-u64vec2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec2-u64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec2-u64vec3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec2-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec2-uint64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec2-uint64_t@3@2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec2-uint64_t@3@2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec3-i64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec3-i64vec2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec3-i64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec3-i64vec3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec3-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec3-int64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec3-int64_t@3@2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec3-int64_t@3@2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec3-u64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec3-u64vec2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec3-u64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec3-u64vec3-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec3-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec3-uint64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec3-uint64_t@3@2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1-vec3-uint64_t@3@2-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1@2-s2@2-s3@2-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1@2-s2@2-s3@2-int64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1@2-s2@2-s3@2-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s1@2-s2@2-s3@2-uint64_t-location-0
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2-i64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2-i64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2-u64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2-u64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2@2-s3@2-float-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2@2-s3@2-float-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2@2-s3@2-vec3-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2@2-s3@2-vec3-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2@2@2-float-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2@2@2-float-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2@2@2-vec2-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2@2@2-vec2-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2@2@2-vec3-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2@2@2-vec3-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2@3-i64vec2-float
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2@3-i64vec3-float
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2@3-int64_t-float
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2@3-u64vec2-float
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2@3-u64vec3-float
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-s2@3-uint64_t-float
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-u64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-u64vec2@3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-u64vec2@4
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-u64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-u64vec3@2@2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-u64vec3@3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-u64vec3@4
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-uint64_t@3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-uint64_t@3@2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-uint64_t@4
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-vec2-and-i64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-vec2-and-i64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-vec2-and-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-vec2-and-int64_t@3@2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-vec2-and-u64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-vec2-and-u64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-vec2-and-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-vec2-and-uint64_t@3@2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-vec3-and-i64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-vec3-and-i64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-vec3-and-int64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-vec3-and-int64_t@3@2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-vec3-and-u64vec2
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-vec3-and-u64vec3
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-vec3-and-uint64_t
spec@arb_gpu_shader_int64@execution@inout@vs-out-fs-in-vec3-and-uint64_t@3@2
```

</details>


## W19 — Bindless images over Tier 1 argument buffers

**Class:** combination  
**Gate:** Three gates stacked. The same vendored front-end refusal and absent MSL lowering as the sampler half; a second unadvertised extension named by forty-nine of the fifty rows; and, measured on this device, argument buffers at Tier 1, where Apple documents that argument buffers cannot include writable textures and cannot be accessed through pointer indexing.  
**Tests affected:** 50

The image half of bindless texture is separated from the sampler half because it carries a genuine device-side constraint that the sampler half does not, and merging them would have attributed a hardware-adjacent limit to fifty rows that do not have one. Argument buffers on this part are Tier 1, measured rather than assumed, and Apple's Tier 1 limits are explicit: argument buffers need to be immutable because the GPU cannot modify their contents, cannot be accessed through pointer indexing, and cannot include writable textures. Writable bindless images are exactly the shape that rules out.

It is worth being precise about what is and is not silicon-limited here, because it is easy to overstate. Read-write texture support on this device is Tier 2, so plain image load and store is not silicon-limited at all — a skip in that family is software-gated and belongs in the tractable bucket, where six hundred and seven of its rows sit. The Tier 1 constraint bites only on the argument-buffer residency model that bindless handles require. Any public statement that conflates the argument-buffer tier with the read-write texture tier is wrong.

Forty-nine of the fifty rows also name the image load-store extension in their configuration, and the glslparser harness reports only the first miss, which is why they surface under the bindless token. That second gate is itself tractable, so the ordering matters: delivering and advertising image load-store would unblock the second gate and leave these rows standing on the first and third.

The reopen condition is conjunctive and should be treated as such. All three must move: a real translator lowering, the second extension delivered, and either a device reporting Tier 2 argument buffers or a demonstrated Tier-1-legal bounded image-table carrier.

**Evidence**

- Measured on this device: argumentBuffersSupport = Tier 1, readWriteTextureSupport = Tier 2
- Measured require census: the compiler image directory names the image load-store extension in 34 of 34 files, execution in 10 of 11 in-cluster, linker in 5 of 6 — 49, not 50
- tests/spec/arb_bindless_texture/execution/images/basic-imagestore.shader_test — declares a bindless writeonly image uniform, the exact shape Tier 1 excludes
- src/extensions/ExtensionRegistry.mm — zero hits for the image load-store and bindless strings; positive control, three neighbouring extension names are present, so no third gate hides behind those configuration lines

**Apple documentation**

- metal/improving-cpu-performance-by-using-argument-buffers.md
- metal/encoding-argument-buffers-on-the-gpu.md:35
- metal/MTLArgumentBuffersTier.md
- metal/MTLReadWriteTextureTier.md

**Re-opens when:** Re-open only when ALL of: the translator lowering exists end to end; the image load-store extension is delivered and advertised, unblocking 49 of the 50; and either the target device reports Tier 2 argument buffers or a Tier-1-legal bounded image-table carrier is demonstrated to satisfy the family's limits.

<details>
<summary>All 50 affected tests</summary>


*Piglit shader — 16*

```
spec@arb_bindless_texture@execution@images@basic-arithmetic-uvec2-imagestore
spec@arb_bindless_texture@execution@images@basic-imageatomicexchange
spec@arb_bindless_texture@execution@images@basic-imagestore
spec@arb_bindless_texture@execution@images@basic-imagestore-function-params
spec@arb_bindless_texture@execution@images@explicit-image-binding
spec@arb_bindless_texture@execution@images@fs-const-index-three-dimensions
spec@arb_bindless_texture@execution@images@fs-struct-non-const-index
spec@arb_bindless_texture@execution@images@image-vertex-attrib-input-output
spec@arb_bindless_texture@execution@images@image-vertex-uniform-input-output
spec@arb_bindless_texture@execution@images@ubo-named-block
spec@arb_bindless_texture@execution@images@uniform-struct
spec@arb_bindless_texture@linker@global_bindless_image_and_bound_image
spec@arb_bindless_texture@linker@global_bindless_image_and_bound_sampler
spec@arb_bindless_texture@linker@global_bindless_sampler_and_bindless_image
spec@arb_bindless_texture@linker@global_bindless_sampler_and_bound_image
spec@arb_bindless_texture@linker@global_bound_sampler_and_bound_image
```

*Piglit glslparser — 34*

```
spec@arb_bindless_texture@compiler@images@arith-bound-image.frag
spec@arb_bindless_texture@compiler@images@arith-expr.vert
spec@arb_bindless_texture@compiler@images@arrays-of-struct.frag
spec@arb_bindless_texture@compiler@images@bindless-global-and-bound-global.vert
spec@arb_bindless_texture@compiler@images@bindless-global.vert
spec@arb_bindless_texture@compiler@images@bindless-local.vert
spec@arb_bindless_texture@compiler@images@bindless-nonuniform.vert
spec@arb_bindless_texture@compiler@images@bound-global.vert
spec@arb_bindless_texture@compiler@images@bound-local.vert
spec@arb_bindless_texture@compiler@images@bound-nonuniform.vert
spec@arb_bindless_texture@compiler@images@direct-use-image-constructor.frag
spec@arb_bindless_texture@compiler@images@explicit-conversions.vert
spec@arb_bindless_texture@compiler@images@flat-input.frag
spec@arb_bindless_texture@compiler@images@func-call-uvec2-image.frag
spec@arb_bindless_texture@compiler@images@implicit_conversions.vert
spec@arb_bindless_texture@compiler@images@indexing.vert
spec@arb_bindless_texture@compiler@images@inout-non-matching-type.frag
spec@arb_bindless_texture@compiler@images@inout-struct.frag
spec@arb_bindless_texture@compiler@images@inout.frag
spec@arb_bindless_texture@compiler@images@input.frag
spec@arb_bindless_texture@compiler@images@input.vert
spec@arb_bindless_texture@compiler@images@interface-block.vert
spec@arb_bindless_texture@compiler@images@nested-struct-arrays-mismatch-format.frag
spec@arb_bindless_texture@compiler@images@nested-struct-with-arrays-no-qualifiers.frag
spec@arb_bindless_texture@compiler@images@out-struct.frag
spec@arb_bindless_texture@compiler@images@out.frag
spec@arb_bindless_texture@compiler@images@output.frag
spec@arb_bindless_texture@compiler@images@output.vert
spec@arb_bindless_texture@compiler@images@return-struct.frag
spec@arb_bindless_texture@compiler@images@struct-inside-uniform-block.frag
spec@arb_bindless_texture@compiler@images@struct-with-arrays-mismatch-format.frag
spec@arb_bindless_texture@compiler@images@struct-with-arrays-no-qualifiers.frag
spec@arb_bindless_texture@compiler@images@temporary.vert
spec@arb_bindless_texture@compiler@images@uniform-block-initializer.frag
```

</details>


## W16 — Rasteriser coverage control Metal does not expose

**Class:** combination  
**Gate:** Metal exposes no conservative rasterisation state anywhere on the render pipeline descriptor or the render command encoder, and MSL rejects an inner-coverage fragment attribute as unknown. Alpha-to-coverage is exposed as a boolean only; Apple documents the coverage-to-mask function as implementation-defined, often using dither patterns, with no dither-mode control anywhere in the API.  
**Tests affected:** 10

Both members of this wall want to reach inside the step where the rasteriser turns geometry and alpha into a coverage mask. Metal treats that step as opaque, and the documentation is explicit that it is implementation-defined.

Conservative rasterisation splits eight rows against two, and the split is worth recording because it is easy to over-claim. Post-depth-coverage is genuinely available in Metal as a fragment-function parameter and the vendored front end already implements it under the ARB and EXT spellings — those two rows are software-gated on a missing vendor token and would move. Inner coverage and conservative rasterisation proper are not available at all; the attribute is rejected as unknown and no pipeline state exists.

The alpha-to-coverage dither rows are the purer platform case. The pipeline descriptor exposes alpha-to-coverage and alpha-to-one as booleans and nothing else. The tests measure the dither pattern the implementation chooses, which Apple documents as implementation-defined and does not parameterise. Two further rows of that family request eight and sixteen samples and are claimed by the device sample ceiling instead, which is why this entry holds four of the six.

A related and separately verified device fact is worth keeping alongside this wall for anyone working nearby: alpha-to-one on this platform is attachment-zero only, so auxiliary attachments need a fragment-shader alpha force while attachment zero stays on the hardware flag.

**Evidence**

- Metal render pipeline descriptor and render command encoder enumerations: no conservative rasterisation or coverage-expansion state exists
- Measured on this device: an inner-coverage fragment attribute is rejected as an unknown attribute, while post-depth-coverage compiles as a positive control
- third_party/glslang implements post-depth-coverage under the ARB and EXT spellings but has no token for the vendor conservative-rasterisation extension
- Catalog: 10 rows on the conservative-rasterisation string and 4 of the 6 dither-control rows, the other 2 being above the device sample ceiling

**Apple documentation**

- metal/MTLRenderPipelineDescriptor.md
- metal/MTLTriangleFillMode.md

**Re-opens when:** Re-open the conservative-rasterisation rows only if Metal adds a conservative rasterisation pipeline state; re-test by probing for an inner-coverage fragment attribute alongside the post-depth-coverage positive control. Re-open the dither rows only if Metal gains an explicit alpha-to-coverage dither control.

<details>
<summary>All 10 affected tests</summary>


*Piglit OpenGL — 4*

```
spec@intel_conservative_rasterization@intel_conservative_rasterization-depthcoverage
spec@intel_conservative_rasterization@intel_conservative_rasterization-innercoverage
spec@intel_conservative_rasterization@intel_conservative_rasterization-invalid
spec@intel_conservative_rasterization@intel_conservative_rasterization-tri
```

*Piglit glslparser — 6*

```
spec@intel_conservative_rasterization@compiler@inner_coverage.gl.frag
spec@intel_conservative_rasterization@compiler@inner_coverage.gl.vert
spec@intel_conservative_rasterization@compiler@inner_post_depth_coverage.gl.frag
spec@intel_conservative_rasterization@compiler@inner_post_depth_coverage.gl.vert
spec@intel_conservative_rasterization@compiler@post_depth_coverage.gl.frag
spec@intel_conservative_rasterization@compiler@post_depth_coverage.gl.vert
```

</details>


## W12 — Compressed formats with no Metal pixel format

**Class:** combination  
**Gate:** Neither format exists in Metal's pixel-format enumeration: zero of the enumerated cases match the 3dfx family, and the ASTC entries are exhaustively two-dimensional block footprints from 4x4 to 12x12 with no volumetric block. Software half: unlike the other compressed families, neither can fall back onto an existing Metal block format, so each would need a complete codec written from scratch.  
**Tests affected:** 7

Compressed-format coverage is otherwise a success story in this catalog — the BC families, ETC2 and EAC, ASTC's two-dimensional footprints and the luminance-alpha variants either work today or are tractable format-table entries. These seven rows are the residue where the borrowing trick does not apply.

The 3dfx format has no Metal pixel format and no block layout close enough to reinterpret, so serving four rows would mean vendoring or writing a complete encoder and decoder for a format with two block geometries. The volumetric ASTC rows are a different shape: two-dimensional ASTC is fully present and the GPU decodes it in fixed-function hardware, but the test sweeps three-dimensional block dimensions from 3x3x3 through 6x6x6, and no volumetric footprint appears anywhere in the enumeration. The only remaining route is CPU decompression, which defeats the purpose of a compressed format and would break the compressed-image round trip.

Both reopen conditions are verifiable by re-enumerating Metal's pixel formats rather than by re-reading release notes, which is the right discipline for a claim of this shape.

**Evidence**

- Metal pixel-format enumeration: zero of the enumerated cases match the 3dfx family; BC1 through BC7, ETC2, EAC, ASTC and PVRTC are all present as positive controls
- Metal pixel-format enumeration: the complete compressed ASTC list is 4x4 through 12x12 in sRGB, LDR and HDR — every footprint two-dimensional
- specs/piglit/tests/spec/oes_texture_compression_astc/oes_compressed_astc-miptree-3d.c:225-235 — the block dimension list runs 3x3x3 through 6x6x6
- src/caps/GLCapabilities.mm — no format-table entry can be constructed for either family because there is no target Metal format

**Apple documentation**

- metal/MTLPixelFormat.md
- metal/MTLPixelFormat.md:167-196

**Re-opens when:** Re-open only if Metal adds the 3dfx format or volumetric ASTC pixel formats — verify by re-listing the pixel-format enumeration, not by reading release notes — or if a licence-compatible codec is vendored for an unrelated reason.

<details>
<summary>All 7 affected tests</summary>


*Piglit OpenGL — 7*

```
spec@3dfx_texture_compression_fxt1@compressedteximage gl_compressed_rgb_fxt1_3dfx
spec@3dfx_texture_compression_fxt1@compressedteximage gl_compressed_rgba_fxt1_3dfx
spec@3dfx_texture_compression_fxt1@fbo-generatemipmap-formats
spec@3dfx_texture_compression_fxt1@fxt1-teximage
spec@oes_texture_compression_astc@miptree-3d-gl hdr
spec@oes_texture_compression_astc@miptree-3d-gl ldr
spec@oes_texture_compression_astc@miptree-3d-gl srgb
```

</details>


## W18 — Derivatives inside a Metal kernel function

**Class:** combination  
**Gate:** Platform half, measured: the Metal compiler rejects derivative intrinsics inside a kernel function outright — "function air.dfdx.f32 is not allowed within a kernel function". Software half: the compute-shader extension is unadvertised and the vendored MSL backend has no derivative-group lowering.  
**Tests affected:** 6

Compute-shader derivatives require the compiler to arrange invocations into quads or linear groups so that neighbouring values are available for a finite difference. Metal's fragment stage does this implicitly; its kernel functions do not, and the compiler rejects the intrinsic by name rather than producing a degraded result. That is a clean, quotable diagnostic and it was measured rather than inferred.

The software half has two parts and both matter for the reopen condition. The compute-shader extension itself is unadvertised — a separate, tractable population of two hundred and twenty-one rows — so even the front end is not currently reached. And the vendored MSL backend has no derivative-group lowering, which is what a software emulation would have to be built on: threadgroup memory exchange between quad neighbours, which is expressible but is real work.

The five compile-only rows of this family are not here. They are compile-only, the vendored front end already implements the qualifiers, and they need nothing but the advertised string; they sit in the tractable advertisement entry. Splitting the family that way is the difference between a twelve-row wall and a seventeen-row overstatement.

**Evidence**

- Measured on this device: the Metal compiler rejects a derivative intrinsic inside a kernel function with a named diagnostic
- third_party/SPIRV-Cross — no derivative-group lowering for MSL; positive control, the fine-derivative opcode is emitted for fragment functions
- src/extensions/ExtensionRegistry.mm — the compute-shader extension string is unadvertised, so the front end is not reached today
- Catalog: 8 execution rows and 4 linker rows carry the platform gate; the 5 compile-only rows do not and are tractable

**Apple documentation**

- metal/improving-edge-rendering-quality-with-multisample-antialiasing-msaa.md:56

**Re-opens when:** Re-open if a Metal release permits derivative intrinsics in kernel functions — re-run the probe and watch that single rejection line — or if SPIRV-Cross gains a compute-derivative emulation over threadgroup memory that AppGL can adopt.

<details>
<summary>All 6 affected tests</summary>


*Piglit shader — 6*

```
spec@nv_compute_shader_derivatives@execution@derivatives-coarse-linear
spec@nv_compute_shader_derivatives@execution@derivatives-coarse-quads
spec@nv_compute_shader_derivatives@execution@derivatives-fine-linear
spec@nv_compute_shader_derivatives@execution@derivatives-fine-quads
spec@nv_compute_shader_derivatives@execution@texture-implicit-lod-linear
spec@nv_compute_shader_derivatives@execution@texture-implicit-lod-quads
```

</details>


## W11 — Host-OS object interop with no macOS import path

**Class:** combination  
**Gate:** Platform half: Metal's cross-process synchronisation primitive is a shareable event handle, an archivable object passed over inter-process communication; there is no POSIX file-descriptor import, which is the entire subject of the file-descriptor variants. Software half: the GL semaphore and memory-object models have zero entry points in the runtime.  
**Tests affected:** 2

External-object interop is the one place in the catalog where the wall is the operating system rather than the GPU or the translator. The GL extensions in question are designed around importing a driver object from a POSIX file descriptor, which is how the Linux and Vulkan ecosystems share memory and synchronisation primitives across processes. Metal's equivalent is an archivable handle object passed over inter-process communication, and no documented path converts between the two.

The software half is real and is what keeps this classified as a combination: the entry points do not exist, so even the intra-process subset of the semaphore model — which a shareable event could serve — is unimplemented. That gives a partial reopen route worth recording. Building the semaphore object model on top of shareable events and advertising only the non-file-descriptor extension would move the base rows, leaving only the file-descriptor variants behind the platform half. Whether that is worth doing for a two-row gain is a project decision, not a technical one, which is exactly why the reopen criterion states both arms.

**Evidence**

- The GL semaphore object model — generate, delete, is-semaphore, parameter, wait and signal — has zero entry points in the runtime
- The external memory-object model likewise has zero entry points
- Catalog: 2 rows on the semaphore string and 2 on the memory-object string, all four printing a require-extension skip as their first log line

**Apple documentation**

- metal/MTLSharedEventHandle.md

**Re-opens when:** Re-open if either Apple documents a file-descriptor or mach-port import for a shared event, or the project adopts the intra-process shared-event framing and accepts advertising the non-file-descriptor extension alone.

<details>
<summary>All 2 affected tests</summary>


*Piglit OpenGL — 2*

```
spec@ext_external_objects_fd@memory-object-api-errors
spec@ext_external_objects_fd@semaphore-api-errors
```

</details>


## W06 — The numeric envelope of the double-float transport

**Class:** combination  
**Gate:** Platform half: Metal exposes no 64-bit floating-point scalar type; the data-type enumeration carries float, half and bfloat families and no double. Software half: AppGL's binary64 emulation is a pair of 32-bit float limbs, so the exponent field is eight bits wide and the mantissa is roughly forty-eight to forty-nine bits against binary64's fifty-three.  
**Tests affected:** 1

This wall is one row, and it is kept separate because it is the only place where a permanent limit is arithmetic rather than architectural, and because it names the boundary of a transport that a great deal of tractable work sits on top of. The test asks for the exponents of values at the extremes of binary64 and expects minus one thousand and twenty-one and positive one thousand and twenty-four. A double-float pair inherits the exponent field of its high limb, which is binary32's eight bits, so those exponents are unrepresentable — the overflow side already saturates to infinity and the underflow side has no encoding state left to borrow.

The research also identified a second row whose tolerance comparison sits inside the mantissa deficit of roughly four bits. That row could not be separated from its siblings by any predicate over the catalog, so it is not claimed here; it sits inside the double-float transport tractable entry and is subtracted from that entry's yield rather than counted twice. Under-claiming is the right error here: this wall's membership is exactly what the predicate can prove.

The distinction that matters for a reader is that almost everything else in the double-float area is tractable. Conversion helpers, packing and unpacking, uniform seeding, namespace-qualified builtin resolution and the transport form of vector uniforms are all defects with fix sites. What is permanent is only the range and precision that two 32-bit limbs can carry.

**Evidence**

- specs/piglit/tests/spec/arb_gpu_shader_fp64/execution/built-in-functions/fs-frexp-dvec4.shader_test:48-72 — the only uncommented draw and probe pair expects exponents -1021, -1021, 1024, 1024
- Metal data-type enumeration: float, half and bfloat families are present; no double entry exists (positive control passes)
- The double-float carrier is a pair of binary32 limbs, so the exponent field is binary32's eight bits and no free encoding state remains at either extreme

**Apple documentation**

- metal/MTLDataType.md

**Re-opens when:** Re-open only if the double-float carrier is replaced by a full binary64 soft-float, or if Apple ships a Metal data type with binary64 range on this GPU family — watch the Metal data-type enumeration for a double entry.

<details>
<summary>All 1 affected tests</summary>


*Piglit shader — 1*

```
spec@arb_gpu_shader_fp64@execution@built-in-functions@fs-frexp-dvec4
```

</details>


---

# Undetermined


## Explicit-layout transport across a real stage boundary

**Tests affected:** 24

The compile-only, linker and preprocessor halves of the explicit-layouts family are well understood and sit in the tractable bucket. What is unresolved is the execution half, and the reason is specific rather than general: the only transport for which the Metal surface was actually probed is vertex to fragment. The geometry-routed rows go through a CPU interpreter that has no concept of a component decoration at all, so their outcome after advertisement is a guess. The tessellation-routed rows are the opposite case — partial component machinery already exists there, and nobody has measured what it does end to end.

Eight further rows are the buffer, offset and stride qualifiers for transform feedback, reported under the transform-feedback token. The capture path for shader-declared feedback is genuinely absent, so these rows would be admitted by advertisement and would then have to fail; whether they fail loudly or produce wrong values has not been established.

This is the largest undetermined group and it is a good candidate for the next round of measurement because the experiment is cheap: advertise in a scratch build, run the forty-nine, and classify the outcomes.

**What would settle it:** A measured run of the forty-nine rows with the extension advertised in a scratch build, classified by stage route. Specifically: whether the geometry interpreter's lack of a component decoration produces a bail, a wrong value or a correct result by accident; whether the existing partial tessellation component machinery carries these cases end to end; and whether the shader-declared feedback rows fail at capture or at reflection.

<details>
<summary>All 24 affected tests</summary>


*Piglit OpenGL — 8*

```
spec@arb_enhanced_layouts@arb_enhanced_layouts-transform-feedback-layout-qualifiers_gs
spec@arb_enhanced_layouts@arb_enhanced_layouts-transform-feedback-layout-qualifiers_gs_max
spec@arb_enhanced_layouts@arb_enhanced_layouts-transform-feedback-layout-qualifiers_vs
spec@arb_enhanced_layouts@arb_enhanced_layouts-transform-feedback-layout-qualifiers_vs_interface
spec@arb_enhanced_layouts@arb_enhanced_layouts-transform-feedback-layout-qualifiers_vs_named_interface
spec@arb_enhanced_layouts@arb_enhanced_layouts-transform-feedback-layout-qualifiers_vs_struct
spec@arb_enhanced_layouts@arb_enhanced_layouts-transform-feedback-layout-query-api
spec@arb_enhanced_layouts@gs-stream-location-aliasing
```

*Piglit shader — 16*

```
spec@arb_enhanced_layouts@execution@block-member-locations@sso-block-member-layout-location
spec@arb_enhanced_layouts@execution@component-layout@fs-output
spec@arb_enhanced_layouts@execution@component-layout@sso-vs-gs-fs-array-interleave
spec@arb_enhanced_layouts@execution@component-layout@tcs-tes-fs-array-with-non-array-interleave
spec@arb_enhanced_layouts@execution@component-layout@vs-attribs-array
spec@arb_enhanced_layouts@execution@component-layout@vs-fs
spec@arb_enhanced_layouts@execution@component-layout@vs-fs-array-dvec3
spec@arb_enhanced_layouts@execution@component-layout@vs-gs-fs
spec@arb_enhanced_layouts@execution@component-layout@vs-gs-fs-double
spec@arb_enhanced_layouts@execution@component-layout@vs-tcs-load-output
spec@arb_enhanced_layouts@execution@component-layout@vs-tcs-load-output-indirect
spec@arb_enhanced_layouts@execution@component-layout@vs-tcs-tes-fs-ifc-array-interleave
spec@arb_enhanced_layouts@matching_64bit_types_1
spec@arb_enhanced_layouts@matching_64bit_types_1_loc_1
spec@arb_enhanced_layouts@matching_64bit_types_2
spec@arb_enhanced_layouts@matching_64bit_types_2_loc_1
```

</details>


## Multisample resolve, blit and coverage residue

**Tests affected:** 2

Every row here is at a sample count the hardware supports, which is what makes the group interesting: the device wall does not explain any of it. The shader-driven copy and resolve path is reached and taken on every tile for depth and stencil region blits and still produces wrong data. Multiple-render-target resolve, flipped and clipped blits and the non-fast-clear path form a second residue. Alpha-to-coverage combined with dual-source blending draws but does not produce the expected coverage. Clearing a multisample framebuffer with no draw buffer zero is rejected with a framebuffer error. Sample-mask execution and multisample stencil clear form a third group, and two sample-position rows report positions that do not match the expected pattern.

Four rows in this set — one-to-many depth and stencil upsampling — are individually tractable, since the shader path declines on a sample-count mismatch and the fallback cannot serve them. They are kept here because separating them would split a group whose members plausibly share instrumentation rather than a fix.

This is the group most likely to yield to a single instrumented run, because the resolve path is one code path and its behaviour can be dumped per tile.

**What would settle it:** An instrumented run of the shader-driven copy and resolve path with per-tile output, plus the Metal validation layer enabled so that an illegal call that currently moves nothing becomes a named defect. Also needed: whether the sample-position rows disagree with Metal's actual pattern or with the expected GL pattern, which are different claims.

<details>
<summary>All 2 affected tests</summary>


*Piglit OpenGL — 2*

```
spec@arb_texture_multisample@sample-position@2
spec@arb_texture_multisample@sample-position@4
```

</details>


---

# Harness anomalies


## Harness anomalies — not conformance results

**Tests affected:** 13

These thirteen rows are excluded from every conformance claim in this document because they carry no information about whether AppGL implements anything. Six were terminated by the harness's resident-memory backstop — four large floating-point multisample texture allocations and two texture-size and streaming-texture tests. Four exceeded the harness timeout: two shader inline-explosion tests, a blend-function sweep and a window-overlap test. Three crashed the test process: a block-name redeclaration compile test and two runs of an interstage-uniform-limit test at its highest subdivision.

The correct reading is that each is a property of the run rather than of the implementation, and each needs a different disposition. The memory-backstop rows should be re-run with a raised backstop to find out whether they pass, fail or genuinely exhaust memory; the timeouts should be re-run with a longer budget and, if they still time out, investigated as potential compile-time blowups rather than as failures; the crashes should be reduced to a minimal case, because a crash in the implementation is more serious than a failure and is currently hidden inside a category that reads as noise.

Until each has been re-run under conditions that let it finish, none of them may be counted as a pass, a fail or a skip. They are counted here, separately, so that the four-number accounting closes at ten thousand two hundred and seventeen without absorbing them into a category they do not belong to.

<details>
<summary>All 13 affected tests</summary>


*Piglit OpenGL — 10*

```
shaders@glsl-uniform-interstage-limits@subdivide 5
shaders@glsl-uniform-interstage-limits@subdivide 5, statechanges
spec@!opengl 1.0@gl-1.0-blend-func
spec@!opengl 1.1@max-texture-size
spec@!opengl 1.1@streaming-texture-leak
spec@!opengl 1.1@windowoverlap
spec@arb_texture_multisample@large-float-texture
spec@arb_texture_multisample@large-float-texture-array
spec@arb_texture_multisample@large-float-texture-array-fp16
spec@arb_texture_multisample@large-float-texture-fp16
```

*Piglit shader — 2*

```
spec@glsl-1.10@execution@glsl-fs-inline-explosion
spec@glsl-1.10@execution@glsl-vs-inline-explosion
```

*Piglit glslparser — 1*

```
spec@glsl-1.50@compiler@interface-blocks-name-reused-globally-6.vert
```

</details>

