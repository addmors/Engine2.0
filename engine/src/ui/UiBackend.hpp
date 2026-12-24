#pragma once

#include <memory>
#include <string_view>

struct GLFWwindow;

namespace engine {
class SceneRenderer;

// Owns platform and graphics backend initialization for an existing ImGui context.
class UiBackend {
public:
    virtual ~UiBackend() = default;
    virtual void beginFrame() = 0;
    virtual void renderFrame() = 0;
};

std::unique_ptr<UiBackend> createGlUiBackend(GLFWwindow* window, std::string_view glslVersion);
std::unique_ptr<UiBackend> createVulkanUiBackend(GLFWwindow* window, SceneRenderer& renderer);
} // namespace engine
