#include "LaunchOptions.hpp"
#include "ProjectSelfTest.hpp"
#include "AssetSelfTest.hpp"
#include "SelfTest.hpp"
#include "SceneSelfTest.hpp"
#include "Editor.hpp"
#include <engine/core/Log.hpp>
#include <engine/project/ProjectContext.hpp>
#include <filesystem>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

application::LaunchOptions application::parseLaunchOptions(int argc, char* argv[])
{
    const std::span<char*> args{argv + 1, argv + argc};
    const bool selftest = std::ranges::find(args, std::string_view{"--selftest"}) != args.end();
    const bool smoke = std::ranges::find(args, std::string_view{"--vulkan-smoke"}) != args.end();
    const bool staticScene = std::ranges::find(args, std::string_view{"--static-scene"}) != args.end();

    if (std::ranges::find(args, std::string_view{"--selftest-project"}) != args.end()) {
        return LaunchOptions{.exitCode = selftest::runProject() ? 0 : 1};
    }
    if (std::ranges::find(args, std::string_view{"--selftest-editor"}) != args.end()) {
        return LaunchOptions{.exitCode = editor::testSettings() ? 0 : 1};
    }
    if (std::ranges::find(args, std::string_view{"--selftest-assets"}) != args.end()) {
        return LaunchOptions{.exitCode = selftest::runAssetStore() ? 0 : 1};
    }
    if (std::ranges::find(args, std::string_view{"--selftest-scenes"}) != args.end()) {
        return LaunchOptions{.exitCode = selftest::runScenes() ? 0 : 1};
    }
    if (std::ranges::find(args, std::string_view{"--selftest-cpu"}) != args.end()) {
        return LaunchOptions{.exitCode = selftest::runProject() && selftest::runHeadless() ? 0 : 1};
    }
    std::optional<engine::ProjectContext> project;
    bool checkProject = false;
    std::string_view mode = "demo";
    for (size_t index = 0; index < args.size(); ++index) {
        const std::string_view argument{args[index]};
        if (argument == "--check-project") { checkProject = true; }
        else if (argument == "--project") {
            if (++index >= args.size()) { throw std::runtime_error("--project requires a file"); }
            project = engine::ProjectContext::load(std::filesystem::path{args[index]});
        } else if (argument.starts_with("--project=")) {
            project = engine::ProjectContext::load(std::filesystem::path{argument.substr(10)});
        } else if (argument.starts_with("--mode=")) { mode = argument.substr(7); }
    }
    if (mode != "demo" && mode != "editor" && mode != "player") {
        throw std::runtime_error("Unknown mode; expected demo, editor, or player");
    }
    if (checkProject) {
        if (!project) { throw std::runtime_error("--check-project requires --project <file>"); }
        engine::Log::info("Project '{}' loaded; assets: {}; startup scene: {}",
            project->name, project->assetRoot.string(), project->startupScene.string());
        return LaunchOptions{.exitCode = 0};
    }
    if (mode == "player") {
        throw std::runtime_error("Player is not implemented yet; use --mode=demo or --mode=editor");
    }
    std::string_view renderer = "vulkan";
    for (size_t index = 0; index < args.size(); ++index) {
        const std::string_view argument{args[index]};
        std::string_view value;
        if (argument == "--renderer") {
            if (index + 1 >= args.size()
                || std::string_view{args[index + 1]}.starts_with("--")) {
                engine::Log::error("--renderer requires a value (gl, opengl, or vulkan)");
                return LaunchOptions{.exitCode = 1};
            }
            value = args[++index];
        } else if (argument.starts_with("--renderer=")) {
            value = argument.substr(std::string_view{"--renderer="}.size());
        } else {
            continue;
        }
        if (value != "gl" && value != "opengl" && value != "vulkan") {
            engine::Log::error("Unknown renderer '{}'; expected gl, opengl, or vulkan", value);
            return LaunchOptions{.exitCode = 1};
        }
        renderer = value;
    }
    const bool skinnedScene = std::ranges::find(args, std::string_view{"--skinned-scene"}) != args.end();
    const bool uiScene = std::ranges::find(args, std::string_view{"--ui-scene"}) != args.end();
    const bool passesScene = std::ranges::find(args, std::string_view{"--passes-scene"}) != args.end() || uiScene;
    unsigned frameLimit = 0;
    if (!selftest && !smoke && !staticScene && !skinnedScene && !passesScene) {
        for (const auto argument : args) {
            const std::string_view value{argument};
            if (value.starts_with("--frames=")) { frameLimit = static_cast<unsigned>(std::stoul(std::string{value.substr(9)})); }
        }
    }
    if (!selftest && !smoke && !staticScene && !skinnedScene && !passesScene && !project) {
        project = engine::ProjectContext::load(std::filesystem::path{CANDY_ASSETS_DIR}.parent_path() / "demo.candy.yaml");
    }
    return {.selftest = selftest, .smoke = smoke, .staticScene = staticScene,
        .skinnedScene = skinnedScene, .uiScene = uiScene, .passesScene = passesScene,
        .renderer = renderer, .frameLimit = frameLimit, .project = std::move(project), .editor = mode == "editor",
        .editorVerify = std::ranges::find(args, std::string_view{"--editor-verify"}) != args.end()};
}
