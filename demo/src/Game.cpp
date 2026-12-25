#include "DemoSession.hpp"
#include "UiPanels.hpp"
#include "systems/PropSystem.hpp"
#include <imgui.h>
#include <engine/core/Input.hpp>
#include <engine/core/Log.hpp>
#include <engine/platform/Window.hpp>
#include <engine/renderers/SceneRenderer.hpp>
#include <engine/ui/Ui.hpp>

namespace game {

DemoSession::DemoSession(engine::Window& sourceWindow, engine::Input& sourceInput, engine::Ui& sourceUi, engine::SceneRenderer& sourceRenderer, const engine::ProjectContext& sourceProject)
    : m_window(sourceWindow), m_input(sourceInput), m_ui(sourceUi), m_renderer(sourceRenderer), m_project(sourceProject),
      m_assetRegistry([&] {
          engine::AssetRegistry assets{sourceProject.assetRoot};
          assets.scan(true);
          return assets;
      }()), m_assetStore(m_assetRegistry, &sourceRenderer),
      m_loaded(sourceProject.startupScene, m_assetRegistry, &m_assetStore)
{
}

DemoSession::~DemoSession()
{
    // Input outlives the world, including when bootstrap or a frame throws.
    m_input.clearActions();
}

int DemoSession::run(unsigned frameLimit)
{
    panels::initializeWorkspace();
    ImGui::GetIO().IniFilename = nullptr;
    bootstrap();
    while (!m_window.shouldClose()) {
        update();
        drawUi();
        syncPropTransforms(m_scene);
        render();
        m_renderer.renderUi(m_ui);
        m_renderer.present(m_window);
        if (frameLimit && --frameLimit == 0) { m_window.requestClose(); }
        ++m_frameIndex;
    }
    m_scene.registry().clear();
    m_assetStore.close();
    m_adapterStore.close();
    engine::Log::info("Demo AssetStore closed before renderer; references invalidated");
    engine::Log::info("clean exit after {} frames", m_frameIndex);
    return 0;
}

int run(engine::Window& window, engine::Input& input, engine::Ui& ui, engine::SceneRenderer& renderer, const engine::ProjectContext& project, unsigned frameLimit)
{
    DemoSession session{window, input, ui, renderer, project};
    return session.run(frameLimit);
}

} // namespace game
