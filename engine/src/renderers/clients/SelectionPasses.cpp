#include "SceneRenderClient.hpp"
#include <algorithm>

namespace engine {
void SceneRenderClient::addSelectionPasses(rhi::RenderGraph &graph, const rhi::RenderTarget &target,
                                           const rhi::Bindings &sceneBindings, std::vector<DrawConstants> &constants,
                                           const std::array<int32_t, 2> &channels, const rhi::Bindings &maskBindings) {
    using namespace rhi;
    graph.import(*m_pickColor, Access::Undefined);
    graph.import(*m_pickMask, Access::Undefined);
    graph.import(*m_pickDepth, Access::Undefined);
    RasterPass picking{"Picking ID and mask",
                       m_pickTarget.get(),
                       {{m_pickColor.get(), Access::ColorAttachment},
                        {m_pickMask.get(), Access::ColorAttachment},
                        {m_pickDepth.get(), Access::DepthAttachment}},
                       {}};
    picking.m_clear.m_color = {0, 0, 0, 0};
    constants.reserve(m_selection.size());
    for (const auto &item : m_selection) {
        if (!item.mesh || item.mesh.value > m_meshes.size() || !m_meshes[item.mesh.value - 1].m_geometry) {
            continue;
        }
        DrawConstants draw;
        draw.m_model = item.model;
        draw.m_objectId = item.objectId;
        draw.m_instanced = item.selected ? 1U : 0U;
        draw.m_hovered = item.hovered ? 1U : 0U;
        constants.push_back(draw);
        const auto &mesh = m_meshes[item.mesh.value - 1];
        const auto *geometry = mesh.m_geometry.get();
        picking.m_draws.push_back({&pipeline(PassKind::Picking, *mesh.m_shader),
                                   geometry,
                                   &sceneBindings,
                                   std::as_bytes(std::span{&constants.back(), 1}),
                                   {geometry->m_indexCount}});
    }
    graph.add(std::move(picking));
    RasterPass highlight{"Highlight",
                         &target,
                         {{m_pickMask.get(), Access::Sampled},
                          {target.m_colors.front(), Access::ColorAttachment},
                          {target.m_depth, Access::DepthAttachment}},
                         {}};
    highlight.m_clear.m_clearColorEnabled = highlight.m_clear.m_clearDepthEnabled = false;
    for (const auto &channel : channels) {
        const bool active = std::any_of(m_selection.begin(), m_selection.end(), [channel](const SelectionDraw &item) {
            return channel == 0 ? item.selected : item.hovered && !item.selected;
        });
        if (active) {
            highlight.m_draws.push_back(
                {&pipeline(PassKind::Highlight, m_highlightShader), nullptr, &maskBindings, std::as_bytes(std::span{&channel, 1}), {3}});
        }
    }
    if (!highlight.m_draws.empty()) {
        graph.add(std::move(highlight));
    }
}
} // namespace engine
