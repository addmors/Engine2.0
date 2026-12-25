// Demo workspace and simulation controls.
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <filesystem>

#include <engine/animation/Animator.hpp>
#include <engine/core/Time.hpp>
#include <engine/physics/PhysicsWorld.hpp>

#include "UiPanels.hpp"
#include "systems/PropSystem.hpp"

#include <engine/scene/Scene.hpp>

namespace game::panels {
namespace {
constexpr ImGuiDockNodeFlags workspaceFlags = ImGuiDockNodeFlags_NoUndocking
    | ImGuiDockNodeFlags_NoDockingSplit;
constexpr ImVec4 accent{0.98F, 0.48F, 0.38F, 1};
constexpr ImVec4 mint{0.47F, 0.84F, 0.71F, 1};
}

void initializeWorkspace() {
    auto& style = ImGui::GetStyle();
    style.WindowPadding = {16, 14};
    style.FramePadding = {10, 7};
    style.ItemSpacing = {10, 9};
    style.ItemInnerSpacing = {8, 6};
    style.CellPadding = {8, 7};
    style.IndentSpacing = 18;
    style.ScrollbarSize = 11;
    style.WindowRounding = 7;
    style.ChildRounding = 5;
    style.FrameRounding = 5;
    style.PopupRounding = 7;
    style.ScrollbarRounding = 8;
    style.GrabRounding = 4;
    style.TabRounding = 4;
    style.WindowBorderSize = 1;
    style.FrameBorderSize = 0;
    style.PopupBorderSize = 1;
    style.DockingSeparatorSize = 5;
    auto* colors = style.Colors;
    colors[ImGuiCol_Text] = {0.87F, 0.89F, 0.92F, 1};
    colors[ImGuiCol_TextDisabled] = {0.49F, 0.54F, 0.61F, 1};
    colors[ImGuiCol_WindowBg] = {0.075F, 0.087F, 0.105F, 1};
    colors[ImGuiCol_ChildBg] = {0.065F, 0.076F, 0.093F, 1};
    colors[ImGuiCol_PopupBg] = {0.10F, 0.12F, 0.145F, 0.99F};
    colors[ImGuiCol_Border] = {0.17F, 0.20F, 0.24F, 1};
    colors[ImGuiCol_BorderShadow] = {0, 0, 0, 0};
    colors[ImGuiCol_FrameBg] = {0.12F, 0.145F, 0.175F, 1};
    colors[ImGuiCol_FrameBgHovered] = {0.18F, 0.22F, 0.26F, 1};
    colors[ImGuiCol_FrameBgActive] = {0.22F, 0.27F, 0.31F, 1};
    colors[ImGuiCol_TitleBg] = colors[ImGuiCol_WindowBg];
    colors[ImGuiCol_TitleBgActive] = {0.12F, 0.145F, 0.175F, 1};
    colors[ImGuiCol_TitleBgCollapsed] = colors[ImGuiCol_WindowBg];
    colors[ImGuiCol_MenuBarBg] = {0.055F, 0.065F, 0.08F, 1};
    colors[ImGuiCol_ScrollbarBg] = {0, 0, 0, 0};
    colors[ImGuiCol_ScrollbarGrab] = {0.24F, 0.28F, 0.33F, 1};
    colors[ImGuiCol_ScrollbarGrabHovered] = {0.35F, 0.40F, 0.46F, 1};
    colors[ImGuiCol_ScrollbarGrabActive] = mint;
    colors[ImGuiCol_CheckMark] = mint;
    colors[ImGuiCol_SliderGrab] = mint;
    colors[ImGuiCol_SliderGrabActive] = accent;
    colors[ImGuiCol_Button] = {0.15F, 0.18F, 0.22F, 1};
    colors[ImGuiCol_ButtonHovered] = {0.23F, 0.29F, 0.33F, 1};
    colors[ImGuiCol_ButtonActive] = {0.28F, 0.35F, 0.39F, 1};
    colors[ImGuiCol_Header] = {0.14F, 0.18F, 0.21F, 1};
    colors[ImGuiCol_HeaderHovered] = {0.20F, 0.26F, 0.29F, 1};
    colors[ImGuiCol_HeaderActive] = {0.22F, 0.33F, 0.31F, 1};
    colors[ImGuiCol_Separator] = {0.17F, 0.20F, 0.24F, 1};
    colors[ImGuiCol_SeparatorHovered] = mint;
    colors[ImGuiCol_SeparatorActive] = accent;
    colors[ImGuiCol_ResizeGrip] = {0.47F, 0.84F, 0.71F, 0.15F};
    colors[ImGuiCol_ResizeGripHovered] = mint;
    colors[ImGuiCol_ResizeGripActive] = accent;
    colors[ImGuiCol_Tab] = {0.09F, 0.11F, 0.135F, 1};
    colors[ImGuiCol_TabHovered] = {0.22F, 0.28F, 0.31F, 1};
    colors[ImGuiCol_TabSelected] = {0.17F, 0.22F, 0.25F, 1};
    colors[ImGuiCol_TabSelectedOverline] = mint;
    colors[ImGuiCol_TabDimmed] = colors[ImGuiCol_Tab];
    colors[ImGuiCol_TabDimmedSelected] = {0.12F, 0.15F, 0.18F, 1};
    colors[ImGuiCol_TabDimmedSelectedOverline] = {0.32F, 0.45F, 0.43F, 1};
    colors[ImGuiCol_DockingPreview] = {0.47F, 0.84F, 0.71F, 0.35F};
    colors[ImGuiCol_DockingEmptyBg] = colors[ImGuiCol_MenuBarBg];
    colors[ImGuiCol_TextSelectedBg] = {0.47F, 0.84F, 0.71F, 0.25F};
    colors[ImGuiCol_TableBorderLight] = {0.15F, 0.18F, 0.21F, 1};
    colors[ImGuiCol_TableRowBgAlt] = {1, 1, 1, 0.025F};

    // Use the Windows UI typeface when available; keep ImGui's bundled fallback.
    const std::filesystem::path font = "C:/Windows/Fonts/segoeui.ttf";
    if (std::filesystem::is_regular_file(font)) {
        ImGui::GetIO().FontDefault = ImGui::GetIO().Fonts->AddFontFromFileTTF(font.string().c_str(), 17.0F);
    } else {
        ImFontConfig config;
        config.SizePixels = 17.0F;
        ImGui::GetIO().FontDefault = ImGui::GetIO().Fonts->AddFontDefault(&config);
    }
}

void drawDockspace(const ImGuiIO& io, bool* sceneCameraPreview)
{
    bool reset = false;
    if (ImGui::BeginMainMenuBar()) {
        ImGui::TextColored(mint, "CANDY");
        ImGui::SameLine();
        ImGui::TextDisabled("/ DEMO");
        if (ImGui::BeginMenu("View")) {
            reset = ImGui::MenuItem("Reset workspace");
            if (sceneCameraPreview) {
                ImGui::MenuItem("Scene camera preview", nullptr, sceneCameraPreview);
            }
            ImGui::TextDisabled("F1  Hide interface");
            ImGui::EndMenu();
        }
        ImGui::EndMainMenuBar();
    }
    const auto* viewport = ImGui::GetMainViewport();
    const auto dock = ImGui::GetID("CandyDemoWorkspace");
    if (reset || !ImGui::DockBuilderGetNode(dock)) {
        ImGui::DockBuilderRemoveNode(dock);
        ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace | workspaceFlags);
        ImGui::DockBuilderSetNodeSize(dock, viewport->WorkSize);
        auto center = dock;
        const float ratio = std::clamp(380.0F / viewport->WorkSize.x, 0.25F, 0.45F);
        const auto right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, ratio, nullptr, &center);
        ImGui::DockBuilderDockWindow("Demo Viewport", center);
        ImGui::DockBuilderDockWindow("Physics", right);
        ImGui::DockBuilderDockWindow("Animation", right);
        ImGui::DockBuilderDockWindow("IK reach", right);
        ImGui::DockBuilderDockWindow("Session", right);
        ImGui::DockBuilderFinish(dock);
    }
    if ((io.ConfigFlags & ImGuiConfigFlags_DockingEnable) != 0) {
        ImGui::DockSpaceOverViewport(dock, viewport, workspaceFlags);
    }
}

