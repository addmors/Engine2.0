#include "UiBackend.hpp"
#include "engine/core/Log.hpp"

#include <stdexcept>
#include <string>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

namespace engine {
namespace {
class GlUiBackend final : public UiBackend {
public:
    GlUiBackend(GLFWwindow* window, std::string_view glslVersion)
    {
        if (!ImGui_ImplGlfw_InitForOpenGL(window, true)) {
            throw std::runtime_error("ImGui GLFW OpenGL initialization failed");
        }
        try {
            const std::string version(glslVersion);
            if (!ImGui_ImplOpenGL3_Init(version.empty() ? nullptr : version.c_str())) {
                throw std::runtime_error("ImGui OpenGL3 initialization failed");
            }
        } catch (...) {
            ImGui_ImplGlfw_Shutdown();
            throw;
        }
    }
    ~GlUiBackend() override
    {
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplGlfw_Shutdown();
    }
    void beginFrame() override
    {
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
    }
    void renderFrame() override
    {
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    }
};
} // namespace

std::unique_ptr<UiBackend> createGlUiBackend(GLFWwindow* window, std::string_view glslVersion)
{
    auto backend = std::make_unique<GlUiBackend>(window, glslVersion);
    Log::info("ImGui initialized (docking enabled, OpenGL3 backend)");
    return backend;
}
} // namespace engine
