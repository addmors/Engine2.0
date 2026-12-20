#pragma once

#include <imgui.h>
#include <glm/vec3.hpp>

#include <engine/core/Time.hpp>

namespace engine {
class Animator;
class Scene;
}

namespace game::panels {

// Full-viewport dockspace so panels can snap anywhere, like a real editor.
// The host window is transparent and the central dock node is pass-through,
// so the 3D scene stays visible and keeps receiving mouse clicks underneath.
void drawDockspace(const ImGuiIO& io);

void drawStatsWindow(const engine::FrameClock& clock, int frameIndex, bool& showDemo);

void drawAnimationPanel(engine::Animator& animator);

void drawPhysicsPanel(engine::Scene& scene, const glm::vec3& spawnPoint,
    const glm::vec3& spawnVelocity, bool& ragdollToggleRequested,
    bool& ragdollSelfCollide, bool ragdollActive, bool& showPropColliders, bool& showTerrainCollider);

} // namespace game::panels
