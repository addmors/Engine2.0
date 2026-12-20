#pragma once

#include <imgui.h>
#include <glm/vec3.hpp>

#include <engine/core/Time.hpp>

namespace engine {
class Animator;
class Scene;
}

namespace game::panels {

// Fixed demo workspace using the editor visual language.
void initializeWorkspace();
void drawDockspace(const ImGuiIO& io);

void drawStatsWindow(const engine::FrameClock& clock, int frameIndex, bool& showDemo);

void drawAnimationPanel(engine::Animator& animator);

void drawPhysicsPanel(engine::Scene& scene, const glm::vec3& spawnPoint,
    const glm::vec3& spawnVelocity, bool& ragdollToggleRequested,
    bool& ragdollSelfCollide, bool ragdollActive, bool& showPropColliders, bool& showTerrainCollider);

} // namespace game::panels
