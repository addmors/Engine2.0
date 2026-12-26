#pragma once

#include <engine/core/Time.hpp>
#include <engine/scene/RuntimeWorld.hpp>
#include <engine/application/ApplicationHost.hpp>
#include <engine/project/ProjectContext.hpp>
#include <engine/renderers/Camera.hpp>
#include <engine/scene/Scene.hpp>
#include "Game.hpp"

namespace game {

// Owns the demo world; platform services outlive the session.
class DemoSession final {
public:
    DemoSession(engine::ApplicationHost& host, const engine::ProjectContext& project);
    ~DemoSession();
    DemoSession(const DemoSession&) = delete;
    DemoSession& operator=(const DemoSession&) = delete;
    int run(unsigned frameLimit);

private:
    void bootstrap();
    void update();
    void render();
    void drawUi();
    void crossFadeAvatarTo(size_t clipIndex);
    void resolveLocomotionClip();

    engine::ApplicationHost& m_host;
    engine::Window& m_window;
    engine::Input& m_input;
    engine::Ui& m_ui;
    engine::SceneRenderer& m_renderer;
    engine::ProjectContext m_project;
    engine::AssetRegistry m_assetRegistry;
    engine::AssetStore m_assetStore;
    engine::AssetRegistry m_adapterRegistry{CANDY_ASSETS_DIR};
    engine::AssetStore m_adapterStore{m_adapterRegistry, &m_renderer};
    engine::RuntimeWorld m_runtime;
    const engine::SceneDocument& m_document = m_runtime.instance().document;
    engine::Scene& m_scene = m_runtime.scene();
    entt::registry& m_registry = m_scene.registry();
    engine::PhysicsWorld* m_physics = nullptr;
    entt::entity m_terrainEntity = entt::null;
    entt::entity m_avatar = entt::null;
    engine::Camera m_camera;
    engine::FrameClock m_clock;
    int m_frameIndex = 0;
    bool m_hasSceneCamera = false;
    bool m_rendererReady = false;
    int m_viewportWidth = 1;
    int m_viewportHeight = 1;
};

} // namespace game
