# Renderer contract

The current API is described in [RHI.md](RHI.md). `engine::Renderer` is the generic
`rhi::Device`: clients create resources and arbitrary pipelines from descriptions,
then submit raster passes through `RenderGraph` and `CommandList`. Neither backend
knows scene effects or preset names. Optional presets live in `renderers/clients/`.

`SceneRenderer` is the separate client used by the existing Scene/AssetStore,
demo and editor. It creates only requested feature pipelines. ApplicationHost
exposes `renderer()` for the generic API and `sceneRenderer()` for that client.
Both backends use `shaders/common/`; Vulkan builds SPIR-V and GL compiles the same
GLSL with API binding macros. The old GlRenderer/VulkanRenderer implementations
and separate GL shader copies have been removed.

## Historical contract and migration notes

The sections below record the previous renderer contract and Vulkan migration.
Their old class names and shader paths are historical; use RHI.md for new code.

The application includes engine/renderers/Renderer.hpp and RenderTypes.hpp.
Concrete GL classes are backend details. createRenderer selects a backend;
Vulkan is the application default via createVulkanRenderer(window). The windowless
createRenderer(Vulkan) returns Unsupported; no automatic fallback is performed.
Use --renderer=gl for OpenGL.

Create the window/context before initializing a renderer. Destroy the renderer
before destroying its window/context. Resource handles are strongly typed,
zero means invalid, and handles belong to the renderer that created them.

For each frame:

1. resize if needed, then beginFrame(environment).
2. Optional beginShadowPass(matrix), geometry draws, endShadowPass().
3. beginMainPass(), sky and geometry draws, endMainPass().
4. beginOverlayPass(), debug draws, endOverlayPass().
5. Build ImGui through Ui, then renderUi(ui), if UI is needed.
6. present(window).

Pass pairs must not overlap. beginFrame saves frame state; beginMainPass
selects and clears the main target. Overlay passes preserve its contents.
Screenshots can be saved after main or overlays and before present; saving
returns only after readback/write succeeds or fails. UI can be omitted in tests.
The immediate GL implementation needs no work for some pass boundaries;
other backends may use them to record commands and transitions.

Draw packets own their arrays and vectors. A backend must consume or copy all
CPU packet data before draw returns, so callers may immediately modify or destroy
packets. GPU resource lifetime is separately owned by the backend: an asynchronous
backend must retain uploads and referenced GPU allocations through GPU completion.
Resource-upload calls likewise cannot retain borrowed CPU source data.

Each SkinnedDraw owns its bones. An empty palette means identity bind pose;
GL fills all 128 entries with identity before copying the supplied palette.
More than 128 bones is rejected. A prior draw never supplies another draw's pose.
Static geometry must have zero skin weights, as in the existing CPU primitives.

The shared interface does not build scene visibility or batching; application
collection remains common to backends. Both backends support the full Game.
Sections below record historical checks; stage 9 describes the current default.

## Vulkan component ownership

`engine/renderers/vk/VulkanRender.hpp` is the entry point; `VulkanRender.cpp`
implements the Renderer adapter and coordinates frame submission and render passes.
Backend components live in `engine/src/renderers/vk/` and own their state privately:

| Component | Ownership and operations |
|---|---|
| `VulkanDevice` | Instance, surface, physical/logical device selection, queues, validation callback and context teardown. Outlives GPU resources. |
| `VulkanSwapchain` | WSI images/views, depth attachments, image presentation semaphores/fences; acquire, present, presentation completion and recreation. |
| `VulkanPipelines` | Shader loading, graphics pipelines and pipeline layouts. Inputs are device, attachment format, descriptor layouts and wireframe capability; no window/swapchain dependency. |
| `VulkanUiRenderer` | ImGui Vulkan backend, texture updates and owned draw-data copies. Receives a completion callback for texture updates. |
| `VulkanResources` | VMA allocator, buffer/image allocation and uploads; move-only buffer/image allocations. |

`VulkanShaderContract.hpp` defines the shared CPU/shader ABI and layout assertions.
The coordinator retains draw packets, asset handles, frame contexts, offscreen editor
targets, descriptor preparation, command recording and capture. It waits for GPU and
presentation completion before replacing or destroying dependent components. Pipelines
are reused on extent-only resize and rebuilt when the attachment format changes.
ImGui's active attachment format must remain compatible with the swapchain.

The separate `runVulkanSmoke` test entry point and `--vulkan-smoke` CLI remain available;
these names describe the WSI/lifetime test, not the renderer implementation.

