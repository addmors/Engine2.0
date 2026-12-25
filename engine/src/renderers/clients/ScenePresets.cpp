#include "engine/renderers/clients/ScenePresets.hpp"
#include "engine/renderers/clients/MeshVertexLayout.hpp"
#include "engine/renderers/clients/SceneShaderData.hpp"

#include <algorithm>
#include <initializer_list>
#include <stdexcept>

namespace engine::presets {
namespace {
template<class T>
void setVertexInput(rhi::PipelineDesc& desc, std::initializer_list<uint32_t> locations) {
    const auto& layout = meshVertexLayout<T>();
    desc.m_vertexStride = layout.m_stride;
    desc.m_attributes.clear();
    for (const auto location : locations) {
        const auto attribute = std::ranges::find(layout.m_attributes, location, &rhi::VertexAttribute::m_location);
        if (attribute == layout.m_attributes.end()) {
            throw std::invalid_argument("Mesh layout is missing an attribute required by the shader");
        }
        desc.m_attributes.push_back(*attribute);
    }
}

rhi::PipelineDesc scenePipeline(rhi::Format color) {
    using namespace rhi;
    PipelineDesc desc;
    desc.m_bindings = {{0, BindingType::Uniform},
                       {1, BindingType::Texture, 5, 1},
                       {2, BindingType::Texture, 1, 6},
                       {3, BindingType::Storage}};
    desc.m_constantBytes = sizeof(DrawConstants);
    desc.m_colorFormats = {color};
    return desc;
}

rhi::PipelineDesc shadowPipeline() {
    auto desc = scenePipeline(rhi::Format::Rgba8);
    desc.m_vertexShader = "shadow.vert";
    desc.m_colorFormats.clear();
    desc.m_cullBack = false;
    desc.m_depthBias = 1;
    desc.m_slopeBias = 1.75F;
    return desc;
}

template<class T>
rhi::PipelineDesc overlayPipeline(rhi::Format color) {
    auto desc = scenePipeline(color);
    desc.m_vertexShader = "overlay.vert";
    desc.m_fragmentShader = "overlay.frag";
    setVertexInput<T>(desc, {0});
    desc.m_blend = true;
    desc.m_depthWrite = false;
    return desc;
}

template<class T>
rhi::PipelineDesc wireframePipeline(rhi::Format color, bool nativeWireframe) {
    auto desc = overlayPipeline<T>(color);
    desc.m_wireframe = nativeWireframe;
    desc.m_lines = !nativeWireframe;
    if (!nativeWireframe) {
        desc.m_cullBack = false;
        desc.m_depthBias = 1;
        desc.m_slopeBias = 1.75F;
    }
    return desc;
}

template<class T>
rhi::PipelineDesc pickingPipeline() {
    auto desc = scenePipeline(rhi::Format::Rgba8);
    desc.m_vertexShader = "editor.vert";
    desc.m_fragmentShader = "editor_pick.frag";
    setVertexInput<T>(desc, {0});
    desc.m_colorFormats = {rhi::Format::R32Uint, rhi::Format::Rgba32Float};
    return desc;
}
} // namespace

rhi::PipelineDesc surface(rhi::Format color) {
    auto desc = scenePipeline(color);
    desc.m_vertexShader = "static.vert";
    desc.m_fragmentShader = "static.frag";
    setVertexInput<Vertex>(desc, {0, 1, 2});
    return desc;
}
rhi::PipelineDesc terrain(rhi::Format color) {
    auto desc = scenePipeline(color);
    desc.m_vertexShader = "terrain.vert";
    desc.m_fragmentShader = "terrain.frag";
    setVertexInput<TerrainVertex>(desc, {0, 1, 2});
    return desc;
}
rhi::PipelineDesc skinned(rhi::Format color, bool deformed) {
    auto desc = scenePipeline(color);
    desc.m_vertexShader = "skinned.vert";
    desc.m_fragmentShader = "skinned.frag";
    if (deformed) {
        setVertexInput<DeformedVertex>(desc, {0, 1, 2, 3});
    } else {
        setVertexInput<Vertex>(desc, {0, 1, 2, 3, 4, 5});
    }
    return desc;
}
rhi::PipelineDesc shadows() {
    auto desc = shadowPipeline();
    setVertexInput<Vertex>(desc, {0});
    return desc;
}
rhi::PipelineDesc terrainShadows() {
    auto desc = shadowPipeline();
    setVertexInput<TerrainVertex>(desc, {0});
    return desc;
}
rhi::PipelineDesc skinnedShadows(bool deformed) {
    auto desc = shadowPipeline();
    desc.m_vertexShader = "skinned_shadow.vert";
    if (deformed) {
        setVertexInput<DeformedVertex>(desc, {0});
    } else {
        setVertexInput<Vertex>(desc, {0, 4, 5});
    }
    return desc;
}
rhi::PipelineDesc sky(rhi::Format color) {
    auto desc = scenePipeline(color);
    desc.m_vertexShader = "sky.vert";
    desc.m_fragmentShader = "sky.frag";
    desc.m_depthTest = desc.m_depthWrite = desc.m_cullBack = false;
    return desc;
}
rhi::PipelineDesc colliders(rhi::Format color) {
    auto desc = overlayPipeline<Vertex>(color);
    desc.m_depthTest = false;
    return desc;
}
rhi::PipelineDesc wireframe(rhi::Format color, bool nativeWireframe) {
    return wireframePipeline<Vertex>(color, nativeWireframe);
}
rhi::PipelineDesc terrainWireframe(rhi::Format color, bool nativeWireframe) {
    return wireframePipeline<TerrainVertex>(color, nativeWireframe);
}
rhi::PipelineDesc picking() {
    return pickingPipeline<Vertex>();
}
rhi::PipelineDesc terrainPicking() {
    return pickingPipeline<TerrainVertex>();
}
rhi::PipelineDesc highlight(rhi::Format color) {
    auto desc = scenePipeline(color);
    desc.m_vertexShader = "editor_composite.vert";
    desc.m_fragmentShader = "editor_outline.frag";
    desc.m_bindings = {{0, rhi::BindingType::Texture, 1, 0}};
    desc.m_constantBytes = sizeof(int32_t);
    desc.m_constantStages = rhi::ShaderStage::Fragment;
    desc.m_depthWrite = desc.m_cullBack = false;
    desc.m_depthLessEqual = desc.m_blend = true;
    return desc;
}
} // namespace engine::presets
