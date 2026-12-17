#pragma once
#include <memory>

namespace engine {
class Window;
class Renderer;
// Window must outlive the renderer. Call init before uploading resources.
[[nodiscard]] std::unique_ptr<Renderer> createVulkanRenderer(Window& window);

// Stages 3–4: WSI and GPU resource lifetime, without the full scene or ImGui.
[[nodiscard]] bool runVulkanSmoke(Window& window, bool automated);
} // namespace engine