Manual editor check: launch `candy_editor.exe`, resize the native window and docked
viewport, minimize/restore, select and hover objects, then close the editor. Verify
the viewport, outlines and ImGui survive every resize and shutdown reports no validation errors.

## Vulkan resource smoke (stages 3–4)

Install a Vulkan 1.4 SDK with glslc and validation layers; set VULKAN_SDK through
the SDK installer. CMake uses the SDK's matching Vulkan-Hpp and C headers.
vk-bootstrap v1.4.341 handles instance/device/queue selection and swapchain
creation; Vulkan-Hpp handles commands and owned GPU objects. VMA v3.3.0 is a
pinned dependency used for buffers and images. Dependency versions
are maintained in cmake/Dependencies.cmake.

From the repository root in PowerShell:

```powershell
cmake --preset debug
cmake --build --preset debug --target candy
.\build\debug\bin\Debug\candy_tests.exe --renderer=vulkan --vulkan-smoke
.\build\debug\bin\Debug\candy_tests.exe --renderer=vulkan --selftest
.\build\debug\bin\Debug\candy_tests.exe --renderer=gl --selftest
```

The interactive smoke displays a textured mesh in a resizable GLFW_NO_API window;
Escape or window close exits. Vulkan --selftest runs the existing CPU suites
then a bounded automated resource test with repeated resize/minimize/restore.
It requires validation layers, including synchronization validation; initialization
or validation errors cause exit 1. Debug interactive smoke also enables validation.
The full Vulkan scene renderer remains unsupported: --renderer=vulkan alone
exits 1, and createRenderer(Vulkan) still returns Unsupported. GL remains default.
The smoke exercises GPU resources independently of the full scene; ImGui integration and screenshot readback remain later stages.

The current smoke requires VK_EXT_surface_maintenance1 and
VK_KHR_get_surface_capabilities2 at instance level, plus
VK_EXT_swapchain_maintenance1 and its feature on the device. Present fences
provide completion before destroying presentation resources during resize or
shutdown. Rendering uses dynamic rendering and Synchronization2, two frame
contexts, and separate presentation semaphores/fences for each swapchain image.
GL context creation and swapBuffers apply only to GL windows.

For partial-init cleanup checks, set CANDY_VK_SMOKE_FAIL_AFTER to instance,
device, allocator, resources, or swapchain before launching the smoke; each injected failure should
exit 1 without validation errors. Remove the environment variable afterward.

Stage 3 debug configuration and candy build passed (exit 0), with no new
VulkanSmoke.cpp warnings. GL selftests passed and all four baseline SHA-256
values matched. Vulkan selftests passed on NVIDIA RTX 4080: 181 frames,
5 swapchains, 20 suspended/minimized iterations, 2 restores, 0 validation errors.
Two external-layer warnings (VK_LAYER_OW_OVERLAY / VK_LAYER_OW_OBS_HOOK) reported
API 1.2 versus requested 1.4. Logs are in artifacts/vulkan-stage3/:
gl-selftest.log and vulkan-selftest.log. Injected failures after instance, device,
and swapchain creation each exited 1 with zero validation errors and no hangs.
Invalid CLI/backend combinations exited 1 before creating a window.
Normal close and close while minimized both exited 0 with zero validation errors.
A zero-size framebuffer was not observed on Windows;
iconify retained its size. The Vulkan migration is complete. See ENGINE_ROADMAP.md for the current engine development plan; renderer details and limitations are documented here.

## Stage 2 validation

The parent integration check built debug candy and ran --selftest --renderer=gl
successfully (exit 0). All four original baseline PNG SHA-256 values matched
stage 1 exactly. The contract A/B/A captures verified independent palettes and
identity reset after an animated draw; packet source storage was released before
use. A1/A2 SHA-256: EDD3AA4AB87A402D8DC822E135F38262600976343F73FD3157984D88AB4C2CE1.
B SHA-256: A4D455752BAA16643D849C3763B085F454FA802F0AD5E2E7CA741AA5818471BE.
Vulkan, unknown backend and missing backend value exited 1 before window creation.

The wireframe backend now resets model and instance transforms, so its packet
cannot inherit a previous collider transform. Raw GL UBO/FBO/depth texture/VAO
resources are released before context destruction. Interactive capsule markers
now follow props; depth-tested IK markers precede overlays. This intentional
pass-order change does not alter the four baseline captures. Interactive input
behavior and performance are not certified by the screenshot test.

MeshDraw uses the model normal matrix (inverse transpose), including non-uniform
scale; its default color is white. The legacy drawMesh default remains gray.

