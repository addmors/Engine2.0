#include "SceneRenderClient.hpp"
#include "engine/renderers/clients/ScenePresets.hpp"

namespace engine {
using rhi::Device;
using rhi::Format;

const SceneRenderClient::Shader SceneRenderClient::m_surfaceShader{Layout::Mesh, {
    {PassKind::Opaque, [](Format f, const Device &) { return presets::surface(f); }},
    {PassKind::Shadow, [](Format, const Device &) { return presets::shadows(); }},
    {PassKind::Wire, [](Format f, const Device &d) { return presets::wireframe(f, d.wireframeSupported()); }},
    {PassKind::Picking, [](Format, const Device &) { return presets::picking(); }},
    {PassKind::Collider, [](Format f, const Device &) { return presets::colliders(f); }},
}};

const SceneRenderClient::Shader SceneRenderClient::m_terrainShader{Layout::Terrain, {
    {PassKind::Opaque, [](Format f, const Device &) { return presets::terrain(f); }},
    {PassKind::Shadow, [](Format, const Device &) { return presets::terrainShadows(); }},
    {PassKind::Wire, [](Format f, const Device &d) { return presets::terrainWireframe(f, d.wireframeSupported()); }},
    {PassKind::Picking, [](Format, const Device &) { return presets::terrainPicking(); }},
}};

const SceneRenderClient::Shader SceneRenderClient::m_skinnedShader{Layout::Mesh, {
    {PassKind::Opaque, [](Format f, const Device &d) { return presets::skinned(f, d.supportsCompute()); }},
    {PassKind::Shadow, [](Format, const Device &d) { return presets::skinnedShadows(d.supportsCompute()); }},
}};

const SceneRenderClient::Shader SceneRenderClient::m_skyShader{Layout::Fullscreen, {
    {PassKind::Sky, [](Format f, const Device &) { return presets::sky(f); }},
}};

const SceneRenderClient::Shader SceneRenderClient::m_highlightShader{Layout::Fullscreen, {
    {PassKind::Highlight, [](Format f, const Device &) { return presets::highlight(f); }},
}};

const rhi::Pipeline &SceneRenderClient::pipeline(PassKind pass, const Shader &shader) {
    // Every preset fixes its vertex layout and raster state. Device capabilities are
    // constant for the cache lifetime. Only window/viewport color formats can vary.
    const auto format = pass == PassKind::Shadow ? Format::Depth32 :
                        pass == PassKind::Picking ? Format::R32Uint : colorFormat();
    const PipelineKey key{pass, &shader, format};
    if (const auto it = m_pipelines.find(key); it != m_pipelines.end()) {
        return *it->second;
    }

    const auto describe = shader.m_variants.at(pass);
    auto created = m_device->createPipeline(describe(format, *m_device));
    return *m_pipelines.emplace(key, std::move(created)).first->second;
}
} // namespace engine
