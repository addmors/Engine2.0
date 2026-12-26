#include "Editor.hpp"
#include <engine/assets/AssetRegistry.hpp>
#include <iostream>
#include <engine/application/Application.hpp>
#include <engine/application/ApplicationHost.hpp>
#include <stdexcept>

namespace {
int run(const engine::application::LaunchOptions& options)
{
    if (!options.project) { throw std::runtime_error("A project is required"); }
    engine::ApplicationHost host{engine::application::windowDescription(options)};
    const int result = editor::run(host, *options.project, options.frameLimit);
    return host.finish() ? result : 1;
}
} // namespace

int main(int argc, char* argv[])
{
    if (argc == 4 && std::string_view{argv[1]} == "--import-model") {
        try {
            engine::AssetRegistry registry{argv[2]};
            const auto id = registry.importModel(argv[3]);
            std::cout << registry.source(id) << '\n';
            return 0;
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    return engine::application::run(argc, argv, engine::application::ApplicationKind::Editor,
        std::filesystem::path{CANDY_ASSETS_DIR}.parent_path() / "editor.candy.yaml", run);
}
