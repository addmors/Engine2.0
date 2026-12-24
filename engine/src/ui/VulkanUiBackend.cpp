#include "UiBackend.hpp"
#include "engine/core/Log.hpp"
#include "../renderers/clients/SceneRenderClient.hpp"
#include "../renderers/rhi/VulkanRhi.hpp"
#include "../renderers/vk/VulkanUiRenderer.hpp"

#include <stdexcept>
#include <imgui_impl_glfw.h>

namespace engine {
namespace {
class VulkanUiBackend final : public UiBackend {
public:
    VulkanUiBackend(GLFWwindow* window, SceneRenderer& renderer)
        : m_renderer(dynamic_cast<SceneRenderClient&>(renderer)), m_device(m_renderer.device())
    {
        if (!ImGui_ImplGlfw_InitForVulkan(window, true)) {
            throw std::runtime_error("ImGui GLFW Vulkan initialization failed");
        }
        try {
            m_ui.initialize(rhi::vulkanContext(m_device), rhi::vulkanSurfaceFormat(m_device), rhi::vulkanImageCount(m_device));
        } catch (...) {
            ImGui_ImplGlfw_Shutdown();
            throw;
        }
    }
    ~VulkanUiBackend() override
    {
        try { m_device.waitIdle(); m_renderer.releaseUiTextures(); m_ui.shutdown(); }
        catch (const std::exception& error) { Log::error("ImGui Vulkan shutdown: {}", error.what()); }
        ImGui_ImplGlfw_Shutdown();
    }
    void beginFrame() override
    {
        rhi::vulkanWaitFrame(m_device);
        m_ui.beginFrame();
        ImGui_ImplGlfw_NewFrame();
    }
    void renderFrame() override
    {
        if (m_ui.needsTextureUpdate()) { m_device.waitIdle(); }
        m_ui.queue();
        m_ui.record(rhi::vulkanCommandBuffer(m_device));
    }
private:
    SceneRenderClient& m_renderer;
    rhi::Device& m_device;
    vulkan::VulkanUiRenderer m_ui;
};
} // namespace

std::unique_ptr<UiBackend> createVulkanUiBackend(GLFWwindow* window, SceneRenderer& renderer)
{
    auto backend = std::make_unique<VulkanUiBackend>(window, renderer);
    Log::info("ImGui initialized (docking enabled, Vulkan backend)");
    return backend;
}
} // namespace engine
