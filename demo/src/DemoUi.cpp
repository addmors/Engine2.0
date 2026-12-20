#include "engine/physics/Components.hpp"
#include "engine/animation/Components.hpp"
#include "DemoSession.hpp"
#include "UiPanels.hpp"
#include "components/AvatarComponents.hpp"
#include "systems/DebugSettings.hpp"
#include <engine/scene/Components.hpp>
#include <engine/ui/Ui.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <engine/renderers/Renderer.hpp>
#include <engine/platform/Window.hpp>
#include <algorithm>

namespace game {

void DemoSession::drawUi()
{
    DebugSettings& settings = registry.ctx().get<DebugSettings>();
    ui.beginFrame();

    if (settings.showUi) {
        constexpr auto barFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings;
        if (ImGui::BeginViewportSideBar("##DemoStatus", ImGui::GetMainViewport(), ImGuiDir_Down, 30.0F, barFlags)) {
            ImGui::Text("%.1f FPS   /   %.2f ms", clock.fps(), clock.smoothedDelta() * 1000.0F);
            ImGui::SameLine();
            ImGui::TextDisabled("   RMB Orbit   MMB Pan   Wheel Zoom   F Recenter   /   F1 Hide UI");
        }
        ImGui::End();
        panels::drawDockspace(ImGui::GetIO());
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0, 0});
        if (ImGui::Begin("Demo Viewport", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            const auto size = ImGui::GetContentRegionAvail();
            const auto scale = ImGui::GetIO().DisplayFramebufferScale;
            viewportWidth = std::clamp(static_cast<int>(size.x * scale.x), 1, 8192);
            viewportHeight = std::clamp(static_cast<int>(size.y * scale.y), 1, 8192);
            renderer.setViewportSize(viewportWidth, viewportHeight);
            if (renderer.viewportTexture()) {
                const bool flipped = renderer.viewportFlipped();
                ImGui::Image(static_cast<ImTextureID>(renderer.viewportTexture()), size,
                    flipped ? ImVec2{0, 1} : ImVec2{0, 0},
                    flipped ? ImVec2{1, 0} : ImVec2{1, 1});
                if (ImGui::IsItemHovered() && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
                    const auto& io = ImGui::GetIO();
                    if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) { camera.orbitDrag(io.MouseDelta.x, io.MouseDelta.y); }
                    if (ImGui::IsMouseDown(ImGuiMouseButton_Middle)) { camera.panDrag(io.MouseDelta.x, io.MouseDelta.y, camera.distance * 0.0015F); }
                    camera.zoomStep(io.MouseWheel);
                }
            }
        }
        ImGui::End();
        ImGui::PopStyleVar();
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
    } else {
        const auto [width, height] = window.framebufferSize();
        viewportWidth = std::max(width, 1);
        viewportHeight = std::max(height, 1);
        renderer.setViewportSize(viewportWidth, viewportHeight);
        ImGui::SetNextWindowPos(ImVec2{0, 0});
        ImGui::SetNextWindowSize(ImGui::GetMainViewport()->Size);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0, 0});
        ImGui::Begin("##DemoFullscreen", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoDocking);
        const bool flipped = renderer.viewportFlipped();
        ImGui::Image(static_cast<ImTextureID>(renderer.viewportTexture()), ImGui::GetContentRegionAvail(),
            flipped ? ImVec2{0, 1} : ImVec2{0, 0}, flipped ? ImVec2{1, 0} : ImVec2{1, 1});
        ImGui::End();
        ImGui::PopStyleVar();
    }

}

} // namespace game
