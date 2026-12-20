#pragma once
#include <string>
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include "engine/scene/Transform.hpp"

namespace engine {
// Optional human-readable tag (editor panels, logs). Not used for lookups.
struct Name {
    std::string value;
};

// Resolved world matrix. Physics-driven entities get it straight from Jolt;
// hierarchy nodes get it from TransformSystem.
struct WorldTransform {
    glm::mat4 matrix{1.0F};
};

// Intrusive child list — no per-node allocation, no vector invalidation.
// `entt::null` means "no such link".
struct Hierarchy {
    entt::entity parent{entt::null};
    entt::entity firstChild{entt::null};
    entt::entity prev{entt::null};
    entt::entity next{entt::null};
};

} // namespace engine
