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

} // namespace game
