#include "engine/scene/Descriptions.hpp"
#include "engine/scene/systems/TransformSystem.hpp"
#include "engine/physics/Components.hpp"
#include "engine/renderers/Components.hpp"

#include <set>
#include <stdexcept>
#include <utility>

namespace engine
{
    namespace
    {
        void require(bool condition, const char *message)
        {
            if (!condition)
            {
                throw std::runtime_error(message);
            }
        }

        template <class T>
        const T &field(const ComponentDescription &description, const char *name)
        {
            return std::get<T>(property(description, name));
        }

        // New component slots are allocated during preparation. Until commit, existing
        // values remain intact; a failed preparation removes only newly installed slots.
        template <class T>
        struct ComponentChange
        {
            bool changed = false;
            bool installed = false;
            std::optional<T> value;

            void allocate(entt::registry &registry, entt::entity entity)
            {
                if (changed && value && !registry.all_of<T>(entity))
                {
                    registry.emplace<T>(entity);
                    installed = true;
                }
            }
            void rollback(entt::registry &registry, entt::entity entity)
            {
                if (installed)
                {
                    registry.remove<T>(entity);
                }
            }
            void commit(entt::registry &registry, entt::entity entity)
            {
                if (!changed)
                {
                    return;
                }
                if (value)
                {
                    std::swap(registry.get<T>(entity), *value);
                }
                else
                {
                    registry.remove<T>(entity);
                }
            }
        };

        struct PreparedComponent
        {
            Scene &scene;
            entt::entity entity = entt::null;
            EntityDescription description;
            bool committed = false;
            bool transformChanged = false;
            Transform transform;
            ComponentChange<Transform> localTransform;
            ComponentChange<Name> name;
            ComponentChange<AssetRef<PrimitiveAsset>> primitive;
            ComponentChange<AssetRef<ModelAsset>> model;
            ComponentChange<AssetRef<TextureAsset>> texture;
            ComponentChange<AssetRef<TerrainAsset>> terrain;
            ComponentChange<MeshRenderer> visual;
            ComponentChange<RigidBody> body;
            ComponentChange<TerrainCollider> terrainBody;

            PreparedComponent(Scene &owner, EntityDescription next) : scene(owner), description(std::move(next)) {}
            ~PreparedComponent()
            {
                auto &registry = scene.registry();
                if (!committed && entity != entt::null)
                {
                    name.rollback(registry, entity);
                    primitive.rollback(registry, entity);
                    model.rollback(registry, entity);
                    texture.rollback(registry, entity);
                    terrain.rollback(registry, entity);
                    visual.rollback(registry, entity);
                    body.rollback(registry, entity);
                    terrainBody.rollback(registry, entity);
                    localTransform.rollback(registry, entity);
                }
                // Before commit these are prepared bodies; afterwards they are replaced
                // bodies. Ownership never depends on whether publication succeeded.
                if (body.value && !body.value->body.IsInvalid())
                {
                    scene.physics()->destroyBody(body.value->body);
                }
                if (terrainBody.value && !terrainBody.value->body.IsInvalid())
                {
                    scene.physics()->destroyBody(terrainBody.value->body);
                }
            }

