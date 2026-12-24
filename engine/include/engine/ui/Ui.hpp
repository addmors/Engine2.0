#pragma once

#include <memory>
#include <string_view>

struct GLFWwindow;

namespace engine {

class SceneRenderer;
class UiBackend;

// Owns the Dear ImGui context and GLFW/renderer backend lifecycle.
// The Vulkan renderer must be initialized first and outlive this object.
class Ui final {
public:
    explicit Ui(GLFWwindow* window, std::string_view glslVersion = {});
    Ui(GLFWwindow* window, SceneRenderer& renderer);
    ~Ui();

    Ui(const Ui&) = delete;
    Ui& operator=(const Ui&) = delete;
    Ui(Ui&&) = delete;
    Ui& operator=(Ui&&) = delete;

    void beginFrame() const;
    void renderFrame() const;
    void discardFrame() const;

private:
    std::unique_ptr<UiBackend> m_backend;
};

} // namespace engine
