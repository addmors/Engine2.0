// Game.cpp -- the interactive scene: renderer/asset bootstrap and the
// per-frame loop (input -> player/ragdoll -> camera -> animation -> IK reach
// -> foot grounding -> render -> overlay). Extracted from main.cpp; main
// only bootstraps the platform and delegates here.
#include <cmath>
#include <filesystem>
#include <optional>
#include <span>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <imgui.h>

#include <engine/assets/Animator.hpp>
#include <engine/assets/Model.hpp>
#include <engine/core/Input.hpp>
#include <engine/core/Log.hpp>
#include <engine/core/Time.hpp>
#include <engine/platform/Window.hpp>
#include <engine/physics/PhysicsWorld.hpp>
#include <engine/physics/PlayerController.hpp>
#include <engine/physics/Ragdoll.hpp>
#include <engine/renderers/gl/GlRenderer.hpp>
#include <engine/scene/Camera.hpp>
#include <engine/scene/Entity.hpp> // Aabb + generateAabb (avatar fit)
#include <engine/scene/Primitives.hpp>
#include <engine/scene/Terrain.hpp>
#include <engine/scene/TerrainMesh.hpp>
#include <engine/ui/Ui.hpp>

#include "ArmReach.hpp"
#include "FootGrounding.hpp"
#include "Game.hpp"
#include "ShapeVisuals.hpp"
#include "UiPanels.hpp"

