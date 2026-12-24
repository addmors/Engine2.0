#include "engine/renderers/clients/ScenePresets.hpp"
#include "engine/assets/Mesh.hpp"
#include "engine/renderers/clients/SceneShaderData.hpp"

namespace engine::presets {
std::vector<rhi::VertexAttribute> vertexLayout() {
    using enum rhi::AttributeType;
    return {{0, Float3, offsetof(Vertex, position)}, {1, Float2, offsetof(Vertex, uv)},
            {2, Float3, offsetof(Vertex, normal)},   {3, Float3, offsetof(Vertex, tangent)},
            {4, Int4, offsetof(Vertex, boneIds)},    {5, Float4, offsetof(Vertex, boneWeights)}};
}
rhi::PipelineDesc surface(rhi::Format color) {
    using namespace rhi;
    PipelineDesc desc;
    desc.m_vertexShader = "static.vert";
    desc.m_fragmentShader = "static.frag";
    desc.m_attributes = vertexLayout();
    desc.m_vertexStride = sizeof(Vertex);
    desc.m_bindings = {{0, BindingType::Uniform},
                       {1, BindingType::Texture, 5, 1},
                       {2, BindingType::Texture, 1, 6},
                       {3, BindingType::Storage}};
    desc.m_constantBytes = sizeof(DrawConstants);
    desc.m_colorFormats = {color};
    return desc;
}
rhi::PipelineDesc terrain(rhi::Format color) {
    return surface(color);
}
rhi::PipelineDesc shadows() {
    auto desc = surface(rhi::Format::Rgba8);
    desc.m_vertexShader = "shadow.vert";
    desc.m_fragmentShader.clear();
    desc.m_colorFormats.clear();
    desc.m_cullBack = false;
    desc.m_depthBias = 1;
    desc.m_slopeBias = 1.75F;
    return desc;
}
rhi::PipelineDesc sky(rhi::Format color) {
    auto desc = surface(color);
    desc.m_vertexShader = "sky.vert";
    desc.m_fragmentShader = "sky.frag";
    desc.m_attributes.clear();
    desc.m_vertexStride = 0;
    desc.m_depthTest = desc.m_depthWrite = desc.m_cullBack = false;
    return desc;
}
rhi::PipelineDesc colliders(rhi::Format color) {
    auto desc = surface(color);
    desc.m_vertexShader = "overlay.vert";
    desc.m_fragmentShader = "overlay.frag";
    desc.m_attributes.resize(1);
    desc.m_blend = true;
    desc.m_depthTest = desc.m_depthWrite = false;
    return desc;
}
rhi::PipelineDesc wireframe(rhi::Format color, bool nativeWireframe) {
    auto desc = colliders(color);
    desc.m_depthTest = true;
    desc.m_wireframe = nativeWireframe;
    desc.m_lines = !nativeWireframe;
    if (!nativeWireframe) {
        desc.m_cullBack = false;
        desc.m_depthBias = 1;
        desc.m_slopeBias = 1.75F;
    }
    return desc;
}
rhi::PipelineDesc picking() {
    auto desc = surface(rhi::Format::Rgba8);
    desc.m_vertexShader = "editor.vert";
    desc.m_fragmentShader = "editor_pick.frag";
    desc.m_attributes.resize(1);
    desc.m_colorFormats = {rhi::Format::R32Uint, rhi::Format::Rgba32Float};
    return desc;
}
rhi::PipelineDesc highlight(rhi::Format color) {
    auto desc = surface(color);
    desc.m_vertexShader = "editor_composite.vert";
    desc.m_fragmentShader = "editor_outline.frag";
    desc.m_attributes.clear();
    desc.m_vertexStride = 0;
    desc.m_bindings = {{0, rhi::BindingType::Texture, 1, 0}};
    desc.m_constantBytes = sizeof(int32_t);
    desc.m_constantStages = rhi::ShaderStage::Fragment;
    desc.m_depthWrite = desc.m_cullBack = false;
    desc.m_depthLessEqual = desc.m_blend = true;
    return desc;
}
} // namespace engine::presets
