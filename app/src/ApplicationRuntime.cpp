#include "LaunchOptions.hpp"
#include "Game.hpp"
#include "Editor.hpp"
#include "ProjectSelfTest.hpp"
#include "AssetSelfTest.hpp"
#include "SelfTest.hpp"
#include <engine/core/Input.hpp>
#include <engine/core/Log.hpp>
#include <engine/platform/Window.hpp>
#include <engine/renderers/Renderer.hpp>
#include <engine/renderers/vk/VulkanSmoke.hpp>
#include <engine/ui/Ui.hpp>
#include <memory>
#include <stdexcept>
#include <utility>

int application::runRuntime(const LaunchOptions& options)
{
    const auto& [exitCode, selftest, smoke, staticScene, skinnedScene, uiScene, passesScene, renderer, frameLimit, project, editor, editorVerify] = options;
    engine::Log::info("starting (selftest: {}, renderer: {})", selftest, renderer);

    if (smoke && renderer != "vulkan") {
        engine::Log::error("--vulkan-smoke requires --renderer=vulkan");
        return 1;
    }
    if (staticScene || skinnedScene || passesScene) { return runRendererScene(options); }
    if (renderer == "vulkan" && smoke) {
        if (selftest && (!selftest::runProject() || !selftest::runHeadless())) {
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

    if (selftest && (!selftest::runProject() || !selftest::runHeadless())) {
        engine::Log::error("selftest failed");
        return 1;
    }

    engine::WindowDesc desc;
    if (selftest) {
        desc.width = 1280;
        desc.height = 720;
        desc.title = "candy [selftest]";
    }

    if (!selftest && project) {
        desc.width = project->windowWidth;
        desc.height = project->windowHeight;
        desc.title = project->windowTitle;
        desc.resizable = project->resizable;
    }
    desc.api = renderer == "vulkan" ? engine::WindowApi::Vulkan : engine::WindowApi::OpenGL;
    if (editor) { desc.resizable = true; desc.title = "Candy Editor"; }
    engine::Window window{desc};
    std::unique_ptr<engine::Renderer> graphics;
    if (renderer == "vulkan") { graphics = engine::createVulkanRenderer(window); }
    else {
        auto result = engine::createRenderer(engine::RenderBackend::OpenGL);
        if (!result) { throw std::runtime_error(result.error().message); }
        graphics = std::move(*result);
    }

    // NOTE: the input listener must be installed BEFORE the ImGui GLFW
    // backend init. ImGui_ImplGlfw_InitForOpenGL installs its own event
    // handlers that chain to whatever was already installed; installing ours
    // afterwards silently replaces ImGui's handlers and the UI stops
    // receiving any mouse/keyboard events (buttons appear completely dead).
    engine::Input input;
    window.setInputListener(&input);

    if (auto initialized = graphics->init(); !initialized) { throw std::runtime_error(initialized.error().message); }
    std::unique_ptr<engine::Ui> ui;
    if (renderer == "vulkan") { ui = std::make_unique<engine::Ui>(window.handle(), *graphics); }
    else { ui = std::make_unique<engine::Ui>(window.handle()); }

    if (selftest) {
        if (!selftest::runAssetGpu(window, *graphics)) { return 1; }
        if (!selftest::runRenderer(window, graphics.get(), renderer == "vulkan" ? "artifacts/vulkan-stage8" : "artifacts/vulkan-baseline")) {
            engine::Log::error("renderer selftest failed");
            return 1;
        }
        ui.reset();
        if (renderer == "vulkan" && !engine::finishVulkanValidation(*graphics)) { return 1; }
        engine::Log::info("renderer selftest passed, exiting cleanly");
        return 0;
    }

    if (!project) { throw std::runtime_error("Demo requires a project"); }
    const int result = editor ? editor::run(window, *ui, *graphics, *project, frameLimit, editorVerify)
                              : game::run(window, input, *ui, *graphics, *project, frameLimit);
    ui.reset();
    if (renderer == "vulkan" && !engine::finishVulkanValidation(*graphics)) { return 1; }
    return result;
}
