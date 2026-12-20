#pragma once
#include "engine/physics/PhysicsWorld.hpp"
#include "engine/physics/PlayerController.hpp"
#include "engine/physics/Ragdoll.hpp"
#include <memory>

namespace engine {
// Per-instance ownership; the heightfield resource remains in AssetStore.
struct TerrainCollider {
    JPH::BodyID body;
};

struct PlayerControllerC {
    std::unique_ptr<PlayerController> controller;
};

// Presence on the avatar entity means "the ragdoll owns the pose". Toggling
// ragdoll is emplace/remove; the side effects live in the Scene hooks.
struct RagdollC {
    std::unique_ptr<Ragdoll> ragdoll;
};

// ---- Physics ---------------------------------------------------------------

// Body owned by PhysicsWorld; the component only holds its Jolt ID. On
// entity destruction the Scene hook calls PhysicsWorld::destroyBody().
// `extents` mirrors PhysicsBodyDesc terms (sphere: x = radius; box: half
// extents; cylinder: x = radius, y = half height) — the renderer scales its
// unit templates from it, and it is read back from the collider at spawn so
// the visual can never drift from the physics.
struct RigidBody {
    JPH::BodyID body;
    PhysicsBodyDesc::Shape shape = PhysicsBodyDesc::Shape::Sphere;
    glm::vec3 extents{0.0F};
};

} // namespace engine
