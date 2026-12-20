#include <engine/application/ApplicationHost.hpp>
#include <engine/renderers/vk/VulkanSmoke.hpp>
#include <stdexcept>
#include <utility>

namespace engine {
ApplicationHost::ApplicationHost(const WindowDesc& desc) : m_vulkan(desc.api == WindowApi::Vulkan), m_window(desc)
{
    if (desc.api == WindowApi::Vulkan) {
        m_renderer = createVulkanRenderer(m_window);
    } else {
        auto result = createRenderer(RenderBackend::OpenGL);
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

bool ApplicationHost::finish()
{
    m_ui.reset();
    return !m_vulkan || finishVulkanValidation(*m_renderer);
}
} // namespace engine
