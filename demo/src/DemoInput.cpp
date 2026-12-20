#include "engine/animation/Components.hpp"
#include "DemoSession.hpp"
#include "components/AvatarComponents.hpp"
#include <engine/animation/Animator.hpp>
#include <engine/scene/Components.hpp>

namespace game {

void DemoSession::crossFadeAvatarTo(size_t clipIndex)
{
    if (auto* animatorComponent = registry.try_get<engine::AnimatorC>(avatar);
        animatorComponent != nullptr && animatorComponent->animator != nullptr) {
        animatorComponent->animator->crossFadeTo(clipIndex);
    }
}

void DemoSession::resolveLocomotionClip()
{
    const auto* locomotion = registry.try_get<LocomotionInput>(avatar);
    if (locomotion == nullptr) {
        return;
    }
    if (locomotion->walkHeld) {
        crossFadeAvatarTo(2); // Walking
    } else if (locomotion->backHeld) {
        crossFadeAvatarTo(3); // Walking Backwards
    } else {
        crossFadeAvatarTo(1); // Idle
    }
}

} // namespace game
