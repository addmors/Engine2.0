#pragma once
#include <memory>

namespace engine {
class Window;
class SceneRenderer;
// Window must outlive the renderer. Call init before uploading resources.
[[nodiscard]] std::unique_ptr<SceneRenderer> createVulkanSceneRenderer(Window& window);

} // namespace engine
