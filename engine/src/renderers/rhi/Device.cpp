#include "engine/renderers/rhi/Device.hpp"
#include "VulkanRhi.hpp"

namespace engine::rhi {
std::unique_ptr<Device> createDevice(Api api, Window &window) {
    if (api == Api::OpenGL) {
        return createGlDevice();
    }
    return std::make_unique<VulkanRhi>(window);
}
} // namespace engine::rhi
