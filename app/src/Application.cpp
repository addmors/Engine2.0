#include "Application.hpp"
#include "LaunchOptions.hpp"
#include <engine/core/Log.hpp>
#include <exception>
#include <print>

int application::run(int argc, char* argv[]) try
{
    std::println("=== candy: Engine 2.0 ===");
    engine::Log::init("candy");
    const auto options = parseLaunchOptions(argc, argv);
    if (options.exitCode) { return *options.exitCode; }
    return runRuntime(options);
}
catch (const std::exception& e) {
    engine::Log::error("fatal: {}", e.what());
    std::println(stderr, "fatal: {}", e.what());
    return 1;
}
