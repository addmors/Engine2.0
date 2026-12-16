# Renderer contract

The application includes engine/renderers/Renderer.hpp and RenderTypes.hpp.
Concrete GL classes are backend details. createRenderer selects a backend;
Vulkan currently returns Unsupported without creating an OpenGL fallback.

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
collection remains common to backends. Vulkan implementation belongs to later
migration stages. Validation results are recorded below.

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
