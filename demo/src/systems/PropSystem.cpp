#include "engine/physics/Components.hpp"
#include "systems/PropSystem.hpp"

#include <engine/scene/Scene.hpp>
#include <engine/scene/Descriptions.hpp>

#include "RenderAssets.hpp"

namespace game {

entt::entity spawnProp(engine::Scene& scene, engine::AssetStore& assets, const engine::PhysicsBodyDesc& desc)
{
    engine::EntityDescription description;
    for (const char* type : {"Name", "Transform", "Collider", "Rigidbody", "Primitive", "Material"}) {
        description.components.emplace(type, engine::describe(type));
    }
    engine::setProperty(description.components.at("Name"), "value", std::string{"prop"});
    engine::setProperty(description.components.at("Transform"), "position", desc.position);
    const auto shape = desc.shape == engine::PhysicsBodyDesc::Shape::Box ? "box"
        : desc.shape == engine::PhysicsBodyDesc::Shape::Sphere ? "sphere" : "cylinder";
    auto& collider = description.components.at("Collider");
    engine::setProperty(collider, "shape", std::string{shape});
    engine::setProperty(collider, "extents", desc.extents);
    engine::setProperty(collider, "layer", static_cast<float>(desc.layer));
    engine::setProperty(collider, "mask", static_cast<float>(desc.mask));
    engine::setProperty(collider, "trigger", desc.trigger ? 1.0F : 0.0F);
    engine::setProperty(description.components.at("Rigidbody"), "mass", desc.mass);
    engine::setProperty(description.components.at("Rigidbody"), "velocity", desc.initialVelocity);
    engine::setProperty(description.components.at("Primitive"), "shape", std::string{shape});
    engine::setProperty(description.components.at("Material"), "color", RenderAssets::colorFor(desc.shape));
    engine::setProperty(description.components.at("Material"), "roughness", 0.6F);
    return engine::instantiateRoot(scene, description, &assets);
}

} // namespace game
