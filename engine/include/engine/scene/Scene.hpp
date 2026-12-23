#pragma once

#include <entt/entt.hpp>

#include <optional>
#include <string>
#include <map>

#include "engine/physics/PhysicsWorld.hpp"
#include "engine/scene/Components.hpp"

namespace engine {
struct EntityId;
struct EntityDescription;
struct ComponentDescription;
class AssetStore;

// The world: one entt::registry plus the subsystems that outlive individual
// frames. Systems take a Scene& and never own state of their own beyond what
// they cache in components.
//
// Destruction order is deliberate: m_physics is declared FIRST, so it is
// destroyed LAST (members die in reverse declaration order). Pool entities
// holding Bodies/constraints are therefore torn down while the physics world
// is still alive.
class Scene final {
public:
    Scene();
    ~Scene();

    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    [[nodiscard]] entt::registry& registry() noexcept { return m_registry; }
    [[nodiscard]] const entt::registry& registry() const noexcept { return m_registry; }

    // Lazily constructs the physics world; nothing is simulated until a system
    // calls step().
    PhysicsWorld& ensurePhysics();

    [[nodiscard]] PhysicsWorld* physics() noexcept { return m_physics ? &*m_physics : nullptr; }
    [[nodiscard]] const PhysicsWorld* physics() const noexcept { return m_physics ? &*m_physics : nullptr; }

    // Creates an entity, optionally tagging it with a Name.
    entt::entity createEntity(std::string name = {});

    // Canonical removal path: unlinks the hierarchy, destroys the physics body
    // (ownership stays with PhysicsWorld), then destroys the entity.
    void destroyEntity(entt::entity entity);
    entt::entity createEntity(const EntityDescription& description, AssetStore* assets = nullptr);
    void removeEntity(EntityId id);
    void addComponent(EntityId id, const ComponentDescription& component, AssetStore* assets = nullptr);
    void setComponent(EntityId id, const ComponentDescription& component, AssetStore* assets = nullptr);
    void removeComponent(EntityId id, const std::string& type, AssetStore* assets = nullptr);
    void setParent(EntityId id, EntityId parent);
    [[nodiscard]] entt::entity findEntity(const EntityId& id) const;

private:
    // on_destroy hooks. Signatures are fixed by EnTT's sink (registry, entity).
    void releaseBody(entt::registry& registry, entt::entity entity);
    void releaseTerrain(entt::registry& registry, entt::entity entity);
    void unlinkFromParent(entt::registry& registry, entt::entity entity);
    void indexEntity(entt::registry& registry, entt::entity entity);
    void unindexEntity(entt::registry& registry, entt::entity entity);

    std::optional<PhysicsWorld> m_physics;
    std::map<std::string, entt::entity> m_entities;
    entt::registry m_registry;
};

} // namespace engine
