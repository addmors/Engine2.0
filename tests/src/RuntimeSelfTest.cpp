#include <engine/core/Input.hpp>
#include <engine/scene/RuntimeWorld.hpp>
#include <engine/scene/systems/TransformSystem.hpp>
#include <GLFW/glfw3.h>
#include <stdexcept>

namespace selftest {
void runtimeSelfTest()
{
    using namespace engine;
    const auto require = [](bool ok, const char* message) {
        if (!ok) { throw std::runtime_error(message); }
    };
    Input input;
    int presses = 0, releases = 0;
    input.addActionOnPress(GLFW_KEY_W, [&] { ++presses; });
    input.addActionOnRelease(GLFW_KEY_W, [&] { ++releases; });
    input.onKey(GLFW_KEY_W, GLFW_PRESS);
    input.dispatchActions();
    input.onMouseButton(0, GLFW_PRESS);
    input.onScroll(0, 1);
    input.resetState();
    input.onKey(GLFW_KEY_W, GLFW_REPEAT);
    input.dispatchActions();
    require(!input.anyKeyDown() && !input.mouseDown(0) && input.scrollDelta().second == 0 &&
        presses == 1 && releases == 1, "Focus loss left active actions");
    input.onKey(GLFW_KEY_W, GLFW_PRESS);
    input.dispatchActions();
    require(presses == 2, "Focus loss removed subscriptions");

    SceneDocument document;
    auto& floor = document.entities.emplace_back();
    floor.components["Transform"] = describe("Transform");
    floor.components["Collider"] = describe("Collider");
    setProperty(floor.components.at("Collider"), "extents", glm::vec3{5, 0.5F, 3});
    setProperty(floor.components.at("Transform"), "rotation", glm::vec3{0, 30, 0});
    auto& cube = document.entities.emplace_back();
    cube.components["Transform"] = describe("Transform");
    setProperty(cube.components.at("Transform"), "position", glm::vec3{0, 4, 0});
    setProperty(cube.components.at("Transform"), "rotation", glm::vec3{12, -20, 8});
    cube.components["Collider"] = describe("Collider");
    cube.components["Rigidbody"] = describe("Rigidbody");
    const auto original = document;
    RuntimeWorld editor(document);
    const auto height = [&](RuntimeWorld& world) {
        return worldMatrix(world.scene().registry(), world.scene().findEntity(cube.id))[3].y;
    };
    for (int run = 0; run < 5; ++run) {
        RuntimeWorld game(document);
        std::string order;
        const RuntimeWorld::Systems systems{
            [&](float) { order += 'F'; }, [&](float) { order += 'U'; }, [&](float) { order += 'A'; }};
        require(game.scene().physics()->bodyCount() == 2 && height(game) == 4, "Play snapshot");
        game.pause(true);
        game.advance(8, systems);
        require(order.empty() && height(game) == 4, "Paused world advanced");
        game.step(systems);
        for (const auto& entity : document.entities) {
            const auto pose = worldMatrix(game.scene().registry(), game.scene().findEntity(entity.id));
            const auto initial = worldMatrix(editor.scene().registry(), editor.scene().findEntity(entity.id));
            for (int axis = 0; axis < 3; ++axis) {
                require(glm::length(pose[axis] - initial[axis]) < 0.0001F, "First step reset rotation");
            }
        }
        const float stepped = height(game);
        game.advance(8, systems);
        require(order == "FUA" && stepped < 4 && height(game) == stepped, "Single step");
        game.pause(false);
        game.advance(8, systems);
        require(order == "FUAFFFFFUA", "Frame time limit or system order");
        for (int i = 0; i < 150; ++i) { game.advance(1.0F / 60); }
        require(std::abs(height(game) - 1) < 0.04F, "Cube did not settle on floor");
        require(document == original && height(editor) == 4 &&
            editor.scene().physics()->bodyCount() == 2, "Play modified editor world");
    }
}
} // namespace selftest
