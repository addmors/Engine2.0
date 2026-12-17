// candy: the 2017 scene resurrected. This file only bootstraps the platform
// (log, window, input, ImGui) and delegates: --selftest runs the test suites
// (SelfTest.cpp), otherwise the interactive scene runs (Game.cpp).
#include <exception>
#include <filesystem>
#include <engine/renderers/StaticSceneFixture.hpp>
#include <engine/renderers/SkinnedSceneFixture.hpp>
#include <print>
#include <ranges>
#include <span>
#include <string_view>

#include <engine/core/Input.hpp>
#include <engine/core/Log.hpp>
#include <engine/platform/Window.hpp>
#include <engine/renderers/vk/VulkanSmoke.hpp>
#include <engine/ui/Ui.hpp>

#include "Game.hpp"
#include "SelfTest.hpp"

int main(int argc, char* argv[]) try
{
    const std::span<char*> args{argv + 1, argv + argc};
    const bool selftest = std::ranges::find(args, std::string_view{"--selftest"}) != args.end();
    const bool smoke = std::ranges::find(args, std::string_view{"--vulkan-smoke"}) != args.end();
    const bool staticScene = std::ranges::find(args, std::string_view{"--static-scene"}) != args.end();

    std::println("=== candy: Engine 2.0 (M0 skeleton) ===");
    engine::Log::init("candy");
    std::string_view renderer = "gl";
    for (size_t index = 0; index < args.size(); ++index) {
        const std::string_view argument{args[index]};
        std::string_view value;
        if (argument == "--renderer") {
            if (index + 1 >= args.size()
                || std::string_view{args[index + 1]}.starts_with("--")) {
                engine::Log::error("--renderer requires a value (gl, opengl, or vulkan)");
                return 1;
            }
            value = args[++index];
        } else if (argument.starts_with("--renderer=")) {
            value = argument.substr(std::string_view{"--renderer="}.size());
        } else {
            continue;
        }
        if (value != "gl" && value != "opengl" && value != "vulkan") {
            engine::Log::error("Unknown renderer '{}'; expected gl, opengl, or vulkan", value);
            return 1;
        }
        renderer = value;
    }
    engine::Log::info("starting (selftest: {}, renderer: {})", selftest, renderer);

    if (smoke && renderer != "vulkan") {
        engine::Log::error("--vulkan-smoke requires --renderer=vulkan");
        return 1;
    }
    const bool skinnedScene = std::ranges::find(args, std::string_view{"--skinned-scene"}) != args.end();
    const bool passesScene = std::ranges::find(args, std::string_view{"--passes-scene"}) != args.end();
    if (staticScene || skinnedScene || passesScene) {
        engine::WindowDesc desc;
        desc.width = 960;
        desc.height = 540;
        desc.resizable = true;
        desc.title = passesScene ? "candy [passes scene]" : skinnedScene ? "candy [skinned scene]" : "candy [static scene]";
        desc.api = renderer == "vulkan" ? engine::WindowApi::Vulkan : engine::WindowApi::OpenGL;
        engine::Window window{desc};
        std::unique_ptr<engine::Renderer> graphics;
        if (renderer == "vulkan") {
            graphics = engine::createVulkanRenderer(window);
        } else {
            auto result = engine::createRenderer(engine::RenderBackend::OpenGL);
            if (!result) { throw std::runtime_error(result.error().message); }
            graphics = std::move(*result);
        }
        if (auto result = graphics->init(); !result) { throw std::runtime_error(result.error().message); }
        std::unique_ptr<engine::SkinnedSceneFixture> skin;
        engine::StaticSceneFixture fixture;
        if (skinnedScene || passesScene) { skin = std::make_unique<engine::SkinnedSceneFixture>(*graphics); }
        if (!skin || passesScene) { fixture = engine::uploadStaticSceneFixture(*graphics); }
        if (skin && selftest && renderer == "vulkan") { skin->validateRejectedDraws(*graphics); }
        unsigned frame = 0;
        while (!window.shouldClose() && (!selftest || frame < (skin ? 160U : 120U))) {
            engine::Window::pollEvents();
            if (window.keyPressed(GLFW_KEY_ESCAPE)) { window.requestClose(); }
            const auto [width, height] = window.framebufferSize();
            if (width <= 0 || height <= 0 || glfwGetWindowAttrib(window.handle(), GLFW_ICONIFIED)) {
                glfwWaitEventsTimeout(0.02);
                continue;
            }
            graphics->resize(width, height);
            graphics->beginFrame(skin && !passesScene ? skin->environment(static_cast<float>(width) / static_cast<float>(height)) : engine::staticSceneEnvironment(static_cast<float>(width) / static_cast<float>(height)));
            if (passesScene) {
                const auto light = glm::ortho(-35.0F, 35.0F, -35.0F, 35.0F, 0.1F, 120.0F)
                    * glm::lookAt(glm::vec3{-25, 60, -15}, glm::vec3{0}, glm::vec3{0,1,0});
                graphics->beginShadowPass(light);
                engine::drawStaticSceneFixture(*graphics, fixture);
                skin->draw(*graphics, frame);
                graphics->endShadowPass();
            }
            graphics->beginMainPass();
            if (passesScene) { graphics->drawSky(); engine::drawStaticSceneFixture(*graphics, fixture); }
            if (skin) { skin->draw(*graphics, frame, !passesScene); } else { engine::drawStaticSceneFixture(*graphics, fixture); }
            graphics->endMainPass();
            if (passesScene) {
                graphics->beginOverlayPass();
                if (frame >= 30) {
                    graphics->draw(engine::ColliderDraw{fixture.box,
                        {glm::translate(glm::mat4{1}, {0,2,0}) * glm::scale(glm::mat4{1}, glm::vec3{1.2F})},
                        {0.1F,0.9F,1.0F}, 0.35F});
                }
                if (frame >= 60) { graphics->draw(engine::WireframeDraw{fixture.terrain.mesh, {1,1,0}, 0.7F}); }
                graphics->endOverlayPass();
            }
            if (selftest && passesScene && (frame == 10 || frame == 40 || frame == 70 || frame == 100)) {
                std::filesystem::create_directories("artifacts/vulkan-stage7");
                const std::string path = std::string{"artifacts/vulkan-stage7/passes-"}
                    + (renderer == "vulkan" ? "vulkan-" : "gl-") + std::to_string(frame) + ".png";
                if (renderer == "vulkan") { engine::requestVulkanValidationCapture(*graphics, path); }
                else if (!graphics->saveScreenshot(path)) { return 1; }
            }
            if (selftest && skin && !passesScene && (frame == 10 || frame == 40 || frame == 70 || frame == 100)) {
                std::filesystem::create_directories("artifacts/vulkan-stage6");
                const std::string path = std::string{"artifacts/vulkan-stage6/skin-"}
                    + (renderer == "vulkan" ? "vulkan-" : "gl-") + std::to_string(frame) + ".png";
                if (renderer == "vulkan") { engine::requestVulkanValidationCapture(*graphics, path); }
                else if (!graphics->saveScreenshot(path)) { return 1; }
            }
            if (selftest && !skin && renderer != "vulkan" && frame == 10) {
                std::filesystem::create_directories("artifacts/vulkan-stage5");
                if (!graphics->saveScreenshot("artifacts/vulkan-stage5/static-gl.png")) { return 1; }
            }
            graphics->present(window);
            if (selftest && skin) {
                if (frame == 120) { glfwSetWindowSize(window.handle(), 800, 600); }
                if (frame == 130) { glfwIconifyWindow(window.handle()); engine::Window::pollEvents(); glfwRestoreWindow(window.handle()); }
                if (frame == 140) { glfwSetWindowSize(window.handle(), 960, 540); }
            }
            ++frame;
        }
        if (skin && renderer == "vulkan" && !engine::finishVulkanValidation(*graphics)) { return 1; }
        return 0;
    }
    if (renderer == "vulkan") {
        if (!smoke && !selftest) {
            engine::Log::error("Use --static-scene, --skinned-scene, --vulkan-smoke or --selftest for Vulkan");
            return 1;
        }
        if (selftest && !selftest::runHeadless()) {
            return 1;
        }
        engine::WindowDesc vkDesc;
        vkDesc.width = 960;
        vkDesc.height = 540;
        vkDesc.title = "candy [Vulkan static scene]";
        vkDesc.api = engine::WindowApi::Vulkan;
        vkDesc.resizable = true;
        engine::Window vkWindow{vkDesc};
        return engine::runVulkanSmoke(vkWindow, selftest) ? 0 : 1;
    }

    if (selftest && !selftest::runHeadless()) {
        engine::Log::error("selftest failed");
        return 1;
    }

    engine::WindowDesc desc;
    if (selftest) {
        desc.width = 1280;
        desc.height = 720;
        desc.title = "candy [selftest]";
    }

    engine::Window window{desc};

    // NOTE: the input listener must be installed BEFORE the ImGui GLFW
    // backend init. ImGui_ImplGlfw_InitForOpenGL installs its own event
    // handlers that chain to whatever was already installed; installing ours
    // afterwards silently replaces ImGui's handlers and the UI stops
    // receiving any mouse/keyboard events (buttons appear completely dead).
    engine::Input input;
    window.setInputListener(&input);

    engine::Ui ui{window.handle()};

    if (selftest) {
        if (!selftest::runRenderer(window)) {
            engine::Log::error("renderer selftest failed");
            return 1;
        }
        engine::Log::info("renderer selftest passed, exiting cleanly");
        return 0;
    }

    return game::run(window, input, ui);
}
catch (const std::exception& e) {
    engine::Log::error("fatal: {}", e.what());
    std::println(stderr, "fatal: {}", e.what());
    return 1;
}
