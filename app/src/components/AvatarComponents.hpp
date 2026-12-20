#pragma once

#include <vector>
#include <memory>
#include <engine/assets/Animator.hpp>

#include <glm/glm.hpp>

#include "ArmReach.hpp"

namespace engine {
class Scene;
}

namespace game {

// Everything the avatar needs that is not a general engine concept. ArmReach
// is a movable value type (no self-references), so it sits in a component
// directly; the animator and the player controller are behind
// unique_ptr because they hold back-references and physics objects.

// Model -> capsule fit, plus the per-clip foot anchors measured at load time.
struct AvatarFit {
    float scale = 1.0F;                 // model units -> world (the DAE is ~100x)
    glm::vec3 center{0.0F};             // model-space center, for XZ centering
    float bindBottomY = 0.0F;           // bind-pose lowest point (fallback anchor)
    std::vector<float> clipFeetY;       // animated lowest point, per clip
    std::vector<float> clipGroundSpeed; // measured stance travel speed, m/s
};

// Locomotion state owned by the input action callbacks (W / S held).
struct LocomotionInput {
    bool walkHeld = false;
    bool backHeld = false;
};

struct AvatarArmReach {
    ArmReach value;
};

// Avatar transform frozen at ragdoll activation: the doll seeded from it and
// must not spin with the camera orbit afterwards.
struct RagdollFrozenTransform {
    glm::mat4 matrix{1.0F};
    float facingYaw = 0.0F;
};

// Independent clip clock: the rendered animator is overwritten by physics.
struct RagdollAnimationTarget {
    std::unique_ptr<engine::Animator> animator;
};

} // namespace game
