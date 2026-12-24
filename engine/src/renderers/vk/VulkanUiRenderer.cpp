#include "VulkanUiRenderer.hpp"
#include <imgui_impl_vulkan.h>
#include <stdexcept>

namespace engine::vulkan
{
VulkanUiRenderer::~VulkanUiRenderer()
{
    shutdown();
}
void VulkanUiRenderer::initialize(const VulkanDevice &context, VkFormat format, uint32_t imageCount)
{
    if (m_uiInitialized)
    {
        throw std::runtime_error("Vulkan UI already initialized");
    }
    m_uiFormat = format;
    ImGui_ImplVulkan_InitInfo info{};
    info.ApiVersion = VK_API_VERSION_1_4;
    info.Instance = context.getInstance().instance;
    info.PhysicalDevice = context.getDevice().physical_device.physical_device;
    info.Device = context.getDevice().device;
    info.QueueFamily = context.getGraphicsFamily();
    info.Queue = static_cast<VkQueue>(context.getGraphics());
    info.DescriptorPoolSize = 128;
    info.MinImageCount = 2;
    info.ImageCount = static_cast<uint32_t>(imageCount);
    info.UseDynamicRendering = true;
    info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    auto &rendering = info.PipelineInfoMain.PipelineRenderingCreateInfo;
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &m_uiFormat;
    rendering.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
    rendering.stencilAttachmentFormat = VK_FORMAT_UNDEFINED;
    info.CheckVkResultFn = [](VkResult result) {
        if (result < 0)
        {
            throw std::runtime_error("ImGui Vulkan: " + vk::to_string(vk::Result{result}));
        }
    };
    try
    {
        if (!ImGui_ImplVulkan_Init(&info))
        {
            throw std::runtime_error("ImGui Vulkan initialization failed");
        }
    }
    catch (...)
    {
        if (ImGui::GetIO().BackendRendererUserData)
        {
            ImGui_ImplVulkan_Shutdown();
        }
        throw;
    }
    m_uiInitialized = true;
    try
    {
        failVulkanAfter("ui");
    }
    catch (...)
    {
        shutdown();
        throw;
    }
}
void VulkanUiRenderer::shutdown()
{
    clearUiData();
    if (m_uiInitialized)
    {
        ImGui_ImplVulkan_Shutdown();
        m_uiInitialized = false;
    }
}
void VulkanUiRenderer::beginFrame()
{
    ImGui_ImplVulkan_NewFrame();
}
void VulkanUiRenderer::clearUiData()
{
    for (auto *list : m_uiData.CmdLists)
    {
        IM_DELETE(list);
    }
    m_uiData.Clear();
}
bool VulkanUiRenderer::needsTextureUpdate() const
{
    const auto* source = ImGui::GetDrawData();
    if (source && source->Textures) {
        for (const auto* texture : *source->Textures) {
            if (texture->Status != ImTextureStatus_OK) { return true; }
        }
    }
    return false;
}
void VulkanUiRenderer::queue()
{
    clearUiData();
    auto *source = ImGui::GetDrawData();
    if (source->Textures)
    {
        bool update = false;
        for (auto *texture : *source->Textures)
        {
            update |= texture->Status != ImTextureStatus_OK;
        }
        if (update)
        {
            // Font atlas updates may replace resources referenced by either frame.
            for (auto *texture : *source->Textures)
            {
                if (texture->Status != ImTextureStatus_OK)
                {
                    ImGui_ImplVulkan_UpdateTexture(texture);
                }
            }
        }
    }
    m_uiData.Valid = source->Valid;
    m_uiData.OwnerViewport = source->OwnerViewport;
    m_uiData.DisplayPos = source->DisplayPos;
    m_uiData.DisplaySize = source->DisplaySize;
    m_uiData.FramebufferScale = source->FramebufferScale;
    m_uiData.TotalIdxCount = source->TotalIdxCount;
    m_uiData.TotalVtxCount = source->TotalVtxCount;
    for (auto *list : source->CmdLists)
    {
        m_uiData.CmdLists.push_back(list->CloneOutput());
    }
    m_uiData.CmdListsCount = m_uiData.CmdLists.Size;
}
void VulkanUiRenderer::record(vk::CommandBuffer command)
{
    if (m_uiData.Valid)
        ImGui_ImplVulkan_RenderDrawData(&m_uiData, static_cast<VkCommandBuffer>(command));
}
} // namespace engine::vulkan
