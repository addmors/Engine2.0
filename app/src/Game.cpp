// Game.cpp -- the interactive scene: renderer/asset bootstrap and the
// per-frame schedule (input -> ragdoll toggle -> camera -> player/physics ->
// avatar transform -> animation/IK -> render -> overlay). The world itself is
// an entt::registry (engine::Scene); this file wires entities up and calls the
// systems in order. Main only bootstraps the platform and delegates here.
#include <cmath>
#include <filesystem>
#include <memory>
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
#include <engine/renderers/Renderer.hpp>
#include <engine/scene/Aabb.hpp> // generateAabb (avatar fit)
#include <engine/scene/Camera.hpp>
#include <engine/scene/Components.hpp>
#include <engine/scene/Primitives.hpp>
#include <engine/scene/Scene.hpp>
#include <engine/scene/Terrain.hpp>
#include <engine/scene/TerrainMesh.hpp>
#include <engine/ui/Ui.hpp>

#include "ArmReach.hpp"
#include "FootGrounding.hpp"
#include "Game.hpp"
#include "RenderAssets.hpp"
#include "ShapeVisuals.hpp"
#include "UiPanels.hpp"
#include "components/AvatarComponents.hpp"
#include "systems/AvatarSystem.hpp"
#include "systems/DebugSettings.hpp"
#include "systems/PropSystem.hpp"

