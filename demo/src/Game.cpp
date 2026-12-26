#include "DemoSession.hpp"
#include "UiPanels.hpp"
#include <imgui.h>
#include <engine/core/Input.hpp>
#include <engine/core/Log.hpp>
#include <engine/platform/Window.hpp>
#include <engine/renderers/SceneRenderer.hpp>
#include <engine/ui/Ui.hpp>

namespace game {

DemoSession::DemoSession(engine::ApplicationHost& host, const engine::ProjectContext& sourceProject)
    : m_host(host), m_window(host.window()), m_input(host.input()), m_ui(host.ui()), m_renderer(host.sceneRenderer()), m_project(sourceProject),
      m_assetRegistry([&] {
          engine::AssetRegistry assets{sourceProject.assetRoot};
          assets.scan(true);
          return assets;
      }()), m_assetStore(m_assetRegistry, &m_renderer),
      m_runtime(engine::SceneDocument::load(sourceProject.startupScene, &m_assetRegistry), &m_assetStore)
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
    m_host.run({
        .frame = [this] {
            update();
            drawUi();
            render();
            m_renderer.renderUi(m_ui);
        },
        .afterPresent = [this] { ++m_frameIndex; }
    }, frameLimit);
    m_scene.registry().clear();
    m_assetStore.close();
    m_adapterStore.close();
    engine::Log::info("Demo AssetStore closed before renderer; references invalidated");
    engine::Log::info("clean exit after {} frames", m_frameIndex);
    return 0;
}

int run(engine::ApplicationHost& host, const engine::ProjectContext& project, unsigned frameLimit)
{
    DemoSession session{host, project};
    return session.run(frameLimit);
}

} // namespace game
