#pragma once
#include "engine/renderers/vk/VulkanResources.hpp"
#include <VkBootstrap.h>
#include <array>

namespace engine::vulkan
{
// Caller retires GPU work and pending presentation before destruction/replacement.
struct VulkanSwapchain final
{
    VulkanSwapchain(const vkb::Device &device, vk::Device vkDevice, VulkanResources &resources, int width, int height,
                    const VulkanSwapchain *previous);
    ~VulkanSwapchain();
    const auto &getBootstrap() const
    {
        return m_bootstrap;
    }
    const auto &getImages() const
    {
        return m_images;
    }
    const auto &getViews() const
    {
        return m_views;
    }
    const auto &getDepth() const
    {
        return m_depth;
    }
    vk::ResultValue<uint32_t> acquire(uint64_t timeout, vk::Semaphore acquired);
    // Returns true when presentation requires recreation.
    bool present(vk::Queue graphics, vk::Queue queue, uint32_t image);
    void waitPresentations(uint64_t timeout) const;
    VulkanSwapchain(const VulkanSwapchain &) = delete;
    VulkanSwapchain &operator=(const VulkanSwapchain &) = delete;

  private:
    vk::Device m_device;
    vkb::Swapchain m_bootstrap;
    std::vector<vk::Image> m_images;
    std::vector<vk::UniqueImageView> m_views;
    std::array<VulkanImage, 2> m_depth;
    // Presentation semaphores/fences belong to images, not frame contexts.
    std::vector<vk::UniqueSemaphore> m_rendered;
    std::vector<vk::UniqueFence> m_presented;
    std::vector<bool> m_pendingPresent;
};
} // namespace engine::vulkan
