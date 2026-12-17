#pragma once

namespace engine {
class Window;

// Stages 3–4: WSI and GPU resource lifetime, without the full scene or ImGui.
[[nodiscard]] bool runVulkanSmoke(Window& window, bool automated);
} // namespace engine
