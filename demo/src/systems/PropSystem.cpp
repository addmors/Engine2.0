#include "engine/renderers/Components.hpp"
#include "engine/physics/Components.hpp"
#include "components/GameplayTags.hpp"
#include "systems/PropSystem.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <engine/scene/Components.hpp>
#include <engine/scene/Scene.hpp>
#include <engine/scene/Descriptions.hpp>

#include "RenderAssets.hpp"
#include "ShapeVisuals.hpp"

namespace game {

entt::entity spawnProp(engine::Scene& scene, const engine::PhysicsBodyDesc& desc)
{
    engine::EntityDescription description;
    for (const char* type : {"Name", "Transform", "Collider", "Rigidbody"}) {
        description.components.emplace(type, engine::describe(type));
    }
    engine::setProperty(description.components.at("Name"), "value", std::string{"prop"});
    engine::setProperty(description.components.at("Transform"), "position", desc.position);
    const auto shape = desc.shape == engine::PhysicsBodyDesc::Shape::Box ? "box"
        : desc.shape == engine::PhysicsBodyDesc::Shape::Sphere ? "sphere" : "cylinder";
    engine::setProperty(description.components.at("Collider"), "shape", std::string{shape});
    engine::setProperty(description.components.at("Collider"), "extents", desc.extents);
    engine::setProperty(description.components.at("Rigidbody"), "mass", desc.mass);
    engine::setProperty(description.components.at("Rigidbody"), "velocity", desc.initialVelocity);
    const entt::entity entity = engine::instantiateRoot(scene, description);
    entt::registry& registry = scene.registry();
    const RenderAssets& assets = registry.ctx().get<RenderAssets>();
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
    registry.emplace<game::PropTag>(entity);
    return entity;
}

void syncPropTransforms(engine::Scene& scene)
{
    auto& registry = scene.registry();
    auto view = registry.view<const engine::RigidBody, engine::WorldTransform>();
    for (const auto [entity, body, world] : view.each()) {
        if (body.body.IsInvalid() || scene.physics() == nullptr) {
            continue;
        }
        const auto& interface = scene.physics()->world()->GetBodyInterface();
        JPH::RVec3 position;
        JPH::Quat rotation;
        interface.GetPositionAndRotation(body.body, position, rotation);
        world.matrix = glm::translate(glm::mat4{1.0F}, engine::physicsToGlm(position))
            * glm::mat4_cast(engine::physicsToGlm(rotation))
            * shapeInstanceScale(body.shape, body.extents);
    }
}

} // namespace game
