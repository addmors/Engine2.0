#include "../renderers/clients/SceneRenderClient.hpp"
#include "../renderers/rhi/VulkanRhi.hpp"
#include <imgui.h>
#include <imgui_impl_vulkan.h>

namespace engine::rhi {
unsigned glTextureName(const Texture &texture);
}

namespace engine {
uintptr_t registerUiTexture(rhi::Device &device, const rhi::Texture &texture, const rhi::Sampler &sampler) {
    if (!ImGui::GetCurrentContext() || !ImGui::GetIO().BackendRendererUserData) {
        return 0;
    }
    if (device.api() == rhi::Api::OpenGL) {
        return rhi::glTextureName(texture);
    }
    const auto& vkSampler = dynamic_cast<const rhi::VkSamplerObject&>(sampler);
    const auto& vkTexture = dynamic_cast<const rhi::VkTextureObject&>(texture);
    return reinterpret_cast<uintptr_t>(ImGui_ImplVulkan_AddTexture(
        static_cast<VkSampler>(*vkSampler.m_sampler), static_cast<VkImageView>(vkTexture.m_view),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL));
}
void unregisterUiTexture(rhi::Device &device, uintptr_t texture) {
    if (device.api() == rhi::Api::Vulkan && ImGui::GetCurrentContext() && ImGui::GetIO().BackendRendererUserData) {
        ImGui_ImplVulkan_RemoveTexture(reinterpret_cast<VkDescriptorSet>(texture));
    }
}
} // namespace engine
