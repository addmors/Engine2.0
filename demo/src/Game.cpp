#include "DemoSession.hpp"
#include "UiPanels.hpp"
#include <imgui.h>
#include <engine/core/Input.hpp>
#include <engine/core/Log.hpp>
#include <engine/platform/Window.hpp>
#include <engine/renderers/Renderer.hpp>
#include <engine/ui/Ui.hpp>

namespace game {

DemoSession::DemoSession(engine::Window& window, engine::Input& input, engine::Ui& ui, engine::Renderer& renderer, const engine::ProjectContext& project)
    : window(window), input(input), ui(ui), renderer(renderer), project(project),
      assetRegistry([&] {
          engine::AssetRegistry assets{project.assetRoot};
          assets.scan();
          return assets;
      }()), assetStore(assetRegistry, &renderer),
      loaded(project.startupScene, assetRegistry, &assetStore)
{
}

DemoSession::~DemoSession()
{
    // Input outlives the world, including when bootstrap or a frame throws.
    input.clearActions();
}

int DemoSession::run(unsigned frameLimit)
{
    panels::initializeWorkspace();
    ImGui::GetIO().IniFilename = nullptr;
    bootstrap();
    while (!window.shouldClose()) {
        update();
        drawUi();
        render();
        renderer.renderUi(ui);
        renderer.present(window);
        if (frameLimit && --frameLimit == 0) { window.requestClose(); }
        ++frameIndex;
    }
    scene.registry().clear();
    assetStore.close();
    adapterStore.close();
    engine::Log::info("Demo AssetStore closed before renderer; references invalidated");
    engine::Log::info("clean exit after {} frames", frameIndex);
    return 0;
}

int run(engine::Window& window, engine::Input& input, engine::Ui& ui, engine::Renderer& renderer, const engine::ProjectContext& project, unsigned frameLimit)
{
    DemoSession session{window, input, ui, renderer, project};
    return session.run(frameLimit);
}

} // namespace game
