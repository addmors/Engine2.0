#pragma once
namespace engine {
class Window;
namespace rhi {
class Device;
}
} // namespace engine
namespace selftest {
bool runRhi();
bool runRhiRequests(engine::rhi::Device &renderer, engine::Window &window);
bool runRhiGpu(bool gl);
} // namespace selftest
