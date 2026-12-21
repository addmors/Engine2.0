#pragma once
#include <atomic>
#include <memory>
#include <string>

namespace engine {
class Renderer;
class Window;

// Must outlive the renderer to include destruction diagnostics.
struct VulkanValidationState {
    std::atomic_uint errors{0};
    std::atomic_uint warnings{0};
};
struct VulkanRenderStatistics {
    unsigned frames;
    unsigned recreations;
    unsigned suspended;
    unsigned retired;
};
[[nodiscard]] bool finishVulkanValidation(Renderer& renderer);
// Diagnostic renderer with bounded waits and optional resource lifetime exercise.
[[nodiscard]] std::unique_ptr<Renderer> createVulkanValidationRenderer(
    Window& window, VulkanValidationState& validation, bool automated);
// Retire storage on the next successful frame while retaining its allocation until the fence.
void requestVulkanStorageRetirement(Renderer& renderer);
void requestVulkanValidationCapture(Renderer& renderer, const std::string& path);
[[nodiscard]] bool drawVulkanValidationFrame(Renderer& renderer);
[[nodiscard]] VulkanRenderStatistics vulkanRenderStatistics(Renderer& renderer);
} // namespace engine
