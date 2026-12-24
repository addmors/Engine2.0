#pragma once

namespace engine {
class Input;
class Ui;
class Window;
class SceneRenderer;
struct ProjectContext;
}

namespace game {

// The interactive scene until the window closes: renderer/asset bootstrap,
// per-frame input/player/ragdoll/camera/animation/IK-reach/render and the
// overlay panels. Expects window + its input listener + the ImGui context to
// be alive for the duration (main wires the input listener before Ui init).
int run(engine::Window& window, engine::Input& input, engine::Ui& ui, engine::SceneRenderer& renderer, const engine::ProjectContext& project, unsigned frameLimit = 0);

} // namespace game