namespace game {

int run(engine::Window& window, engine::Input& input, engine::Ui& ui, engine::Renderer& renderer, unsigned frameLimit)
{
    // --- M2 scene state (input already wired above, before Ui init) ---------
    std::vector<engine::ColliderDraw> overlays;
    const auto drawInstanced = [&renderer](engine::MeshHandle mesh,
        std::span<const glm::mat4> instances, const glm::vec3& color) {
        renderer.draw(engine::InstancedDraw{mesh, {instances.begin(), instances.end()}, color});
    };
    const auto drawColliders = [&overlays](engine::MeshHandle mesh,
        std::span<const glm::mat4> instances, const glm::vec3& color, float alpha) {
        overlays.push_back(engine::ColliderDraw{mesh, {instances.begin(), instances.end()}, color, alpha});
    };
    bool rendererReady = false;

    // The world. Everything below either lives inside the registry or is a
    // scene-wide singleton reachable from it.
    engine::Scene scene;
    entt::registry& registry = scene.registry();
    engine::PhysicsWorld* physics = nullptr; // owned by `scene`

    entt::entity terrainEntity = entt::null;
    entt::entity avatar = entt::null;
    engine::Camera camera;

    // Scene-wide toggles the panels edit and the systems read.
    registry.ctx().emplace<DebugSettings>();
    // Filled by the bootstrap below; a default entry keeps the loop running
    // even when the renderer fails to initialize (handles stay 0 = invalid).
    registry.ctx().emplace<RenderAssets>();
    game::installAvatarHooks(scene);

    // Locomotion animation state, driven by Input action callbacks (W = walk,
    // S = back-pedal, none = idle). The handlers are stored inside `input`
    // (which outlives run()) and only ever touch the registry, never locals of
    // the bootstrap block. They are detached before run() returns.
    const auto crossFadeAvatarTo = [&registry, &avatar](const size_t clipIndex) {
        if (auto* animatorComponent = registry.try_get<engine::AnimatorC>(avatar);
            animatorComponent != nullptr && animatorComponent->animator != nullptr) {
            animatorComponent->animator->crossFadeTo(clipIndex);
        }
    };
    const auto resolveLocomotionClip = [&registry, &avatar, &crossFadeAvatarTo] {
        const auto* locomotion = registry.try_get<LocomotionInput>(avatar);
        if (locomotion == nullptr) {
            return;
        }
        if (locomotion->walkHeld) {
            crossFadeAvatarTo(2); // Walking
        } else if (locomotion->backHeld) {
            crossFadeAvatarTo(3); // Walking Backwards
        } else {
            crossFadeAvatarTo(1); // Idle
        }
    };

    {
        const std::filesystem::path assetsDir{CANDY_ASSETS_DIR};

        {
            rendererReady = true;
            const auto [framebufferWidth, framebufferHeight] = window.framebufferSize();
            renderer.resize(framebufferWidth, framebufferHeight);

            // Procedural level: rolling hills (mound to climb NE, bowl SW,
            // flat spawn apron). Exact heights like the old plain+ramp â€” no
            // heightmap quantization, so heightAt(), the rendered mesh and
            // the physics collider agree to the last bit and grounding /
            // foot IK stay verifiable on slopes.
            const engine::Terrain terrain = engine::Terrain::makeHills();
            terrainEntity = scene.createEntity("terrain");
            registry.emplace<engine::TerrainRenderer>(terrainEntity,
                engine::TerrainRenderer{
                    renderer.uploadMesh(engine::generateTerrainMesh(terrain)),
                    {
                        renderer.createTextureFromFile((assetsDir / "terrain/blendMap.png").string(), true),
                        renderer.createTextureFromFile((assetsDir / "terrain/grass.png").string(), true),
                        renderer.createTextureFromFile((assetsDir / "terrain/rTexture.png").string(), true),
                        renderer.createTextureFromFile((assetsDir / "terrain/gTexture.png").string(), true),
                        renderer.createTextureFromFile((assetsDir / "terrain/bTexture.png").string(), true),
                    },
                });

            physics = &scene.ensurePhysics();
            physics->addStaticTerrain(terrain);

            const glm::vec3 spawn{0.0F, terrain.heightAt(0.0F, 0.0F) + 2.0F, 0.0F};
            camera.target = spawn; // capsule center â‰ˆ chest height of the avatar
            camera.distance = 7.0F;

            // Fallback capsule (0.4 radius + 1.0 cylinder = 1.8 m tall), used
            // only when the model fails to load; otherwise rebuilt from the
            // model (capsuleFitFromRig â€” skeleton radius, silhouette height,
            // arms excluded).
            engine::CapsuleFit playerCapsule{0.4F, 1.0F};
            AvatarFit avatarFit;

            avatar = scene.createEntity("avatar");
            registry.emplace<engine::WorldTransform>(avatar);
            registry.emplace<engine::PlayerTag>(avatar);
            registry.emplace<LocomotionInput>(avatar);

            if (auto dragon = engine::Model::loadFromFile(
                    (assetsDir / "objects/dragon/ganfaul_m_aure.dae").generic_string());
                dragon) {
                dragon->loadAnimations((assetsDir / "objects/dragon/Idle.dae").generic_string());
                dragon->loadAnimations((assetsDir / "objects/dragon/Walking.dae").generic_string());
                dragon->loadAnimations((assetsDir / "objects/dragon/Walking Backwards.dae").generic_string());

                const engine::Aabb dragonAabb = engine::generateAabb(*dragon);
                // Fit the avatar to the player capsule: exactly 1.8 tall (the
                // capsule's total height). The FEET anchor is resolved every
                // frame from the current clip's animated lowest point (see
                // AvatarSystem) so the planted foot stays exactly on the
                // capsule bottom â€” no hover while idle, no sinking into the
                // floor mid-stride.
                avatarFit.scale = 1.8F / glm::max(2.0F * dragonAabb.halfExtents.y, 1e-3F);
                avatarFit.center = dragonAabb.center;
                avatarFit.bindBottomY = dragonAabb.center.y - dragonAabb.halfExtents.y;

                // Capsule from the SKELETON (Head/Hips/Foot bones in bind
                // pose â€” height and body radius, arms excluded), scaled to
                // world units. spawn stays the feet point (PlayerController).
                playerCapsule = engine::capsuleFitFromRig(*dragon, avatarFit.scale, 0.4F);

                const auto& material = dragon->materials().front();
                const std::array<engine::TextureHandle, 3> dragonTextures{
                    renderer.createTextureFromFile(
                        (std::filesystem::path{dragon->sourceDirectory()} / material.diffuse).string(), true),
                    renderer.createTextureFromFile(
                        (std::filesystem::path{dragon->sourceDirectory()} / material.normal).string()),
                    renderer.createTextureFromFile(
                        (std::filesystem::path{dragon->sourceDirectory()} / material.specular).string()),
                };
                const engine::MeshHandle dragonMesh = renderer.uploadMesh(dragon->meshes().front());

                // The Model is shared, not owned by the entity: Animator holds
                // a const Model& and both must keep stable addresses while the
                // pools move components around.
                auto model = std::make_shared<engine::Model>(std::move(*dragon));
                registry.emplace<engine::ModelHandle>(avatar, engine::ModelHandle{model});
                registry.emplace<engine::AnimatorC>(
                    avatar, engine::AnimatorC{std::make_unique<engine::Animator>(*model)});
                registry.emplace<engine::SkinnedMeshRenderer>(
                    avatar, engine::SkinnedMeshRenderer{dragonMesh, dragonTextures});

                engine::Animator& animator = *registry.get<engine::AnimatorC>(avatar).animator;
                animator.play(1); // clip 0 is the DAE's built-in stub

                // Animation switching is signal-driven: the loop pumps these
                // handlers (input.dispatchActions()) right after pollEvents(),
                // so a key edge cross-fades within the same frame, before
                // update() samples the pose. Locomotion hold flags live in the
                // LocomotionInput component (last pressed key wins; releasing
                // one of two held keys falls back to the other, releasing both
                // lands on idle); 1/2/3 switch clips manually.
                input.addActionOnPress(GLFW_KEY_W, [&registry, &avatar, &resolveLocomotionClip] {
                    if (auto* locomotion = registry.try_get<LocomotionInput>(avatar)) {
                        locomotion->walkHeld = true;
                    }
                    resolveLocomotionClip();
                });
                input.addActionOnRelease(GLFW_KEY_W, [&registry, &avatar, &resolveLocomotionClip] {
                    if (auto* locomotion = registry.try_get<LocomotionInput>(avatar)) {
                        locomotion->walkHeld = false;
                    }
                    resolveLocomotionClip();
                });
                input.addActionOnPress(GLFW_KEY_S, [&registry, &avatar, &resolveLocomotionClip] {
                    if (auto* locomotion = registry.try_get<LocomotionInput>(avatar)) {
                        locomotion->backHeld = true;
                    }
                    resolveLocomotionClip();
                });
                input.addActionOnRelease(GLFW_KEY_S, [&registry, &avatar, &resolveLocomotionClip] {
                    if (auto* locomotion = registry.try_get<LocomotionInput>(avatar)) {
                        locomotion->backHeld = false;
                    }
                    resolveLocomotionClip();
                });
                input.addActionOnPress(GLFW_KEY_1, [&crossFadeAvatarTo] { crossFadeAvatarTo(1); }); // Idle
                input.addActionOnPress(GLFW_KEY_2, [&crossFadeAvatarTo] { crossFadeAvatarTo(2); }); // Walking
                input.addActionOnPress(GLFW_KEY_3, [&crossFadeAvatarTo] { crossFadeAvatarTo(3); }); // Back-pedal

                // IK chains: shoulder -> elbow -> wrist of the right arm, and
                // both legs down to the ankles (the same bone names the
                // ragdoll's part table uses). Attached once, updated per frame,
                // reset when the ragdoll takes over.
                auto& armComponent = registry.emplace<AvatarArmReach>(avatar);
                armComponent.value.attach(animator);
                auto& feetComponent = registry.emplace<AvatarFootGrounding>(avatar);
                feetComponent.value.attach(animator, *model, avatarFit.scale, avatarFit.bindBottomY);

                // Measure the animated lowest point of every clip (CPU
                // skinning, same palette math as the GPU) for per-clip foot
                // anchoring.
                avatarFit.clipFeetY.reserve(animator.clipCount());
                for (size_t clip = 0; clip < animator.clipCount(); ++clip) {
                    avatarFit.clipFeetY.push_back(animator.clipLowestPoint(clip));
                }
                engine::Log::info("avatar foot anchor: bind bottom {:.3f}, idle {:.3f}, walk {:.3f}, back {:.3f}",
                    avatarFit.bindBottomY,
                    avatarFit.clipFeetY.size() > 1 ? avatarFit.clipFeetY[1] : avatarFit.bindBottomY,
                    avatarFit.clipFeetY.size() > 2 ? avatarFit.clipFeetY[2] : avatarFit.bindBottomY,
                    avatarFit.clipFeetY.size() > 3 ? avatarFit.clipFeetY[3] : avatarFit.bindBottomY);
            } else {
                engine::Log::error("dragon failed: {}", dragon.error().message);
            }

            registry.emplace<AvatarFit>(avatar, avatarFit);

            // The capsule follows the avatar's skeleton, so the model has to
            // load (or the fallback fit apply) before the player is created.
            registry.emplace<engine::PlayerControllerC>(avatar,
                engine::PlayerControllerC{std::make_unique<engine::PlayerController>(
                    *physics, spawn, playerCapsule)});

            const engine::MeshHandle boxMesh = renderer.uploadMesh(engine::makeBoxMesh({0.5F, 0.5F, 0.5F}));
            const engine::MeshHandle sphereMesh = renderer.uploadMesh(engine::makeSphereMesh(0.5F));
            const engine::MeshHandle cylinderMesh = renderer.uploadMesh(engine::makeCylinderMesh(0.5F, 1.0F));

            // Scene-wide handles the systems read (prop spawn, debug overlays).
            registry.ctx().get<game::RenderAssets>()
                = game::RenderAssets{boxMesh, sphereMesh, cylinderMesh};
        }
    }

    engine::FrameClock clock;
    int frameIndex = 0;

    while (!window.shouldClose()) {
        DebugSettings& settings = registry.ctx().get<DebugSettings>();
        const RenderAssets& assets = registry.ctx().get<RenderAssets>();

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
            settings.showUi = !settings.showUi;
        }

        clock.beginFrame();
        const float deltaSeconds = clock.deltaTime();

        // Physics-panel ragdoll toggle (deferred from the previous frame's UI
        // pass). Presence of engine::RagdollC is the mode switch; the hooks
        // installed at bootstrap seed or tear the doll down.
        game::updateRagdollToggle(scene, avatar);

        // Camera: editor-style controls â€” RMB drag orbits around the focus,
        // MMB drag pans the focus point in the view plane, wheel dollies.
        // Nothing responds to plain mouse movement, so reaching toward a
        // panel can no longer swing the scene (the old always-on mouse-look
        // did). WantCaptureMouse here lags one frame (read before ImGui's
        // NewFrame); that only matters while a drag is already held â€” moving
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

        if (physics != nullptr) {
            // While the ragdoll owns the avatar the capsule stays parked (its
            // action is removed; input must not queue movement).
            if (!registry.all_of<engine::RagdollC>(avatar)) {
                if (auto* playerComponent = registry.try_get<engine::PlayerControllerC>(avatar);
                    playerComponent != nullptr && playerComponent->controller != nullptr) {
                    playerComponent->controller->update(input, deltaSeconds, camera.forward(), camera.right());
                }
            }
            physics->step(deltaSeconds); // the ragdoll bodies keep simulating

            // Spawn keys (B/C/N) like the 2017 build: from the camera into the
            // scene. Each spawn is a real entity now â€” the body, the transform
            // and the visual are created and destroyed together.
            const glm::vec3 spawnPoint = camera.target + camera.forward() * 3.0F + glm::vec3{0.0F, 3.0F, 0.0F};
            const glm::vec3 spawnVelocity = camera.forward() * 8.0F + glm::vec3{0.0F, 4.0F, 0.0F};
            if (input.pressed(GLFW_KEY_B)) {
                game::spawnProp(scene, {engine::PhysicsBodyDesc::Shape::Box, spawnPoint,
                    {0.5F, 0.5F, 0.5F}, 1.0F, spawnVelocity});
            }
            if (input.pressed(GLFW_KEY_C)) {
                game::spawnProp(scene, {engine::PhysicsBodyDesc::Shape::Cylinder, spawnPoint,
                    {0.5F, 1.0F, 0.0F}, 1.0F, spawnVelocity});
            }
            if (input.pressed(GLFW_KEY_N)) {
                game::spawnProp(scene, {engine::PhysicsBodyDesc::Shape::Sphere, spawnPoint,
                    {0.5F, 0.0F, 0.0F}, 1.0F, spawnVelocity});
            }

            // Simulation -> presentation: every body writes its entity's world
            // matrix here, once per frame, before anything reads it.
            game::syncPropTransforms(scene);
        }

        // Camera follows the avatar: the ragdoll's hips while it owns the
        // pose, otherwise the capsule center.
        camera.target = game::avatarCameraTarget(scene, avatar);
        if (input.pressed(GLFW_KEY_F)) {
            camera.recenter(); // drop the pan offset, frame the target again
        }
        camera.update(deltaSeconds); // damp the rendered rig toward the desired state

        // Avatar transform for this frame: capsule bottom (or the frozen
        // ragdoll pose) plus the model-space fit and the camera yaw. Computed
        // BEFORE the animation update â€” the IK pass maps its target into node
        // space through exactly this matrix.
        game::updateAvatarWorldTransform(scene, avatar, camera.renderedYaw());

        // Ragdoll update, or clip sampling followed by the arm reach and the
        // foot plant.
        game::updateAvatarAnimation(scene, avatar, camera, input, deltaSeconds);

        const auto [framebufferWidth, framebufferHeight] = window.framebufferSize();
        renderer.resize(framebufferWidth, framebufferHeight);

        const engine::Environment environment{
            .view = camera.viewMatrix(),
            .projection = camera.projectionMatrix(
                static_cast<float>(framebufferWidth) / static_cast<float>(framebufferHeight)),
            .cameraPosition = camera.position(),
            .sunDirection = glm::normalize(glm::vec3{0.4F, -1.0F, 0.2F}),
        };
        const glm::mat4 lightView = glm::lookAt(
            camera.target - environment.sunDirection * 100.0F, camera.target, glm::vec3{0.0F, 1.0F, 0.0F});
        // Snap the projection to shadow texels to keep edges stable as the rig moves.
        glm::mat4 lightViewProjection
            = glm::ortho(-32.0F, 32.0F, -32.0F, 32.0F, 1.0F, 300.0F) * lightView;
        const glm::vec4 shadowOrigin = lightViewProjection * glm::vec4{0, 0, 0, 1};
        const glm::vec2 texelOrigin = glm::vec2{shadowOrigin} * 2048.0F;
        const glm::vec2 snap = (glm::round(texelOrigin) - texelOrigin) / 2048.0F;
        lightViewProjection[3][0] += snap.x;
        lightViewProjection[3][1] += snap.y;

        // Instances come from the scene: one entity per body carries the world
        // matrix syncPropTransforms() wrote this frame.
        const auto buildInstances = [&registry](engine::PhysicsBodyDesc::Shape shape) {
            std::vector<glm::mat4> matrices;
            const auto view = registry.view<const engine::RigidBody, const engine::WorldTransform>();
            for (const auto [entity, body, world] : view.each()) {
                if (body.shape == shape) {
                    matrices.push_back(world.matrix);
                }
            }
            return matrices;
        };

        if (rendererReady) {
            const auto* animatorComponent = registry.try_get<engine::AnimatorC>(avatar);
            const auto* skinned = registry.try_get<engine::SkinnedMeshRenderer>(avatar);
            const auto* avatarWorld = registry.try_get<engine::WorldTransform>(avatar);
            const auto* terrainRenderer = registry.try_get<engine::TerrainRenderer>(terrainEntity);

            overlays.clear();
            // Both passes consume the exact same animation/IK/ragdoll palette.
            engine::SkinnedDraw avatarDraw{};
            if (skinned != nullptr && static_cast<bool>(skinned->mesh) && avatarWorld != nullptr) {
                avatarDraw.mesh = skinned->mesh;
                avatarDraw.model = avatarWorld->matrix;
                avatarDraw.textures = skinned->textures;
                if (animatorComponent != nullptr && animatorComponent->animator != nullptr) {
                    const auto palette = animatorComponent->animator->bonePalette();
                    avatarDraw.bones.assign(palette.begin(), palette.end());
                }
            }
            renderer.beginFrame(environment);
            renderer.beginShadowPass(lightViewProjection);
            if (avatarDraw.mesh) {
                renderer.draw(avatarDraw);
            }
            if (terrainRenderer != nullptr) {
                renderer.draw(engine::TerrainDraw{terrainRenderer->mesh, terrainRenderer->textures});
            }
            drawInstanced(
                assets.boxMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Box), {0.6F, 0.4F, 0.3F});
            drawInstanced(
                assets.sphereMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Sphere), {0.3F, 0.5F, 0.7F});
            drawInstanced(
                assets.cylinderMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Cylinder), {0.4F, 0.6F, 0.4F});
            renderer.endShadowPass();

            renderer.beginMainPass();
            renderer.drawSky();
            if (terrainRenderer != nullptr) {
                renderer.draw(engine::TerrainDraw{terrainRenderer->mesh, terrainRenderer->textures});
            }
            if (avatarDraw.mesh) {
                renderer.draw(avatarDraw);
            }
            // DEBUG (sinking probe): the capsule center (green) and its bottom --
            // the feet anchor the avatar parks on (red) -- as x-ray markers
            // (depth test off, main pass only), visible through the avatar AND
            // the terrain, so burial depth is directly readable. NOTE:
            // drawInstanced/drawColliders take the instance matrix as the FULL
            // world transform (the model UBO is uploaded as identity on that
            // path), so the matrix must be built in world units: reusing the
            // avatar matrix directly carries its S(scale) (~0.01 -- the DAE is
            // centimeter-scaled) and shrinks the 0.5-radius sphere template
            // into an invisible millimeter dot at the feet anchor.
            if (const auto* playerComponent = registry.try_get<engine::PlayerControllerC>(avatar);
                playerComponent != nullptr && playerComponent->controller != nullptr) {
                const engine::PlayerController& player = *playerComponent->controller;
                const glm::vec3 capsuleCenter = player.position();
                const glm::vec3 capsuleBottom
                    = capsuleCenter - glm::vec3{0.0F, player.halfHeight(), 0.0F};
                const glm::mat4 centerMark
                    = glm::scale(glm::translate(glm::mat4{1.0F}, capsuleCenter), glm::vec3{0.1F});
                const glm::mat4 bottomMark
                    = glm::scale(glm::translate(glm::mat4{1.0F}, capsuleBottom), glm::vec3{0.1F});
                drawColliders(assets.sphereMesh, std::span{&centerMark, 1}, {0.2F, 0.9F, 0.3F}, 0.6F);
                drawColliders(assets.sphereMesh, std::span{&bottomMark, 1}, {1.0F, 0.25F, 0.15F}, 0.6F);

                // The capsule itself (blue x-ray): the cylinder part + two
                // hemisphere caps composed from the shared templates. The
                // cylinder template is radius 0.5 / FULL height 2.0, so
                // scale.y is half the wanted cylinder height; the sphere
                // template is radius 0.5, so the caps scale by 2*radius. Full
                // spheres parked at the cylinder part's ends cover exactly
                // the hemispheres (their inner halves hide inside the
                // cylinder volume), so the union is the exact btCapsuleShape
                // footprint â€” the bottom pole lands on the red marker above.
                // Dimensions come from player.fit() (the collider's true
                // size), never the spawn constants.
                const engine::CapsuleFit& fit = player.fit();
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
                drawColliders(
                    assets.cylinderMesh, std::span{&capsuleInstances[0], 1}, capsuleColor, 0.30F);
                drawColliders(
                    assets.sphereMesh, std::span{&capsuleInstances[1], 2}, capsuleColor, 0.30F);
            }
            drawInstanced(
                assets.boxMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Box), {0.6F, 0.4F, 0.3F});
            drawInstanced(
                assets.sphereMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Sphere), {0.3F, 0.5F, 0.7F});
            drawInstanced(
                assets.cylinderMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Cylinder), {0.4F, 0.6F, 0.4F});
            // IK targets remain ordinary depth-tested main-pass geometry.
            if (const auto* arm = registry.try_get<AvatarArmReach>(avatar)) {
                arm->value.drawDebug(renderer, assets.sphereMesh);
            }
            renderer.endMainPass();
            renderer.beginOverlayPass();
            // Collider debug overlays (main pass only; the shadow pass skips
            // them internally): x-ray solids over the props and the terrain
            // heightfield wireframe.
            if (settings.showPropColliders) {
                const glm::vec3 colliderColor{0.1F, 1.0F, 0.2F};
                drawColliders(
                    assets.boxMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Box), colliderColor, 0.30F);
                drawColliders(
                    assets.sphereMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Sphere), colliderColor, 0.30F);
                drawColliders(
                    assets.cylinderMesh, buildInstances(engine::PhysicsBodyDesc::Shape::Cylinder), colliderColor,
                    0.30F);
            }

            for (const auto& overlay : overlays) {
                renderer.draw(overlay);
            }
            if (settings.showTerrainCollider && terrainRenderer != nullptr) {
                renderer.draw(engine::WireframeDraw{terrainRenderer->mesh, {0.1F, 1.0F, 0.2F}, 0.35F});
            }
            renderer.endOverlayPass();
        }

        ui.beginFrame();

        if (settings.showUi) {
            panels::drawDockspace(ImGui::GetIO());
            panels::drawStatsWindow(clock, frameIndex, settings.showDemo);
            if (const auto* animatorComponent = registry.try_get<engine::AnimatorC>(avatar);
                animatorComponent != nullptr && animatorComponent->animator != nullptr) {
                panels::drawAnimationPanel(*animatorComponent->animator);
            }
            if (physics != nullptr) {
                panels::drawPhysicsPanel(scene,
                    camera.target + camera.forward() * 3.0F + glm::vec3{0.0F, 3.0F, 0.0F},
                    camera.forward() * 8.0F + glm::vec3{0.0F, 4.0F, 0.0F},
                    settings.ragdollToggleRequested, settings.ragdollSelfCollide,
                    registry.all_of<engine::RagdollC>(avatar), settings.showPropColliders,
                    settings.showTerrainCollider);
            }
            if (auto* arm = registry.try_get<AvatarArmReach>(avatar)) {
                arm->value.drawPanel();
            }
            if (settings.showDemo) {
                ImGui::ShowDemoWindow(&settings.showDemo);
            }
        }

        renderer.renderUi(ui);
        renderer.present(window);
        if (frameLimit && --frameLimit == 0) { window.requestClose(); }
        ++frameIndex;
    }

    // Detach the input action handlers before the state they capture lives on:
    // input outlives run() inside main(), the handlers capture `registry`.
    input.clearActions();

    engine::Log::info("clean exit after {} frames", frameIndex);
    return 0;
}
} // namespace game
