#include "TestRuntime.hpp"
#include "ProjectSelfTest.hpp"
#include "AssetSelfTest.hpp"
#include "SceneSelfTest.hpp"
#include "SelfTest.hpp"
#include "EditorSelfTest.hpp"
#include "PickingSelfTest.hpp"
#include "RhiSelfTest.hpp"
#include <engine/application/ApplicationHost.hpp>
#include <engine/core/Log.hpp>
#include "VulkanSmoke.hpp"
#include <ranges>
#include <span>
#include <filesystem>

std::optional<int> selftest::runCommand(int argc, char *argv[])
{
    const std::span<char *> args{argv + 1, argv + argc};
    const auto has = [&](std::string_view flag)
    { return std::ranges::find(args, flag) != args.end(); };
    if (has("--selftest-project"))
    {
        return runProject() ? 0 : 1;
    }
    if (has("--selftest-rhi")) { return runRhi() ? 0 : 1; }
    if (has("--selftest-rhi-gpu")) { return runRhiGpu(has("--renderer=gl")) ? 0 : 1; }
    if (has("--selftest-editor"))
    {
        return runEditorSettings() ? 0 : 1;
    }
    if (has("--selftest-assets"))
    {
        return runAssetStore() ? 0 : 1;
    }
    if (has("--selftest-scenes"))
    {
        return runScenes() ? 0 : 1;
    }
    if (has("--selftest-cpu"))
    {
        return runProject() && runHeadless() ? 0 : 1;
    }
    return std::nullopt;
}

int selftest::runApplication(const engine::application::LaunchOptions &options)
{
    const auto &[exitCode, selftest, smoke, staticScene, skinnedScene, uiScene, passesScene,
                 renderer, frameLimit, project, editor] = options;
    engine::Log::info("starting (selftest: {}, renderer: {})", selftest, renderer);

    if (smoke && renderer != "vulkan")
    {
        engine::Log::error("--vulkan-smoke requires --renderer=vulkan");
        return 1;
    }
    if (staticScene || skinnedScene || passesScene)
    {
        return runRendererScene(options);
    }
    if (renderer == "vulkan" && smoke)
    {
        if (selftest && (!selftest::runProject() || !selftest::runHeadless()))
        {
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

    if (selftest && (!selftest::runProject() || !selftest::runHeadless()))
    {
        engine::Log::error("selftest failed");
        return 1;
    }

    if (selftest)
    {
        engine::ApplicationHost pickingHost{engine::application::windowDescription(options)};
        const auto pickingRoot = std::string{"artifacts/picking/"} + std::string{renderer};
        std::filesystem::create_directories(pickingRoot);
        selftest::runPicking(pickingHost.sceneRenderer(), pickingHost.window(), pickingHost.ui(), pickingRoot);
        if (!selftest::runRhiRequests(pickingHost.renderer(), pickingHost.window())) { return 1; }
        if (!pickingHost.finish())
        {
            return 1;
        }
    }

    engine::ApplicationHost host{engine::application::windowDescription(options)};
    auto &window = host.window();
    auto *graphics = &host.sceneRenderer();

    if (selftest)
    {
        if (!selftest::runAssetGpu(window, *graphics))
        {
            return 1;
        }
        if (!selftest::runRenderer(window, graphics, renderer == "vulkan" ? "artifacts/vulkan-stage8" : "artifacts/vulkan-baseline"))
        {
            engine::Log::error("renderer selftest failed");
            return 1;
        }
        if (!host.finish())
        {
            return 1;
        }
        engine::Log::info("renderer selftest passed, exiting cleanly");
        return 0;
    }

    return 1;
}
