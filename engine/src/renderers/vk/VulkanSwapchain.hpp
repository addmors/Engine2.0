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
        return bootstrap;
    }
    const auto &getImages() const
    {
        return images;
    }
    const auto &getViews() const
    {
        return views;
    }
    const auto &getDepth() const
    {
        return depth;
    }
    vk::ResultValue<uint32_t> acquire(uint64_t timeout, vk::Semaphore acquired);
    // Returns true when presentation requires recreation.
    bool present(vk::Queue graphics, vk::Queue queue, uint32_t image);
    void waitPresentations(uint64_t timeout) const;
    VulkanSwapchain(const VulkanSwapchain &) = delete;
    VulkanSwapchain &operator=(const VulkanSwapchain &) = delete;

  private:
    vk::Device m_device;
    vkb::Swapchain bootstrap;
    std::vector<vk::Image> images;
    std::vector<vk::UniqueImageView> views;
    std::array<VulkanImage, 2> depth;
    // Presentation semaphores/fences belong to images, not frame contexts.
    std::vector<vk::UniqueSemaphore> rendered;
    std::vector<vk::UniqueFence> presented;
    std::vector<bool> pendingPresent;
};
} // namespace engine::vulkan
