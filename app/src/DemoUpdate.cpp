#include "DemoSession.hpp"
#include "RenderAssets.hpp"
#include "systems/AvatarSystem.hpp"
#include "systems/DebugSettings.hpp"
#include "systems/PropSystem.hpp"
#include <engine/core/Input.hpp>
#include <engine/platform/Window.hpp>
#include <engine/physics/PlayerController.hpp>
#include <engine/scene/Components.hpp>
#include <imgui.h>
#include <cmath>

namespace game {

void DemoSession::update()
{
    DebugSettings& settings = registry.ctx().get<DebugSettings>();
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
        // The live capsule guides locomotion; death parks it.
        if (!settings.avatarDead) {
            game::updateAvatarGaitSpeed(scene, avatar);
            if (auto* playerComponent = registry.try_get<engine::PlayerControllerC>(avatar);
                playerComponent != nullptr && playerComponent->controller != nullptr) {
                playerComponent->controller->update(input, deltaSeconds, camera.forward(), camera.right());
            }
        }
        game::prepareRagdollMotors(scene, avatar, deltaSeconds, camera.forward(), camera.renderedYaw(),
            &camera, input.isDown(GLFW_KEY_E) && !ImGui::GetIO().WantCaptureKeyboard);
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

    // Physical pose readback, or animated hand reach for nonphysical avatars.
    game::updateAvatarAnimation(scene, avatar, camera, input, deltaSeconds);

}

} // namespace game
