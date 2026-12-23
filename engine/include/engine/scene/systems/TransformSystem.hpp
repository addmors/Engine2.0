#pragma once

#include <entt/entt.hpp>

#include <glm/glm.hpp>

namespace engine {

struct Hierarchy;

// Composes local matrices from this entity through all ancestors to the root.
// Nodes without Transform contribute identity. Simulation-driven roots use WorldTransform.
[[nodiscard]] glm::mat4 worldMatrix(const entt::registry& registry, entt::entity entity);

// Reparents `child` under `parent` (entt::null detaches it to a root). Both
// sides of the link live in the Hierarchy component: an intrusive sibling list
// on the parent plus parent/prev/next on the child, so no allocation happens
// and no container can invalidate anything.
void attachToParent(entt::registry& registry, entt::entity child, entt::entity parent);

// Unlinks `child` from its parent and neighbours. Safe to call from the
// on_destroy<Hierarchy> hook: it never writes to `child`'s own component, only
// to the surviving entities that point at it.
void detachFromParent(entt::registry& registry, entt::entity child, const Hierarchy& hierarchy);

// Explicitly refreshes world snapshots for consumers that need stored matrices.
// Does not change local Transform components. Normal scene queries use worldMatrix.
void updateWorldTransforms(entt::registry& registry);
// Explicitly refreshes snapshots only for this entity and descendants.
void updateWorldTransformSubtree(entt::registry& registry, entt::entity entity);

} // namespace engine
