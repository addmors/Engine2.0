#pragma once
#include <memory>
#include <string>

namespace engine {
class Window;
class Renderer;
// Window must outlive the renderer. Call init before uploading resources.
[[nodiscard]] std::unique_ptr<Renderer> createVulkanRenderer(Window& window);

void requestVulkanValidationCapture(Renderer& renderer, const std::string& path);
bool finishVulkanValidation(Renderer& renderer);

// WSI and GPU resource lifetime validation without the full scene or ImGui.
[[nodiscard]] bool runVulkanSmoke(Window& window, bool automated);
} // namespace engine
