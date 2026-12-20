#include "engine/physics/Components.hpp"
#include "DescriptionSelfTest.hpp"
#include <engine/scene/Descriptions.hpp>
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
}
bool runDescriptions() try {
    using namespace engine;
    for (const auto& spec : componentSpecs()) {
        auto c = describe(spec.name);
        validate(c);
        for (const auto& field : spec.fields) {
            require(property(c, field.name) == field.initial);
            rejects([&] { setProperty(c, field.name, field.initial.index() == 3 ? PropertyValue{std::string{"wrong"}} : PropertyValue{AssetId::generate()}); validate(c); });
        }
        auto broken = c; broken.version = 2; rejects([&] { validate(broken); });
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
    hierarchy[0].parent = child.id; rejects([&] { validate(hierarchy); });
    AssetRegistry registry{CANDY_ASSETS_DIR};
    const auto id = registry.import("tests/triangle.ply", AssetType::Model);
    AssetStore store{registry};
    auto mesh = describe("Mesh"); setProperty(mesh, "model", id);
    parent.components.emplace("Mesh", mesh);
    child.components.emplace("Mesh", mesh);
    const std::vector models{parent, child};
    validate(models, &registry);
    runtime = instantiate(models, &store);
    const auto ref = store.model(id);
    require(ref.get() && ref.get() == store.model(id).get());
    runtime.reset(); store.close(); require(!ref.get());
    require(models == std::vector{parent, child});
    auto wrongType = models;
    wrongType[0].components.emplace("Material", describe("Material"));
    setProperty(wrongType[0].components.at("Material"), "texture", id);
    rejects([&] { validate(wrongType, &registry); });
    rejects([&] { auto failed = instantiate(wrongType, &store); });
    store.close();
    Log::info("Description selftests passed");
    return true;
} catch (const std::exception& error) {
    engine::Log::error("Description selftest: {}", error.what()); return false;
}
} // namespace selftest
