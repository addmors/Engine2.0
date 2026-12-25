#pragma once

#include <entt/entt.hpp>

#include <engine/physics/PhysicsWorld.hpp>

namespace engine {
class AssetStore;
class Scene;
} // namespace engine

namespace game {

// Instantiates a body, a shared primitive and its surface in the current scene.
entt::entity spawnProp(engine::Scene& scene, engine::AssetStore& assets, const engine::PhysicsBodyDesc& desc);

// Publishes body poses. Spawned props also scale their unit primitives to their collider.
void syncPropTransforms(engine::Scene& scene);

} // namespace game
