#pragma once
#include <engine/application/LaunchOptions.hpp>

namespace selftest {
std::optional<int> runCommand(int argc, char* argv[]);
int runApplication(const engine::application::LaunchOptions& options);
int runRendererScene(const engine::application::LaunchOptions& options);
} // namespace selftest
