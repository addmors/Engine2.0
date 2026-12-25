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
#include <engine/renderers/SceneRenderer.hpp>
#include <engine/platform/Window.hpp>
#include <algorithm>

namespace game {

void DemoSession::drawUi()
{
    DebugSettings& settings = m_registry.ctx().get<DebugSettings>();
    m_ui.beginFrame();

    if (settings.showUi) {
        constexpr auto barFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings;
        if (ImGui::BeginViewportSideBar("##DemoStatus", ImGui::GetMainViewport(), ImGuiDir_Down, 30.0F, barFlags)) {
            ImGui::Text("%.1f FPS   /   %.2f ms", m_clock.fps(), m_clock.smoothedDelta() * 1000.0F);
            ImGui::SameLine();
            ImGui::TextDisabled("%s", settings.useSceneCamera
                ? "   Scene camera preview   /   F1 Return to avatar and hide UI"
                : "   RMB Orbit   MMB Pan   Wheel Zoom   F Recenter   /   F1 Hide UI");
        }
        ImGui::End();
        panels::drawDockspace(ImGui::GetIO(), m_hasSceneCamera ? &settings.useSceneCamera : nullptr);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0, 0});
        if (ImGui::Begin("Demo Viewport", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            const auto size = ImGui::GetContentRegionAvail();
            const auto scale = ImGui::GetIO().DisplayFramebufferScale;
            m_viewportWidth = std::clamp(static_cast<int>(size.x * scale.x), 1, 8192);
            m_viewportHeight = std::clamp(static_cast<int>(size.y * scale.y), 1, 8192);
            m_renderer.setViewportSize(m_viewportWidth, m_viewportHeight);
            if (m_renderer.viewportTexture()) {
                const bool flipped = m_renderer.viewportFlipped();
                ImGui::Image(static_cast<ImTextureID>(m_renderer.viewportTexture()), size,
                    flipped ? ImVec2{0, 1} : ImVec2{0, 0},
                    flipped ? ImVec2{1, 0} : ImVec2{1, 1});
                if (!settings.useSceneCamera && ImGui::IsItemHovered() && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
                    const auto& io = ImGui::GetIO();
                    if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) { m_camera.orbitDrag(io.MouseDelta.x, io.MouseDelta.y); }
                    if (ImGui::IsMouseDown(ImGuiMouseButton_Middle)) { m_camera.panDrag(io.MouseDelta.x, io.MouseDelta.y, m_camera.m_distance * 0.0015F); }
                    m_camera.zoomStep(io.MouseWheel);
                }
            }
        }
        ImGui::End();
        ImGui::PopStyleVar();
        panels::drawStatsWindow(m_clock, m_frameIndex, settings.showDemo);
        if (const auto* animatorComponent = m_registry.try_get<engine::AnimatorC>(m_avatar);
            animatorComponent != nullptr && animatorComponent->animator != nullptr) {
            panels::drawAnimationPanel(*animatorComponent->animator);
        }
        if (m_physics != nullptr) {
            panels::drawPhysicsPanel(m_scene, m_assetStore,
                m_camera.m_target + m_camera.forward() * 3.0F + glm::vec3{0.0F, 3.0F, 0.0F},
                m_camera.forward() * 8.0F + glm::vec3{0.0F, 4.0F, 0.0F},
                settings.ragdollToggleRequested, settings.ragdollSelfCollide,
                m_registry.all_of<engine::RagdollC>(m_avatar), settings.showPropColliders,
                settings.showTerrainCollider);
        }
        if (auto* arm = m_registry.try_get<AvatarArmReach>(m_avatar)) {
            arm->value.drawPanel();
        }
        if (settings.showDemo) {
            ImGui::ShowDemoWindow(&settings.showDemo);
        }
    } else {
        const auto [width, height] = m_window.framebufferSize();
        m_viewportWidth = std::max(width, 1);
        m_viewportHeight = std::max(height, 1);
        m_renderer.setViewportSize(m_viewportWidth, m_viewportHeight);
        ImGui::SetNextWindowPos(ImVec2{0, 0});
        ImGui::SetNextWindowSize(ImGui::GetMainViewport()->Size);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0, 0});
        ImGui::Begin("##DemoFullscreen", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoDocking);
        const bool flipped = m_renderer.viewportFlipped();
        ImGui::Image(static_cast<ImTextureID>(m_renderer.viewportTexture()), ImGui::GetContentRegionAvail(),
            flipped ? ImVec2{0, 1} : ImVec2{0, 0}, flipped ? ImVec2{1, 0} : ImVec2{1, 1});
        ImGui::End();
        ImGui::PopStyleVar();
    }

}

} // namespace game
