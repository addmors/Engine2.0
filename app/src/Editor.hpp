#pragma once
namespace engine { class Window; class Ui; class Renderer; struct ProjectContext; }
namespace editor {
bool testSettings();
int run(engine::Window&, engine::Ui&, engine::Renderer&, const engine::ProjectContext&, unsigned frameLimit, bool verify = false);
}
