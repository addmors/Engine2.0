#pragma once

#include <engine/core/Time.hpp>
#include <engine/scene/SceneDocument.hpp>
#include <engine/project/ProjectContext.hpp>
#include <engine/renderers/Camera.hpp>
#include <engine/scene/Scene.hpp>
#include "Game.hpp"

namespace game {

// Owns the demo world; platform services outlive the session.
class DemoSession final {
public:
    DemoSession(engine::Window& window, engine::Input& input, engine::Ui& ui, engine::Renderer& renderer, const engine::ProjectContext& project);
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

    engine::Window& window;
    engine::Input& input;
    engine::Ui& ui;
    engine::Renderer& renderer;
    engine::ProjectContext project;
    engine::AssetRegistry assetRegistry;
    engine::AssetStore assetStore;
    engine::AssetRegistry adapterRegistry{CANDY_ASSETS_DIR};
    engine::AssetStore adapterStore{adapterRegistry, &renderer};
    engine::SceneInstance loaded;
    engine::SceneDocument& document = loaded.document;
    engine::Scene& scene = *loaded.runtime;
    entt::registry& registry = scene.registry();
    engine::PhysicsWorld* physics = nullptr;
    entt::entity terrainEntity = entt::null;
    entt::entity avatar = entt::null;
    engine::Camera camera;
    engine::FrameClock clock;
    int frameIndex = 0;
    bool rendererReady = false;
    int viewportWidth = 1;
    int viewportHeight = 1;
};

} // namespace game
