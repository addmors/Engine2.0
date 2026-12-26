#include "engine/assets/Components.hpp"
#include "engine/core/Log.hpp"
#include "engine/physics/Components.hpp"
#include <engine/scene/Descriptions.hpp>
#include <engine/scene/systems/TransformSystem.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace engine
{
    namespace
    {
        void check(bool condition, const std::string &message)
        {
            if (!condition)
            {
                throw std::runtime_error("Description: " + message);
            }
        }
        const ComponentSpec &spec(const std::string &name)
        {
            for (const auto &item : componentSpecs())
            {
                if (item.name == name)
                {
                    return item;
                }
            }
            throw std::runtime_error("Unknown component: " + name);
        }
        template <class T>
        const T &get(const ComponentDescription &c, const char *name)
        {
            return std::get<T>(property(c, name));
        }
    }
    const std::vector<ComponentSpec> &componentSpecs()
    {
        static const std::vector<ComponentSpec> specs{
            {"Name", 1, {{"value", std::string{"Object"}, "UTF-8"}}},
            {"Transform", 1, {{"position", glm::vec3{0}, "m"}, {"rotation", glm::vec3{0}, "degrees XYZ"}, {"scale", glm::vec3{1}, "ratio"}}},
            {"Camera", 1, {{"fov", 60.0F, "degrees vertical"}, {"near", 0.1F, "m"}, {"far", 1000.0F, "m"}}},
            {"Terrain", 1, {{"asset", AssetId{}, "AssetId<Terrain>"}}},
            {"Primitive", 1, {{"shape", std::string{"box"}, "box/sphere/cylinder"}}},
            {"Mesh", 1, {{"model", AssetId{}, "AssetId<Model>"}}},
            {"Material", 1, {{"color", glm::vec3{1}, "linear RGB"}, {"texture", AssetId{}, "AssetId<Texture>"}, {"metallic", 0.0F, "ratio"}, {"roughness", 0.5F, "ratio"}}},
            {"SharedMaterial", 1, {{"asset", AssetId{}, "AssetId<Material>"}}},
            {"Environment", 1, {{"ambient", glm::vec3{0.40F, 0.42F, 0.48F}, "linear RGB"}}},
            {"Light", 1, {{"color", glm::vec3{1}, "linear RGB"}, {"intensity", 1.0F, "relative"}}},
            {"Rigidbody", 1, {{"mass", 1.0F, "kg (0 = static)"}, {"velocity", glm::vec3{0}, "m/s"}}},
            {"Collider", 2, {{"shape", std::string{"box"}, "box/sphere/cylinder"},
                             {"extents", glm::vec3{0.5F}, "m: box half extents; sphere x radius; cylinder x radius/y half height"},
                             {"layer", 0.0F, "index 0-7"}, {"mask", 255.0F, "bits 0-7"}, {"trigger", 0.0F, "0 or 1"}}},
        };
        return specs;
    }
    ComponentDescription describe(const std::string &type)
    {
        const auto &schema = spec(type);
        ComponentDescription result{type, schema.version};
        for (const auto &field : schema.fields)
        {
            result.properties.emplace(field.name, field.initial);
        }
        return result;
    }
    const PropertyValue &property(const ComponentDescription &c, const std::string &field)
    {
        return c.properties.at(field);
    }
    void validate(const ComponentDescription &c)
    {
        const auto &schema = spec(c.type);
        check(c.version == schema.version, "unsupported version: " + c.type);
        check(c.properties.size() == schema.fields.size(), "unknown or missing fields: " + c.type);
        for (const auto &field : schema.fields)
        {
            const auto it = c.properties.find(field.name);
            check(it != c.properties.end() && it->second.index() == field.initial.index(), "field type: " + field.name);
            if (const auto *f = std::get_if<float>(&it->second))
            {
                check(std::isfinite(*f), "nonfinite " + field.name);
            }
            if (const auto *v = std::get_if<glm::vec3>(&it->second))
            {
                check(std::isfinite(v->x) && std::isfinite(v->y) && std::isfinite(v->z), "nonfinite " + field.name);
            }
        }
        if (c.type == "Name")
        {
            check(get<std::string>(c, "value").size() <= 1024, "name too long");
        }
        if (c.type == "Transform")
        {
            check(glm::all(glm::greaterThan(get<glm::vec3>(c, "scale"), glm::vec3{0})), "scale must be positive");
        }
        if (c.type == "Camera")
        {
            check(get<float>(c, "fov") > 1 && get<float>(c, "fov") < 179, "fov range");
            check(get<float>(c, "near") > 0 && get<float>(c, "far") > get<float>(c, "near"), "camera planes");
        }
        if (c.type == "Material" || c.type == "Light")
        {
            const auto color = get<glm::vec3>(c, "color");
            check(glm::all(glm::greaterThanEqual(color, glm::vec3{0})) && glm::all(glm::lessThanEqual(color, glm::vec3{1})), "color range");
        }
        if (c.type == "Material")
        {
            for (const auto *key : {"metallic", "roughness"})
            {
                check(get<float>(c, key) >= 0 && get<float>(c, key) <= 1, "material range");
            }
        }
        if (c.type == "Environment")
        {
            check(glm::all(glm::greaterThanEqual(get<glm::vec3>(c, "ambient"), glm::vec3{0})), "negative ambient radiance");
        }
        if (c.type == "Light")
        {
            check(get<float>(c, "intensity") >= 0, "negative intensity");
        }
        if (c.type == "Rigidbody")
        {
            check(get<float>(c, "mass") >= 0, "negative mass");
        }
        if (c.type == "Primitive")
        {
            const auto &shape = get<std::string>(c, "shape");
            check(shape == "box" || shape == "sphere" || shape == "cylinder", "primitive shape");
        }
        if (c.type == "Collider")
        {
            const auto integer = [&](const char *key, float maximum) {
                const float value = get<float>(c, key);
                check(value >= 0 && value <= maximum && value == std::floor(value), std::string{"invalid collider "} + key);
            };
            integer("layer", 7);
            integer("mask", 255);
            integer("trigger", 1);
            const auto &shape = get<std::string>(c, "shape");
            check(shape == "box" || shape == "sphere" || shape == "cylinder", "collider shape");
            const auto extents = get<glm::vec3>(c, "extents");
            check(glm::all(glm::greaterThanEqual(extents, glm::vec3{0})) && extents.x > 0 && (shape == "sphere" || extents.y > 0) && (shape != "box" || extents.z > 0), "collider extents");
        }
    }
    PhysicsBodyDesc describeBody(const EntityDescription &description)
    {
        const auto &c = description.components;
        const auto &collider = c.at("Collider");
        const auto &shape = get<std::string>(collider, "shape");
        PhysicsBodyDesc body;
        body.shape = shape == "box" ? PhysicsBodyDesc::Shape::Box : shape == "sphere" ? PhysicsBodyDesc::Shape::Sphere
                                                                                      : PhysicsBodyDesc::Shape::Cylinder;
        body.position = get<glm::vec3>(c.at("Transform"), "position");
        body.rotation = glm::quat(glm::radians(get<glm::vec3>(c.at("Transform"), "rotation")));
        body.extents = get<glm::vec3>(collider, "extents");
        body.mass = c.contains("Rigidbody") ? get<float>(c.at("Rigidbody"), "mass") : 0;
        body.initialVelocity = c.contains("Rigidbody") ? get<glm::vec3>(c.at("Rigidbody"), "velocity") : glm::vec3{0};
        body.layer = static_cast<unsigned>(get<float>(collider, "layer"));
        body.mask = static_cast<unsigned>(get<float>(collider, "mask"));
        body.trigger = get<float>(collider, "trigger") != 0;
        return body;
    }
    void setProperty(ComponentDescription &c, const std::string &field, PropertyValue value)
    {
        auto candidate = c;
        candidate.properties.at(field) = std::move(value);
        validate(candidate);
        c = std::move(candidate);
    }
    AssetType assetPropertyType(const std::string &component)
    {
        if (component == "Mesh") { return AssetType::Model; }
        if (component == "Terrain") { return AssetType::Terrain; }
        if (component == "SharedMaterial") { return AssetType::Material; }
        return AssetType::Texture;
    }

    SceneSurface resolveSceneSurface(const EntityDescription &description, AssetStore *assets)
    {
        SceneSurface surface;
        const auto &components = description.components;
        if (const auto it = components.find("Material"); it != components.end())
        {
            const auto id = get<AssetId>(it->second, "texture");
            if (id)
            {
                check(assets != nullptr, "AssetStore required for texture");
                surface.m_albedo = assets->texture(id);
                if (!surface.m_albedo.get()) { Log::warn("{}", surface.m_albedo.error()); }
            }
        }
        if (const auto it = components.find("SharedMaterial"); it != components.end())
        {
            const auto id = get<AssetId>(it->second, "asset");
            if (id)
            {
                check(assets != nullptr, "AssetStore required for material");
                surface.m_material = assets->material(id);
                if (!surface.m_material.get()) { Log::warn("{}", surface.m_material.error()); }
            }
        }
        return surface;
    }

    void validate(const std::vector<EntityDescription> &entities, const AssetRegistry *assets)
    {
        std::map<EntityId, const EntityDescription *> index;
        for (const auto &entity : entities)
        {
            check(bool(entity.id) && index.emplace(entity.id, &entity).second, "zero or duplicate EntityId");
            for (const auto &[type, c] : entity.components)
            {
                check(type == c.type, "component key mismatch");
                validate(c);
                for (const auto &[field, value] : c.properties)
                {
                    if (const auto *id = std::get_if<AssetId>(&value); id && *id && assets)
                    {
                        const auto record = assets->records().find(*id);
                        if (type == "Terrain")
                        {
                            check(assets->find(*id).type == AssetType::Terrain, "asset type mismatch: " + field);
                            check(std::filesystem::is_regular_file(assets->source(*id)), "missing asset source: " + field);
                        }
                        else if (record != assets->records().end())
                        {
                            check(record->second.type == assetPropertyType(type), "asset type mismatch: " + field);
                        }
                    }
                }
            }
            const auto &c = entity.components;
            check(!c.contains("Primitive") || (!c.contains("Mesh") && !c.contains("Terrain")), "Primitive excludes Mesh/Terrain");
            check((!c.contains("Material") && !c.contains("SharedMaterial")) ||
                  c.contains("Mesh") || c.contains("Primitive"), "Material requires Mesh or Primitive");
            check(!c.contains("Rigidbody") || c.contains("Collider"), "Rigidbody requires Collider");
            if (c.contains("Terrain"))
            {
                check(c.contains("Transform"), "Terrain requires Transform");
                check(bool(get<AssetId>(c.at("Terrain"), "asset")), "Terrain asset required");
                check(!c.contains("Mesh") && !c.contains("Material") && !c.contains("Collider") && !c.contains("Rigidbody"), "Terrain owns its visual and static collider");
                const auto &t = c.at("Transform");
                check(!entity.parent && get<glm::vec3>(t, "position") == glm::vec3{0} && get<glm::vec3>(t, "rotation") == glm::vec3{0} && get<glm::vec3>(t, "scale") == glm::vec3{1},
                      "Terrain currently requires an identity root transform");
            }
            if (c.contains("Collider"))
            {
                check(c.contains("Transform"), "Collider requires Transform");
                check(!entity.parent, "physics must be a root");
                const auto &t = c.at("Transform");
                check(get<glm::vec3>(t, "scale") == glm::vec3{1}, "physics requires unit scale");
            }
        }
        for (const auto &entity : entities)
        {
            auto parent = entity.parent;
            size_t depth = 0;
            while (parent)
            {
                check(index.contains(parent), "missing parent");
                check(parent != entity.id && ++depth <= entities.size(), "hierarchy cycle");
                parent = index.at(parent)->parent;
            }
        }
    }
    namespace
    {
        entt::entity createRuntimeEntity(Scene &scene, const EntityDescription &description, AssetStore *assets)
        {
            auto &registry = scene.registry();
            entt::entity created = entt::null;
            try
            {
                const auto &c = description.components;
                const auto entity = scene.createEntity(c.contains("Name") ? get<std::string>(c.at("Name"), "value") : "");
                created = entity;
                registry.emplace<EntityId>(entity, description.id);
                Transform transform;
                if (c.contains("Transform")) {
                    const auto &t = c.at("Transform");
                    transform.setPosition(get<glm::vec3>(t, "position"));
                    transform.setEulerRotation(get<glm::vec3>(t, "rotation"));
                    transform.setScale(get<glm::vec3>(t, "scale"));
                    registry.emplace<Transform>(entity, transform);
                }
                registry.emplace<WorldTransform>(entity, WorldTransform{transform.modelMatrix()});
                // Keep supported authoring settings in a runtime copy, never aliases.
                registry.emplace<EntityDescription>(entity, description);
                if (c.contains("Terrain"))
                {
                    check(assets != nullptr, "AssetStore required for terrain");
                    const auto terrain = assets->terrain(get<AssetId>(c.at("Terrain"), "asset"));
                    check(terrain.get() != nullptr, terrain.error());
                    registry.emplace<AssetRef<TerrainAsset>>(entity, terrain);
                    auto &collider = registry.emplace<TerrainCollider>(entity);
                    collider.body = scene.ensurePhysics().addStaticTerrain(terrain.get()->cpu);
                }
                if (c.contains("Primitive"))
                {
                    check(assets != nullptr, "AssetStore required for primitive");
                    registry.emplace<AssetRef<PrimitiveAsset>>(entity, assets->primitive(get<std::string>(c.at("Primitive"), "shape")));
                }
                if (c.contains("Mesh"))
                {
                    const auto id = get<AssetId>(c.at("Mesh"), "model");
                    if (id)
                    {
                        check(assets != nullptr, "AssetStore required");
                        const auto model = assets->model(id);
                        registry.emplace<AssetRef<ModelAsset>>(entity, model);
                        if (!model.get())
                        {
                            Log::warn("{}", model.error());
                            registry.emplace<ModelPlaceholder>(entity, assets->primitive("box"));
                        }
                    }
                }
                if (c.contains("Material") || c.contains("SharedMaterial"))
                {
                    registry.emplace<SceneSurface>(entity, resolveSceneSurface(description, assets));
                }
                if (c.contains("Collider"))
                {
                    const auto body = describeBody(description);
                    // Install the ownership hook before allocating the body.
                    auto &owned = registry.emplace<RigidBody>(entity);
                    owned.shape = body.shape;
                    owned.extents = body.extents;
                    owned.body = scene.ensurePhysics().spawnBody(body);
                    check(!owned.body.IsInvalid(), "physics allocation failed");
                }
                return entity;
            }
            catch (...)
            {
                if (created != entt::null)
                {
                    scene.destroyEntity(created);
                }
                throw;
            }
        }
    }
    bool updateSceneTransforms(Scene &scene, const std::vector<EntityDescription> &entities)
    {
        auto &registry = scene.registry();
        std::map<EntityId, entt::entity> index;
        for (const auto &description : entities)
        {
            const auto entity = scene.findEntity(description.id);
            if (entity == entt::null || !registry.all_of<EntityDescription, Transform>(entity)
                || !description.components.contains("Transform")) { return false; }
            check(index.emplace(description.id, entity).second, "duplicate transform edit");
        }
        // Allocate all authoring copies before touching the live scene.
        auto copies = entities;
        for (const auto &description : copies)
        {
            const auto found = index.find(description.id);
            if (found == index.end()) { return false; }
            auto previous = registry.get<EntityDescription>(found->second);
            previous.components.at("Transform") = description.components.at("Transform");
            if (previous != description) { return false; }
            // Parent links are unchanged. Validate local constraints without requiring
            // unchanged ancestors to be included in the change set.
            auto local = description;
            if (!local.components.contains("Collider") && !local.components.contains("Terrain")) { local.parent = {}; }
            validate(std::vector{local});
        }
        for (auto &description : copies)
        {
            const auto entity = index.at(description.id);
            auto &previous = registry.get<EntityDescription>(entity);
            if (previous.components.at("Transform") == description.components.at("Transform")) { continue; }
            const auto &t = description.components.at("Transform");
            auto &transform = registry.get<Transform>(entity);
            transform.setPosition(get<glm::vec3>(t, "position"));
            transform.setEulerRotation(get<glm::vec3>(t, "rotation"));
            transform.setScale(get<glm::vec3>(t, "scale"));
            if (const auto *body = registry.try_get<RigidBody>(entity))
            {
                scene.physics()->world()->GetBodyInterface().SetPositionAndRotation(
                    body->body, toPhysics(transform.position()), toPhysics(transform.rotation()), JPH::EActivation::Activate);
                registry.get<WorldTransform>(entity).matrix = transform.modelMatrix();
            }
            std::swap(previous, description);
        }
        return true;
    }
    entt::entity instantiateRoot(Scene &scene, const EntityDescription &description, AssetStore *assets)
    {
        validate(std::vector{description});
        check(scene.findEntity(description.id) == entt::null, "duplicate runtime EntityId");
        return createRuntimeEntity(scene, description, assets);
    }
    std::unique_ptr<Scene> instantiate(const std::vector<EntityDescription> &entities, AssetStore *assets)
    {
        validate(entities);
        auto scene = std::make_unique<Scene>();
        auto &registry = scene->registry();
        std::map<EntityId, entt::entity> index;
        for (const auto &description : entities)
        {
            index.emplace(description.id, createRuntimeEntity(*scene, description, assets));
        }
        for (const auto &description : entities)
        {
            attachToParent(registry, index.at(description.id), description.parent ? index.at(description.parent) : entt::null);
        }
        updateWorldTransforms(registry);
        return scene;
    }
} // namespace engine
