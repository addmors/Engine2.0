#include "systems/PropSystem.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <engine/scene/Components.hpp>
#include <engine/scene/Scene.hpp>

#include "RenderAssets.hpp"
#include "ShapeVisuals.hpp"

namespace game {

entt::entity spawnProp(engine::Scene& scene, const engine::PhysicsBodyDesc& desc)
{
    engine::PhysicsWorld& physics = scene.ensurePhysics();
    btRigidBody* body = physics.spawnBody(desc);

    const RenderAssets& assets = scene.registry().ctx().get<RenderAssets>();

    const entt::entity entity = scene.createEntity("prop");
    entt::registry& registry = scene.registry();
    registry.emplace<engine::RigidBody>(entity, engine::RigidBody{body, desc.shape, desc.extents});
    registry.emplace<engine::WorldTransform>(entity);
    registry.emplace<engine::MeshRenderer>(entity,
        engine::MeshRenderer{assets.meshFor(desc.shape), RenderAssets::colorFor(desc.shape)});

    // Culling bounds in MODEL space: the template meshes are unit-sized, so a
    // body of extents E never reaches further than |E| from its center. The
    // world matrix carries the scale, so the radius itself is unit-free.
    const glm::vec3 halfExtents = desc.shape == engine::PhysicsBodyDesc::Shape::Cylinder
        ? glm::vec3{desc.extents.x, desc.extents.y, desc.extents.x}
        : desc.extents;
    registry.emplace<engine::BoundingSphere>(
        entity, engine::BoundingSphere{glm::vec3{0.0F}, glm::length(halfExtents)});
    registry.emplace<engine::PropTag>(entity);
    return entity;
}

void syncPropTransforms(engine::Scene& scene)
{
    auto& registry = scene.registry();
    auto view = registry.view<const engine::RigidBody, engine::WorldTransform>();
    for (const auto [entity, body, world] : view.each()) {
        if (body.body == nullptr) {
            continue;
        }
        btTransform transform;
        body.body->getMotionState()->getWorldTransform(transform);
        const btVector3 origin = transform.getOrigin();
        const btQuaternion rotation = transform.getRotation();
        world.matrix = glm::translate(glm::mat4{1.0F}, glm::vec3{origin.x(), origin.y(), origin.z()})
            * glm::mat4_cast(glm::quat{rotation.w(), rotation.x(), rotation.y(), rotation.z()})
            * shapeInstanceScale(body.shape, body.extents);
    }
}

} // namespace game
