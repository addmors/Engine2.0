#pragma once
namespace engine { class SceneRenderer; class Window; }
namespace selftest {
bool runAssetStore();
bool runAssetGpu(engine::Window& window, engine::SceneRenderer& renderer);
}
