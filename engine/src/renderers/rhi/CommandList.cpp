#include "engine/renderers/rhi/CommandList.hpp"

#include <stdexcept>

namespace engine::rhi {

void CommandList::bindVertexBuffer(const Buffer &) {
    throw std::logic_error("Vertex buffer overrides are unsupported");
}

void CommandList::dispatch(const Pipeline &, const Bindings &, std::span<const std::byte>, uint32_t, uint32_t) {
    throw std::logic_error("Compute dispatch is unsupported");
}

void CommandList::computeToVertex(const Buffer &) {
    throw std::logic_error("Compute buffer synchronization is unsupported");
}

void execute(CommandList &commands, const DrawCommand &draw) {
    if (!draw.m_draw.m_count || !draw.m_draw.m_instances) {
        return;
    }
    if (!draw.m_pipeline) {
        throw std::invalid_argument("RHI draw requires a pipeline");
    }
    if (!draw.m_geometry && draw.m_draw.m_vertexOffset) {
        throw std::invalid_argument("RHI vertex offset requires indexed geometry");
    }
    commands.bindPipeline(*draw.m_pipeline);
    if (draw.m_bindings) {
        commands.bindResources(*draw.m_bindings);
    }
    if (!draw.m_constants.empty()) {
        commands.setConstants(draw.m_constants);
    }
    if (draw.m_geometry) {
        commands.bindGeometry(*draw.m_geometry);
        if (draw.m_vertices) {
            commands.bindVertexBuffer(*draw.m_vertices);
        }
        commands.drawIndexed(draw.m_draw);
    } else {
        commands.draw(draw.m_draw);
    }
}

} // namespace engine::rhi
