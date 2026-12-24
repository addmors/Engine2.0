#include "UiBackend.hpp"
#include "engine/core/Log.hpp"
#include "../renderers/clients/SceneRenderClient.hpp"
#include "../renderers/rhi/VulkanRhi.hpp"
#include "../renderers/vk/VulkanSwapchain.hpp"
#include "../renderers/vk/VulkanUiRenderer.hpp"

#include <stdexcept>
#include <imgui_impl_glfw.h>

namespace engine {
namespace {
class VulkanUiBackend final : public UiBackend {
public:
    VulkanUiBackend(GLFWwindow* window, SceneRenderer& renderer)
        : m_renderer(dynamic_cast<SceneRenderClient&>(renderer)), m_device(dynamic_cast<rhi::VulkanRhi&>(m_renderer.device()))
    {
        if (!ImGui_ImplGlfw_InitForVulkan(window, true)) {
            throw std::runtime_error("ImGui GLFW Vulkan initialization failed");
        }
        try {
            const auto& swapchain = m_device.swapchain();
            m_ui.initialize(m_device.context(), swapchain.getBootstrap().image_format,
                            static_cast<uint32_t>(swapchain.getImages().size()));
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
        m_device.waitFrame();
        m_ui.beginFrame();
        ImGui_ImplGlfw_NewFrame();
    }
    void renderFrame() override
    {
        if (m_ui.needsTextureUpdate()) { m_device.waitIdle(); }
        m_ui.queue();
        m_ui.record(m_device.current());
    }
private:
    SceneRenderClient& m_renderer;
    rhi::VulkanRhi& m_device;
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
