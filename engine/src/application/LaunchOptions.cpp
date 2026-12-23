#include <engine/application/LaunchOptions.hpp>
#include <engine/core/Log.hpp>
#include <engine/project/ProjectContext.hpp>
#include <filesystem>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

engine::application::LaunchOptions engine::application::parseLaunchOptions(
    int argc, char* argv[], ApplicationKind kind, const std::filesystem::path& defaultProject)
{
    const std::span<char*> args{argv + 1, argv + argc};
    const bool selftest = kind == ApplicationKind::Tests;
    const bool smoke = std::ranges::find(args, std::string_view{"--vulkan-smoke"}) != args.end();
    const bool staticScene = std::ranges::find(args, std::string_view{"--static-scene"}) != args.end();
    if (!selftest) {
        for (const auto arg : args) {
            const std::string_view value{arg};
            if (value.starts_with("--selftest") || value == "--vulkan-smoke"
                || value == "--static-scene" || value == "--skinned-scene"
                || value == "--ui-scene" || value == "--passes-scene") {
                throw std::runtime_error("Run renderer fixtures and selftests with candy_tests.exe");
            }
        }
    }
    std::optional<engine::ProjectContext> project;
    bool checkProject = false;
    std::string_view mode = kind == ApplicationKind::Editor ? "editor" : "demo";
    for (size_t index = 0; index < args.size(); ++index) {
        const std::string_view argument{args[index]};
        if (argument == "--check-project") { checkProject = true; }
        else if (argument == "--editor-verify") {
            throw std::runtime_error("--editor-verify has been removed; run tests with candy_tests.exe");
        }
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
    if (kind == ApplicationKind::Editor && mode != "editor") {
        throw std::runtime_error("Use candy.exe for the demo");
    }
    if (kind == ApplicationKind::Demo && mode != "demo") {
        throw std::runtime_error("Use candy_editor.exe for the editor");
    }
    if (kind == ApplicationKind::Tests && mode != "demo") {
        throw std::runtime_error("candy_tests.exe runs tests only");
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
        project = engine::ProjectContext::load(defaultProject);
    }
    return {.selftest = selftest, .smoke = smoke, .staticScene = staticScene,
        .skinnedScene = skinnedScene, .uiScene = uiScene, .passesScene = passesScene,
        .renderer = renderer, .frameLimit = frameLimit, .project = std::move(project), .editor = mode == "editor"};
}

engine::WindowDesc engine::application::windowDescription(const LaunchOptions& options)
{
    WindowDesc desc;
    if (options.selftest) {
        desc.width = 1280;
        desc.height = 720;
        desc.title = "candy [selftest]";
    } else if (options.project) {
        desc.width = options.project->windowWidth;
        desc.height = options.project->windowHeight;
        desc.title = options.project->windowTitle;
        desc.resizable = options.project->resizable;
    }
    desc.api = options.renderer == "vulkan" ? WindowApi::Vulkan : WindowApi::OpenGL;
    if (options.editor) { desc.resizable = true; desc.title = "Candy Editor"; }
    return desc;
}