void drawStatsWindow(const engine::FrameClock& clock, int frameIndex, bool& showDemo)
{
    ImGui::Begin("Session");
    ImGui::Text("fps: %.1f (%.2f ms)", clock.fps(), 1000.0F * clock.smoothedDelta());
    ImGui::Text("frame: %d", frameIndex);
    ImGui::TextDisabled("F1: toggle UI");
    ImGui::TextWrapped("RMB orbit / MMB pan / wheel zoom / F recenter");
    ImGui::SeparatorText("Player");
    ImGui::TextWrapped("W/S move, Space jump, E reach. B/C/N spawn physics props.");
    ImGui::Checkbox("ImGui demo window", &showDemo);
    ImGui::End();
}

void drawAnimationPanel(engine::Animator& animator)
{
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


void drawPhysicsPanel(engine::Scene& scene, engine::AssetStore& assets, const glm::vec3& spawnPoint,
    const glm::vec3& spawnVelocity, bool& ragdollToggleRequested,
    bool& ragdollSelfCollide, bool ragdollActive, bool& showPropColliders, bool& showTerrainCollider)
{
    const auto& physics = scene.ensurePhysics();
    if (ImGui::Begin("Physics")) {
        ImGui::Text("dynamic bodies: %d", static_cast<int>(physics.bodyCount()));
        ImGui::TextDisabled("keys: B = box, C = cylinder, N = sphere");
        if (ImGui::Button("Spawn box")) {
            spawnProp(scene, assets, {engine::PhysicsBodyDesc::Shape::Box, spawnPoint,
                {0.5F, 0.5F, 0.5F}, 1.0F, spawnVelocity});
        }
        if (ImGui::Button("Spawn cylinder")) {
            spawnProp(scene, assets, {engine::PhysicsBodyDesc::Shape::Cylinder, spawnPoint,
                {0.5F, 1.0F, 0.0F}, 1.0F, spawnVelocity});
        }
        if (ImGui::Button("Spawn sphere")) {
            spawnProp(scene, assets, {engine::PhysicsBodyDesc::Shape::Sphere, spawnPoint,
                {0.5F, 0.0F, 0.0F}, 1.0F, spawnVelocity});
        }

        ImGui::Separator();
        ImGui::TextWrapped("Collider debug: green shows the physics geometry.");
        ImGui::Checkbox("prop colliders (x-ray)", &showPropColliders);
        ImGui::Checkbox("terrain collider wireframe", &showTerrainCollider);

        ImGui::Separator();
        ImGui::Text("avatar ragdoll: %s", ragdollActive ? "active" : "off");
        if (ImGui::Button(ragdollActive ? "Restore animation" : "Make ragdoll")) {
            ragdollToggleRequested = true; // applied in the next frame's update section
        }
        ImGui::Checkbox("limb self-collision (on next activation)", &ragdollSelfCollide);
        ImGui::TextWrapped(ragdollSelfCollide
                ? "non-adjacent parts collide; joint-linked stay filtered"
                : "parts never collide with each other (smoothest)");
    }
    ImGui::End();
}
} // namespace game::panels
