#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include "engine/assets/Animator.hpp"
#include "engine/assets/Model.hpp"
#include "engine/physics/PhysicsWorld.hpp" // RigidBody carries PhysicsBodyDesc::Shape
#include "engine/physics/PlayerController.hpp"
#include "engine/physics/Ragdoll.hpp"
#include "engine/scene/Transform.hpp"
#include "engine/renderers/RenderTypes.hpp"

namespace engine {

// ---- Identity / scene graph ------------------------------------------------

// Optional human-readable tag (editor panels, logs). Not used for lookups.
struct Name {
    std::string value;
};

// Local transform of a hierarchy node. The existing Transform already caches
// its matrix behind a dirty flag; the transform system writes it there.
// Unused names in this file are spelled out for the docs: components are plain
// values, except the subsystem wrappers at the bottom.

// Resolved world matrix. Physics-driven entities get it straight from Bullet;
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

// Bounding sphere in MODEL space: the transform system / renderer scales it by
// the world matrix, so a node's own transform never has to touch it.
struct BoundingSphere {
    glm::vec3 center{0.0F};
    float radius{0.0F};
};

// ---- Rendering -------------------------------------------------------------

// Instanced, untextured solid drawn from a shared template mesh. Entities
// sharing `mesh` are batched into one draw call by the renderer.
struct MeshRenderer {
    MeshHandle mesh{};
    glm::vec3 color{1.0F};
    // Overlay pass (main pass only, depth test off, alpha blended) instead of
    // the lit pass — the collider x-ray visualization.
    bool overlay = false;
    float overlayAlpha = 1.0F;
};

// Skinned avatar: one skinned mesh + its three PBR maps.
struct SkinnedMeshRenderer {
    MeshHandle mesh{};
    std::array<TextureHandle, 3> textures{};
};

// Textured heightfield terrain.
struct TerrainRenderer {
    MeshHandle mesh{};
    std::array<TextureHandle, 5> textures{};
};

// ---- Assets / subsystems ---------------------------------------------------
// These wrap objects whose ADDRESS MUST BE STABLE (they hold back-references,
// Bullet objects by value or a const Model&). EnTT moves component values when
// a pool grows or sorts, so anything with such invariants lives behind a
// unique_ptr inside the component.

struct ModelHandle {
    std::shared_ptr<const Model> model;
};

struct AnimatorC {
    std::unique_ptr<Animator> animator;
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

// Body owned by PhysicsWorld; the component only borrows the pointer. On
// entity destruction the Scene hook calls PhysicsWorld::destroyBody().
// `extents` mirrors PhysicsBodyDesc terms (sphere: x = radius; box: half
// extents; cylinder: x = radius, y = half height) — the renderer scales its
// unit templates from it, and it is read back from the collider at spawn so
// the visual can never drift from the physics.
struct RigidBody {
    btRigidBody* body = nullptr;
    PhysicsBodyDesc::Shape shape = PhysicsBodyDesc::Shape::Sphere;
    glm::vec3 extents{0.0F};
};

// ---- Tags ------------------------------------------------------------------

struct PlayerTag {};
struct PropTag {};

} // namespace engine
