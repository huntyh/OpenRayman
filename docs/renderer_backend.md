# Renderer backend audit and migration plan

Card #164, audited at `b45ed25` on `vulkan164`. The immediate target is Android on GLES 3.0. Vulkan (#47) follows, with GL 3.3 core and GLES 3.0 retained as the fallback. This is a source audit and design proposal. Builds, shader compilation, device runs and image comparisons were outside this audit.

## OpenGL call sites

The engine has **274 direct GL invocation sites** in six files and **16 SDL_GL/glad setup and presentation calls**. A site is one function-call expression in source, even on a shared line, inside a loop, or in a branch that rarely runs. Shader text, type/constant references, and function-pointer assignments are outside those totals. The right column in the function tables counts calls to `submission::` wrappers and `gl::create_*` helpers separately. Those are the caller expressions affected by the migration. Functions such as `draw_triangles` that call a wrapper have one wrapper site regardless of how often the function is called. Shader status queries and uniform location lookups belong to programs. Capability, profiler, and fog readbacks belong to queries. Texture-unit selection and upload pixel-store belong to textures. Pack alignment, clears, viewport, colour mask and scissor belong to targets. Depth masks belong to depth, including the one immediately before the frame clear.

| Group | Direct engine sites | Submission callers | Helper callers | Client sites to migrate |
| --- | ---: | ---: | ---: | ---: |
| P · shaders/programs and uniforms | 82 | 122 | 5 | 181 |
| T · texture lifecycle, upload, binding and sampling | 53 | 10 | 7 | 61 |
| V · vertex and index buffers, VAOs and layouts | 60 | 26 | 0 | 84 |
| B · blend enable and factors | 7 | 8 | 0 | 12 |
| D · depth, culling and depth bias | 38 | 0 | 0 | 38 |
| R · targets, viewport, clears, scissor and pixel readback | 18 | 0 | 0 | 18 |
| Q · state, capability and timing queries | 11 | 0 | 0 | 11 |
| A · array and indexed draw dispatch | 5 | 3 | 0 | 6 |
| S · SDL context, loader and presentation | 16 | 0 | 0 | 16 |
| **Total** | **290** | **169** | **12** | **427** |

The client estimate counts the direct calls in the four client source files plus the wrapper and helper callers. It excludes the 44 direct GL expressions already in `gl.cc` and `submission_state.h`. Several client sites can collapse into one backend operation. These counts describe the edit surface. The profiler measures calls actually submitted.

| File | Direct GL | SDL_GL/glad |
| --- | ---: | ---: |
| `src/main.cc` | 45 | 16 |
| `src/renderer/level_renderer.cc` | 122 | 0 |
| `src/renderer/dialog_renderer.cc` | 28 | 0 |
| `src/renderer/loading_screen.cc` | 35 | 0 |
| `src/renderer/gl.cc` | 25 | 0 |
| `src/renderer/submission_state.h` | 19 | 0 |

### `gl.cc`

