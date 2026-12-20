#include "DemoSession.hpp"
#include "UiPanels.hpp"
#include "components/AvatarComponents.hpp"
#include "systems/DebugSettings.hpp"
#include <engine/scene/Components.hpp>
#include <engine/ui/Ui.hpp>
#include <imgui.h>

namespace game {

void DemoSession::drawUi()
{
    DebugSettings& settings = registry.ctx().get<DebugSettings>();
    ui.beginFrame();

    if (settings.showUi) {
        panels::drawDockspace(ImGui::GetIO());
        panels::drawStatsWindow(clock, frameIndex, settings.showDemo);
        if (const auto* animatorComponent = registry.try_get<engine::AnimatorC>(avatar);
            animatorComponent != nullptr && animatorComponent->animator != nullptr) {
            auto* target = registry.try_get<RagdollAnimationTarget>(avatar);
            panels::drawAnimationPanel(target != nullptr && target->animator != nullptr
                ? *target->animator : *animatorComponent->animator);
        }
        if (physics != nullptr) {
            panels::drawPhysicsPanel(scene,
                camera.target + camera.forward() * 3.0F + glm::vec3{0.0F, 3.0F, 0.0F},
                camera.forward() * 8.0F + glm::vec3{0.0F, 4.0F, 0.0F},
                settings.ragdollToggleRequested, settings.ragdollSelfCollide,
                settings.avatarDead, settings.showPropColliders,
                settings.showTerrainCollider);
            if (ImGui::Begin("Active ragdoll")) {
                ImGui::Checkbox("Standing assistance", &settings.ragdollStandingAssist);
                ImGui::SliderFloat("Base frequency (Hz)", &settings.motorFrequency, 0.5F, 8.0F);
                ImGui::SliderFloat("Damping", &settings.motorDamping, 0.1F, 2.0F);
                ImGui::SliderFloat("Base torque (Nm)", &settings.motorTorque, 0.0F, 500.0F);
                ImGui::TextDisabled("Core/hips/shoulders x3; legs/elbows x2");
                ImGui::TextDisabled("Neck x1.5; wrists x1; neck/arm frequency x3");
                ImGui::SliderFloat("Push impulse (Ns)", &settings.ragdollPushImpulse, 0.0F, 150.0F);
                ImGui::BeginDisabled(!registry.all_of<engine::RagdollC>(avatar));
                if (ImGui::Button("Push torso")) {
                    settings.ragdollPushRequested = true;
                }
                ImGui::EndDisabled();
                ImGui::TextWrapped("Alive: physical animation and standing assistance. Kill / Respawn in Physics.");
                ImGui::TextWrapped("Assisted balance uses limited external pelvis force and upright torque. No recovery steps or get-up yet.");
            }
            ImGui::End();
        }
        if (auto* arm = registry.try_get<AvatarArmReach>(avatar)) {
            arm->value.drawPanel();
        }
        if (settings.showDemo) {
            ImGui::ShowDemoWindow(&settings.showDemo);
        }
    }

}

} // namespace game
