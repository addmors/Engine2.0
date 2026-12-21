#include "UiBackend.hpp"
#include "engine/core/Log.hpp"
#include "../renderers/vk/VulkanRenderer.hpp"

#include <stdexcept>
#include <imgui_impl_glfw.h>

namespace engine {
namespace {
class VulkanUiBackend final : public UiBackend {
public:
    VulkanUiBackend(GLFWwindow* window, Renderer& renderer)
        : m_renderer(dynamic_cast<VulkanRenderer&>(renderer))
    {
        if (!ImGui_ImplGlfw_InitForVulkan(window, true)) {
            throw std::runtime_error("ImGui GLFW Vulkan initialization failed");
        }
        try {
            m_renderer.initializeUi();
        } catch (...) {
            ImGui_ImplGlfw_Shutdown();
            throw;
        }
    }
    ~VulkanUiBackend() override
    {
        try { m_renderer.shutdownUi(); }
        catch (const std::exception& error) { Log::error("ImGui Vulkan shutdown: {}", error.what()); }
        ImGui_ImplGlfw_Shutdown();
    }
    void beginFrame() override
    {
        m_renderer.beginUiFrame();
        ImGui_ImplGlfw_NewFrame();
    }
    void renderFrame() override
    {
        m_renderer.queueUi();
    }
private:
    VulkanRenderer& m_renderer;
};
} // namespace

std::unique_ptr<UiBackend> createVulkanUiBackend(GLFWwindow* window, Renderer& renderer)
{
    auto backend = std::make_unique<VulkanUiBackend>(window, renderer);
    Log::info("ImGui initialized (docking enabled, Vulkan backend)");
    return backend;
}
} // namespace engine