Interactive smoke: clean exit after 304 frames on window close; stderr was empty.
The PowerShell process handle did not provide a numeric exit code for this run.
Final debug candy build after the MeshDraw normal-matrix correction passed (exit 0).

## Stage 4 resources and validation

VulkanResources owns VMA buffers/images and records mesh/texture staging uploads.
Mesh uploads use the shared Vertex layout and indexed device-local buffers;
integer bone IDs use R32G32B32A32_SINT. Texture uploads accept RGBA8 CPU data,
choose sRGB or UNORM, and generate every mip level on the CPU. RGB mip filtering
uses linear light for sRGB textures; alpha stays linear. Callers retain staging
and uploaded allocations until their graphics submission finishes.

The smoke samples both texture formats and binds a separate 16-byte std140 UBO
and std430 SSBO for each frame. Descriptor offsets are zero, satisfying device
alignment without a suballocation arena. Each frame owns a D32_SFLOAT depth
attachment. The automated run replaces two storage buffers while the other
frame may still be executing, retaining old allocations until its fence completes.
Descriptors and mapped data are updated only after the owning frame completes.
Initialization uploads wait on a fence; steady rendering has no deviceWaitIdle.
Resize/shutdown wait for GPU and presentation completion before releasing resources.

Debug candy build and both backend selftests passed. Vulkan on RTX 4080:
181 frames, 5 swapchains, 20 suspended/minimized iterations, 2 restores,
2 deferred buffer destructions, 0 validation errors including shutdown.
Fault injection after allocator/resources/swapchain returned the expected exit 1
with zero validation errors. The four GL baseline SHA-256 values still match.
Two existing external overlay-layer API-version warnings remain. Logs are in
artifacts/vulkan-stage4/. Full scene rendering, ImGui and screenshot readback
remain subsequent migration stages; this test does not certify scene parity.


## Stage 5 static scene

`createVulkanRenderer(window)` returns the window-bound implementation of the
shared Renderer interface. The window must outlive it; call init before uploads.
MeshDraw, InstancedDraw and TerrainDraw use the same owning CPU packets as GL.
Shadows, sky, overlays, UI and the public screenshot API remain
future stages and are rejected explicitly. Skinned meshes are supported from stage 6. The full Game scene is still GL-only.

Run the shared static fixture (Escape or close exits):

```powershell
.\build\debug\bin\Debug\candy_tests.exe --static-scene --renderer=gl
.\build\debug\bin\Debug\candy_tests.exe --static-scene --renderer=vulkan
```

Add `--selftest` for 120 frames and automatic exit. The GL variant saves
artifacts/vulkan-stage5/static-gl.png. `--selftest --renderer=vulkan` runs the
headless suites followed by the static fixture with resize/minimize/restore,
deferred buffer retirement and synchronization validation, saving its tenth
frame to artifacts/vulkan-stage5/static-vulkan.png. This one-off validation
capture waits for the graphics fence, invalidates host memory and converts BGRA
to RGBA; Renderer::saveScreenshot is still unavailable until stage 8.

UBO binding 0 is 128 bytes: viewProjection at 0, camera at 64, sunDirection at 80,
sunColor at 96 and ambient at 112. Binding 1 contains five combined image samplers
(blend/base/R/G/B); binding 3 is a std430 mat4 instance array. Push constants are
96 bytes: model at 0, color at 64, terrain at 80 and instanced at 84. Static asserts
check CPU offsets. Separate frame buffers and descriptor pools are reused only
after their fence. Per-frame draws are capped at 1024 and instance bytes are
checked against maxStorageBufferRange. Instance batches use separate firstInstance
ranges. Vertex position/UV/normal use offsetof/sizeof of the shared Vertex.

Environment projection keeps OpenGL clip depth for CPU culling. Vulkan applies
Y inversion and depth conversion to [0,w] only in its GPU matrix, uses a positive
viewport, CCW front faces, back-face culling and less-depth testing. The UNORM
swapchain matches the existing GL framebuffer's lack of output sRGB encoding;
texture sRGB decoding is unchanged. Anisotropy is required and enabled at the
device maximum to match GL filtering. Automated capture also needs transfer-source
swapchain usage. GLSL include files are explicit SPIR-V build dependencies.

