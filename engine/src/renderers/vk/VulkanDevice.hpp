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
        return m_instance;
    }
    const VkSurfaceKHR &getSurface() const
    {
        return m_surface;
    }
    const vkb::Device &getDevice() const
    {
        return m_device;
    }
    const vk::Device &getVkDevice() const
    {
        return m_vkDevice;
    }
    const vk::Queue &getGraphics() const
    {
        return m_graphics;
    }
    const vk::Queue &getPresent() const
    {
        return m_present;
    }
    const uint32_t &getGraphicsFamily() const
    {
        return m_graphicsFamily;
    }
    const bool &getNonSolid() const
    {
        return m_nonSolid;
    }

  private:
    vkb::Instance m_instance;
    VkSurfaceKHR m_surface = VK_NULL_HANDLE;
    vkb::Device m_device;
    vk::Device m_vkDevice;
    vk::Queue m_graphics, m_present;
    uint32_t m_graphicsFamily = 0;
    bool m_nonSolid = false;
};
} // namespace engine::vulkan
