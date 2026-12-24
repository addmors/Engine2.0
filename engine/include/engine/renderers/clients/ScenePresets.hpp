#pragma once
#include "engine/renderers/rhi/Device.hpp"
#include "engine/renderers/clients/SceneShaderData.hpp"

namespace engine::presets {
std::vector<rhi::VertexAttribute> vertexLayout();
rhi::PipelineDesc surface(rhi::Format color);
rhi::PipelineDesc terrain(rhi::Format color);
rhi::PipelineDesc shadows();
rhi::PipelineDesc sky(rhi::Format color);
rhi::PipelineDesc colliders(rhi::Format color);
rhi::PipelineDesc wireframe(rhi::Format color, bool nativeWireframe);
rhi::PipelineDesc picking();
rhi::PipelineDesc highlight(rhi::Format color);
} // namespace engine::presets
