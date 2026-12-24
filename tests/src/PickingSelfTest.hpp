#pragma once
#include <string>

namespace engine {
class SceneRenderer;
class Window;
class Ui;
}

namespace selftest {
void runPicking(engine::SceneRenderer& renderer, engine::Window& window, engine::Ui& ui, const std::string& root);
}
