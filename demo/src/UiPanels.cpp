// UiPanels.cpp -- the ImGui overlay windows (dockspace host, stats,
// animation and physics panels), extracted from main.cpp verbatim.
#include <imgui.h>

#include <engine/animation/Animator.hpp>
#include <engine/core/Time.hpp>
#include <engine/physics/PhysicsWorld.hpp>

#include "UiPanels.hpp"
#include "systems/PropSystem.hpp"

#include <engine/scene/Scene.hpp>

namespace game::panels {
// Full-viewport dockspace so panels can snap anywhere, like a real editor.
// The host window is transparent and the central dock node is pass-through,
// so the 3D scene stays visible and keeps receiving mouse clicks underneath.
void drawDockspace(const ImGuiIO& io)
{
    const ImGuiViewport* viewport = ImGui::GetMainViewport();

    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::SetNextWindowBgAlpha(0.0F); // scene renders underneath the host

    constexpr ImGuiWindowFlags windowFlags
        = ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar
        | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove
        | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus
        | ImGuiWindowFlags_NoBackground;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0F, 0.0F});
    ImGui::Begin("##DockSpaceHost", nullptr, windowFlags);
    ImGui::PopStyleVar(3);

    if ((io.ConfigFlags & ImGuiConfigFlags_DockingEnable) != 0) {
        constexpr ImGuiDockNodeFlags dockspaceFlags = ImGuiDockNodeFlags_PassthruCentralNode;
        const ImGuiID dockspaceId = ImGui::GetID("CandyDockspace");
        ImGui::DockSpace(dockspaceId, ImVec2{0.0F, 0.0F}, dockspaceFlags);
    }
    ImGui::End();
}

void drawStatsWindow(const engine::FrameClock& clock, int frameIndex, bool& showDemo)
{
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2{viewport->WorkPos.x + 12.0F, viewport->WorkPos.y + 12.0F},
        ImGuiCond_FirstUseEver, ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{270.0F, 130.0F}, ImGuiCond_FirstUseEver);
    ImGui::Begin("Candy");
    ImGui::Text("fps: %.1f (%.2f ms)", clock.fps(), 1000.0F * clock.smoothedDelta());
    ImGui::Text("frame: %d", frameIndex);
    ImGui::TextDisabled("F1: toggle UI");
    ImGui::TextDisabled("RMB orbit / MMB pan / wheel zoom / F recenter");
    ImGui::Checkbox("ImGui demo window", &showDemo);
    ImGui::End();
}

void drawAnimationPanel(engine::Animator& animator)
{
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2{viewport->WorkPos.x + viewport->WorkSize.x - 292.0F,
        viewport->WorkPos.y + 12.0F}, ImGuiCond_FirstUseEver, ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{280.0F, 176.0F}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Animation")) {
        ImGui::Text("clips: %d", static_cast<int>(animator.clipCount()));
        ImGui::Text("time: %.2f s (norm %.2f)", animator.currentTime(), animator.normalizedTime());

        int clip = static_cast<int>(animator.currentClip());
        if (ImGui::SliderInt("clip", &clip, 0, static_cast<int>(animator.clipCount()) - 1)) {
            animator.crossFadeTo(static_cast<size_t>(clip));
        }

        ImGui::Separator();
        ImGui::Text("bone palette: %d matrices", static_cast<int>(animator.bonePalette().size()));
    }
    ImGui::End();
}


void drawPhysicsPanel(engine::Scene& scene, const glm::vec3& spawnPoint,
    const glm::vec3& spawnVelocity, bool& ragdollToggleRequested,
    bool& ragdollSelfCollide, bool ragdollActive, bool& showPropColliders, bool& showTerrainCollider)
{
    const auto& physics = scene.ensurePhysics();
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2{viewport->WorkPos.x + 12.0F,
        viewport->WorkPos.y + viewport->WorkSize.y - 232.0F}, ImGuiCond_FirstUseEver,
        ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{300.0F, 220.0F}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Physics")) {
        ImGui::Text("dynamic bodies: %d", static_cast<int>(physics.bodyCount()));
        ImGui::TextDisabled("keys: B = box, C = cylinder, N = sphere");
        if (ImGui::Button("Spawn box")) {
            spawnProp(scene, {engine::PhysicsBodyDesc::Shape::Box, spawnPoint,
                {0.5F, 0.5F, 0.5F}, 1.0F, spawnVelocity});
        }
        ImGui::SameLine();
        if (ImGui::Button("Spawn cylinder")) {
            spawnProp(scene, {engine::PhysicsBodyDesc::Shape::Cylinder, spawnPoint,
                {0.5F, 1.0F, 0.0F}, 1.0F, spawnVelocity});
        }
        ImGui::SameLine();
        if (ImGui::Button("Spawn sphere")) {
            spawnProp(scene, {engine::PhysicsBodyDesc::Shape::Sphere, spawnPoint,
                {0.5F, 0.0F, 0.0F}, 1.0F, spawnVelocity});
        }

        ImGui::Separator();
        ImGui::Text("collider debug (green = where physics sees geometry):");
        ImGui::Checkbox("prop colliders (x-ray)", &showPropColliders);
        ImGui::Checkbox("terrain collider wireframe", &showTerrainCollider);

        ImGui::Separator();
        ImGui::Text("avatar ragdoll: %s", ragdollActive ? "active" : "off");
        if (ImGui::Button(ragdollActive ? "Restore animation" : "Make ragdoll")) {
            ragdollToggleRequested = true; // applied in the next frame's update section
        }
        ImGui::Checkbox("limb self-collision (on next activation)", &ragdollSelfCollide);
        ImGui::TextDisabled(ragdollSelfCollide
                ? "non-adjacent parts collide; joint-linked stay filtered"
                : "parts never collide with each other (smoothest)");
    }
    ImGui::End();
}
} // namespace game::panels
