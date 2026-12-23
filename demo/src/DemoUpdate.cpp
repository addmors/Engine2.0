#include "engine/physics/Components.hpp"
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
    DebugSettings& settings = m_registry.ctx().get<DebugSettings>();
    m_input.beginFrame();
    engine::Window::pollEvents();
    // Pump the queued key edges: the animation-switching callbacks fire
    // here, so a press cross-fades the avatar within this same frame,
    // before update() below samples the pose.
    m_input.dispatchActions();
    if (m_window.keyPressed(GLFW_KEY_ESCAPE)) {
        m_window.requestClose();
    }
    if (m_input.pressed(GLFW_KEY_F1)) {
        settings.showUi = !settings.showUi;
    }

    m_clock.beginFrame();
    const float deltaSeconds = m_clock.deltaTime();

    // Physics-panel ragdoll toggle (deferred from the previous frame's UI
    // pass). Presence of engine::RagdollC is the mode switch; the hooks
    // installed at bootstrap seed or tear the doll down.
    game::updateRagdollToggle(m_scene, m_avatar);

    // The workspace handles viewport input; fullscreen uses raw input.
    if (!settings.showUi) {
        const auto [mouseX, mouseY] = m_input.mouseDelta();
        if (m_input.mouseDown(GLFW_MOUSE_BUTTON_RIGHT)) {
            m_camera.orbitDrag(static_cast<float>(mouseX), static_cast<float>(mouseY));
        } else if (m_input.mouseDown(GLFW_MOUSE_BUTTON_MIDDLE)) {
            // Pan speed follows the zoom level: view-plane world units
            // covered by one screen pixel at the focus distance.
            const float framebufferHeight = static_cast<float>(m_window.framebufferSize().second);
            const float worldPerPixel = 2.0F * m_camera.m_distance
                * std::tan(glm::radians(m_camera.m_fov) * 0.5F) / glm::max(framebufferHeight, 1.0F);
            m_camera.panDrag(static_cast<float>(mouseX), static_cast<float>(mouseY), worldPerPixel);
        }
        const auto [scrollX, scrollY] = m_input.scrollDelta();
        m_camera.zoomStep(static_cast<float>(scrollY));
    }

    if (m_physics != nullptr) {
        // While the ragdoll owns the avatar the capsule stays parked (its
        // action is removed; input must not queue movement).
        if (!m_registry.all_of<engine::RagdollC>(m_avatar)) {
            if (auto* playerComponent = m_registry.try_get<engine::PlayerControllerC>(m_avatar);
                playerComponent != nullptr && playerComponent->controller != nullptr) {
                playerComponent->controller->update(m_input, deltaSeconds, m_camera.forward(), m_camera.right());
            }
        }
        m_physics->step(deltaSeconds); // the ragdoll bodies keep simulating

        // Spawn keys (B/C/N) like the 2017 build: from the camera into the
        // scene. Each spawn is a real entity now â€” the body, the transform
        // and the visual are created and destroyed together.
        const glm::vec3 spawnPoint = m_camera.m_target + m_camera.forward() * 3.0F + glm::vec3{0.0F, 3.0F, 0.0F};
        const glm::vec3 spawnVelocity = m_camera.forward() * 8.0F + glm::vec3{0.0F, 4.0F, 0.0F};
        if (m_input.pressed(GLFW_KEY_B)) {
            game::spawnProp(m_scene, {engine::PhysicsBodyDesc::Shape::Box, spawnPoint,
                {0.5F, 0.5F, 0.5F}, 1.0F, spawnVelocity});
        }
        if (m_input.pressed(GLFW_KEY_C)) {
            game::spawnProp(m_scene, {engine::PhysicsBodyDesc::Shape::Cylinder, spawnPoint,
                {0.5F, 1.0F, 0.0F}, 1.0F, spawnVelocity});
        }
        if (m_input.pressed(GLFW_KEY_N)) {
            game::spawnProp(m_scene, {engine::PhysicsBodyDesc::Shape::Sphere, spawnPoint,
                {0.5F, 0.0F, 0.0F}, 1.0F, spawnVelocity});
        }

        // Simulation -> presentation: every body writes its entity's world
        // matrix here, once per frame, before anything reads it.
        game::syncPropTransforms(m_scene);
    }

    // Camera follows the avatar: the ragdoll's hips while it owns the
    // pose, otherwise the capsule center.
    m_camera.m_target = game::avatarCameraTarget(m_scene, m_avatar);
    if (m_input.pressed(GLFW_KEY_F)) {
        m_camera.recenter(); // drop the pan offset, frame the target again
    }
    m_camera.update(deltaSeconds); // damp the rendered rig toward the desired state

    // Avatar transform for this frame: capsule bottom (or the frozen
    // ragdoll pose) plus the model-space fit and the camera yaw. Computed
    // BEFORE the animation update â€” the IK pass maps its target into node
    // space through exactly this matrix.
    game::updateAvatarWorldTransform(m_scene, m_avatar, m_camera.renderedYaw());

    // Ragdoll update, or clip sampling followed by the arm reach and the
    // foot plant.
    game::updateAvatarAnimation(m_scene, m_avatar, m_camera, m_input, deltaSeconds);

}

} // namespace game
