#include "engine/physics/Components.hpp"
#include "engine/scene/Scene.hpp"
#include "engine/scene/Descriptions.hpp"
#include <stdexcept>

#include <utility>

#include "engine/scene/systems/TransformSystem.hpp"

namespace engine {

Scene::Scene()
{
    // Safety net for entities destroyed through the raw registry: EnTT emits
    // on_destroy while the component is still reachable (the standard way to
    // let a signal read what it is about to lose), so the body is released
    // here too. Scene::destroyEntity() nulls the pointer first, so the two
    // paths can never destroy the same body twice.
    m_registry.on_destroy<RigidBody>().connect<&Scene::releaseBody>(*this);
    m_registry.on_destroy<TerrainCollider>().connect<&Scene::releaseTerrain>(*this);
    m_registry.on_destroy<Hierarchy>().connect<&Scene::unlinkFromParent>(*this);
    m_registry.on_construct<EntityId>().connect<&Scene::indexEntity>(*this);
    m_registry.on_destroy<EntityId>().connect<&Scene::unindexEntity>(*this);
}

void Scene::indexEntity(entt::registry& registry, const entt::entity entity)
{
    const auto& id = registry.get<EntityId>(entity);
    if (!id || !m_entities.emplace(id.value.string(), entity).second) {
        throw std::runtime_error("Zero or duplicate runtime EntityId");
    }
}

void Scene::unindexEntity(entt::registry& registry, const entt::entity entity)
{
    const auto found = m_entities.find(registry.get<EntityId>(entity).value.string());
    if (found != m_entities.end() && found->second == entity) { m_entities.erase(found); }
}

entt::entity Scene::findEntity(const EntityId& id) const
{
    const auto found = m_entities.find(id.value.string());
    return found == m_entities.end() ? entt::null : found->second;
}

Scene::~Scene()
{
    // Pools (and the subsystems they own) must die before the physics world:
    // PlayerController unregisters itself and Ragdoll detaches its bodies
    // through PhysicsWorld references that are still valid here.
    m_registry.clear();
}

void Scene::releaseBody(entt::registry& registry, const entt::entity entity)
{
    const RigidBody* body = registry.try_get<RigidBody>(entity);
    if (body == nullptr || body->body.IsInvalid()) {
        return;
    }
    if (m_physics) {
        m_physics->destroyBody(body->body);
    }
}

void Scene::releaseTerrain(entt::registry& registry, const entt::entity entity)
{
    const auto& collider = registry.get<TerrainCollider>(entity);
    if (m_physics && !collider.body.IsInvalid()) { m_physics->destroyBody(collider.body); }
}

void Scene::unlinkFromParent(entt::registry& registry, const entt::entity entity)
{
    if (const Hierarchy* hierarchy = registry.try_get<Hierarchy>(entity); hierarchy != nullptr) {
        detachFromParent(registry, entity, *hierarchy);
    }
}

PhysicsWorld& Scene::ensurePhysics()
{
    if (!m_physics) {
        m_physics.emplace();
    }
    return *m_physics;
}

entt::entity Scene::createEntity(std::string name)
{
    const entt::entity entity = m_registry.create();
    if (!name.empty()) {
        m_registry.emplace<Name>(entity, Name{std::move(name)});
    }
    return entity;
}

void Scene::destroyEntity(const entt::entity entity)
{
    if (!m_registry.valid(entity)) {
        return;
    }
    // Canonical order: release the physics body while the component is still
    // addressable, null it so the on_destroy hook is a no-op, then let the
    // registry tear everything else down (the Hierarchy hook relinks siblings).
    if (RigidBody* body = m_registry.try_get<RigidBody>(entity); body != nullptr && !body->body.IsInvalid()) {
        if (m_physics) {
            m_physics->destroyBody(body->body);
        }
        body->body = JPH::BodyID{};
    }
    m_registry.destroy(entity);
}

} // namespace engine
