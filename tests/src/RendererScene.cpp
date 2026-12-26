#include "AvatarFixture.hpp"
#include "TestRuntime.hpp"
#include "UiPanels.hpp"
#include <engine/core/Log.hpp>
#include <engine/assets/Image.hpp>
#include <engine/platform/Window.hpp>
#include <engine/renderers/StaticSceneFixture.hpp>
#include <engine/renderers/SkinnedSceneFixture.hpp>
#include <engine/renderers/vk/VulkanRender.hpp>
#include <engine/renderers/vk/VulkanValidation.hpp>
#include <engine/ui/Ui.hpp>
#include <imgui.h>
#include <filesystem>
#include <array>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

int selftest::runRendererScene(const engine::application::LaunchOptions& options)
{
    const auto& [exitCode, selftest, smoke, staticScene, skinnedScene, uiScene, passesScene, renderer, frameLimit, project, editor] = options;
    engine::WindowDesc desc;
    desc.width = 960;
    desc.height = 540;
    desc.resizable = true;
    desc.title = passesScene ? "candy [passes scene]" : skinnedScene ? "candy [skinned scene]" : "candy [static scene]";
    desc.api = renderer == "vulkan" ? engine::WindowApi::Vulkan : engine::WindowApi::OpenGL;
    engine::Window window{desc};
    std::unique_ptr<engine::SceneRenderer> graphics;
    if (renderer == "vulkan") {
        graphics = engine::createVulkanSceneRenderer(window);
    } else {
        auto result = engine::createSceneRenderer(engine::RenderBackend::OpenGL);
        if (!result) { throw std::runtime_error(result.error().message); }
        graphics = std::move(*result);
    }
    if (auto result = graphics->init(); !result) { throw std::runtime_error(result.error().message); }
    std::unique_ptr<engine::Ui> sceneUi;
    if (uiScene) {
        if (renderer == "vulkan") { sceneUi = std::make_unique<engine::Ui>(window.handle(), *graphics); }
        else { sceneUi = std::make_unique<engine::Ui>(window.handle()); }
        ImGui::GetIO().IniFilename = nullptr;
    }
    std::unique_ptr<engine::SkinnedSceneFixture> skin;
    engine::StaticSceneFixture fixture;
    if (skinnedScene || passesScene) { skin = std::make_unique<engine::SkinnedSceneFixture>(*graphics, selftest::avatarFixture()); }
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
        if (sceneUi) {
            if (selftest && (frame == 25 || frame == 26)) {
                ImGui::GetIO().AddMousePosEvent(40, 74);
                ImGui::GetIO().AddMouseButtonEvent(0, frame == 25);
            }
            sceneUi->beginFrame();
            game::panels::drawDockspace(ImGui::GetIO());
            ImGui::SetNextWindowPos({20, 20}, ImGuiCond_Always);
            ImGui::SetNextWindowSize({320, 150}, ImGuiCond_Always);
            ImGui::Begin("SceneRenderer parity");
            if (frame >= 140) { ImGui::PushFont(nullptr, 18.0F); }
            ImGui::TextUnformatted("Candy: fonts / docking / resize");
            if (frame >= 140) { ImGui::PopFont(); }
            static bool checked = true;
            ImGui::Checkbox("Shared UI", &checked);
            ImGui::End();
            if (selftest && frame == 27 && checked) {
                engine::Log::error("UI input test: checkbox did not respond");
                return 1;
            }
            graphics->renderUi(*sceneUi);
        }
        if (selftest && passesScene && (frame == 10 || frame == 40 || frame == 70 || frame == 100 || (uiScene && (frame == 122 || frame == 150)))) {
            std::filesystem::create_directories(uiScene ? "artifacts/vulkan-stage8" : "artifacts/vulkan-stage7");
            const std::string path = std::string{uiScene ? "artifacts/vulkan-stage8/ui-" : "artifacts/vulkan-stage7/passes-"}
                + (renderer == "vulkan" ? "vulkan-" : "gl-") + std::to_string(frame) + ".png";
            if (!graphics->saveScreenshot(path)) { return 1; }
        }
        if (selftest && skin && !passesScene && (frame == 10 || frame == 40 || frame == 70 || frame == 100)) {
            std::filesystem::create_directories("artifacts/vulkan-stage6");
            const std::string path = std::string{"artifacts/vulkan-stage6/skin-"}
                + (renderer == "vulkan" ? "vulkan-" : "gl-") + std::to_string(frame) + ".png";
            if (!graphics->saveScreenshot(path)) { return 1; }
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
            if (uiScene && frame == 125) { glfwSetWindowSize(window.handle(), 960, 540); }
            if (uiScene && frame == 135) { glfwSetWindowSize(window.handle(), 800, 600); }
            if (uiScene && frame == 145) { glfwIconifyWindow(window.handle()); engine::Window::pollEvents(); glfwRestoreWindow(window.handle()); }
        }
        ++frame;
    }
    if (selftest && uiScene) {
        // A fully composed scene must not blend with the UI background again.
        const auto [width, height] = window.framebufferSize();
        graphics->setViewportSize(width, height);
        std::filesystem::create_directories("artifacts/viewport-alpha");
        std::array<std::string, 2> paths;
        for (int background = 0; background < 2; ++background) {
            engine::Window::pollEvents();
            sceneUi->beginFrame();
            auto* draw = ImGui::GetBackgroundDrawList();
            const auto size = ImGui::GetMainViewport()->Size;
            draw->AddRectFilled({0, 0}, size, background ? IM_COL32_WHITE : IM_COL32_BLACK);
            const bool flipped = graphics->viewportFlipped();
            draw->AddImage(static_cast<ImTextureID>(graphics->viewportTexture()), {0, 0}, size,
                flipped ? ImVec2{0, 1} : ImVec2{0, 0}, flipped ? ImVec2{1, 0} : ImVec2{1, 1});
            graphics->beginFrame(engine::staticSceneEnvironment(static_cast<float>(width) / static_cast<float>(height)));
            graphics->beginMainPass();
            graphics->endMainPass();
            graphics->beginOverlayPass();
            graphics->draw(engine::ColliderDraw{fixture.box,
                {glm::scale(glm::mat4{1}, glm::vec3{10})}, {0.25F, 0.55F, 1.0F}, 0.30F});
            graphics->endOverlayPass();
            graphics->renderUi(*sceneUi);
            paths[background] = std::string{"artifacts/viewport-alpha/"} + std::string{renderer}
                + (background ? "-white.png" : "-black.png");
            if (!graphics->saveScreenshot(paths[background])) { return 1; }
            graphics->present(window);
        }
        const auto black = engine::loadImage(paths[0], 4);
        const auto white = engine::loadImage(paths[1], 4);
        if (!black || !white || black->width != white->width || black->height != white->height) { return 1; }
        size_t changed = 0;
        for (size_t pixel = 0; pixel < black->pixels.size(); pixel += 4) {
            for (size_t channel = 0; channel < 3; ++channel) {
                if (black->pixels[pixel + channel] != white->pixels[pixel + channel]) { ++changed; }
            }
        }
        engine::Log::info("Viewport alpha regression: {} RGB channels depend on UI background", changed);
        if (changed) { return 1; }
    }
    sceneUi.reset();
    if (skin && renderer == "vulkan" && !engine::finishVulkanValidation(*graphics)) { return 1; }
    return 0;
}
