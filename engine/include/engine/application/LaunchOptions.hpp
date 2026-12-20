#pragma once
#include <optional>
#include <filesystem>
#include <engine/platform/Window.hpp>
#include <engine/project/ProjectContext.hpp>
#include <string_view>

namespace engine::application {
enum class ApplicationKind { Demo, Editor, Tests };

struct LaunchOptions {
    std::optional<int> exitCode;
    bool selftest = false;
    bool smoke = false;
    bool staticScene = false;
    bool skinnedScene = false;
    bool uiScene = false;
    bool passesScene = false;
    std::string_view renderer = "vulkan";
    unsigned frameLimit = 0;
    std::optional<engine::ProjectContext> project;
    bool editor = false;
    bool editorVerify = false;
};
LaunchOptions parseLaunchOptions(int argc, char* argv[], ApplicationKind kind,
    const std::filesystem::path& defaultProject);
WindowDesc windowDescription(const LaunchOptions& options);
} // namespace engine::application
