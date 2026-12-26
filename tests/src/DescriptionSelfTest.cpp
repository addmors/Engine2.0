#include "engine/assets/Components.hpp"
#include "engine/physics/Components.hpp"
#include "DescriptionSelfTest.hpp"
#include <engine/scene/Descriptions.hpp>
#include <engine/scene/systems/TransformSystem.hpp>
#include <engine/core/Log.hpp>
#include <limits>
#include <stdexcept>

namespace selftest {
namespace {
void require(bool ok) { if (!ok) { throw std::runtime_error("Description invariant failed"); } }
template<class F> void rejects(F action) {
    bool rejected = false;
    try { action(); } catch (const std::exception&) { rejected = true; }
    require(rejected);
}
void checkComponentOperations() {
    using namespace engine;
    Scene scene;
    EntityDescription object;
    for (const char* type : {"Transform", "Name", "Collider", "Rigidbody"}) {
        object.components.emplace(type, describe(type));
    }
    auto& transform = object.components.at("Transform");
    setProperty(transform, "rotation", glm::vec3{12, -20, 8});
    const auto root = scene.createEntity(object);
    auto* physics = scene.physics();
    auto& registry = scene.registry();
    auto& bodies = physics->world()->GetBodyInterface();
    auto body = registry.get<RigidBody>(root).body;
    const auto checkRotation = [&] {
        const auto expected = registry.get<Transform>(root).rotation();
        require(std::abs(glm::dot(expected, physicsToGlm(bodies.GetRotation(body)))) > 0.99999F);
    };
    checkRotation();
    setProperty(transform, "rotation", glm::vec3{0, 45, 0});
    scene.setComponent(object.id, transform);
    checkRotation();
    setProperty(transform, "rotation", glm::vec3{15, 25, -10});
    require(updateSceneTransforms(scene, {object}));
    checkRotation();
    const auto simulated = glm::angleAxis(0.7F, glm::vec3{1, 0, 0});
    bodies.SetPositionAndRotation(body, toPhysics(glm::vec3{10, 20, 30}), toPhysics(simulated), JPH::EActivation::Activate);
    bodies.SetLinearVelocity(body, toPhysics(glm::vec3{3, 4, 5}));
    bodies.SetAngularVelocity(body, toPhysics(glm::vec3{1, 2, 3}));
    auto name = describe("Name"); setProperty(name, "value", std::string{"Renamed"});
    scene.setComponent(object.id, name);
    scene.addComponent(object.id, describe("Camera"));
    scene.addComponent(object.id, describe("Light"));
    require(registry.get<Name>(root).value == "Renamed");
    require(scene.findEntity(object.id) == root && scene.physics() == physics);
    require(registry.get<RigidBody>(root).body == body && physics->bodyCount() == 1);
    rejects([&] { scene.addComponent(object.id, name); });
    rejects([&] { scene.removeComponent(object.id, "Collider"); });
    rejects([&] { scene.removeComponent(object.id, "Transform"); });
    rejects([&] { scene.setComponent(EntityId::generate(), name); });
    auto collider = describe("Collider"); setProperty(collider, "extents", glm::vec3{1, 2, 3});
    scene.setComponent(object.id, collider);
    require(registry.get<RigidBody>(root).body != body && physics->bodyCount() == 1);
    body = registry.get<RigidBody>(root).body;
    require(physicsToGlm(bodies.GetPosition(body)) == glm::vec3(10, 20, 30));
    require(std::abs(glm::dot(simulated, physicsToGlm(bodies.GetRotation(body)))) > 0.99999F);
    require(physicsToGlm(bodies.GetLinearVelocity(body)) == glm::vec3(3, 4, 5));
    require(physicsToGlm(bodies.GetAngularVelocity(body)) == glm::vec3(1, 2, 3));
    const auto before = registry.get<EntityDescription>(root);
    rejects([&] { scene.addComponent(object.id, describe("Primitive")); });
    require(registry.get<EntityDescription>(root) == before && registry.get<RigidBody>(root).body == body);
    EntityDescription parent; parent.components.emplace("Transform", describe("Transform"));
    setProperty(parent.components.at("Transform"), "position", glm::vec3{4, 0, 0});
    auto child = parent; child.id = EntityId::generate(); child.parent = parent.id;
    setProperty(child.components.at("Transform"), "position", glm::vec3{2, 0, 0});
    const auto parentEntity = scene.createEntity(parent);
    const auto childEntity = scene.createEntity(child);
    require(glm::vec3(worldMatrix(registry, childEntity)[3]) == glm::vec3(6, 0, 0));
    rejects([&] { scene.removeEntity(parent.id); });
    rejects([&] { scene.setParent(parent.id, child.id); });
    rejects([&] { scene.createEntity(parent); });
    scene.setParent(child.id, {});
    scene.setParent(parent.id, child.id);
    require(registry.get<Hierarchy>(parentEntity).parent == childEntity);
    scene.removeEntity(parent.id); scene.removeEntity(child.id);
    require(scene.findEntity(parent.id) == entt::null && scene.findEntity(child.id) == entt::null);
    scene.removeComponent(object.id, "Rigidbody");
    require(bodies.GetMotionType(registry.get<RigidBody>(root).body) == JPH::EMotionType::Static);
    scene.removeComponent(object.id, "Collider"); scene.removeComponent(object.id, "Name");
    require(!registry.any_of<RigidBody, Name>(root) && physics->bodyCount() == 0);
    scene.addComponent(object.id, object.components.at("Collider"));
    scene.addComponent(object.id, object.components.at("Rigidbody"));
    require(physics->bodyCount() == 1);
    scene.removeEntity(object.id);
    require(scene.findEntity(object.id) == entt::null && physics->bodyCount() == 0);
    Log::info("Component operations passed: add/remove/set, live physics, hierarchy and failure rollback");
}

}
bool runDescriptions() try {
    using namespace engine;
    checkComponentOperations();
    for (const auto& spec : componentSpecs()) {
        auto c = describe(spec.name);
        validate(c);
        for (const auto& field : spec.fields) {
            require(property(c, field.name) == field.initial);
            rejects([&] { setProperty(c, field.name, field.initial.index() == 3 ? PropertyValue{std::string{"wrong"}} : PropertyValue{AssetId::generate()}); validate(c); });
        }
        auto broken = c; ++broken.version; rejects([&] { validate(broken); });
        broken = c; broken.properties.emplace("unknown", 1.0F); rejects([&] { validate(broken); });
        broken = c; broken.properties.erase(spec.fields.front().name); rejects([&] { validate(broken); });
    }
    EntityDescription object;
    for (const char* type : {"Name", "Transform", "Collider", "Rigidbody", "Mesh", "Material"}) {
        object.components.emplace(type, describe(type));
    }
    auto& transform = object.components.at("Transform");
    setProperty(transform, "position", glm::vec3{1, 3, 2});
    rejects([&] { setProperty(transform, "scale", glm::vec3{0}); });
    rejects([&] { setProperty(transform, "position", glm::vec3{std::numeric_limits<float>::infinity()}); });
    require(std::get<glm::vec3>(property(transform, "position")) == glm::vec3(1, 3, 2));
    auto& body = object.components.at("Rigidbody");
    rejects([&] { setProperty(body, "mass", -1.0F); });
    auto camera = describe("Camera");
    rejects([&] { setProperty(camera, "near", 2000.0F); });
    rejects([&] { setProperty(camera, "fov", 180.0F); });
    auto material = describe("Material");
    rejects([&] { setProperty(material, "roughness", 2.0F); });
    rejects([&] { setProperty(object.components.at("Collider"), "shape", std::string{"invalid"}); });
    rejects([&] { setProperty(object.components.at("Collider"), "layer", 8.0F); });
    rejects([&] { setProperty(object.components.at("Collider"), "mask", -1.0F); });
    rejects([&] { setProperty(object.components.at("Collider"), "trigger", 0.5F); });
    auto sphere = describe("Collider");
    setProperty(sphere, "shape", std::string{"sphere"});
    setProperty(sphere, "extents", glm::vec3{0.5F, 0, 0});
    const std::vector<EntityDescription> descriptions{object};
    validate(descriptions);
    for (int cycle = 0; cycle < 3; ++cycle) {
        auto runtime = instantiate(descriptions);
        require(runtime->physics()->bodyCount() == 1);
        const auto view = runtime->registry().view<RigidBody>();
        const auto entity = *view.begin();
        runtime->physics()->step(0.1F);
        runtime->destroyEntity(entity);
        require(runtime->physics()->bodyCount() == 0);
        require(descriptions == std::vector{object});
        require(std::get<glm::vec3>(property(descriptions.front().components.at("Transform"), "position")) == glm::vec3(1, 3, 2));
    }
    Scene existing;
    const auto root = instantiateRoot(existing, object);
    require(existing.physics()->bodyCount() == 1);
    auto *physics = existing.physics();
    const auto bodyId = existing.registry().get<RigidBody>(root).body;
    auto moved = std::vector{object};
    for (int move = 0; move < 20; ++move) {
        const glm::vec3 position{float(move), 5, 2};
        setProperty(moved[0].components.at("Transform"), "position", position);
        require(updateSceneTransforms(existing, moved));
        require(existing.physics() == physics && physics->bodyCount() == 1);
        require(existing.registry().get<RigidBody>(root).body == bodyId);
        require(existing.registry().get<Transform>(root).position() == position);
        require(physics->snapshots().front().position == position);
        require(existing.registry().get<EntityDescription>(root) == moved[0]);
    }
    require(updateSceneTransforms(existing, descriptions));
    require(physics->snapshots().front().position == glm::vec3(1, 3, 2));
    require(updateSceneTransforms(existing, moved));
    auto structural = moved;
    setProperty(structural[0].components.at("Rigidbody"), "mass", 2.0F);
    require(!updateSceneTransforms(existing, structural));
    require(existing.registry().get<EntityDescription>(root) == moved[0]);
    auto badTransform = moved;
    setProperty(badTransform[0].components.at("Transform"), "scale", glm::vec3{2});
    rejects([&] { updateSceneTransforms(existing, badTransform); });
    require(existing.registry().get<EntityDescription>(root) == moved[0]);
    rejects([&] { (void)instantiateRoot(existing, object); });
    require(existing.physics()->bodyCount() == 1);
    existing.destroyEntity(root);
    require(existing.physics()->bodyCount() == 0);
    auto invalid = descriptions;
    invalid.push_back(object); rejects([&] { validate(invalid); });
    invalid = descriptions; invalid[0].parent = EntityId::generate(); rejects([&] { validate(invalid); });
    invalid = descriptions; invalid[0].components.erase("Collider"); rejects([&] { validate(invalid); });
    EntityDescription parent; parent.components.emplace("Transform", describe("Transform"));
    auto child = parent; child.id = EntityId::generate(); child.parent = parent.id;
    auto hierarchy = std::vector{parent, child};
    auto runtime = instantiate(hierarchy);
    require(runtime->registry().view<Hierarchy>().size() == 2);
    setProperty(hierarchy[0].components.at("Transform"), "position", glm::vec3{4, 0, 0});
    require(updateSceneTransforms(*runtime, hierarchy));
    for (const auto entity : runtime->registry().view<WorldTransform>()) {
        require(glm::vec3(worldMatrix(runtime->registry(), entity)[3]) == glm::vec3(4, 0, 0));
    }
    hierarchy[0].parent = child.id; rejects([&] { validate(hierarchy); });
    // A partial edit must not require the rest of the scene or refresh unrelated caches.
    EntityDescription leaf;
    leaf.components.emplace("Transform", describe("Transform"));
    Scene sparse;
    const auto edited = instantiateRoot(sparse, leaf);
    const auto untouched = sparse.createEntity();
    sparse.registry().emplace<Transform>(untouched);
    auto &untouchedWorld = sparse.registry().emplace<WorldTransform>(untouched);
    untouchedWorld.matrix[3] = glm::vec4{91, 92, 93, 1};
    for (int i = 0; i < 10000; ++i) {
        auto extra = leaf; extra.id = EntityId::generate();
        (void)instantiateRoot(sparse, extra);
    }
    auto edit = leaf;
    setProperty(edit.components.at("Transform"), "position", glm::vec3{7, 0, 0});
    require(updateSceneTransforms(sparse, {edit}));
    require(sparse.registry().get<Transform>(edited).position() == glm::vec3(7, 0, 0));
    require(sparse.registry().get<WorldTransform>(untouched).matrix[3] == glm::vec4(91, 92, 93, 1));
    require(updateSceneTransforms(sparse, {}));
    rejects([&] { updateSceneTransforms(sparse, {edit, edit}); });
    auto missing = edit; missing.id = EntityId::generate();
    require(!updateSceneTransforms(sparse, {leaf, missing}));
    require(sparse.registry().get<EntityDescription>(edited) == edit);
    require(sparse.findEntity(leaf.id) == edited);
    sparse.registry().destroy(edited);
    require(sparse.findEntity(leaf.id) == entt::null);
    require(!updateSceneTransforms(sparse, {edit}));
    const auto recreated = instantiateRoot(sparse, leaf);
    require(sparse.findEntity(leaf.id) == recreated);
    sparse.registry().remove<EntityId>(recreated);
    require(sparse.findEntity(leaf.id) == entt::null);
    sparse.registry().emplace<EntityId>(recreated, leaf.id);
    require(sparse.findEntity(leaf.id) == recreated);
    // Child-only changes use the unchanged parent's world; overlapping changes
    // apply parent-first even when the input lists the child first.
    hierarchy = {parent, child};
    runtime = instantiate(hierarchy);
    setProperty(hierarchy[1].components.at("Transform"), "position", glm::vec3{2, 0, 0});
    require(updateSceneTransforms(*runtime, {hierarchy[1]}));
    setProperty(hierarchy[0].components.at("Transform"), "position", glm::vec3{3, 0, 0});
    require(updateSceneTransforms(*runtime, {hierarchy[1], hierarchy[0]}));
    require(glm::vec3(worldMatrix(runtime->registry(), runtime->findEntity(child.id))[3]) == glm::vec3(5, 0, 0));
    AssetRegistry registry{CANDY_ASSETS_DIR};
    const auto id = registry.import("tests/triangle/triangle.model.yaml", AssetType::Model);
    AssetStore store{registry};
    auto mesh = describe("Mesh"); setProperty(mesh, "model", id);
    parent.components.emplace("Mesh", mesh);
    child.components.emplace("Mesh", mesh);
    const std::vector models{parent, child};
    validate(models, &registry);
    runtime = instantiate(models, &store);
    const auto ref = store.model(id);
    require(ref.get() && ref.get() == store.model(id).get());
    const auto modelEntity = runtime->findEntity(parent.id);
    const auto childModelEntity = runtime->findEntity(child.id);
    const auto* sharedModel = runtime->registry().get<AssetRef<ModelAsset>>(childModelEntity).get();
    auto primitiveObject = parent;
    primitiveObject.components.erase("Mesh");
    primitiveObject.components.emplace("Primitive", describe("Primitive"));
    runtime->removeComponent(parent.id, "Mesh", &store);
    runtime->addComponent(parent.id, primitiveObject.components.at("Primitive"), &store);
    require(runtime->findEntity(parent.id) == modelEntity && runtime->findEntity(child.id) == childModelEntity);
    require(!runtime->registry().all_of<AssetRef<ModelAsset>>(modelEntity));
    const auto* box = runtime->registry().get<AssetRef<PrimitiveAsset>>(modelEntity).get();
    require(box != nullptr);
    setProperty(primitiveObject.components.at("Primitive"), "shape", std::string{"sphere"});
    runtime->setComponent(parent.id, primitiveObject.components.at("Primitive"), &store);
    require(runtime->registry().get<AssetRef<PrimitiveAsset>>(modelEntity).get() != box);
    runtime->removeComponent(parent.id, "Primitive", &store);
    runtime->addComponent(parent.id, parent.components.at("Mesh"), &store);
    require(!runtime->registry().all_of<AssetRef<PrimitiveAsset>>(modelEntity));
    require(runtime->registry().get<AssetRef<ModelAsset>>(modelEntity).get() == sharedModel);
    require(runtime->registry().get<AssetRef<ModelAsset>>(childModelEntity).get() == sharedModel);
    runtime.reset(); store.close(); require(!ref.get());
    require(models == std::vector{parent, child});
    auto wrongType = models;
    wrongType[0].components.emplace("Material", describe("Material"));
    setProperty(wrongType[0].components.at("Material"), "texture", id);
    rejects([&] { validate(wrongType, &registry); });
    const auto fallback = instantiate(wrongType, &store);
    const auto &surface = fallback->registry().get<SceneSurface>(fallback->findEntity(parent.id));
    require(surface.m_albedo.state() == AssetState::Failed);
    store.close();
    Log::info("Description selftests passed");
    return true;
} catch (const std::exception& error) {
    engine::Log::error("Description selftest: {}", error.what()); return false;
}
} // namespace selftest
