#pragma once

#include <engine/application/LaunchOptions.hpp>

namespace engine::application {

using Runtime = int (*)(const LaunchOptions&);
using Command = std::optional<int> (*)(int argc, char* argv[]);

// Consumers supply runtime and optional command dispatch; engine never includes them.
int run(int argc, char* argv[], ApplicationKind kind,
    const std::filesystem::path& defaultProject, Runtime runtime, Command command = nullptr);

} // namespace engine::application
