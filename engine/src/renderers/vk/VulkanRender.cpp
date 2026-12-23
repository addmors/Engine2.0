#include "VulkanRenderer.hpp"

VULKAN_HPP_DEFAULT_DISPATCH_LOADER_DYNAMIC_STORAGE

namespace engine
{
    std::unique_ptr<Renderer> createVulkanRenderer(Window &window)
    {
        return std::make_unique<VulkanRenderer>(window);
    }


    bool finishVulkanValidation(Renderer &renderer)
    {
        return dynamic_cast<VulkanRenderer &>(renderer).validationPassed();
    }

    std::unique_ptr<Renderer> createVulkanValidationRenderer(
        Window &window, VulkanValidationState &validation, bool automated)
    {
        auto renderer = std::make_unique<VulkanRenderer>(window, validation);
        renderer->init(automated);
        return renderer;
    }

    bool drawVulkanValidationFrame(Renderer &renderer)
    {
        return dynamic_cast<VulkanRenderer &>(renderer).draw();
    }

    void requestVulkanStorageRetirement(Renderer &renderer)
    {
        dynamic_cast<VulkanRenderer &>(renderer).requestStorageRetirement();
    }

    void requestVulkanValidationCapture(Renderer &renderer, const std::string &path)
    {
        dynamic_cast<VulkanRenderer &>(renderer).requestCapture(path);
    }

    VulkanRenderStatistics vulkanRenderStatistics(Renderer &renderer)
    {
        const auto &vk = dynamic_cast<VulkanRenderer &>(renderer);
        return {vk.m_frameCount, vk.m_recreations, vk.m_suspended, vk.m_retired};
    }
} // namespace engine
