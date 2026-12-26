#include <engine/physics/Components.hpp>
#include <engine/scene/Descriptions.hpp>
#include <stdexcept>

namespace selftest {
void contactSelfTest()
{
    using namespace engine;
    const auto require = [](bool ok, const char* message) {
        if (!ok) throw std::runtime_error(message);
    };
    const auto box = [](float y, float layer, float mask) {
        EntityDescription entity;
        auto& transform = entity.components["Transform"] = describe("Transform");
        setProperty(transform, "position", glm::vec3{0, y, 0});
        auto& collider = entity.components["Collider"] = describe("Collider");
        setProperty(collider, "layer", layer);
        setProperty(collider, "mask", mask);
        return entity;
    };
    auto cube = box(4, 1, 129);
    cube.components["Rigidbody"] = describe("Rigidbody");
    auto sensor = box(1, 7, 2);
    const auto floor = box(-2, 0, 2);
    auto scene = instantiate({cube, sensor, floor, box(2, 0, 0), box(3, 2, 2)});
    auto& physics = *scene->physics();
    const auto id = [&](const EntityDescription& e) {
        return scene->registry().get<RigidBody>(scene->findEntity(e.id)).body;
    };
    auto& collider = sensor.components.at("Collider");
    setProperty(collider, "trigger", 1.0F);
    scene->setComponent(sensor.id, collider);
    const glm::vec3 start{0, 5, 0}, end{0, -5, 0};
    const auto hit = physics.raycast(start, end, 128);
    require(hit && hit->body == id(sensor) && hit->trigger && hit->normal.y > 0.99F
        && std::abs(hit->position.y - 1.5F) < 0.001F, "Layer-filtered ray missed trigger");
    require(!physics.raycast(start, end, 128, false) && !physics.raycast(start, start),
        "Trigger exclusion or empty ray failed");
    const auto nearest = physics.raycast(start, end);
    require(nearest && nearest->body == id(cube), "Ray missed closest body");
    int enters = 0, exits = 0;
    bool landed = false;
    for (int i = 0; i < 300; ++i) {
        physics.step(physics.fixedStepTime());
        for (const auto& event : physics.contacts()) {
            const auto other = event.first == id(cube) ? event.second : event.first;
            if (event.trigger) {
                require(other == id(sensor), "Unexpected trigger");
                if (event.entered) ++enters;
                else ++exits;
            } else {
                require(other == id(floor), "Mask did not exclude a contact");
                landed |= event.entered;
            }
        }
    }
    require(enters == 1 && exits == 1 && landed, "Missing or repeated contact events");
}
} // namespace selftest
