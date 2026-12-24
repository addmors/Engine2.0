#include "engine/ui/Ui.hpp"
#include "UiBackend.hpp"

#include <imgui.h>

namespace engine {
namespace {
void createContext()
{
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_DockingEnable;
    ImGui::StyleColorsDark();
}
} // namespace

Ui::Ui(GLFWwindow* window, std::string_view glslVersion)
{
    createContext();
    try {
        m_backend = createGlUiBackend(window, glslVersion);
    } catch (...) {
        ImGui::DestroyContext();
        throw;
    }
}

Ui::Ui(GLFWwindow* window, SceneRenderer& renderer)
{
    createContext();
    try {
        m_backend = createVulkanUiBackend(window, renderer);
    } catch (...) {
        ImGui::DestroyContext();
        throw;
    }
}

Ui::~Ui()
{
    m_backend.reset();
    ImGui::DestroyContext();
}

void Ui::beginFrame() const
{
    m_backend->beginFrame();
    ImGui::NewFrame();
}

void Ui::renderFrame() const
{
    ImGui::Render();
    m_backend->renderFrame();
}
void Ui::discardFrame() const
{
    ImGui::EndFrame();
}
} // namespace engine
