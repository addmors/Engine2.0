#pragma once
#include <memory>

namespace engine {
class Window;
class Renderer;
// Window must outlive the renderer. Call init before uploading resources.
[[nodiscard]] std::unique_ptr<Renderer> createVulkanRenderer(Window& window);

} // namespace engine
