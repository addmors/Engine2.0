#pragma once
#define VULKAN_HPP_DISPATCH_LOADER_DYNAMIC 1
#include <VkBootstrap.h>
#include <engine/renderers/vk/VulkanValidation.hpp>
#include <vulkan/vulkan.hpp>

namespace engine
{
class Window;
}
namespace engine::vulkan
{
using Validation = VulkanValidationState;

void failVulkanAfter(const char *stage);
// Instance, surface and logical device have one lifetime, longer than all GPU components.
class VulkanDevice final
{
  public:
    VulkanDevice() = default;
    ~VulkanDevice()
    {
        reset();
    }
    VulkanDevice(const VulkanDevice &) = delete;
    VulkanDevice &operator=(const VulkanDevice &) = delete;
    void initialize(Window &window, Validation &validationState, bool automated);
    void reset() noexcept;
    const vkb::Instance &getInstance() const
    {
        return instance;
    }
    const VkSurfaceKHR &getSurface() const
    {
        return surface;
    }
    const vkb::Device &getDevice() const
    {
        return device;
    }
    const vk::Device &getVkDevice() const
    {
        return vkDevice;
    }
    const vk::Queue &getGraphics() const
    {
        return graphics;
    }
    const vk::Queue &getPresent() const
    {
        return present;
    }
    const uint32_t &getGraphicsFamily() const
    {
        return graphicsFamily;
    }
    const bool &getNonSolid() const
    {
        return nonSolid;
    }

  private:
    vkb::Instance instance;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    vkb::Device device;
    vk::Device vkDevice;
    vk::Queue graphics, present;
    uint32_t graphicsFamily = 0;
    bool nonSolid = false;
};
} // namespace engine::vulkan
