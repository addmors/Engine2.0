#include "../clients/SceneRenderClient.hpp"
#include "../rhi/VulkanRhi.hpp"
#include "engine/renderers/vk/VulkanRender.hpp"
#include <stdexcept>

namespace engine {
std::unique_ptr<SceneRenderer> createVulkanSceneRenderer(Window &window) {
    return std::make_unique<SceneRenderClient>(std::make_unique<rhi::VulkanRhi>(window));
}
bool finishVulkanValidation(SceneRenderer &renderer) {
    return dynamic_cast<rhi::VulkanRhi &>(renderer.device()).valid();
}
std::unique_ptr<SceneRenderer> createVulkanValidationRenderer(Window &window, VulkanValidationState &validation,
                                                         bool automated) {
    auto renderer = std::make_unique<SceneRenderClient>(std::make_unique<rhi::VulkanRhi>(window, &validation, automated));
    const auto initialized = renderer->init();
    if (!initialized) {
        throw std::runtime_error(initialized.error().message);
    }
    return renderer;
}
bool drawVulkanValidationFrame(SceneRenderer &renderer, Window &window) {
    auto &forward = dynamic_cast<SceneRenderClient &>(renderer);
    if (!forward.finishFrame()) {
        return false;
    }
    forward.device().present(window);
    return true;
}
void requestVulkanStorageRetirement(SceneRenderer &renderer) {
    dynamic_cast<SceneRenderClient &>(renderer).requestStorageRetirement();
}
void requestVulkanValidationCapture(SceneRenderer &renderer, const std::string &path) {
    dynamic_cast<SceneRenderClient &>(renderer).requestCapture(path);
}
VulkanRenderStatistics vulkanRenderStatistics(SceneRenderer &renderer) {
    auto result = dynamic_cast<rhi::VulkanRhi &>(renderer.device()).statistics();
    result.retired = dynamic_cast<SceneRenderClient &>(renderer).retiredBuffers();
    return result;
}
} // namespace engine
