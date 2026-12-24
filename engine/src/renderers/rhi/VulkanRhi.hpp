#pragma once
#include "engine/renderers/rhi/Device.hpp"
#include "../vk/VulkanDevice.hpp"

namespace engine::rhi {
std::unique_ptr<Device> createVulkanDevice(Window &window, VulkanValidationState *validation = nullptr,
                                           bool automated = false);
const vulkan::VulkanDevice &vulkanContext(Device &device);
vk::CommandBuffer vulkanCommandBuffer(Device &device);
vk::ImageView vulkanImageView(const Texture &texture);
vk::Sampler vulkanSampler(const Sampler &sampler);
VkFormat vulkanSurfaceFormat(Device &device);
uint32_t vulkanImageCount(Device &device);
void vulkanWaitFrame(Device &device);
bool vulkanValidationPassed(Device &device);
VulkanRenderStatistics vulkanStatistics(Device &device);
Window &vulkanWindow(Device &device);
} // namespace engine::rhi
