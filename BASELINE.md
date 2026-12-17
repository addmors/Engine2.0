# OpenGL migration baseline

Run from repository root:

    cmake --build --preset debug --target candy
    .\build\debug\app\Debug\candy.exe --selftest

Original and modified debug selftests passed (exit 0) on 2026-12-18 local time.
Renderer: OpenGL 4.6.0 NVIDIA 610.88. Requested framebuffer: 1280x720.

Artifacts (local PNGs, do not commit automatically): artifacts/vulkan-baseline/.
- selftest_bind.png: identity bone palette, terrain, sky, shadows, instanced primitives.
- selftest_probe.png: walking pose; 15 warmup updates then second frame at 1/30 s.
- selftest_overlays.png: same frame with terrain wireframe and a fixed box x-ray probe beside the avatar.
- selftest_ragdoll_colliders.png: 120 physics steps at 1/60 s, platform/pillar and green solid capsule geometry.

Camera and lighting are explicit constants in continueRendererTest. Main camera:
distance 16, pitch 25, yaw 210; ragdoll camera: distance 9, pitch 32, yaw 200.
Physics advances at 1/60 s. No wall-clock time or random seed drives these captures.
Sun direction normalize(0.4,-1,0.2), color (1,.98,.92), ambient (.28,.29,.33).
Shadow map 2048 square. Diffuse/terrain textures are sRGB; normal/specular linear.
Current renderer has no explicit framebuffer sRGB conversion; preserve this baseline
until a deliberate color-space correction is approved. Blend map is currently loaded
as sRGB too; record this behavior rather than silently changing it during migration.

Existing compilation warnings (also C4127 in Bullet headers and C4457 in SelfTest): discarded nodiscard results in SelfTest.cpp (spawnBody
and animation imports); not introduced by capture changes. Ragdoll platform clearance
reported -0.001 m, consistent with existing contact tolerance.

Limits: GPU/CPU Release performance baseline not collected: existing selftest has no
GPU timer and uses vsync. Screenshots are regression inputs, not automated proof of
visual correctness. Cross-driver byte equality is not guaranteed. See journal in plan
for repeatability validation and any remaining limitations.

Repeatability: final captures matched SHA-256 across two runs on this GPU/driver.
All four PNGs were visually inspected. The initial main-scene physics props are
not reliably visible from this camera; the ragdoll capture provides visible
instanced box/cylinder/sphere geometry, and the overlay probe is placed beside
the avatar. This is a baseline of current behavior, not a visual-quality signoff.

Final SHA-256:
selftest_bind.png: 03E032515A5DCA57C45ECAEC816F106297221DD079CF7A24D2ABB25762520CE4
selftest_overlays.png: FD682D3F3281B2A3A8F8CC9E1EC096DD0C080B408DC5BA91922767EB54E1B22B
selftest_probe.png: D7A2BD9F0D2C09A4A8281B87BDFCDDE6387B0A0C09BD3115B38A9A230D3F104C
selftest_ragdoll_colliders.png: A2FFE451DB915C3DE22EBF3A6A8BE2E8D4E53CCAB6D0BAAB3774E927DA055D36
Renderer selection: OpenGL is the default. Use --renderer=gl or
--renderer=opengl (also accepted as --renderer gl / --renderer opengl).
These options can be combined with --selftest. --renderer=vulkan alone reports
that the Vulkan scene renderer is unavailable and exits with code 1 before
creating a window. Stages 3–4 provide the separate Vulkan resource smoke test described
in RENDERER.md; --renderer=vulkan --selftest runs headless suites followed by
that automated smoke, rather than the GL baseline captures.
Unknown renderer values and missing values also exit 1.
There is no automatic fallback from a requested Vulkan renderer to OpenGL.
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

Interactive smoke: clean exit after 304 frames on window close; stderr was empty.
The PowerShell process handle did not provide a numeric exit code for this run.
Final debug candy build after the MeshDraw normal-matrix correction passed (exit 0).

## Stage 3 validation

Debug configuration and candy build passed (exit 0). GL --selftest --renderer=gl
passed (exit 0); all four captures matched the SHA-256 values above.
Vulkan --selftest --renderer=vulkan passed on NVIDIA RTX 4080: 181 frames,
5 swapchains, 20 suspended/minimized iterations, 2 restores, and 0 validation
errors. Two warnings came from external VK_LAYER_OW_OVERLAY / VK_LAYER_OW_OBS_HOOK
layers advertising API 1.2 against the requested 1.4. Logs:
artifacts/vulkan-stage3/gl-selftest.log and vulkan-selftest.log.
Partial-init failures after instance/device/swapchain each exited 1 without
validation errors or hangs; invalid CLI/backend combinations exited 1 before
window creation. Normal close and close while minimized both exited 0 without
validation errors. Windows
iconify retained a nonzero framebuffer size, so the zero-size branch is handled
in code but not confirmed by this runtime check.
