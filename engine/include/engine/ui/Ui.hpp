#pragma once

#include <string_view>

struct GLFWwindow;

namespace engine {

class Renderer;

// Owns the Dear ImGui context and GLFW/renderer backend lifecycle.
// The Vulkan renderer must be initialized first and outlive this object.
class Ui final {
public:
    explicit Ui(GLFWwindow* window, std::string_view glslVersion = {});
    Ui(GLFWwindow* window, Renderer& renderer);
    ~Ui();

    Ui(const Ui&) = delete;
    Ui& operator=(const Ui&) = delete;
    Ui(Ui&&) = delete;
    Ui& operator=(Ui&&) = delete;

    void beginFrame() const;
    void renderFrame() const;

private:
    GLFWwindow* m_window = nullptr;
    Renderer* m_vulkanRenderer = nullptr;
};

} // namespace engine
