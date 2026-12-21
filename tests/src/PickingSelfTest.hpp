#pragma once
#include <string>

namespace engine {
class Renderer;
class Window;
class Ui;
}

namespace selftest {
void runPicking(engine::Renderer& renderer, engine::Window& window, engine::Ui& ui, const std::string& root);
}
