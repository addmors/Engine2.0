#include <engine/application/ApplicationHost.hpp>
#include <engine/renderers/vk/VulkanRender.hpp>
#include <engine/renderers/vk/VulkanValidation.hpp>
#include <stdexcept>
#include <utility>

namespace engine {
ApplicationHost::ApplicationHost(const WindowDesc& desc) : m_vulkan(desc.api == WindowApi::Vulkan), m_window(desc)
{
    if (desc.api == WindowApi::Vulkan) {
        m_renderer = createVulkanSceneRenderer(m_window);
    } else {
        auto result = createSceneRenderer(RenderBackend::OpenGL);
        if (!result) { throw std::runtime_error(result.error().message); }
        m_renderer = std::move(*result);
    }
    m_window.setInputListener(&m_input);
    if (auto result = m_renderer->init(); !result) {
        throw std::runtime_error(result.error().message);
    }
    if (desc.api == WindowApi::Vulkan) {
        m_ui = std::make_unique<Ui>(m_window.handle(), *m_renderer);
    } else {
        m_ui = std::make_unique<Ui>(m_window.handle());
    }
}
ApplicationHost::~ApplicationHost() = default;

unsigned ApplicationHost::run(const LoopCallbacks& callbacks, unsigned frameLimit)
{
    unsigned frames = 0;
    while (!frameLimit || frames < frameLimit) {
        m_input.beginFrame();
        Window::pollEvents();
        m_input.dispatchActions();
        if (m_window.shouldClose()) {
            if (!callbacks.closeRequested) { break; }
            glfwSetWindowShouldClose(m_window.handle(), GLFW_FALSE);
            callbacks.closeRequested();
        }
        if (callbacks.update && !callbacks.update()) { break; }
        const bool ready = !callbacks.beforeFrame || callbacks.beforeFrame();
        const auto [width, height] = m_window.framebufferSize();
        if (!ready || width <= 0 || height <= 0 ||
            glfwGetWindowAttrib(m_window.handle(), GLFW_ICONIFIED)) {
            if (callbacks.suspended) { callbacks.suspended(); }
            glfwWaitEventsTimeout(0.05);
            continue;
        }
        m_renderer->resize(width, height);
        callbacks.frame();
        m_renderer->present(m_window);
        if (callbacks.afterPresent) { callbacks.afterPresent(); }
        ++frames;
    }
    return frames;
}

bool ApplicationHost::finish()
{
    m_ui.reset();
    return !m_vulkan || finishVulkanValidation(*m_renderer);
}
} // namespace engine
