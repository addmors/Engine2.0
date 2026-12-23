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
        return m_layout;
    }
    const vk::UniquePipelineLayout &getCompositeLayout() const
    {
        return m_compositeLayout;
    }
    const vk::UniquePipeline &getPipeline() const
    {
        return m_pipeline;
    }
    const vk::UniquePipeline &getShadowPipeline() const
    {
        return m_shadowPipeline;
    }
    const vk::UniquePipeline &getSkyPipeline() const
    {
        return m_skyPipeline;
    }
    const vk::UniquePipeline &getColliderPipeline() const
    {
        return m_colliderPipeline;
    }
    const vk::UniquePipeline &getWirePipeline() const
    {
        return m_wirePipeline;
    }
    const vk::UniquePipeline &getPickPipeline() const
    {
        return m_pickPipeline;
    }
    const vk::UniquePipeline &getOutlinePipeline() const
    {
        return m_outlinePipeline;
    }
    VulkanPipelines(const VulkanPipelines &) = delete;
    VulkanPipelines &operator=(const VulkanPipelines &) = delete;

  private:
    vk::UniquePipelineLayout m_layout, m_compositeLayout;
    vk::UniquePipeline m_pipeline;
    vk::UniquePipeline m_shadowPipeline, m_skyPipeline, m_colliderPipeline, m_wirePipeline;
    vk::UniquePipeline m_pickPipeline, m_outlinePipeline;
};
} // namespace engine::vulkan