            void prepare(AssetStore *assets, const std::string &editedType)
            {
                auto &registry = scene.registry();
                const auto &previous = registry.get<EntityDescription>(entity);
                const auto &c = description.components;
                const auto changed = [&](const char *type)
                {
                    return editedType == type;
                };
                transformChanged = changed("Transform");
                if (c.contains("Transform") && (transformChanged || changed("Collider") || changed("Rigidbody")))
                {
                    const auto &t = c.at("Transform");
                    transform.setPosition(field<glm::vec3>(t, "position"));
                    transform.setEulerRotation(field<glm::vec3>(t, "rotation"));
                    transform.setScale(field<glm::vec3>(t, "scale"));
                }
                localTransform.changed = transformChanged;
                if (transformChanged && c.contains("Transform")) { localTransform.value = transform; }

                name.changed = changed("Name");
                if (name.changed && c.contains("Name"))
                {
                    name.value = Name{field<std::string>(c.at("Name"), "value")};
                }
                primitive.changed = changed("Primitive");
                if (primitive.changed && c.contains("Primitive"))
                {
                    require(assets != nullptr, "AssetStore required for primitive");
                    primitive.value = assets->primitive(field<std::string>(c.at("Primitive"), "shape"));
                    require(primitive.value->get() != nullptr, "Primitive asset unavailable");
                }
                model.changed = changed("Mesh");
                if (model.changed && c.contains("Mesh"))
                {
                    const auto id = field<AssetId>(c.at("Mesh"), "model");
                    if (id)
                    {
                        require(assets != nullptr, "AssetStore required for model");
                        model.value = assets->model(id);
                        require(model.value->get() != nullptr, "Model asset unavailable");
                    }
                }
                texture.changed = changed("Material");
                if (texture.changed && c.contains("Material"))
                {
                    const auto id = field<AssetId>(c.at("Material"), "texture");
                    if (id)
                    {
                        require(assets != nullptr, "AssetStore required for texture");
                        texture.value = assets->texture(id);
                        require(texture.value->get() != nullptr, "Texture asset unavailable");
                    }
                }
                visual.changed = model.changed || changed("Material");
                if (visual.changed)
                {
                    const auto *ref = model.changed ? (model.value ? &*model.value : nullptr)
                                                    : registry.try_get<AssetRef<ModelAsset>>(entity);
                    if (ref && ref->get() && !ref->get()->gpu.empty())
                    {
                        visual.value = MeshRenderer{ref->get()->gpu.front(),
                                                    c.contains("Material") ? field<glm::vec3>(c.at("Material"), "color") : glm::vec3{1}};
                    }
                }
                terrain.changed = terrainBody.changed = changed("Terrain");
                if (terrain.changed && c.contains("Terrain"))
                {
                    require(assets != nullptr, "AssetStore required for terrain");
                    terrain.value = assets->terrain(field<AssetId>(c.at("Terrain"), "asset"));
                    require(terrain.value->get() != nullptr, "Terrain asset unavailable");
                    terrainBody.value.emplace();
                    terrainBody.value->body = scene.ensurePhysics().addStaticTerrain(terrain.value->get()->cpu);
                    require(!terrainBody.value->body.IsInvalid(), "Terrain physics allocation failed");
                }
                body.changed = changed("Collider") || changed("Rigidbody");
                if (body.changed && c.contains("Collider"))
                {
                    const auto &collider = c.at("Collider");
                    const auto &shape = field<std::string>(collider, "shape");
                    PhysicsBodyDesc next;
                    next.shape = shape == "box"      ? PhysicsBodyDesc::Shape::Box
                                 : shape == "sphere" ? PhysicsBodyDesc::Shape::Sphere
                                                     : PhysicsBodyDesc::Shape::Cylinder;
                    next.position = transform.position();
                    next.extents = field<glm::vec3>(collider, "extents");
                    next.mass = c.contains("Rigidbody") ? field<float>(c.at("Rigidbody"), "mass") : 0;
                    next.initialVelocity = c.contains("Rigidbody") ? field<glm::vec3>(c.at("Rigidbody"), "velocity") : glm::vec3{0};
                    const auto *old = registry.try_get<RigidBody>(entity);
                    auto &physics = scene.ensurePhysics();
                    auto &bodies = physics.world()->GetBodyInterface();
                    if (old && !old->body.IsInvalid())
                    {
                        if (!transformChanged)
                        {
                            next.position = physicsToGlm(bodies.GetPosition(old->body));
                        }
                        const bool velocityChanged = !previous.components.contains("Rigidbody") || !c.contains("Rigidbody") || property(previous.components.at("Rigidbody"), "velocity") != property(c.at("Rigidbody"), "velocity");
                        if (!velocityChanged)
                        {
                            next.initialVelocity = physicsToGlm(bodies.GetLinearVelocity(old->body));
                        }
                    }
                    body.value.emplace();
                    body.value->shape = next.shape;
                    body.value->extents = next.extents;
                    body.value->body = physics.spawnBody(next);
                    require(!body.value->body.IsInvalid(), "Physics allocation failed");
                    if (old && !old->body.IsInvalid() && !transformChanged)
                    {
                        bodies.SetPositionAndRotation(body.value->body, bodies.GetPosition(old->body),
                                                      bodies.GetRotation(old->body), JPH::EActivation::Activate);
                        if (next.mass > 0)
                        {
                            bodies.SetAngularVelocity(body.value->body, bodies.GetAngularVelocity(old->body));
                        }
                    }
                }
                name.allocate(registry, entity);
                primitive.allocate(registry, entity);
                model.allocate(registry, entity);
                texture.allocate(registry, entity);
                terrain.allocate(registry, entity);
                visual.allocate(registry, entity);
                body.allocate(registry, entity);
                terrainBody.allocate(registry, entity);
                localTransform.allocate(registry, entity);
            }

