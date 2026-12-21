#pragma once
#include "engine/renderers/vk/VulkanResources.hpp"

namespace engine::vulkan
{
// Format-dependent graphics state. No window or swapchain ownership.
struct VulkanPipelines final
{
    VulkanPipelines(vk::Device device, vk::Format format, vk::DescriptorSetLayout descriptorLayout,
                    vk::DescriptorSetLayout maskLayout, bool nonSolid);
    const vk::UniquePipelineLayout &getLayout() const
    {
        return layout;
    }
    const vk::UniquePipelineLayout &getCompositeLayout() const
    {
        return compositeLayout;
    }
    const vk::UniquePipeline &getPipeline() const
    {
        return pipeline;
    }
    const vk::UniquePipeline &getShadowPipeline() const
    {
        return shadowPipeline;
    }
    const vk::UniquePipeline &getSkyPipeline() const
    {
        return skyPipeline;
    }
    const vk::UniquePipeline &getColliderPipeline() const
    {
        return colliderPipeline;
    }
    const vk::UniquePipeline &getWirePipeline() const
    {
        return wirePipeline;
    }
    const vk::UniquePipeline &getPickPipeline() const
    {
        return pickPipeline;
    }
    const vk::UniquePipeline &getOutlinePipeline() const
    {
        return outlinePipeline;
    }
    VulkanPipelines(const VulkanPipelines &) = delete;
    VulkanPipelines &operator=(const VulkanPipelines &) = delete;

  private:
    vk::UniquePipelineLayout layout, compositeLayout;
    vk::UniquePipeline pipeline;
    vk::UniquePipeline shadowPipeline, skyPipeline, colliderPipeline, wirePipeline;
    vk::UniquePipeline pickPipeline, outlinePipeline;
};
} // namespace engine::vulkan
