#pragma once

namespace engine {
class Window;
class Renderer;
}

namespace selftest {

// Headless suites (assets, animation, IK solver + physics sensor, physics
// simulation, player grounding probe, scene graph, ragdoll) — no GL context
// required. True = all passed.
[[nodiscard]] bool runHeadless();

// Full GL pipeline render + screenshot dump for manual verification; needs a
// live window with its GL surface. True = passed.
[[nodiscard]] bool runRenderer(engine::Window& window, engine::Renderer* graphics = nullptr, const char* artifactDirectory = "artifacts/vulkan-baseline");

} // namespace selftest
