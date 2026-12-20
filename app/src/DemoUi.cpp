#include "engine/physics/Components.hpp"
#include "engine/animation/Components.hpp"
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
    }

}

} // namespace game
