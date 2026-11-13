#pragma once

#include <imgui.h>

#include <engine/core/Time.hpp>

namespace engine {
class Animator;
class PhysicsWorld;
}

namespace game::panels {

// Full-viewport dockspace so panels can snap anywhere, like a real editor.
// The host window is transparent and the central dock node is pass-through,
// so the 3D scene stays visible and keeps receiving mouse clicks underneath.
void drawDockspace(const ImGuiIO& io);

void drawStatsWindow(const engine::FrameClock& clock, int frameIndex, bool& showDemo);

void drawAnimationPanel(engine::Animator& animator);

void drawPhysicsPanel(engine::PhysicsWorld& physics, bool& ragdollToggleRequested,
    bool& ragdollSelfCollide, bool ragdollActive, bool& showPropColliders, bool& showTerrainCollider);

} // namespace game::panels
