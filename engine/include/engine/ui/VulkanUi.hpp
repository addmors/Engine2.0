#pragma once

namespace engine {
class Renderer;
void initializeVulkanUi(Renderer& renderer);
void shutdownVulkanUi(Renderer& renderer);
void beginVulkanUiFrame(Renderer& renderer);
void renderVulkanUi(Renderer& renderer);
} // namespace engine
