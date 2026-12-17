#pragma once

namespace engine {
class Window;

// Stage 3 only: triangle/WSI, without scene resources or ImGui.
[[nodiscard]] bool runVulkanSmoke(Window& window, bool automated);
} // namespace engine