            void commit()
            {
                auto &registry = scene.registry();
                name.commit(registry, entity);
                primitive.commit(registry, entity);
                model.commit(registry, entity);
                texture.commit(registry, entity);
                terrain.commit(registry, entity);
                visual.commit(registry, entity);
                body.commit(registry, entity);
                terrainBody.commit(registry, entity);
                localTransform.commit(registry, entity);
                if (transformChanged && !body.changed)
                {
                    if (const auto *currentBody = registry.try_get<RigidBody>(entity))
                    {
                        scene.physics()->world()->GetBodyInterface().SetPositionAndRotation(currentBody->body,
                                                                                            toPhysics(transform.position()), JPH::Quat::sIdentity(), JPH::EActivation::Activate);
                        registry.get<WorldTransform>(entity).matrix = transform.modelMatrix();
                    }
                }
                std::swap(registry.get<EntityDescription>(entity), description);
                committed = true;
            }
        };
    } // namespace

    namespace
    {
        EntityDescription &description(Scene &scene, EntityId id)
        {
            const auto entity = scene.findEntity(id);
            require(entity != entt::null, "Entity does not exist");
            return scene.registry().get<EntityDescription>(entity);
        }

        void editComponent(Scene &scene, EntityId id, EntityDescription next,
                           const std::string &type, AssetStore *assets)
        {
            auto local = next;
            if (!local.components.contains("Collider") && !local.components.contains("Terrain")) { local.parent = {}; }
            validate(std::vector{local});
            PreparedComponent prepared(scene, std::move(next));
            prepared.entity = scene.findEntity(id);
            prepared.prepare(assets, type);
            prepared.commit();
        }
    }

    void Scene::addComponent(EntityId id, const ComponentDescription &component, AssetStore *assets)
    {
        auto next = description(*this, id);
        require(!next.components.contains(component.type), "Component already exists");
        next.components.emplace(component.type, component);
        editComponent(*this, id, std::move(next), component.type, assets);
    }

    void Scene::setComponent(EntityId id, const ComponentDescription &component, AssetStore *assets)
    {
        auto next = description(*this, id);
        require(next.components.contains(component.type), "Component does not exist");
        if (next.components.at(component.type) == component) { return; }
        next.components.at(component.type) = component;
        editComponent(*this, id, std::move(next), component.type, assets);
    }

    void Scene::removeComponent(EntityId id, const std::string &type, AssetStore *assets)
    {
        auto next = description(*this, id);
        require(next.components.erase(type) != 0, "Component does not exist");
        editComponent(*this, id, std::move(next), type, assets);
    }

    void Scene::setParent(EntityId id, EntityId parent)
    {
        auto &current = description(*this, id);
        if (current.parent == parent) { return; }
        require(!parent || (!current.components.contains("Collider") && !current.components.contains("Terrain")),
                "Physics entities must be roots");
        std::set<EntityId> ancestors{id};
        auto ancestor = parent;
        while (ancestor)
        {
            require(ancestors.insert(ancestor).second, "Hierarchy cycle");
            ancestor = description(*this, ancestor).parent;
        }
        const auto entity = findEntity(id);
        // Allocate both hierarchy slots before unlinking the existing edge.
        const auto parentEntity = parent ? findEntity(parent) : entt::null;
        const bool childSlot = !registry().all_of<Hierarchy>(entity);
        const bool parentSlot = parentEntity != entt::null && !registry().all_of<Hierarchy>(parentEntity);
        try
        {
            (void)registry().get_or_emplace<Hierarchy>(entity);
            if (parentEntity != entt::null) { (void)registry().get_or_emplace<Hierarchy>(parentEntity); }
        }
        catch (...)
        {
            if (childSlot) { registry().remove<Hierarchy>(entity); }
            if (parentSlot) { registry().remove<Hierarchy>(parentEntity); }
            throw;
        }
        attachToParent(registry(), entity, parentEntity);
        current.parent = parent;
    }

    entt::entity Scene::createEntity(const EntityDescription &source, AssetStore *assets)
    {
        if (source.parent) { (void)description(*this, source.parent); }
        auto root = source;
        root.parent = {};
        const auto entity = instantiateRoot(*this, root, assets);
        try { setParent(source.id, source.parent); }
        catch (...) { destroyEntity(entity); throw; }
        return entity;
    }

    void Scene::removeEntity(EntityId id)
    {
        (void)description(*this, id);
        const auto entity = findEntity(id);
        const auto *hierarchy = registry().try_get<Hierarchy>(entity);
        require(!hierarchy || hierarchy->firstChild == entt::null, "Remove children before their parent");
        destroyEntity(entity);
    }
} // namespace engine