Debug candy and both backend selftests passed on RTX 4080. All four original GL
baseline hashes match. The shared static frames were visually compared, including
overlapping boxes, two instance batches, non-uniform scale, front/back triangles,
near/far rejection and five-layer terrain. Small terrain filtering differences
remain between CPU-generated Vulkan mips and GL driver mips; geometry, winding,
materials and depth agree. Captures, comparison data and logs are local ignored
artifacts under artifacts/vulkan-stage5/. Two pre-existing overlay layer API
version warnings remain; synchronization validation reports zero errors.


## Stage 6 skinning

SkinnedDraw uses the shared graphics pipeline with a skinning branch and three
material maps (sRGB albedo, linear normal and specular). Integer bone IDs and
weights use the shared Vertex layout. Normals and tangents follow the GL skinning
math, including the model inverse-transpose and tangent-space normal mapping.
Lighting matches GL with shadows disabled, as shadows belong to stage 7.

Each queued draw owns its palette. Its matrices occupy a separate range of the
current frame's std430 matrix storage; push constants at offsets 88 and 92 carry
the skinning flag and palette matrix offset. Copies and descriptor updates happen
only after the frame fence. Different objects and frames cannot overwrite each
other's palettes. The 128-bone limit matches GL; active IDs, palette ranges,
nonfinite/negative weights, nonfinite matrices and maxStorageBufferRange are
checked before GPU access. Zero-weight IDs may retain the -1 sentinel and are
never indexed by the Vulkan shader. Unweighted vertices use identity skinning.
Animator, IK and ragdoll continue to produce the common CPU palette without
changes to their algorithms.


Run the same animated fixture on both backends:

```powershell
.\build\debug\bin\Debug\candy_tests.exe --selftest --skinned-scene --renderer=gl
.\build\debug\bin\Debug\candy_tests.exe --selftest --skinned-scene --renderer=vulkan
```

Without --selftest the fixture remains interactive until Escape or close. The
selftest runs 160 frames with fixed 1/60 s pose/physics steps. It captures bind,
walking, arm IK and ragdoll at frames 10/40/70/100, each with a second independent
walking animator. After queuing the first draw, it overwrites caller palette
storage to exercise ownership. Vulkan additionally rejects empty/oversize and
out-of-range palettes, invalid active bone IDs, negative/NaN weights and NaN
matrices. Resize/minimize/restore follows the captures. This fixture intentionally
omits shadows, sky, overlays and UI from subsequent stages.

Stage 6 debug build, both full backend selftests and both skinned fixtures passed
on RTX 4080. Synchronization validation and shutdown reported zero errors, with
the same two external overlay layer warnings. Original GL baseline hashes match.
All four GL/Vulkan pose captures have silhouette IoU 1.0; maximum mean RGB channel
error is 0.0391/255. At most 0.077% of pixels differ by more than 8 in a channel,
with sparse texture-filtering differences (maximum 78/255). Local ignored
artifacts: artifacts/vulkan-stage6/{skin-*.png,diff-*-x4.png,comparison.json,
compare.py,poses.png,*.log}. The comparison script uses Pillow. Public Vulkan
screenshot/UI integration remains in stage 8; validation captures use the
existing fence-waiting readback path.


## Stage 7 shadows, sky and overlays

```powershell
.\build\debug\bin\Debug\candy_tests.exe --selftest --passes-scene --renderer=gl
.\build\debug\bin\Debug\candy_tests.exe --selftest --passes-scene --renderer=vulkan
# Exercise the indexed-line fallback even on devices supporting polygon lines:
$env:CANDY_VK_FORCE_LINES = '1'
.\build\debug\bin\Debug\candy_tests.exe --selftest --passes-scene --renderer=vulkan
Remove-Item Env:CANDY_VK_FORCE_LINES
```

The fixture runs 160 frames with static meshes, two instance batches, terrain,
and two independently animated avatars (bind/walk/IK/ragdoll). Animation advances
once before shadow submission; main consumes the same pose. Captures at
10/40/70/100 add collider x-ray after frame 30 and terrain wireframe after 60.
Resize to 800x600, minimize/restore and return to 960x540 follow the captures.
Without --selftest it runs until Escape or window close.

Vulkan records shadow, main and overlays in submission order. Each frame context
owns a 2048x2048 D32 shadow image, reused after its fence, with explicit
attachment-write to fragment-read barriers. Light projection uses the same local
Y/depth conversion as the camera. Front-face shadow culling, linear depth
sampling with white border, manual 3x3 PCF (2/2048 spacing) and 0.0015 comparison
bias match GL. D32 sampled-image linear filtering is required and checked.
The ordinary descriptor layout includes a separate shadow sampler; the shared
UBO is 272 bytes with asserted CPU offsets.

