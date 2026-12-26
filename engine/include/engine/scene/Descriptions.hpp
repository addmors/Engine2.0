#pragma once
#include <engine/assets/AssetStore.hpp>
#include <engine/scene/Scene.hpp>
#include <map>
#include <variant>
#include <vector>

namespace engine {
struct SceneSurface;
struct PhysicsBodyDesc;
// Separate type domain: entity IDs cannot be assigned to asset properties.
struct EntityId {
    AssetId value;
    static EntityId generate() { return {AssetId::generate()}; }
    explicit operator bool() const { return bool(value); }
    auto operator<=>(const EntityId&) const = default;
};
using PropertyValue = std::variant<std::string, float, glm::vec3, AssetId>;
struct PropertySpec {
    std::string name;
    PropertyValue initial;
    std::string units;
};
struct ComponentSpec {
    std::string name;
    unsigned version = 1;
    std::vector<PropertySpec> fields;
};
struct ComponentDescription {
    std::string type;
    unsigned version = 1;
    std::map<std::string, PropertyValue> properties;
    bool operator==(const ComponentDescription&) const = default;
};
struct EntityDescription {
    EntityId id = EntityId::generate();
    EntityId parent;
    std::map<std::string, ComponentDescription> components;
    bool operator==(const EntityDescription&) const = default;
};
const std::vector<ComponentSpec>& componentSpecs();
AssetType assetPropertyType(const std::string& component);
SceneSurface resolveSceneSurface(const EntityDescription& description, AssetStore* assets);
ComponentDescription describe(const std::string& type);
PhysicsBodyDesc describeBody(const EntityDescription& description);
const PropertyValue& property(const ComponentDescription& component, const std::string& field);
// Strong exception guarantee: validates the whole candidate before replacement.
void setProperty(ComponentDescription& component, const std::string& field, PropertyValue value);
void validate(const ComponentDescription& component);
void validate(const std::vector<EntityDescription>& entities, const AssetRegistry* assets = nullptr);
// Adds one independent root; rolls back the entity and body on failure.
entt::entity instantiateRoot(Scene& scene, const EntityDescription& description, AssetStore* assets = nullptr);
// Creates an independent snapshot. Authoring descriptions and store are not owned.
std::unique_ptr<Scene> instantiate(const std::vector<EntityDescription>& entities, AssetStore* assets = nullptr);
// Accepts only local Transform edits, not a scene snapshot. Does not visit descendants.
// World matrices are composed on request. Returns false without changes
// for missing entities/structural edits.
// EntityId is immutable while attached to a registry; remove/re-add to change it.
bool updateSceneTransforms(Scene& scene, const std::vector<EntityDescription>& entities);
} // namespace engine
