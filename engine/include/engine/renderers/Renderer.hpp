#pragma once
#include "engine/renderers/rhi/Device.hpp"

namespace engine {
// The renderer executes GPU requests. Scene features are clients of this API.
using Renderer = rhi::Device;

inline std::unique_ptr<Renderer> createRenderer(rhi::Api api, Window &window) {
    return rhi::createDevice(api, window);
}
} // namespace engine
