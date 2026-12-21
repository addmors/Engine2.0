#pragma once
#include "VulkanDevice.hpp"
#include <functional>
#include <imgui.h>

namespace engine::vulkan
{
// Owns the ImGui Vulkan backend and cloned draw data. Synchronization is supplied by the coordinator.
class VulkanUiRenderer final
{
  public:
    VulkanUiRenderer() = default;
    ~VulkanUiRenderer();
    VulkanUiRenderer(const VulkanUiRenderer &) = delete;
    VulkanUiRenderer &operator=(const VulkanUiRenderer &) = delete;
    void initialize(const VulkanDevice &context, VkFormat format, uint32_t imageCount);
    void shutdown();
    void beginFrame();
    void discard() { clearUiData(); }
    void queue(const std::function<void()> &waitForFrames);
    void record(vk::CommandBuffer command);
    bool initialized() const
    {
        return m_uiInitialized;
    }
    VkFormat format() const
    {
        return m_uiFormat;
    }

  private:
    void clearUiData();
    ImDrawData m_uiData;
    VkFormat m_uiFormat = VK_FORMAT_UNDEFINED;
    bool m_uiInitialized = false;
};
} // namespace engine::vulkan
