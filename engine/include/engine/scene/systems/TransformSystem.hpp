#pragma once

#include <entt/entt.hpp>

#include <glm/glm.hpp>

namespace engine {

struct Hierarchy;

// Reparents `child` under `parent` (entt::null detaches it to a root). Both
// sides of the link live in the Hierarchy component: an intrusive sibling list
// on the parent plus parent/prev/next on the child, so no allocation happens
// and no container can invalidate anything.
void attachToParent(entt::registry& registry, entt::entity child, entt::entity parent);

// Unlinks `child` from its parent and neighbours. Safe to call from the
// on_destroy<Hierarchy> hook: it never writes to `child`'s own component, only
// to the surviving entities that point at it.
void detachFromParent(entt::registry& registry, entt::entity child, const Hierarchy& hierarchy);

// Recomputes WorldTransform for every hierarchy root and its subtree,
// parents first. Entities that carry WorldTransform but live outside the
// hierarchy (physics-driven props) are left untouched — their matrix comes
// straight from the simulation.
void updateWorldTransforms(entt::registry& registry);

} // namespace engine
