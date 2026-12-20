#pragma once

#include <vector>

#include <glm/glm.hpp>

#include "ArmReach.hpp"
#include <engine/animation/FootGrounding.hpp>

namespace engine {
class Scene;
}

namespace game {

// Everything the avatar needs that is not a general engine concept. ArmReach
// and FootGrounding are movable value types (no self-references), so they sit
// in components directly; the animator and the player controller are behind
// unique_ptr because they hold back-references and physics objects.

// Model -> capsule fit, plus the per-clip foot anchors measured at load time.
struct AvatarFit {
    float scale = 1.0F;                 // model units -> world (the DAE is ~100x)
    glm::vec3 center{0.0F};             // model-space center, for XZ centering
    float bindBottomY = 0.0F;           // bind-pose lowest point (fallback anchor)
    std::vector<float> clipFeetY;       // animated lowest point, per clip
};

// Locomotion state owned by the input action callbacks (W / S held).
struct LocomotionInput {
    bool walkHeld = false;
    bool backHeld = false;
};

struct AvatarArmReach {
    ArmReach value;
};

struct AvatarFootGrounding {
    engine::FootGrounding value;
};

// Avatar transform frozen at ragdoll activation: the doll seeded from it and
// must not spin with the camera orbit afterwards.
struct RagdollFrozenTransform {
    glm::mat4 matrix{1.0F};
};

} // namespace game
