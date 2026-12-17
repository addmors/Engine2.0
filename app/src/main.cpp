// candy: the 2017 scene resurrected. This file only bootstraps the platform
// (log, window, input, ImGui) and delegates: --selftest runs the test suites
// (SelfTest.cpp), otherwise the interactive scene runs (Game.cpp).
#include <exception>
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
    if (renderer == "vulkan") {
        if (!smoke && !selftest) {
            engine::Log::error("Vulkan scene renderer is not available; use --vulkan-smoke or --selftest");
            return 1;
        }
        if (selftest && !selftest::runHeadless()) {
            return 1;
        }
        engine::WindowDesc vkDesc;
        vkDesc.width = 960;
        vkDesc.height = 540;
        vkDesc.title = "candy [Vulkan resources]";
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
