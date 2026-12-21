#pragma once

namespace engine {
class Window;

// WSI and GPU resource lifetime validation without the full scene or ImGui.
[[nodiscard]] bool runVulkanSmoke(Window& window, bool automated);
} // namespace engine
