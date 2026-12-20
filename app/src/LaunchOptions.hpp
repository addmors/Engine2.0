#pragma once
#include <optional>
#include <engine/project/ProjectContext.hpp>
#include <string_view>

namespace application {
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
LaunchOptions parseLaunchOptions(int argc, char* argv[]);
int runRendererScene(const LaunchOptions& options);
int runRuntime(const LaunchOptions& options);
} // namespace application
