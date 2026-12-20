#pragma once

#include <engine/core/Input.hpp>
#include <engine/platform/Window.hpp>
#include <engine/renderers/Renderer.hpp>
#include <engine/ui/Ui.hpp>
#include <memory>

namespace engine {

// Owns the platform/render/UI lifetime for demo, editor and test consumers.
// Input callbacks are installed before ImGui; destruction runs in reverse order.
class ApplicationHost final {
public:
    explicit ApplicationHost(const WindowDesc& desc);
    ~ApplicationHost();
    ApplicationHost(const ApplicationHost&) = delete;
    ApplicationHost& operator=(const ApplicationHost&) = delete;

    Window& window() { return m_window; }
    Input& input() { return m_input; }
    Renderer& renderer() { return *m_renderer; }
    Ui& ui() { return *m_ui; }
    // Release UI before the Vulkan validation/shutdown check.
    [[nodiscard]] bool finish();

private:
    bool m_vulkan;
    Window m_window;
    Input m_input;
    std::unique_ptr<Renderer> m_renderer;
    std::unique_ptr<Ui> m_ui;
};

} // namespace engine
