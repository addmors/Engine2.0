#pragma once
namespace engine { class Renderer; class Window; }
namespace selftest {
bool runAssetStore();
bool runAssetGpu(engine::Window& window, engine::Renderer& renderer);
}