namespace game {

int run(engine::Window& window, engine::Input& input, engine::Ui& ui)
{
    // --- M2 scene state (input already wired above, before Ui init) ---------
    engine::GlRenderer renderer;
    bool rendererReady = false;

    std::optional<engine::Model> dragonModel;
    std::optional<engine::Animator> dragonAnimator;
    std::optional<engine::PhysicsWorld> physics;
    std::optional<engine::PlayerController> player;
    std::optional<engine::Ragdoll> dragonRagdoll; // skeleton ragdoll over the avatar
    engine::Camera camera;

    // Ragdoll toggle (Physics panel button) + the avatar transform frozen at
    // activation: the ragdoll seeds from it and must not spin with camera
    // orbiting afterwards.
    bool ragdollToggleRequested = false;
    // Real self-collision: non-adjacent parts collide (hands can rest on the
    // chest) while joint-linked capsules stay filtered — measured smoothest
    // and most lifelike; the joints never fight their own contacts.
    bool ragdollSelfCollide = true;
    // Collider debug overlays (Physics panel): x-ray solids for the dynamic
    // bodies and the terrain heightfield wireframe — the direct view of where
    // Bullet thinks the surfaces are versus the rendered visuals.
    bool showPropColliders = true;
    bool showTerrainCollider = false;
    glm::mat4 dragonRagdollTransform{1.0F};
    glm::mat4 dragonTransform{1.0F};

    // Locomotion animation state, driven by Input action callbacks (W = walk,
    // S = back-pedal, none = idle). ALL captured state lives at run() scope:
    // the handlers are stored inside `input` (which outlives run()) and must
    // not reference anything from the bootstrap block, which ends before the
    // loop starts. They are detached before run() returns (clearActions()).
    bool walkHeld = false;
    bool backHeld = false;
    const auto crossFadeAvatarTo = [&dragonAnimator](const size_t clipIndex) {
        if (dragonAnimator) {
            dragonAnimator->crossFadeTo(clipIndex);
        }
    };
    const auto resolveLocomotionClip = [&walkHeld, &backHeld, &crossFadeAvatarTo] {
        if (walkHeld) {
            crossFadeAvatarTo(2); // Walking
        } else if (backHeld) {
            crossFadeAvatarTo(3); // Walking Backwards
        } else {
            crossFadeAvatarTo(1); // Idle
        }
    };

    // IK reach: the two-bone solver, physics-clamped target, punch feedback,
    // tuning panel and debug markers all live in ArmReach; the loop below
    // only samples input and hands it the frame context.
    ArmReach armReach;
    // FootGrounding: the legs' share of the IK pass — both ankles planted on
    // the terrain every frame (the one-way sensor), same doctrine as the
    // arm. No key and no panel: it must simply always work on hills.
    FootGrounding footGrounding;

    uint32_t terrainMesh = 0;
    std::array<uint32_t, 5> terrainTextures{};
    uint32_t dragonMesh = 0;
    std::array<uint32_t, 3> dragonTextures{};
    uint32_t boxMesh = 0;
    uint32_t sphereMesh = 0;
    uint32_t cylinderMesh = 0;
    // Avatar fit: the FEET anchor is resolved every frame from the CURRENT
    // clip's animated lowest point (see the game loop) — the walk cycle dips
    // the feet below the bind-pose AABB bottom, which is what made the avatar
    // visibly sink into flat ground while walking.
    float dragonScale = 1.0F;           // model -> capsule height fit (1.8 m)
    glm::vec3 dragonCenter{0.0F};       // model-space center, for XZ centering
    float dragonBindBottomY = 0.0F;     // bind-pose bottom, fallback anchor
    std::vector<float> dragonClipFeetY; // animated lowest point per clip

    {
        const std::filesystem::path assetsDir{CANDY_ASSETS_DIR};

        if (auto initialized = renderer.init(); !initialized) {
            engine::Log::error("renderer init failed: {}", initialized.error().message);
        } else {
            rendererReady = true;
            const auto [framebufferWidth, framebufferHeight] = window.framebufferSize();
            renderer.resize(framebufferWidth, framebufferHeight);

            // Procedural level: rolling hills (mound to climb NE, bowl SW,
            // flat spawn apron). Exact heights like the old plain+ramp — no
            // heightmap quantization, so heightAt(), the rendered mesh and
            // the physics collider agree to the last bit and grounding /
            // foot IK stay verifiable on slopes.
            const engine::Terrain terrain = engine::Terrain::makeHills();
            terrainMesh = renderer.uploadMesh(engine::generateTerrainMesh(terrain));
            terrainTextures = {
                renderer.createTextureFromFile((assetsDir / "terrain/blendMap.png").string(), true),
                renderer.createTextureFromFile((assetsDir / "terrain/grass.png").string(), true),
                renderer.createTextureFromFile((assetsDir / "terrain/rTexture.png").string(), true),
                renderer.createTextureFromFile((assetsDir / "terrain/gTexture.png").string(), true),
                renderer.createTextureFromFile((assetsDir / "terrain/bTexture.png").string(), true),
            };

            physics.emplace();
            physics->addStaticTerrain(terrain);

            const glm::vec3 spawn{0.0F, terrain.heightAt(0.0F, 0.0F) + 2.0F, 0.0F};
            camera.target = spawn; // capsule center ≈ chest height of the avatar
            camera.distance = 7.0F;

            // Fallback capsule (0.4 radius + 1.0 cylinder = 1.8 m tall), used
            // only when the model fails to load; otherwise rebuilt from the
            // model (capsuleFitFromRig — skeleton radius, silhouette height,
            // arms excluded).
            engine::CapsuleFit avatarFit{0.4F, 1.0F};
            if (auto dragon = engine::Model::loadFromFile(
                    (assetsDir / "objects/dragon/ganfaul_m_aure.dae").generic_string());
                dragon) {
                dragon->loadAnimations((assetsDir / "objects/dragon/Idle.dae").generic_string());
                dragon->loadAnimations((assetsDir / "objects/dragon/Walking.dae").generic_string());
                dragon->loadAnimations((assetsDir / "objects/dragon/Walking Backwards.dae").generic_string());

                const engine::Aabb dragonAabb = engine::generateAabb(*dragon);
                // Fit the avatar to the player capsule: exactly 1.8 tall (the
                // capsule's total height). The FEET anchor is resolved every
                // frame from the current clip's animated lowest point (see the
                // game loop) so the planted foot stays exactly on the capsule
                // bottom — no hover while idle, no sinking into the floor
                // mid-stride.
                dragonScale = 1.8F / glm::max(2.0F * dragonAabb.halfExtents.y, 1e-3F);
                dragonCenter = dragonAabb.center;
                dragonBindBottomY = dragonAabb.center.y - dragonAabb.halfExtents.y;

                // Capsule from the SKELETON (Head/Hips/Foot bones in bind
                // pose — height and body radius, arms excluded), scaled to
                // world units. spawn stays the feet point (PlayerController).
                avatarFit = engine::capsuleFitFromRig(*dragon, dragonScale, 0.4F);

                const auto& material = dragon->materials().front();
                dragonTextures = {
                    renderer.createTextureFromFile(
                        (std::filesystem::path{dragon->sourceDirectory()} / material.diffuse).string(), true),
                    renderer.createTextureFromFile(
                        (std::filesystem::path{dragon->sourceDirectory()} / material.normal).string()),
                    renderer.createTextureFromFile(
                        (std::filesystem::path{dragon->sourceDirectory()} / material.specular).string()),
                };
                dragonMesh = renderer.uploadMesh(dragon->meshes().front());

                dragonModel.emplace(std::move(*dragon));
                dragonAnimator.emplace(*dragonModel);
                dragonAnimator->play(1); // clip 0 is the DAE's built-in stub

                // Animation switching is signal-driven: the loop pumps these
                // handlers (input.dispatchActions()) right after pollEvents(),
                // so a key edge cross-fades within the same frame, before
                // update() samples the pose. Locomotion toggles hold flags
                // (last pressed key wins; releasing one of two held keys falls
                // back to the other, releasing both lands on idle); 1/2/3
                // switch clips manually. Captures are run()-scope locals —
                // see the declarations above.
                input.addActionOnPress(GLFW_KEY_W, [&] {
                    walkHeld = true;
                    resolveLocomotionClip();
                });
                input.addActionOnRelease(GLFW_KEY_W, [&] {
                    walkHeld = false;
                    resolveLocomotionClip();
                });
                input.addActionOnPress(GLFW_KEY_S, [&] {
                    backHeld = true;
                    resolveLocomotionClip();
                });
                input.addActionOnRelease(GLFW_KEY_S, [&] {
                    backHeld = false;
                    resolveLocomotionClip();
                });
                input.addActionOnPress(GLFW_KEY_1, [&] { crossFadeAvatarTo(1); }); // Idle
                input.addActionOnPress(GLFW_KEY_2, [&] { crossFadeAvatarTo(2); }); // Walking
                input.addActionOnPress(GLFW_KEY_3, [&] { crossFadeAvatarTo(3); }); // Back-pedal

                // IK chain: shoulder -> elbow -> wrist of the right arm (the
                // same bone names the ragdoll's part table uses).
                armReach.attach(*dragonAnimator);

                // Legs: both leg chains + the bind sole geometry, so the
                // foot pass can plant the ankles on the terrain (hills
                // included). Same lifecycle as the arm: attach once here,
                // update every frame, reset when the ragdoll takes over.
                footGrounding.attach(*dragonAnimator, *dragonModel, dragonScale,
                    dragonBindBottomY);

                // Measure the animated lowest point of every clip (CPU
                // skinning, same palette math as the GPU) for per-clip foot
                // anchoring.
                dragonClipFeetY.reserve(dragonAnimator->clipCount());
                for (size_t clip = 0; clip < dragonAnimator->clipCount(); ++clip) {
                    dragonClipFeetY.push_back(dragonAnimator->clipLowestPoint(clip));
                }
                engine::Log::info("avatar foot anchor: bind bottom {:.3f}, idle {:.3f}, walk {:.3f}, back {:.3f}",
                    dragonBindBottomY,
                    dragonClipFeetY.size() > 1 ? dragonClipFeetY[1] : dragonBindBottomY,
                    dragonClipFeetY.size() > 2 ? dragonClipFeetY[2] : dragonBindBottomY,
                    dragonClipFeetY.size() > 3 ? dragonClipFeetY[3] : dragonBindBottomY);
            } else {
                engine::Log::error("dragon failed: {}", dragon.error().message);
            }

            // The capsule follows the avatar's skeleton, so the model has to
            // load (or the fallback fit apply) before the player is created.
            player.emplace(*physics, spawn, avatarFit);

            boxMesh = renderer.uploadMesh(engine::makeBoxMesh({0.5F, 0.5F, 0.5F}));
            sphereMesh = renderer.uploadMesh(engine::makeSphereMesh(0.5F));
            cylinderMesh = renderer.uploadMesh(engine::makeCylinderMesh(0.5F, 1.0F));
        }
    }

    engine::FrameClock clock;
    bool showDemo = false; // opt-in via the checkbox in the stats panel
    bool showUi = true;    // F1 hides the whole overlay for a clean view
    int frameIndex = 0;

    while (!window.shouldClose()) {
        input.beginFrame();
        engine::Window::pollEvents();
        // Pump the queued key edges: the animation-switching callbacks fire
        // here, so a press cross-fades the avatar within this same frame,
        // before update() below samples the pose.
        input.dispatchActions();
        if (window.keyPressed(GLFW_KEY_ESCAPE)) {
            window.requestClose();
        }
        if (input.pressed(GLFW_KEY_F1)) {
            showUi = !showUi;
        }

        clock.beginFrame();
        const float deltaSeconds = clock.deltaTime();

        // Physics-panel ragdoll toggle (deferred from the previous frame's UI
        // pass). Activation seeds the ragdoll from the current animated pose
        // at the current avatar transform and parks the player capsule's
        // controller — its action would keep stepping the capsule, and its
        // ghost overlaps the freshly seeded bodies. Restore tears the ragdoll
        // down (the destructor detaches bodies + joints) and hands the
        // palette back to the clips.
        if (ragdollToggleRequested) {
            ragdollToggleRequested = false;
            if (dragonRagdoll) {
                dragonRagdoll.reset();
                if (player) {
                    player->setEnabled(true);
                }
            } else if (dragonAnimator && physics) {
                // The doll inherits the capsule's momentum (the walking
                // inertia PlayerController tracked): a character in motion
                // trips forward instead of freezing on the spot.
                const glm::vec3 walkInertia = player ? player->velocity() : glm::vec3{0.0F};
                dragonRagdoll.emplace(*physics, *dragonAnimator, dragonTransform,
                    ragdollSelfCollide, walkInertia);
                dragonRagdollTransform = dragonTransform;
                if (player) {
                    player->setEnabled(false);
                }
                // The ragdoll owns the limbs; drop any reach mid-flight so
                // restoring the clips does not blend from a stale IK target.
                armReach.resetForRagdoll();
                // Same for the feet: no plant may survive into the restore.
                footGrounding.resetForRagdoll();
            }
        }

        // Camera: editor-style controls — RMB drag orbits around the focus,
        // MMB drag pans the focus point in the view plane, wheel dollies.
        // Nothing responds to plain mouse movement, so reaching toward a
        // panel can no longer swing the scene (the old always-on mouse-look
        // did). WantCaptureMouse here lags one frame (read before ImGui's
        // NewFrame); that only matters while a drag is already held — moving
        // the pointer across a panel mid-drag freezes the camera instead of
        // fighting the UI underneath.
        if (!ImGui::GetIO().WantCaptureMouse) {
            const auto [mouseX, mouseY] = input.mouseDelta();
            if (input.mouseDown(GLFW_MOUSE_BUTTON_RIGHT)) {
                camera.orbitDrag(static_cast<float>(mouseX), static_cast<float>(mouseY));
            } else if (input.mouseDown(GLFW_MOUSE_BUTTON_MIDDLE)) {
                // Pan speed follows the zoom level: view-plane world units
                // covered by one screen pixel at the focus distance.
                const float framebufferHeight = static_cast<float>(window.framebufferSize().second);
                const float worldPerPixel = 2.0F * camera.distance
                    * std::tan(glm::radians(camera.fov) * 0.5F) / glm::max(framebufferHeight, 1.0F);
                camera.panDrag(static_cast<float>(mouseX), static_cast<float>(mouseY), worldPerPixel);
            }
            const auto [scrollX, scrollY] = input.scrollDelta();
            camera.zoomStep(static_cast<float>(scrollY));
        }

        if (player && physics) {
            if (!dragonRagdoll) {
                // While the ragdoll owns the avatar the capsule stays parked
                // (its action is removed; input must not queue movement).
                player->update(input, deltaSeconds, camera.forward(), camera.right());
            }
            physics->step(deltaSeconds); // the ragdoll bodies keep simulating

            // Spawn keys (B/C/N) like the 2017 build: from the camera into the scene.
            const glm::vec3 spawnPoint = camera.target + camera.forward() * 3.0F + glm::vec3{0.0F, 3.0F, 0.0F};
            const glm::vec3 spawnVelocity = camera.forward() * 8.0F + glm::vec3{0.0F, 4.0F, 0.0F};
            if (input.pressed(GLFW_KEY_B)) {
                physics->spawnBody({engine::PhysicsBodyDesc::Shape::Box, spawnPoint,
                    {0.5F, 0.5F, 0.5F}, 1.0F, spawnVelocity});
            }
            if (input.pressed(GLFW_KEY_C)) {
                physics->spawnBody({engine::PhysicsBodyDesc::Shape::Cylinder, spawnPoint,
                    {0.5F, 1.0F, 0.0F}, 1.0F, spawnVelocity});
            }
            if (input.pressed(GLFW_KEY_N)) {
                physics->spawnBody({engine::PhysicsBodyDesc::Shape::Sphere, spawnPoint,
                    {0.5F, 0.0F, 0.0F}, 1.0F, spawnVelocity});
            }
        }

        if (dragonRagdoll) {
            camera.target = dragonRagdoll->hipsPosition(); // follow the falling body
        } else if (player) {
            camera.target = player->position(); // capsule center ≈ chest height
        }
        if (input.pressed(GLFW_KEY_F)) {
            camera.recenter(); // drop the pan offset, frame the target again
        }
        camera.update(deltaSeconds); // damp the rendered rig toward the desired state

        // Dragon = the player's avatar: follows position, faces the movement
        // direction. Feet parked at the capsule's bottom (`position()` is the
        // capsule CENTER), so the visual stands exactly where the physics
        // capsule stands. The fit matrix is rebuilt per frame: the feet anchor
        // uses the CURRENT clip's animated lowest point, so the planted foot
        // rests exactly on the capsule bottom in every animation state —
        // no hover while idle, no sinking into flat ground mid-stride.
        // (Computed BEFORE the animation update: the IK pass needs this
        // frame's avatar transform to map its target into node space; every
        // input here — player position, camera yaw, clip foot anchor — is
        // already final by this point.)
        const glm::vec3 dragonPosition = player
            ? player->position() - glm::vec3{0.0F, player->halfHeight(), 0.0F}
            : glm::vec3{0.0F};
        float dragonAnchorY = dragonBindBottomY;
        if (dragonAnimator && dragonClipFeetY.size() > dragonAnimator->currentClip()) {
            dragonAnchorY = dragonClipFeetY[dragonAnimator->currentClip()];
        }
        const glm::mat4 dragonFitFrame = glm::scale(glm::mat4{1.0F}, glm::vec3{dragonScale})
            * glm::translate(glm::mat4{1.0F}, glm::vec3{-dragonCenter.x, -dragonAnchorY, -dragonCenter.z});
        dragonTransform = glm::translate(glm::mat4{1.0F}, dragonPosition)
            * glm::rotate(glm::mat4{1.0F}, glm::radians(camera.renderedYaw() + 180.0F), glm::vec3{0.0F, 1.0F, 0.0F})
            * dragonFitFrame;
        if (dragonRagdoll) {
            // Frozen at activation (persistent, declared above): the ragdoll
            // seeded from this exact transform and must not rotate with the
            // camera orbit afterwards.
            dragonTransform = dragonRagdollTransform;
        }

        if (dragonRagdoll) {
            // Ragdoll owns the pose: read the simulated bodies back into the
            // animator (same composePalette path the clips use). The IK pass
            // is structurally skipped — the ragdoll's bodies ARE the limbs.
            dragonRagdoll->update();
        } else if (dragonAnimator) {
            // Clip selection is signal-driven now: the W/S press/release
            // action callbacks registered at bootstrap carry the locomotion
            // state (dispatchActions pumps them at the top of this loop).
            // This per-frame pass only samples whatever clip is current.
            dragonAnimator->update(deltaSeconds);

            // IK reach on top of the freshly sampled pose: the weight fade,
            // the physics-clamped target, punch feedback and the palette
            // commit (without ending the crossfade) happen inside ArmReach.
            armReach.update(*dragonAnimator, dragonTransform, camera, &*physics,
                input.isDown(GLFW_KEY_E), deltaSeconds);

            // Feet: plant both ankles on the terrain the capsule stands on —
            // the arms' snapshot/commit pair composes with this one (the
            // second snapshot reads the first's committed pose). The sensor
            // lifts a buried foot and grounds a floating one within
            // plantBand, so the walk cycle keeps playing underneath.
            footGrounding.update(*dragonAnimator, dragonTransform, &*physics, deltaSeconds);
        }

        const auto [framebufferWidth, framebufferHeight] = window.framebufferSize();
        renderer.resize(framebufferWidth, framebufferHeight);

        const engine::GlRenderer::Environment environment{
            .view = camera.viewMatrix(),
            .projection = camera.projectionMatrix(
                static_cast<float>(framebufferWidth) / static_cast<float>(framebufferHeight)),
            .cameraPosition = camera.position(),
            .sunDirection = glm::normalize(glm::vec3{0.4F, -1.0F, 0.2F}),
        };
        const glm::mat4 lightView = glm::lookAt(
            camera.target - environment.sunDirection * 100.0F, camera.target, glm::vec3{0.0F, 1.0F, 0.0F});
        const glm::mat4 lightViewProjection
            = glm::ortho(-60.0F, 60.0F, -60.0F, 60.0F, 1.0F, 300.0F) * lightView;

        const auto buildInstances = [&physics](engine::PhysicsBodyDesc::Shape shape) {
            std::vector<glm::mat4> matrices;
            if (physics) {
                for (const auto& snapshot : physics->snapshots()) {
                    if (snapshot.shape != shape) {
                        continue;
                    }
                    matrices.push_back(glm::translate(glm::mat4{1.0F}, snapshot.position)
                        * glm::mat4_cast(snapshot.rotation)
                        * shapeInstanceScale(shape, snapshot.extents));
                }
            }
            return matrices;
        };

        if (rendererReady) {
            if (dragonAnimator) {
                renderer.setBonePalette(dragonAnimator->bonePalette());
            }

            renderer.drawInstanced(
                boxMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Box), {0.6F, 0.4F, 0.3F});

            renderer.beginShadowPass(lightViewProjection);
            renderer.drawTerrain(terrainMesh, terrainTextures);
            renderer.drawInstanced(
                boxMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Box), {0.6F, 0.4F, 0.3F});
            renderer.drawInstanced(
                sphereMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Sphere), {0.3F, 0.5F, 0.7F});
            renderer.drawInstanced(
                cylinderMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Cylinder), {0.4F, 0.6F, 0.4F});
            renderer.endShadowPass();

            renderer.beginFrame(environment);
            renderer.drawSky();
            renderer.drawTerrain(terrainMesh, terrainTextures);
            renderer.drawSkinned(dragonMesh, dragonTransform, dragonTextures.data());
            // DEBUG (sinking probe): the capsule center (green) and its bottom --
            // the feet anchor the avatar parks on (red) -- as x-ray markers
            // (depth test off, main pass only), visible through the avatar AND
            // the terrain, so burial depth is directly readable. NOTE:
            // drawInstanced/drawColliders take the instance matrix as the FULL
            // world transform (the model UBO is uploaded as identity on that
            // path), so the matrix must be built in world units: reusing
            // dragonTransform directly carries its S(dragonScale) (~0.01 -- the
            // DAE is centimeter-scaled) and shrinks the 0.5-radius sphere
            // template into an invisible millimeter dot at the feet anchor.
            if (player) {
                const glm::vec3 capsuleCenter = player->position();
                const glm::vec3 capsuleBottom
                    = capsuleCenter - glm::vec3{0.0F, player->halfHeight(), 0.0F};
                const glm::mat4 centerMark
                    = glm::scale(glm::translate(glm::mat4{1.0F}, capsuleCenter), glm::vec3{0.1F});
                const glm::mat4 bottomMark
                    = glm::scale(glm::translate(glm::mat4{1.0F}, capsuleBottom), glm::vec3{0.1F});
                renderer.drawColliders(sphereMesh, std::span{&centerMark, 1}, {0.2F, 0.9F, 0.3F}, 0.6F);
                renderer.drawColliders(sphereMesh, std::span{&bottomMark, 1}, {1.0F, 0.25F, 0.15F}, 0.6F);

                // The capsule itself (blue x-ray): the cylinder part + two
                // hemisphere caps composed from the shared templates. The
                // cylinder template is radius 0.5 / FULL height 2.0, so
                // scale.y is half the wanted cylinder height; the sphere
                // template is radius 0.5, so the caps scale by 2*radius. Full
                // spheres parked at the cylinder part's ends cover exactly
                // the hemispheres (their inner halves hide inside the
                // cylinder volume), so the union is the exact btCapsuleShape
                // footprint — the bottom pole lands on the red marker above.
                // Dimensions come from player->fit() (the collider's true
                // size), never the spawn constants.
                const engine::CapsuleFit& fit = player->fit();
                const glm::vec3 capOffset{0.0F, 0.5F * fit.height, 0.0F};
                const std::array<glm::mat4, 3> capsuleInstances = {
                    glm::scale(glm::translate(glm::mat4{1.0F}, capsuleCenter),
                        glm::vec3{2.0F * fit.radius, 0.5F * fit.height, 2.0F * fit.radius}),
                    glm::scale(glm::translate(glm::mat4{1.0F}, capsuleCenter + capOffset),
                        glm::vec3{2.0F * fit.radius}),
                    glm::scale(glm::translate(glm::mat4{1.0F}, capsuleCenter - capOffset),
                        glm::vec3{2.0F * fit.radius}),
                };
                const glm::vec3 capsuleColor{0.25F, 0.55F, 1.0F};
                renderer.drawColliders(
                    cylinderMesh, std::span{&capsuleInstances[0], 1}, capsuleColor, 0.30F);
                renderer.drawColliders(
                    sphereMesh, std::span{&capsuleInstances[1], 2}, capsuleColor, 0.30F);
            }
            renderer.drawInstanced(
                boxMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Box), {0.6F, 0.4F, 0.3F});
            renderer.drawInstanced(
                sphereMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Sphere), {0.3F, 0.5F, 0.7F});
            renderer.drawInstanced(
                cylinderMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Cylinder), {0.4F, 0.6F, 0.4F});
            // Collider debug overlays (main pass only; the shadow pass skips
            // them internally): x-ray solids over the props and the terrain
            // heightfield wireframe.
            if (showPropColliders) {
                const glm::vec3 colliderColor{0.1F, 1.0F, 0.2F};
                renderer.drawColliders(
                    boxMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Box), colliderColor, 0.30F);
                renderer.drawColliders(
                    sphereMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Sphere), colliderColor, 0.30F);
                renderer.drawColliders(
                    cylinderMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Cylinder), colliderColor, 0.30F);
            }
            if (showTerrainCollider) {
                renderer.drawTerrainWireframe(terrainMesh, {0.1F, 1.0F, 0.2F}, 0.35F);
            }

            // IK reach debug: desired target (green) vs the clamped/safe
            // target (red), gated inside ArmReach. Main pass only — no shadows.
            armReach.drawDebug(renderer, sphereMesh);
            renderer.finishFrame();
        }

        ui.beginFrame();

        if (showUi) {
            panels::drawDockspace(ImGui::GetIO());
            panels::drawStatsWindow(clock, frameIndex, showDemo);
            if (dragonAnimator) {
                panels::drawAnimationPanel(*dragonAnimator);
            }
            if (physics) {
                panels::drawPhysicsPanel(*physics, ragdollToggleRequested, ragdollSelfCollide,
                    dragonRagdoll.has_value(), showPropColliders, showTerrainCollider);
            }
            armReach.drawPanel();
            if (showDemo) {
                ImGui::ShowDemoWindow(&showDemo);
            }
        }

        ui.renderFrame();
        window.swapBuffers();
        ++frameIndex;
    }

    // Detach the input action handlers before the state they capture (the
    // animator optional, the hold flags) dies with this frame — input itself
    // outlives run() inside main().
    input.clearActions();

    engine::Log::info("clean exit after {} frames", frameIndex);
    return 0;
}
} // namespace game