Sky is a fullscreen triangle with depth test/write disabled. Collider solids use
source-alpha blending and no depth test/write. Wireframe uses less-depth testing,
no depth writes, and the same blending. The device's fillModeNonSolid feature is
queried and enabled only when supported; otherwise uploaded triangle edges are
drawn as an indexed line list. The fallback also shows back-facing edges and
can blend shared edges more than once; its rasterization can differ from polygon
wireframe. Edge buffers are allocated only for the fallback.

Validation on RTX 4080: debug candy build, both full backend selftests, both
passes fixtures and forced-line fixture passed. Synchronization validation and
shutdown reported zero errors. Partial-init faults after resources/swapchain
returned the expected exit 1 with zero validation errors. The two existing
external overlay layer API-version warnings remain. Four GL baseline hashes
are unchanged. Captures and comparison helpers are local and ignored under
artifacts/vulkan-stage7/; compare.py uses Pillow and checks whole-frame mean
channel error <2/255, pixels with channel error >8 below 2%, and sky mean error
<0.05/255. Observed maximum mean channel error is 1.574/255, >8 pixel fraction
1.468%, and sky mean error below 0.001/255. Sparse maxima reach 228 at line edges.

An explicit reference difference: GL drawMesh binds texture unit 8 to zero in
the main pass, so ordinary MeshDraw surfaces sample an unbound shadow texture
and lose direct lighting. Vulkan samples the actual shadow map for these draws;
those lit faces are intentionally brighter. GL remains unchanged as the reference.
Other observed differences are terrain mip filtering (CPU versus driver mipmaps)
and line coverage/depth precision. Public screenshots, UI and full Game integration
remain outside this fixture and belong to stage 8.


## Stage 8: shared UI, screenshots and backend parity

At stage 8 OpenGL remained the default. Both backends run the full Game and the same
CPU and render selftests. Run from the repository root:

```powershell
cmake --build --preset debug --target candy
.\build\debug\bin\Debug\candy.exe --renderer=vulkan
.\build\debug\bin\Debug\candy_tests.exe --selftest --renderer=gl
.\build\debug\bin\Debug\candy_tests.exe --selftest --renderer=vulkan
.\build\debug\bin\Debug\candy_tests.exe --selftest --ui-scene --renderer=gl
.\build\debug\bin\Debug\candy_tests.exe --selftest --ui-scene --renderer=vulkan
# WSI/resource stress remains separately available:
.\build\debug\bin\Debug\candy_tests.exe --selftest --vulkan-smoke --renderer=vulkan
# Finite full-Game run, including the normal UI:
.\build\debug\bin\Debug\candy.exe --renderer=vulkan --frames=120
cmake --preset release
cmake --build --preset release --target candy
.\build\release\bin\Release\candy_tests.exe --selftest --renderer=vulkan
.\build\release\bin\Release\candy.exe --renderer=gl --frames=120
.\build\release\bin\Release\candy.exe --renderer=vulkan --frames=120
```

The pinned ImGui v1.93.0-docking Vulkan API uses PipelineInfoMain and dynamic
font texture updates (verified against the upstream tagged header). Ui owns the
context/platform backend; the initialized renderer must outlive it. UI draw lists
are cloned, texture updates wait for both frame fences, and Vulkan records UI
inside dynamic rendering after overlays and before submit/present. Docking and
all Game panels are shared. Multi-viewport windows are not enabled.

saveScreenshot(path) is synchronous, includes UI if already rendered, and leaves
presentation to present(). Vulkan reuses the acquired image when a second capture
adds overlays before present. Transfer barriers, transfer-to-host visibility,
fence completion, noncoherent allocation invalidation and BGRA-to-RGBA conversion
precede PNG output. Vulkan's image orientation is already top-down; GL flips its
readback. A filename without a parent directory is supported. PNG/output errors
return false. GL baseline captures stay under artifacts/vulkan-baseline;
Vulkan selftest captures and UI comparisons use ignored artifacts/vulkan-stage8.

The 160-frame UI fixture includes terrain, geometry, independent poses, shadows,
sky and overlays. It injects a checkbox click and checks the changed value, resizes
four times, minimizes/restores twice, captures at 800x600 and 960x540, and changes
font size late in the run to exercise atlas uploads with frames in flight.
Six GL/Vulkan pairs pass whole-frame mean channel error <2/255, pixels with a
channel error >8 below 2%, and UI region mean error <0.2/255. UI regions match
exactly on RTX 4080. Whole-frame maximum mean channel error is 1.473/255;
common baseline render captures are below 1.334/255 and 1.264% >8 pixels.
The known stage 7 lighting/filtering/line-coverage differences still apply.

