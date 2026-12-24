#include "SceneRenderClient.hpp"
#include "engine/renderers/clients/ScenePresets.hpp"

namespace engine {
const rhi::Pipeline &SceneRenderClient::opaquePipeline() {
    if (!m_opaquePipeline) {
        m_opaquePipeline = m_device->createPipeline(presets::surface(colorFormat()));
    }
    return *m_opaquePipeline;
}
const rhi::Pipeline &SceneRenderClient::shadowPipeline() {
    if (!m_shadowPipeline) {
        m_shadowPipeline = m_device->createPipeline(presets::shadows());
    }
    return *m_shadowPipeline;
}
const rhi::Pipeline &SceneRenderClient::skyPipeline() {
    if (!m_skyPipeline) {
        m_skyPipeline = m_device->createPipeline(presets::sky(colorFormat()));
    }
    return *m_skyPipeline;
}
const rhi::Pipeline &SceneRenderClient::colliderPipeline() {
    if (!m_colliderPipeline) {
        m_colliderPipeline = m_device->createPipeline(presets::colliders(colorFormat()));
    }
    return *m_colliderPipeline;
}
const rhi::Pipeline &SceneRenderClient::wirePipeline() {
    if (!m_wirePipeline) {
        m_wirePipeline = m_device->createPipeline(presets::wireframe(colorFormat(), m_device->wireframeSupported()));
    }
    return *m_wirePipeline;
}
const rhi::Pipeline &SceneRenderClient::pickingPipeline() {
    if (!m_pickPipeline) {
        m_pickPipeline = m_device->createPipeline(presets::picking());
    }
    return *m_pickPipeline;
}
const rhi::Pipeline &SceneRenderClient::highlightPipeline() {
    if (!m_highlightPipeline) {
        m_highlightPipeline = m_device->createPipeline(presets::highlight(colorFormat()));
    }
    return *m_highlightPipeline;
}
} // namespace engine
