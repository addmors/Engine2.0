#include "Game.hpp"
#include <engine/application/Application.hpp>
#include <engine/application/ApplicationHost.hpp>
#include <stdexcept>

namespace {
int run(const engine::application::LaunchOptions& options)
{
    if (!options.project) { throw std::runtime_error("A project is required"); }
    engine::ApplicationHost host{engine::application::windowDescription(options)};
    const int result = game::run(host.window(), host.input(), host.ui(), host.sceneRenderer(), *options.project, options.frameLimit);
    return host.finish() ? result : 1;
}
} // namespace

int main(int argc, char* argv[])
{
    return engine::application::run(argc, argv, engine::application::ApplicationKind::Demo,
        std::filesystem::path{CANDY_ASSETS_DIR}.parent_path() / "demo.candy.yaml", run);
}