Debug and Release candy builds, both full selftests and finite Game runs pass.
Synchronization validation, UI stress, WSI smoke and partial-init failures after
resources/swapchain/UI report zero validation errors, including shutdown. The
WSI smoke still covers 181 frames, five swapchains and two deferred retirements.
The two external overlay layer API-version warnings remain. GL baseline hashes
are unchanged. Local logs, PNGs, comparison.json and compare.py are under
artifacts/vulkan-stage8; binaries are not added to git.

Release checks use the same default scene/window and 120 frames on each backend,
with GL swap interval 1 and Vulkan FIFO. Wall time includes asset loading,
CPU work, GPU waits and vsync; it is not a CPU/GPU performance measurement.
No GPU timestamp instrumentation was added, so isolated CPU/GPU timing is not
claimed. Actual zero-sized Windows framebuffers and forced OUT_OF_DATE/SUBOPTIMAL
remain unverified; minimize can retain a nonzero framebuffer. A swapchain format
change while UI is active fails explicitly; ordinary extent changes are supported.
Stage 9 switches the default to Vulkan.

## Stage 9: Vulkan default

Run candy.exe (demo) or candy_tests.exe (selftests) without a renderer option for Vulkan.
--renderer=gl (also --renderer=opengl) selects the preserved GL renderer.
Vulkan initialization failures remain explicit. README.md documents SDK/driver,
shader compilation, builds and launches. Obsolete first-triangle shaders were
removed from source and CMake. --vulkan-smoke remains useful independent
WSI/resource lifetime stress coverage. Stage 8 limitations remain documented;
none blocks default startup.

Stage 9 validation: Debug/Release candy builds passed. On each configuration,
full default Vulkan selftests, explicit GL selftests and 120-frame Game runs
with both backends exited 0. Debug Vulkan reported zero validation errors,
with the two known external overlay warnings. Logs: artifacts/vulkan-stage9/.
Existing compiler/linker warnings and stage 8 limits remain unchanged.


## PBR materials

Opaque mesh, instanced, terrain and skinned draws use Cook-Torrance lighting
with GGX, Smith visibility and Schlick Fresnel in both Vulkan and OpenGL.
`draw.material.metallic` defaults to 0 and `draw.material.roughness` to 0.6.
Shader evaluation clamps metallic to [0, 1] and roughness to [0.045, 1].
Base colors are linear; albedo textures retain their existing sRGB decoding.
The directional BRDF conserves energy between diffuse and specular reflection.
Ambient is still a diffuse approximation; environment specular IBL, HDR tone
mapping and metallic/roughness texture import are not implemented. Existing
legacy specular textures are retained in draw packets but are not used by PBR.
Old Blinn-Phong image baselines no longer describe the expected lighting.
GL mesh draws now preserve the shadow map binding during the main pass.


## Shadow quality update (2026-12-18)

Both backends use 4096x4096 D32 shadow maps, comparison samplers and weighted
5x5 PCF (bilinear depth comparisons). Receiver bias uses projected depth derivatives and per-tap receiver-plane correction;
two-sided shadow rasterization preserves thin casters. The game uses a 64 m
orthographic region centered on the avatar, snapped to texels to reduce shimmer.
The avatar is submitted to both passes with one shared animation/IK/ragdoll
palette. Outside that region surfaces remain lit; this is a single map, without
cascades. Storage is 64 MiB per shadow map (two frame-local maps in Vulkan).

Validation: Debug candy build, Vulkan and GL selftests and 60-frame game runs
passed. Vulkan reported zero validation errors; four warnings concern installed
Overwolf layers. Selftest bind captures were inspected on both backends.
Logs: artifacts/shadow-{selftest,game}-{vk,gl}.log (local artifacts).

Shadow artifact correction (2026-12-18): two-sided casters require slope-scaled
raster depth bias (1.75 slope, 1 constant unit), enabled only in the shadow pass.
Both fragment paths now compensate receiver depth at each PCF tap and reserve
one texel of slope bias for bilinear comparison filtering. This prevents terrain
self-shadow speckling/bands without removing terrain or avatar shadow submission.
Debug build and both selftests passed; Vulkan: zero validation errors.
Logs: artifacts/shadow-fix-{vk,gl}.log. Bind captures inspected on both APIs;
the exact user-reported in-game view was not available for comparison.
