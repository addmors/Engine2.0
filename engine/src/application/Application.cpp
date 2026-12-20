#include <engine/application/Application.hpp>
#include <engine/core/Log.hpp>
#include <exception>
#include <print>

int engine::application::run(int argc, char* argv[], ApplicationKind kind,
    const std::filesystem::path& defaultProject, Runtime runtime, Command command) try
{
    const auto name = kind == ApplicationKind::Editor ? "candy_editor"
        : kind == ApplicationKind::Tests ? "candy_tests" : "candy";
    std::println("=== {}: Engine 2.0 ===", name);
    engine::Log::init(name);
    if (command) {
        if (const auto result = command(argc, argv)) { return *result; }
    }
    const auto options = parseLaunchOptions(argc, argv, kind, defaultProject);
    if (options.exitCode) { return *options.exitCode; }
    return runtime(options);
}
catch (const std::exception& e) {
    engine::Log::error("fatal: {}", e.what());
    std::println(stderr, "fatal: {}", e.what());
    return 1;
}
