#include "engine/renderers/rhi/Device.hpp"
#include "VulkanRhi.hpp"

namespace engine::rhi {
std::unique_ptr<Device> createDevice(Api api, Window &window) {
    return api == Api::OpenGL ? createGlDevice() : createVulkanDevice(window);
}
} // namespace engine::rhi
