#pragma once
#include "engine/renderers/rhi/Device.hpp"

namespace engine::presets {
rhi::PipelineDesc surface(rhi::Format color);
rhi::PipelineDesc terrain(rhi::Format color);
rhi::PipelineDesc skinned(rhi::Format color, bool deformed);
rhi::PipelineDesc shadows();
rhi::PipelineDesc terrainShadows();
rhi::PipelineDesc skinnedShadows(bool deformed);
rhi::PipelineDesc sky(rhi::Format color);
rhi::PipelineDesc colliders(rhi::Format color);
rhi::PipelineDesc wireframe(rhi::Format color, bool nativeWireframe);
rhi::PipelineDesc terrainWireframe(rhi::Format color, bool nativeWireframe);
rhi::PipelineDesc picking();
rhi::PipelineDesc terrainPicking();
rhi::PipelineDesc highlight(rhi::Format color);
} // namespace engine::presets