| Function or block | Direct call sites by group | Submission and helper sites |
| --- | --- | --- |
| [`compile`](../src/renderer/gl.cc#L17) | P7 | — |
| [`create_program`](../src/renderer/gl.cc#L40) | P10 | — |
| [`create_texture`](../src/renderer/gl.cc#L64) | T8 | — |

### `submission_state.h`

| Function or block | Direct call sites by group | Submission and helper sites |
| --- | --- | --- |
| [`Uniform*`](../src/renderer/submission_state.h#L97) | P10 | |
| [`UseProgram`](../src/renderer/submission_state.h#L108) | P1 | |
| [`BindTexture`, `BindBuffer`, `BindVertexArray`](../src/renderer/submission_state.h#L117) | T1 V2 | |
| [`EnableBlend`, `BlendFunc`](../src/renderer/submission_state.h#L145) | B3 | |
| [`DrawArrays`, `DrawElements`](../src/renderer/submission_state.h#L165) | A2 | |

### `level_renderer.cc`

| Function or block | Direct call sites by group | Submission and helper sites |
| --- | --- | --- |
| [`draw_triangles`](../src/renderer/level_renderer.cc#L31) | — | A1 |
| [`upload_texture`](../src/renderer/level_renderer.cc#L576) | T9 | T1 |
| [`upload_texture / anisotropy lambda`](../src/renderer/level_renderer.cc#L587) | Q2 | — |
| [`upload_faded_mipmaps`](../src/renderer/level_renderer.cc#L627) | T1 | — |
| [`level_renderer`](../src/renderer/level_renderer.cc#L635) | P36 V1 | P2, P1 helper |
| [`level_renderer / vertex_layout`](../src/renderer/level_renderer.cc#L675) | V14 | V3 |
| [`~level_renderer`](../src/renderer/level_renderer.cc#L704) | P1 T1 V5 | — |
| [`clear`](../src/renderer/level_renderer.cc#L718) | T1 | — |
| [`set_blend`](../src/renderer/level_renderer.cc#L802) | D2 | P6 B4 |
| [`texture_for`](../src/renderer/level_renderer.cc#L938) | T2 | — |
| [`load`](../src/renderer/level_renderer.cc#L1263) | T2 V1 | T1 V1 |
| [`draw / setup`](../src/renderer/level_renderer.cc#L1540) | T1 D2 | P14 |
| [`draw / use_fog`](../src/renderer/level_renderer.cc#L1595) | — | P3 |
| [`draw / backdrop and sky shell`](../src/renderer/level_renderer.cc#L1630) | V1 D8 Q1 | P12 T2 V3 |
| [`draw / cull setup`](../src/renderer/level_renderer.cc#L1701) | D1 | V1 |
| [`draw / use_lights`](../src/renderer/level_renderer.cc#L1704) | — | P6 |
| [`draw / use_cull`](../src/renderer/level_renderer.cc#L1732) | D4 | — |
| [`draw / set_model`](../src/renderer/level_renderer.cc#L1740) | — | P1 |
| [`draw / draw_batches`](../src/renderer/level_renderer.cc#L1773) | D4 | P30 T1 B2 A1 |
| [`draw / morph`](../src/renderer/level_renderer.cc#L1881) | V2 | V1 |
| [`draw / static passes and actors`](../src/renderer/level_renderer.cc#L1917) | D2 R2 | P18 |
| [`draw / opaque cores`](../src/renderer/level_renderer.cc#L2023) | — | P7 |
| [`draw / projected shadows`](../src/renderer/level_renderer.cc#L2106) | V1 D2 | P4 T1 V3 |
| [`draw / deferred surfaces`](../src/renderer/level_renderer.cc#L2190) | V1 | P6 V2 |
| [`draw / pre-sprite setup and draw_sprites`](../src/renderer/level_renderer.cc#L2250) | V1 Q1 | P5 T1 V2 |
| [`draw / particles`](../src/renderer/level_renderer.cc#L2449) | V1 | P3 T1 V2 |
| [`draw / screen objects and collision`](../src/renderer/level_renderer.cc#L2473) | V1 D7 R1 | P3 T1 V4 |

### `dialog_renderer.cc`

| Function or block | Direct call sites by group | Submission and helper sites |
| --- | --- | --- |
| [`dialog_renderer`](../src/renderer/dialog_renderer.cc#L19) | V8 | V2, P1 T1 helper |
| [`~dialog_renderer`](../src/renderer/dialog_renderer.cc#L41) | P1 T3 V2 | — |
| [`texture_for`](../src/renderer/dialog_renderer.cc#L110) | T4 | T1 helper |
| [`joined_tiles`](../src/renderer/dialog_renderer.cc#L214) | T5 | T1 helper |
| [`draw`](../src/renderer/dialog_renderer.cc#L553) | P1 T1 V1 D2 | P2 T1 V2 B2 A1 |

### `loading_screen.cc`

| Function or block | Direct call sites by group | Submission and helper sites |
| --- | --- | --- |
| [`loading_screen`](../src/renderer/loading_screen.cc#L18) | V10 | P1 T1 helper |
| [`~loading_screen`](../src/renderer/loading_screen.cc#L42) | P1 T2 V2 | — |
| [`texture`](../src/renderer/loading_screen.cc#L103) | T4 | T1 helper |
| [`quad`](../src/renderer/loading_screen.cc#L124) | T1 V1 B1 A1 | — |
| [`draw`](../src/renderer/loading_screen.cc#L135) | P5 T1 V2 B1 D2 R1 | — |

### `main.cc`

| Function or block | Direct call sites by group | Submission and helper sites |
| --- | --- | --- |
| [`apply_vsync`](../src/main.cc#L461) | S3 | — |
| [`begin_gpu_timer`](../src/main.cc#L477) | Q4 | — |
| [`end_gpu_timer`](../src/main.cc#L501) | Q1 | — |
| [`update_profile_texture`](../src/main.cc#L556) | T1 | T1 helper |
| [`draw_profile`](../src/main.cc#L574) | P3 T2 V1 B2 D1 A1 | — |
| [`show_texture`](../src/main.cc#L657) | T1 | T1 helper |
| [`create_context`](../src/main.cc#L2623) | S11 | — |
| [`draw`](../src/main.cc#L2679) | P2 T2 V1 D1 R14 S1 A1 | — |
| [`SDL_AppInit`](../src/main.cc#L3079) | P4 V1 Q2 | P2 helper |
| [`SDL_AppQuit`](../src/main.cc#L3763) | S1 | — |

### Whole-repository checks

| Location | Graphics involvement |
| --- | --- |
| [`src/main.cc:SDL_AppInit`](../src/main.cc#L3071) and [`SDL_AppQuit`](../src/main.cc#L3755) | One ordinary `SDL_CreateWindow` with `SDL_WINDOW_OPENGL`, plus one explicit `SDL_DestroyWindow`. Both sit alongside the 16 setup calls. `SDL_GL_GetProcAddress` appears twice as a callback reference passed to glad. `draw` gets drawable pixels with `SDL_GetWindowSizeInPixels`. |
| [`lib/glad/src/gl.c`](../lib/glad/src/gl.c#L1056) | Generated loader, with five additional direct driver invocations through `glad_gl*`: three extension queries in `glad_gl_get_extensions` and one version query each in [`glad_gl_find_core_gl`](../lib/glad/src/gl.c#L1145) and [`glad_gl_find_core_gles2`](../lib/glad/src/gl.c#L1229). Its proc table and loading loops stay with the GL backend. The generated [header](../lib/glad/include/glad/gl.h) merges GL 3.3 core and GLES 3.0 with an empty extension list. [`lib/CMakeLists.txt`](../lib/CMakeLists.txt) builds glad and [`src/CMakeLists.txt`](../src/CMakeLists.txt) links it into the engine. |
| [`tests/submission_tests.cc`](../tests/submission_tests.cc#L29) | Replaces five glad pointers with test stubs to count calls through the wrappers. Zero direct driver calls. Keep coverage for redundant uploads/binds and VAO-dependent index bindings when the cache moves. |
| [`src/renderer/gl.h`](../src/renderer/gl.h) and the three renderer headers | Carry GL types or the profile enum into clients. Replace these dependencies with typed handles as each client moves. `backdrop.h` and `transparent_order.h` contain renderer logic with zero GL calls. |
| [`src/main.cc:update_profile_texture`](../src/main.cc#L539) | SDL draws profiler glyphs into a CPU surface using `SDL_CreateSoftwareRenderer`. The GL work starts at texture upload. |
| Game runtime, `libopenrayman`, `ortool`, legacy `android/` | Zero direct GL calls. The checked-in Android Gradle app is a game-folder chooser from the old project. Phase 5 still needs to package the current SDL3 engine. |

### What the calls do

- **Programs.** `gl.cc:compile/create_program` compile, link, collect logs and delete shader objects. Clients look up and set uniform locations. `submission_state.h` caches bytes per location and counts submissions per pass. A cache scope starts fresh for each renderer invocation, since other renderers can change state between calls.
- **Textures.** `gl.cc:create_texture` makes top-down RGBA8 textures with linear minification, nearest magnification and clamp-to-edge. `level_renderer.cc:upload_texture` generates mipmaps, uses trilinear minification, linear magnification and optional anisotropy capped at 16. `texture_for` keeps per-axis mirror wrapping and clamps selected untiled cutouts. `load` sets mirrored repeat on both axes for the shadow texture. `upload_faded_mipmaps` replaces levels with CPU box-filtered data and cleared borders where applicable (#124). `dialog_renderer.cc:texture_for` uses linear/linear and clamp. `joined_tiles` builds a CPU-joined logo texture with trilinear sampling. `loading_screen.cc:texture` uses linear/linear and mirrors the `_mxy` Lums. GF decoding, colour keys, edge bleeding, additive low-value cleanup and joined logo construction are CPU work. The level shader's `u_edge_clamp` separately bounds UVs per primitive and discards outside the shadow bounds in its second mode. Keep this logic with the shader and retain explicit gradients around UV changes. See [geometry](formats/geometry.md), [lighting](formats/lighting.md) and [text](formats/text.md).
- **Geometry and draws.** The level uses one mostly static interleaved VBO, subrange updates for morph/restore, a streamed VBO for generated geometry and a streamed unsigned-32 index buffer for deferred triangles. Its layout has six float attributes (position, UV, normal, UV bounds, colour and sphere centre/validity). Dialog and loading use position, colour and UV with different CPU structs. The browser and profiler use a four-vertex strip from `gl_VertexID` with an empty VAO. All other draws use triangles, including the indexed deferred draws. Preserve array first/count and index offset/count. Element buffer binding belongs to the active VAO in GL.
- **Blend and depth.** `level_renderer.cc:set_blend` ties opaque, alpha and additive modes to depth writes and shader controls. Blend equations use addition with factors `SRC_ALPHA, ONE_MINUS_SRC_ALPHA` and `SRC_ALPHA, ONE`. Soft lightning uses `DST_COLOR, ONE` temporarily inside `draw_batches`. Keep GL's alpha-channel factor rules when defining the equivalent Vulkan state. Preserve shader alpha cuts (including 0.5 opaque, 0.01 blended and 0.9 core), per-part alpha and fog treatment. The world uses `LESS`, projected shadows temporarily use `EQUAL`, sky and overlays can disable depth testing, and some screen draws write depth. `use_cull` selects no culling or back-face culling with either winding, accounting for mirrored parts. The filled collision overlay uses `glPolygonOffset(-1, -2)`. Stencil has zero sites.
- **Targets.** The window framebuffer is the only target. `main.cc:draw` clears colour and depth at the start and restores the write masks for that clear. `level_renderer.cc:draw` has three depth-only clears separating sky, distant backdrop and screen-object rendering. The two `glReadPixels` sites in `main.cc:draw` capture full RGBA8 before the red recording square and profiler overlay. SDL flips the rows, forces saved alpha opaque, and scales recordings to quarter size. The recording square uses a scissored colour clear. There are zero FBO, renderbuffer, blit or resolve calls.
- **Queries and setup.** Apart from the two driver strings in `SDL_AppInit`, two anisotropy probe calls and two `glGetUniformfv` reads of current fog, the five query calls implement desktop GPU timing in `begin_gpu_timer/end_gpu_timer`. The timer polls a ring for available results without waiting. `create_context` requests a 24-bit depth buffer and tries desktop core 3.3 then ES 3.0. Android and iOS try ES only. SDL creates the context and glad loads it through SDL. Swap mode is adaptive (-1, falling back to 1), strict (1) or off (0). `SDL_AppQuit` currently destroys the context while renderer owners are still alive. Give the backend explicit lifetime ordering so renderer objects, browser/profiler resources and timer queries are released with a current context, before the context and window go away.

## GLES 3.0 compatibility

The current GLES branch selects the context, changes the shader preamble, and skips the desktop elapsed-time queries. The same renderer bodies and texture/screenshot formats are used for both profiles. These are spec and source findings. Test actual driver behaviour on Android during Phase 5.

| Feature | What the engine uses and what ES 3.0 requires |
| --- | --- |
| Shader version and interfaces | `gl.cc:header` supplies `#version 330 core` or `#version 300 es` with `precision mediump float;` for both stages. Vertex `layout(location=...)`, fragment `out vec4`, named interstage `in/out`, `flat` varyings, `sampler2D`, `texture`, `textureSize`, `gl_VertexID`, `gl_FragCoord`, integer loops/array indexing and the `&` and `>>` operations are available in ES 3.00. Preserve explicit numeric conversions in expressions when editing shared GLSL. [GLSL ES 3.00 specification](https://registry.khronos.org/OpenGL/specs/es/3.0/GLSL_ES_Specification_3.00.pdf) |
| Gradients and numeric precision | Fragment `textureGrad`, `dFdx`, `dFdy`, `fwidth` and `round` are core. Derivatives inside non-uniform control flow can give undefined results. Check branches around star layers, sky, waterfall and swirl. `mediump` is a real device risk for squared light distances, large world coordinates, camera subtraction, small gradients and the star hash's `43758.5453`. Make precision changes in a GLES-only follow-up if needed. Start by testing `highp` for world/clip transforms, distance, sky UVs and star math. Match shared `u_camera` and `u_fog_infinite` precision between stages. Fragment highp float is core in ES 3.00. [GLSL ES 3.00 specification, precision and derivatives](https://registry.khronos.org/OpenGL/specs/es/3.0/GLSL_ES_Specification_3.00.pdf) |
| Texture formats | All uploads are `GL_RGBA8` with external `GL_RGBA/GL_UNSIGNED_BYTE`, core on both. CPU decoding already handles the game data's packed pixels. `GL_RGB5_A1` is a supported ES sized internal format with specified upload format/type combinations, including `RGBA/UNSIGNED_SHORT_5_5_5_1`. `GL_BGRA` is outside the ES 3.0 core upload formats, so a future BGRA input would need a supported extension or conversion. Both packed and BGRA uploads have zero sites. [OpenGL ES 3.0, texture format tables](https://registry.khronos.org/OpenGL/specs/es/3.0/es_spec_3.0.pdf), [BGRA8888 extension](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_texture_format_BGRA8888.txt) |
| Tiling, filtering and anisotropy | Repeat, mirrored repeat, clamp-to-edge, NPOT RGBA8 mipmaps, and trilinear filtering are core. `GL_CLAMP_TO_BORDER` is outside ES 3.0 core and has zero sites. Anisotropy is optional on both target profiles. Today `upload_texture` probes the numeric enum and falls back to 1 on error. This can consume an earlier GL error and the static result survives a context change. Query extension support and the limit once per current context, then use the existing cap of 16 or a 1× fallback. [OpenGL ES 3.0 specification](https://registry.khronos.org/OpenGL/specs/es/3.0/es_spec_3.0.pdf), [EXT anisotropy specification](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_texture_filter_anisotropic.txt) |
| Draw and raster state | VAOs, 32-bit element indices, blend factors, depth compare/write controls, back-face culling and PolygonOffset for filled primitives are core. `glPolygonMode` is outside ES 3.0 and has zero sites. The collision display already draws filled triangles. [OpenGL ES 3.0 specification](https://registry.khronos.org/OpenGL/specs/es/3.0/es_spec_3.0.pdf) |
| Readback and sRGB | `GL_RGBA/GL_UNSIGNED_BYTE` is the portable normalized fixed-point colour readback pair (§4.3.1). Alternate pairs can depend on `GL_IMPLEMENTATION_COLOR_READ_FORMAT/TYPE`; use those queries only if adding alternate readback. Current captures use the portable pair. ES 3 supports sRGB textures and framebuffer encoding, with no desktop-style core `GL_FRAMEBUFFER_SRGB` switch. Current RGBA8 uploads are UNORM, and the engine neither requests an sRGB window nor enables sRGB writes. Preserve current sampling/blending behaviour and check the chosen drawable's encoding before any sRGB/HDR change. [OpenGL ES 3.0 specification](https://registry.khronos.org/OpenGL/specs/es/3.0/es_spec_3.0.pdf) |
| Timer queries and context validation | `GL_TIME_ELAPSED` and 64-bit query results are desktop GL 3.3 here. ES 3.0 core queries do not provide that elapsed-time path. Leave timing optional on GLES, or explicitly add and check `EXT_disjoint_timer_query` and reject disjoint results. `create_context` currently tests only a nonzero loader result. Check for GL 3.3 or ES 3.0 and the corresponding required entry points before creating renderer resources. [EXT disjoint timer query specification](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_disjoint_timer_query.txt), [SDL GL proc lookup](https://wiki.libsdl.org/SDL3/SDL_GL_GetProcAddress) |

## Proposed thin backend

Keep sector selection, lighting inputs, effect geometry, batching, transparent sort order, texture preparation and HUD layout in their present clients. Put driver objects, resource lifetimes and frame submission behind the following operations. The renderers should pass their chosen states with the draw, while the GL implementation can still apply and cache them incrementally. Use typed handles or move-only owners at the boundary, with data passed as spans. The names below describe the proposed operations.

| Resource or operation | What callers need | Client sites affected |
| --- | --- | ---: |
| Shader and pipeline | One identifier for each existing program. Pipeline state selects shader, layout, topology, colour/depth formats, blend mode, depth test/compare/write, winding/cull and depth bias. Bind shader data through typed parameter blocks described below. | 181 programs/uniforms + 12 blend + 38 depth/cull |
| Texture and sampler description | Create/destroy 2D RGBA8; supply base level, optional generated mipmaps or explicit levels; choose min/mag/mip filters, per-axis wrap and optional anisotropy. Bind one texture with its sampler to the draw. A white fallback is an ordinary texture. GL can keep parameters on the texture, Vulkan can reuse samplers. | 61 |
| Buffer and vertex layout | Create/destroy vertex/index buffers, upload static data, stream generated vertices/indices, update a byte range for morphs. Three layouts suffice (level, coloured 2D, and no vertex attributes). Describe the 2D offsets/stride from each CPU struct so both existing sources can use the same attribute meanings. GL builds VAOs internally. | 84 |
| Draw | Submit triangles or a four-vertex strip. Accept vertex first/count or unsigned-32 index first/count, plus buffer offsets. Preserve the order produced by the renderers. Keep runtime submission counters and the `OPENRAYMAN_DRAW_BASELINE` comparison. | 6 |
| Frame/target | Start the drawable frame, set viewport in drawable pixels, clear colour/depth, clear depth at pass boundaries, clear a small colour rectangle, read back RGBA8 before presentation, and present. Expose the window target with depth and reserve attachment formats in the pipeline key. | 18 + 16 setup/present, plus SDL window creation/destruction |
| Diagnostics | Device name/version, per-device anisotropy limit, optional asynchronous timing around level draw. Keep current fog values in the client so sky/sprite paths can save and restore CPU state. | 11 |

Keep the first interface scoped to a single window target. Offscreen colour is an internal Vulkan fallback if the presentable image cannot be copied to a buffer. A render graph, general purpose descriptor API and arbitrary uniform-name lookup would add work to today's clients. In GL, keep a cache per pass scope or explicitly invalidate it at boundaries, including any legacy calls during the migration. Bind the program, texture unit, layout and depth/blend/cull when a new pass needs them. Preserve the current submission tests around cache invalidation, uniform-array size and index-buffer binding where applicable.

### Shader data and Vulkan descriptors

The browser and profiler programs share a vertex shader. Dialog and loading share a
fragment shader. World text, HUD and the loading screen do their placement on the CPU
or in the 2D vertex shader as shown below.

| Program and stage | Uniforms |
| --- | --- |
| [Level vertex](../src/renderer/gl_shaders.cc#L69), vertex only | `u_view_projection`, `u_model`, `u_fog_model` (mat4); `u_camera_forward` (vec3); `u_lighting`, `u_light_count` (int); `u_light_kind` (int[8]); `u_light_vector` (vec3[8]); `u_light_color` (vec4[8]); `u_light_range` (vec2[8]); `u_material_ambient`, `u_material_diffuse` (vec4); `u_luminosity` (float). |
| Level, both stages | `u_camera`, `u_sky_eye` (vec3), `u_fog_infinite` (float). |
| [Level fragment](../src/renderer/gl_shaders.cc#L169), fragment only | `u_texture` (sampler2D); `u_alpha_to_coverage` (bool); `u_alpha_cut`, `u_edge_clamp`, `u_lightning`, `u_sky_haze`, `u_angular_sky`, `u_twinkle`, `u_additive`, `u_light_alpha`, `u_sharpen`, `u_part_alpha` (float); `u_sky_haze_color` (vec3); `u_uv_offset`, `u_lake`, `u_star_floor`, `u_swirl` (vec2); `u_well`, `u_falls`, `u_fog_color`, `u_fog` (vec4). |
| [Dialog/HUD](../src/renderer/gl_shaders.cc#L46) | Vertex has zero uniforms. Fragment uses `image` (sampler2D). |
| [Loading](../src/renderer/gl_shaders.cc#L54) | Vertex uses `size` (vec2, drawable pixels). Fragment uses `image` (sampler2D). |
| [Texture browser](../src/renderer/gl_shaders.cc#L25) | Vertex uses `u_rect` (vec4, clip-space rectangle). Fragment uses `u_texture` (sampler2D). |
| [Profiler overlay](../src/renderer/gl_shaders.cc#L39) | Same `u_rect` vertex uniform. Its own fragment shader uses `u_texture` (sampler2D). |

A simple starting Vulkan layout uses a combined image sampler descriptor per texture/sampler pair and uniform buffer descriptors for level data. Split frame/view constants (projection, camera, forward, luminosity) from mutable data (model, fog and effects, materials and up to eight lights). Sky/backdrop draws also change some nominal view values, so write per-view slices or snapshot the changed values for each draw. Use aligned UBO slices with dynamic offsets from a per-frame upload arena. Define `std140` offsets and array strides explicitly, including the 16-byte stride for scalar and vec2 arrays. GL's `glUniform*` inputs are tightly packed. A whole level parameter record exceeds the guaranteed minimum Vulkan push-constant budget. The two small 2D values `size` and `u_rect` fit push constants. Keep GL and GLES compiling the existing shader profiles while introducing Vulkan declarations for blocks, descriptor sets/bindings and stage I/O locations, and use `gl_VertexIndex` for the strip. Build SPIR-V with host `glslang -V` or shaderc's `glslc` through CMake with explicit source dependencies and an explicit Vulkan target environment. Package the SPIR-V with the Vulkan build. [Vulkan shader interfaces](https://docs.vulkan.org/spec/latest/chapters/interfaces.html), [glslang](https://github.com/KhronosGroup/glslang), [shaderc](https://github.com/google/shaderc)

## Migration order and checks

The counts below are existing client expressions. Estimates are proposed engineering time for one implementer, including local regression checks and excluding the wait for device access or review. Keep the active GL renderer buildable at each step. Each GL migration change should produce the same captured pixels on the same driver and settings. Android-specific corrections can be validated separately against a GLES baseline and the GL reference.

| Step | Change and main risk | Size |
| --- | --- | --- |
| 0. Capture the baseline | Save repeatable commands and pixel hashes for the cases below. Exercise `OPENRAYMAN_DRAW_BASELINE=1` and the normal cached path, and record submission counters. Record display settings and camera positions with the hashes. | 0 sites, ½–1 day |
| 1. Own the GL frame and context | Move SDL GL setup, swap, default target clears, readback and timer/driver diagnostics into a GL device. Preserve clear masks, capture order and window sizing. Check loaded versions. Destroy GPU resources while the context is current. Confirm fullscreen/resize, vsync, full-size screenshots and quarter-size recording. | 41 sites (16 setup/present + 18 target + 7 queries), 1–2 days |
| 2. Move texture ownership and sampling | Introduce RGBA8 descriptors, explicit/generated mips, texture handles and per-context anisotropy. Move loading/HUD/browser and level textures in separate changes if useful. Compare lettering, foliage, shadow edges and distant Lum wings. | 63 sites (61 texture + 2 queries), 1–2 days |
| 3. Move the geometry and draws | Convert the simple 2D layouts first, then the level's static/dynamic/index streams. Carry exact byte stride, offsets and types through the interface. Verify morphs, sprites, transparent order and collision geometry. | 90 sites (84 buffer/layout + 6 draw), 2–3 days |
| 4. Move the 2D pipelines | Use shader IDs and typed draw data for browser/profiler, loading and dialog. Keep current blending and ordering and make their required state explicit. Keep the first GL pipeline implementation close to the original operations. | 35 sites (23 program/uniform + 6 blend + 6 depth/masks), 1–2 days |
| 5. Move the level pipeline | Convert groups of level uniforms by pass, then combine state with the draw descriptor. Track fog on the CPU and keep the sky/depth reset order, lightning blend, shadow compare and mirrored cull cases. Compare both submissions paths and check that draw counts and CPU time remain comparable. | 198 sites (158 program/uniform + 6 blend + 32 depth/cull + 2 fog reads), 3–5 days in several buildable changes |
| 6. Validate GLES on the Phase 5 app | Run the suite on a real GLES 3.0 device. Test startup, background/resume, resize/orientation, loading and capture, plus fallback without anisotropy and timer queries. Patch any demonstrated GLES precision or capability issue in its own change. | 1–3 days after the Android app can launch the engine |
| 7. Prototype Vulkan under #47 | Stage 1 (#180) presents and captures the browser and loading screen. Stage 2 moves the full level and HUD shader set, buffer streams and pass order. GL remains available for comparisons and fallback. | Roughly 1–2 weeks for a desktop prototype, with mobile validation and optimization sized from the prototype |

Use the #170 method (commit `b4ed10f` records a matching frame hash with Visual improvements off). Build with `OPENRAYMAN_GAME_DIR` set to the installed game. Record the effective default depth and colour formats during the frame/context migration. SDL's actual attributes can differ from the requests, and a format change can affect shadow and blend results. [SDL GL window attributes](https://wiki.libsdl.org/SDL3/SDL_GL_SetAttribute)

Renderer backend step 2 (card #176, frame and context ownership in migration row 1) is implemented in
[`gl_device`](../src/renderer/gl_device.h). It owns the SDL window and GL context, drawable viewport
and clears, swap interval, presentation, GPU timer queries and top-down RGBA8 readback. The app
releases its renderer resources before the device and handles BMP encoding and recording scale.
All 44 release BMPs matched byte for byte on desktop GL (RTX 3090, driver 621.35). The drawable
reported 8 bits per RGBA channel and 24 depth bits. Interactive resize, fullscreen, vsync and
capture checks are pending.

Renderer backend step 3 (card #177, migration rows 2 and 3) routes texture, vertex buffer, index
buffer and vertex layout handles through `gl_device`. The device uploads RGBA8 and generated or
explicit mip levels, applies the sampler with a per-context anisotropy cap, and handles buffer
uploads and array/indexed draws through the existing submission cache and counters. Texture
preparation, animation frame selection, vertex layout definitions and draw order stay with the
renderers. All 44 release BMPs matched byte for byte on desktop GL (RTX 3090, driver 621.35).
Learn_10's per-pass counters matched with the cache enabled and disabled. Interactive checks
for the texture browser, loading transitions, live texture animation and morphs are pending.

Cards #51 and #52 add an optional scene target in `gl_device`. It allocates RGBA8 colour and
24-bit depth multisampled renderbuffers at the drawable's pixel size, recreates them when
the size or setting changes, and tries lower sample counts if the requested count is
unavailable. Off draws directly to the window. The device resolves colour with
`glBlitFramebuffer` before screen-space objects and the HUD. On GLES 3.0 it resolves to
single-sample RGBA8 first so the window can have a different colour format. Screenshots and
recording pictures read back the composited window at the usual point.

For opaque cut-out batches and sprites, the level shader passes filtered alpha to the device's
alpha-to-coverage state. Blended surfaces and their solid-core passes retain their existing
alpha thresholds, blend modes and submission order.

Renderer backend step 4 (card #178, migration rows 4 and 5) moves browser, profiler, loading,
dialog/HUD and level draws onto pipeline handles created up front. A pipeline describes the
shader, vertex layout, topology, blend, depth test and write, winding, colour writes, alpha to
coverage and depth bias. `gl_device` binds that state and owns the linked programs, uniform
locations and typed setters. The level renderer retains pass order and tracks current fog on
the CPU so sky and additive sprites can suspend and restore it. Draws still use the existing
submission cache and its per-pass counters. GL resolves scene MSAA before screen objects and
the HUD as before. The level pipelines include `DST_COLOR, ONE` lightning, `EQUAL` shadows,
both culling windings and the collision overlay's depth bias. Sky, backdrop and screen
objects still clear depth at their original pass boundaries.

On desktop GL (RTX 3090, driver 621.35), all 44 release BMPs matched byte for byte.
Learn_10's counters matched in every pass with the cache enabled (217 draws) and disabled
(631 draws). Learn_10 and Menu matched at 4? MSAA on the verification replay. One initial
Menu capture differed across ten pixels by at most one value per channel. All 32
subsequent Menu repeats (16 per executable) matched the reference. The debug build
passed all 13 CTest entries with real game data, and the release build succeeded.
Live checks for loading transitions, the texture browser and profiler are pending.

### Baseline

After a release build, run the following with Python 3 and Pillow installed:

```powershell
$env:OPENRAYMAN_GAME_DIR = 'F:\Games\Rayman 2'
python tools/renderer_baseline.py --output H:\r2export\renderer_baseline\reference
python tools/renderer_baseline.py --check H:\r2export\renderer_baseline\reference\manifest.json --output H:\r2export\renderer_baseline\check
```

The 44 captures cover Menu, Jail_10, Jail_20, Learn_10 (HUD and waterfall), Learn_30,
Learn_31, Bast_20, Water_10, Whale_00 and Mapmonde, at 1600x1200 and 1920x1080,
with Visual improvements off and on. Most use the scripted game camera; the waterfall
uses a fixed camera. Each run starts with an empty temporary save directory. The manifest
records the shot parameters, OpenGL version/renderer and SHA-256 of decoded, top-down RGB
pixels. The check replays the manifest, reports differences in hashes or GL strings, and
returns a nonzero status on a difference or capture failure. Use a separate output directory
to retain the reference. `--exe` and `--game` override the release executable and game
folder. Without `--output`, the script prefers `H:\r2export\renderer_baseline`, falling
back to `.codex-scratch\baseline` when it cannot write there. Screenshots contain game
assets and must stay out of git. Compare hashes on the same driver and display setup;
different graphics drivers can produce different pixels.

On 2026-11-24, two consecutive release runs matched all 44 RGB hashes on an NVIDIA
GeForce RTX 3090 with OpenGL 3.3.0, driver 621.35. This is a same-machine stability
check, not a guarantee of identical pixels on another driver.

Save both builds' captures outside the repo, under `H:\r2export`, with separate filenames. Example PowerShell command after creating `H:\r2export\renderer164` and choosing a known-good camera (press P in the engine to copy it).

```powershell
$camera = '<x,y,z,yaw,pitch copied with P>'
.\build\windows-debug\bin\openrayman.exe --game 'F:\Games\Rayman 2' --level Learn_10 --window-size 1280x720 --camera $camera --time 2 --screenshot 'H:\r2export\renderer164\before.bmp'
Get-FileHash -Algorithm SHA256 -LiteralPath 'H:\r2export\renderer164\before.bmp','H:\r2export\renderer164\after.bmp'
```

Repeat with the new executable and `after.bmp`. Compare decoded RGBA if BMP metadata differs, and make a pixel diff for mismatches. Keep the same level, camera, time/tick, effective drawable size, save, input replay, language, display options, driver and build type. Capture each baseline twice to confirm reproducibility. For test cases driven by game scripts, omit `--camera` so it does not switch the game to the fly camera. Keep game captures and saved data outside git. Use hashes for same-driver GL refactors. Compare GLES/Vulkan to the GL reference with pixel diffs and visual inspection, since mip generation, rasterization and shader math can differ across drivers and APIs.

| Case | Check |
| --- | --- |
| Learn_10, fixed camera and game camera | Opaque and cut-out scenery, fog, actor light, alpha water, shadow and Lum cores/glows. Include F2 edge clamp and C collision overlay. Use P to save positions that see those features. |
| Menu and pause screen | Capture the Menu at a fixed `--time` with Visual improvements both off and on (#170). Inspect clouds, font, butterfly and the pause swirl. Use fixed input replay for the pause transition. |
| Jail_10 intro and Jail_20 cell | Inspect sky/backdrop, fog, lightning, fade, logo tiles and screen-object depth. Use the fixed cases in [`tools/text_pictures.py`](../tools/text_pictures.py) at 4:3 and 16:9, including HUD and Murfy. |
| Loading, texture browser and profiler | Inspect one actual loading transition including hopping Lums, T's checkerboard and F8's overlay. Use `OPENRAYMAN_LOADING_PREVIEW_TIME` to hold the Lums at a reproducible phase for hashes. Compare profiler timings visually. |
| Window and capture | Resize, toggle fullscreen, test present modes and minimize/restore. Check that captures are upright, full size or quarter size as expected, and omit the recorder marker and profiler. Verify on GLES when the Phase 5 build can run these paths. |

## Vulkan under #47

### Stage 1: card #180

Build with `OPENRAYMAN_VULKAN=ON` to add the experimental device. OpenGL is the default.
`--renderer gl|vulkan` overrides `OPENRAYMAN_RENDERER`. Use `--texture <index>` for
the browser or `OPENRAYMAN_LOADING_PREVIEW` for a loading picture. In these modes
`--game` supplies the asset folder. Stage 1 supported 2D draws. Stage 2 also opens
levels directly on Vulkan. A Vulkan setup or device error logs its reason and opens a
fresh GL window.

The prototype submits the browser, loading picture, fade and hopping Lums, and F8's
profiler overlay with CPU timings. The Vulkan dialog shader and layouts support the same 2D draw
interface. Stage 2 uses the same 2D pipelines for gameplay dialogs and the HUD. The build uses Vulkan-Headers 1.3.296 and glslang 15.1.0.
The glslang host executable produces embedded SPIR-V. The runtime loads Vulkan
entry points through SDL. A combined
image sampler is bound per texture, and a small push constant holds the quad rectangle
and drawable extent. The shared GLSL coordinate helper converts GL clip Y and Z and
maps fragment Y back to GL's bottom-left origin for the checkerboard.

The Vulkan 1.1 device uses a render pass, two command and upload slots, and a
render-finished semaphore per swapchain image. It rebuilds the swapchain on drawable
size, present mode and out-of-date changes, and skips draws while minimised. The log
reports the selected present mode and whether the colour attachment is on the swapchain.
Capture reads a UNORM swapchain image when possible. If it cannot serve as a transfer
source, the device renders to a copyable UNORM attachment and copies to a transfer-capable
swapchain. The same intermediate keeps SDR blending in UNORM for an sRGB-only surface.
Surfaces that offer neither transfer usage fall back to GL.
Texture uploads stage RGBA8 with explicit levels or a CPU box-filtered mip chain. Stage 2 batches transfers and waits once per batch. The graphics frame fence
protects streamed geometry and resources retired during a frame. Debug builds request the Khronos
validation layer when available and log warnings and errors through debug utils.

Example captures on Windows, with an existing output directory and an empty save folder
to keep the display settings reproducible.

```powershell
$exe = '.\build\windows-release\bin\openrayman.exe'
$game = 'F:\Games\Rayman 2'
$out = 'H:\r2export\vulkan180'
$env:OPENRAYMAN_SAVE_DIR = "$out\save"
foreach ($backend in @('gl', 'vulkan')) {
    & $exe --renderer $backend --game $game --texture 35 --window-size 641x479 --screenshot "$out\browser-$backend.bmp"
}
$env:OPENRAYMAN_LOADING_PREVIEW = 'VigLoadLearn01'
$env:OPENRAYMAN_LOADING_PREVIEW_TIME = '0.60'
$env:OPENRAYMAN_LOADING_PREVIEW_ALPHA = '0.5'
foreach ($backend in @('gl', 'vulkan')) {
    & $exe --renderer $backend --game $game --texture 0 --window-size 641x479 --screenshot "$out\loading-$backend.bmp"
}
Remove-Item Env:OPENRAYMAN_LOADING_PREVIEW, Env:OPENRAYMAN_LOADING_PREVIEW_TIME, Env:OPENRAYMAN_LOADING_PREVIEW_ALPHA, Env:OPENRAYMAN_SAVE_DIR
```

The optional preview time holds the Lums at a fixed animation phase in seconds. The
preview alpha sets the fade fraction. Omit both for the live, fully visible preview.
Captures read the composited frame before the profiler and recording marker, and
each of the commands above exits after capturing.

### Stage 2: level rendering

`level_renderer` submits the same ordered passes to either device. Vulkan draws the
sky and backdrop, opaque scenery and actors, cut-out cores, projected shadows, deferred
alpha and additive geometry (including the lightning blend), cards and particles, and
screen actors before the dialog and HUD. The device maps the two culling windings and
the intervening depth clears. Projected shadows redraw receiver triangles at the original
depth with `EQUAL`. The collision overlay uses the signed slope and constant depth bias
from its existing pipeline. The device prefers 24-bit UNORM depth where available.

The level shaders use aligned std140 view and draw blocks with dynamic offsets. An
unchanged view can reuse its slice within an upload chunk. Draw data, vertex streams,
morph overrides and deferred indices each have immutable slices until the frame fence
signals. Morph draws bind the changed range with a vertex base adjustment, then return
to the original mesh. Pipeline variants are cached by the full descriptor and render
target compatibility, including sample count. Combined image sampler descriptors live
with their texture/sampler pair. Texture uploads copy the explicit mip chain, including
the custom bordered levels, and generate a CPU mip chain where the caller supplies only
the base. Transfers are staged in batches of up to 64 textures or 32 MiB, with a larger
single texture allowed.

The following command captures Learn_10 through Vulkan on Windows.

```powershell
$exe = '.\build\windows-release\bin\openrayman.exe'
$out = Join-Path $env:TEMP 'openrayman-vulkan180b'
New-Item -ItemType Directory -Force $out | Out-Null
$env:OPENRAYMAN_SAVE_DIR = Join-Path $out 'example-save'
& $exe --renderer vulkan --game 'F:\Games\Rayman 2' --level Learn_10 --time 1 --window-size 1600x1200 --screenshot "$out\learn10.bmp"
Remove-Item Env:OPENRAYMAN_SAVE_DIR
```

Use a fresh save directory for reproducible options. Add `--antialiasing 2`, `4`
or `8` to request multisampling. Vulkan chooses the highest supported scene sample
count at or below the request and logs the effective count. It uses alpha to coverage
on the existing cut-out pipelines and resolves the scene before screen actors and 2D
overlays. The RTX 3090 ran at the requested 2x, 4x and 8x. A 300-frame debug run at
800x600 and 4x exited after capturing. This machine did not have the Khronos
validation layer.

The following release captures use the 1600x1200, Visual improvements off cases in
`tools/renderer_baseline.py` on an NVIDIA GeForce RTX 3090. All four OpenGL BMPs
matched the before-change files byte for byte. A pixel in the table differs if any RGB
channel differs. The final column counts only pixels with a channel delta greater than
16 and describes their location. The PNGs in `%TEMP%\openrayman-vulkan180b\diff`
show absolute RGB differences amplified 8x. The waterfall uses the baseline
fixed camera `-93.7,223.0,2.3,700.0,0.1`. The other cases use the game camera.

| Case | Max RGB channel delta (0-255) | Differing pixels out of 1,920,000 | Pixels above 16 and location |
| --- | ---: | ---: | --- |
| Learn_10, game camera at 1 s | 124 | 5,353 | 38, upper-left water and the portal effect |
| Learn_10, waterfall at 2 s | 65 | 6,996 | 3, around the lower-right riverbank |
| Menu, game camera at 3 s | 60 | 4,722 | 9, mostly near the lower pool and terrain |
| Jail_10, intro at 8.7 s | 33 | 22,604 | 21, along the centre-left rock silhouette |

With Visual improvements on in Jail_10, switching from classic to soft lightning
changed 229,494 pixels on GL and 229,491 on Vulkan at 8.7 s. The two soft-lightning
captures differed at 22,619 pixels, with a maximum channel delta of 34. A separate
Learn_10 collision-overlay capture at 5 s differed at 5,018 pixels. With 4x
MSAA and Visual improvements on, Menu differed at 31,567 pixels, with 2,194 above
16, concentrated on foliage cut-outs and geometry edges.

GLES and Android remain to be tested on their intended hardware. The prototype
still allocates separate images and uses host-visible memory for static geometry.

### Stage 3: GPU timing and texture uploads

F8 and `OPENRAYMAN_PROFILE` use the existing `gpu` zone for level draws. Vulkan
brackets those draws with two timestamps in each frame slot's query pool. When
reusing the slot, it reads the results after the existing frame fence wait,
without a query wait. The tick difference wraps at the selected graphics queue's
`timestampValidBits` and is converted to nanoseconds with `timestampPeriod`.
A queue with zero valid bits yields no GPU samples.
[Vulkan timestamp queries](https://docs.vulkan.org/spec/latest/chapters/queries.html#queries-timestamps)

Texture creation packs mip data into mapped 8 MiB staging chunks, with bigger
chunks for individual textures as needed. Before the first draw that can sample
the textures, one command buffer transitions the pending images to transfer
destinations, copies their mip levels and transitions them to shader-read
layout. The copies and draws share one graphics submission and frame fence,
which protects the staging and retired textures. This covers level loads,
the loading screen, the texture browser and lazy HUD textures.

#### Release measurements on Windows (GeForce RTX 3090)

Each entry is the median of seven launches after one warm-up per level and
backend. The same 1600x1200 `--time 0 --screenshot` run was used for both stages,
with fresh save directories and Visual improvements off. The level log ends at
the end of level preparation, before the final texture transfers and first
draw. The first BMP time starts at process launch and includes device setup,
the first draw, and screenshot readback.

| Level | Backend | Level log before (ms) | Level log after (ms) | First BMP before (ms) | First BMP after (ms) |
| --- | --- | ---: | ---: | ---: | ---: |
| Learn_10 | OpenGL | 383 | 415 | 1,383 | 1,455 |
| Learn_10 | Vulkan | 416 | 358 | 1,798 | 1,783 |
| Jail_20 | OpenGL | 349 | 394 | 1,302 | 1,428 |
| Jail_20 | Vulkan | 382 | 338 | 1,632 | 1,686 |

Vulkan's logged preparation fell by 58 ms in Learn_10 and 44 ms in Jail_20.
The first BMP was 15 ms earlier in Learn_10 and 54 ms later in Jail_20. OpenGL
startup varied between runs as well.

For the Learn_10 GPU zone, `--time 1 --vsync strict --screenshot` with
`OPENRAYMAN_BENCHMARK_FRAMES=900` and `OPENRAYMAN_PROFILE` repeats the frozen
frame and exits automatically. After omitting the first CSV reporting window,
the frame-weighted averages were 0.186 ms on OpenGL (561 frames) and 0.124 ms on
Vulkan (821 frames). The worst samples were 3.138 ms and 0.152 ms respectively.

The 1600x1200 release captures with Visual improvements off were byte-identical
before and after on each backend for Learn_10 at 1 s, its fixed waterfall view at
2 s, and Menu at 3 s. The OpenGL captures also matched the Stage 2 reference BMPs.
The Vulkan browser and loading preview also matched their Stage 2 captures. A
300-frame Vulkan debug capture at 4x MSAA produced GPU samples. The Khronos
validation layer was unavailable on this machine. Stage 3 captures and CSVs
are in `%TEMP%\openrayman-vulkan180c`.

Each pending or in-flight batch holds its full mip data until its frame fence
signals, with some unused space at the end of staging chunks. Devices with
less host-visible memory and drivers on other platforms still need validation.

### Vulkan design notes

1. Create an SDL window with `SDL_WINDOW_VULKAN`, get SDL's instance extensions and `vkGetInstanceProcAddr`, create the instance and call `SDL_Vulkan_CreateSurface`. Enable validation for development. Select graphics/present queues and a device supporting `VK_KHR_swapchain`. Choose the surface format, depth format and present mode from reported capabilities. Prefer a single graphics/present queue when available. Use FIFO for strict vsync, FIFO_RELAXED for adaptive when available, and IMMEDIATE for off when offered. Log the effective fallback. Start with a Vulkan 1.1 profile and ordinary render passes as a prototype baseline, then validate it against intended Android hardware. If Vulkan setup fails, rebuild the window for the GL path with its SDL window flags. [SDL3 Vulkan support](https://wiki.libsdl.org/SDL3/CategoryVulkan), [Android NDK Vulkan guidance](https://developer.android.com/ndk/guides/graphics/getting-started), [Vulkan WSI specification](https://docs.vulkan.org/spec/latest/chapters/VK_KHR_surface/wsi.html)
2. Reuse pipelines keyed by shader/layout/topology, attachment formats, blend, depth compare/test/write, cull/winding and bias. Make viewport and scissor dynamic. Preserve the order of sky, backdrop, opaque, cores, shadows, deferred alpha/additive, sprites, particles, screen actors and UI from the current code. Use attachment clears for the in-frame depth resets and the marker rectangle. GL's matrices use clip-space Z in −W…W and its screen origin differs. Centralize Vulkan's Z and Y conversion, verify front-face winding with mirrored parts, and account for the browser's `gl_FragCoord` checker pattern. Check the flat varyings against Vulkan's default provoking vertex and keep the per-primitive inputs consistent. Test `EQUAL` shadows and bias with the actual depth format. [Vulkan rasterization specification](https://docs.vulkan.org/spec/latest/chapters/primsrast.html)
3. Start with two frames in flight and one command buffer, completion fence, acquire semaphore and upload arena per slot. Acquire, record, submit and present with explicit synchronization. Associate render-finished semaphores with swapchain images. Wait for completion before recycling CPU-visible uploads or destroying resources used by a submitted draw. Version streamed vertex/index slices and morph writes even within one frame so later writes cannot change earlier draws. Stage device-local uploads and issue the transfer/layout barriers. Recreate the swapchain and depth attachments on resize, out-of-date/suboptimal results or surface changes, pausing during zero drawable extent. Retire swapchain resources when safe for both rendering and presentation. [Vulkan Guide on swapchain semaphore reuse](https://docs.vulkan.org/guide/latest/swapchain_semaphore_reuse.html)
4. Prefer a UNORM presentation format for the existing SDR colour math. Check render-target and texture format support. If the surface offers only an sRGB target, preserve today's blend results in UNORM first and handle the final output conversion explicitly. For screenshots, copy to a host-visible staging buffer before the recording marker/profiler. Request swapchain `TRANSFER_SRC` usage when supported, or use a copyable intermediate colour target. Wait for completion, invalidate non-coherent memory as needed and deliver top-down RGBA8, swizzling BGRA surfaces. Leave opaque alpha, quarter-size scaling and BMP encoding in the app. Avoid readback waits in normal play. Vulkan has no built-in equivalent of GL-generated mip chains. Use supported filtered blits or CPU generation, and upload the game's custom bordered levels verbatim. [Vulkan WSI specification](https://docs.vulkan.org/spec/latest/chapters/VK_KHR_surface/wsi.html), [Vulkan formats specification](https://docs.vulkan.org/spec/latest/chapters/formats.html)

| Component | Proposed use and license |
| --- | --- |
| SDL3 and Vulkan headers | Keep the pinned SDL3 (zlib). Use pinned Vulkan-Headers (Apache-2.0 and MIT per file). Load the platform Vulkan library via SDL for optional Vulkan support. [Repository third-party notices](../THIRD_PARTY_LICENSES.md), [Vulkan-Headers license](https://raw.githubusercontent.com/KhronosGroup/Vulkan-Headers/main/LICENSE.md) |
| volk | MIT dispatcher. Useful once the prototype uses enough Vulkan entry points to justify it. Feed `volkInitializeCustom` the SDL-provided proc address and load instance/device entries after creation. Use one dispatch setup. [volk API](https://raw.githubusercontent.com/zeux/volk/master/volk.h), [volk license](https://github.com/zeux/volk) |
| Vulkan Memory Allocator (VMA) | MIT. Use when adding image/buffer heaps and staging to the prototype. It handles allocation/suballocation and memory types. The renderer still owns synchronization and retirement. [VMA source and license](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator) |
| glslang or shaderc | Build-time host executable. glslang ships several permissive notices including BSD terms. shaderc is Apache-2.0 with its own dependency notices. Use one of them and preserve relevant notices for any shipped tools or dependencies. [glslang license](https://raw.githubusercontent.com/KhronosGroup/glslang/main/LICENSE.txt), [shaderc license](https://raw.githubusercontent.com/google/shaderc/main/LICENSE) |

These dependency licenses fit the engine's GPLv3 distribution with their notices retained. Record pinned versions and notices in `THIRD_PARTY_LICENSES.md` if the prototype adds them. [Apache Software Foundation on GPLv3 compatibility](https://www.apache.org/licenses/GPL-compatibility.html)

The largest risks are preserving blending and colour encoding, matching depth and winding for shadows/sky, streaming without overwriting data still in use, and driver/lifecycle variation on Android. Time pipeline creation and upload churn on mobile. Allocate descriptors and streamed data from reusable pools, and keep validation and the GL screenshot suite available while bringing up Vulkan. Select the Vulkan version and optional features after measuring the intended devices. Keep HDR and modern lighting under #48 after the SDR baseline is working.

### SDR reference for the HDR work (card #191)

The RGBA8 check requires Pillow and a release build with Vulkan enabled. Use a local
manifest for each GPU and driver. The check renders Learn_10's waterfall, tablet and
Lums, Jail_10's intro clouds, the Menu's main screen and Jail_10's animated title
logo at both aspect ratios, and a loading preview. Level scenes use MSAA Off and 2x.
Loading uses the single-sample 2D pass. The script reports the effective MSAA and
rejects a Vulkan run that fell back to GL.

```powershell
$work = 'H:\r2export\research\hdr\work'
python tools/renderer_baseline.py --sdr --manifest "$work\baseline.txt"
python tools/renderer_baseline.py --sdr --check "$work\baseline.txt" --manifest "$work\repeat.txt"
```

Add `--output "$work\captures"` to retain BMPs outside the worktree. Without
`--output`, the engine streams the screenshot through `--screenshot -` and
the script hashes its decoded RGBA8 bytes in memory. This stream preserves the
readback alpha. Ordinary screenshot files still force opaque alpha for viewing.

### Vulkan float scene on an SDR display (card #192)

Set `OPENRAYMAN_HDR=1` and use `--renderer vulkan` to render the level into
RGBA16F. The resolve and fixed-exposure luminance shoulder run before the SDR
overlays. The scene uses its existing RGB values and blend modes. The shoulder
starts at luminance 0.8 and rolls off existing bright values as well as overbright
blends. OpenGL ignores the switch. Vulkan logs an SDR fallback if it cannot set
up the float target, including when the requested float MSAA is unavailable.

```powershell
$env:OPENRAYMAN_HDR = '1'
.\build\windows-release\bin\openrayman.exe --game 'F:\Games\Rayman 2' --renderer vulkan --level Learn_10 --camera '-100,280.4,-12.6,169,-2.1' --place '-100,280.4,-13.4,0@12' --time 12.3 --window-size 1280x720 --antialiasing 2 --screenshot "$work\hdr-vulkan-learn10_lum_river-msaa2.bmp"
```

Run the SDR check against the original local manifest after renderer changes.
The check removes inherited OpenRayman switches, including `OPENRAYMAN_HDR`.

### HDR output (card #195)

Our own design on public Vulkan and SDL interfaces; nothing here comes from the game.

- The swapchain uses scRGB (RGBA16F, extended linear sRGB), else HDR10 (10-bit, ST 2084), through
  `VK_EXT_swapchain_colorspace`. Without either it stays SDR and logs why.
- The whole frame, overlays included, is composed in an RGBA16F image holding the usual encoded
  values, where 1 is menu white. Blending is therefore the same as in SDR up to white.
  `tone_map.frag` skips its shoulder (a specialization constant, so the SDR shader is unchanged).
- `hdr_output.frag` encodes once, at present: 2.2 curve, straight line above 1, a shoulder toward
  the screen's headroom by the strongest channel, times the SDR white level. The RGB is then read in
  the screen's own primaries, because with HDR off Windows doesn't correct colours and the screen
  shows the game's RGB that way. Windows reports them (`IDXGIOutput6::GetDesc1`, `screen_colours.cc`,
  asked again on another screen); elsewhere, or when the values can't be right, DCI-P3 stands in.
  `OPENRAYMAN_HDR_COLOURS=p3` forces that, `exact` the defined sRGB colours; both looked wrong next
  to HDR off on the user's OLED, whose own range is wider than DCI-P3 (user, 2026-12-26). HDR10 then converts to BT.2020 and PQ. The curves are in `hdr_curve.inc`, shared with the tests.
- Options -> Display -> HDR colours (50 to 200%, 100 by default, shown only while HDR is on in
  both the system and the game) moves each
  colour along the line from the grey of the same brightness, before the shoulder. Colours
  near the edge of the screen's own range move less and never reach it (`hdr_colour_amount`). Our own design,
  because the user's monitor locks its colour settings in HDR.
- White level and headroom are SDL's window properties, read every frame. Turning Windows' HDR on or
  off, or moving to another screen, rebuilds the swapchain at the next frame, on a new surface, and
  once more a second later (a reused surface seemed to stay HDR after the monitor's own HDR switch).
- Under gamescope (Steam's console mode on Linux, card #195) SDL's X11 windows have no HDR state.
  gamescope's Vulkan layer offers the HDR formats while its screen is in HDR, so we list the surface
  formats once a second. White is Steam's own brightness for ordinary games on an HDR screen, the X
  property `GAMESCOPE_SDR_ON_HDR_CONTENT_BRIGHTNESS` on display `:0` (a float's bits, in nits; 203
  without it). The peak is assumed to be 1000 nits: gamescope doesn't tell it and the user's LG TV
  leaves it out of its EDID. Seen with gamescope 3.17.1 on the BC-250 (own observation with
  `xprop`, `vulkaninfo` and `edid-decode`).
- Measured on the desktop's float picture (RTX 3090, driver 621.35, HDR on, white 280 nits): this
  path gives 2.2 x 280 nits. With HDR output off, the driver itself converts our SDR swapchain, to
  2.2 x 150 nits, with or without the colour-space extension.
- `read_rgba8` blits the float image to RGBA8, so screenshots clip at white.
- With Visual improvements off, glows still pass white, because the composed image is float.

`OPENRAYMAN_HDR_OUTPUT=force` runs the path with Windows' HDR off, using a 200-nit white and an
800-nit peak. It is a diagnostic: it shows that the path runs, not that the brightness is right.
