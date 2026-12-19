#pragma once

#include <entt/entt.hpp>

#include <engine/physics/PhysicsWorld.hpp>

namespace engine {
class Scene;
} // namespace engine

namespace game {

// Spawns a simulated prop as a real entity: a physics body owned by the
// scene's PhysicsWorld, plus the transform, bounds and instanced visual that
// make it renderable. The mesh handle comes from the RenderAssets singleton,
// so callers pass only the physics description.
entt::entity spawnProp(engine::Scene& scene, const engine::PhysicsBodyDesc& desc);

// Copies every simulated body transform into its entity's WorldTransform
// (world matrix = body pose * the template scale derived from the collider
// extents). Bounds follow the body so frustum culling stays honest.
void syncPropTransforms(engine::Scene& scene);

} // namespace game
