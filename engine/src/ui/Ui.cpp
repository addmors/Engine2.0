#include "engine/ui/Ui.hpp"

#include <stdexcept>

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include "engine/core/Log.hpp"
#include "engine/renderers/Renderer.hpp"
#include "engine/ui/VulkanUi.hpp"

namespace engine {

Ui::Ui(GLFWwindow* window, std::string_view glslVersion)
    : m_window(window)
{
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;

    ImGui::StyleColorsDark();

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glslVersion.empty() ? nullptr : glslVersion.data());

    Log::info("ImGui initialized (docking enabled, OpenGL3 backend)");
}

Ui::Ui(GLFWwindow* window, Renderer& renderer)
    : m_window(window), m_vulkanRenderer(&renderer)
{
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_DockingEnable;
    ImGui::StyleColorsDark();
    if (!ImGui_ImplGlfw_InitForVulkan(window, true)) {
        ImGui::DestroyContext();
        throw std::runtime_error("ImGui GLFW Vulkan initialization failed");
    }
    try {
        initializeVulkanUi(renderer);
    } catch (...) {
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        throw;
    }
    Log::info("ImGui initialized (docking enabled, Vulkan backend)");
}

Ui::~Ui()
{
    if (m_vulkanRenderer) {
        try { shutdownVulkanUi(*m_vulkanRenderer); }
        catch (const std::exception& error) { Log::error("ImGui Vulkan shutdown: {}", error.what()); }
    }
    else { ImGui_ImplOpenGL3_Shutdown(); }
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
}

void Ui::beginFrame() const
{
    if (m_vulkanRenderer) { beginVulkanUiFrame(*m_vulkanRenderer); }
    else { ImGui_ImplOpenGL3_NewFrame(); }
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
}

void Ui::renderFrame() const
{
    ImGui::Render();
    if (m_vulkanRenderer) { renderVulkanUi(*m_vulkanRenderer); }
    else { ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData()); }
}

} // namespace engine
