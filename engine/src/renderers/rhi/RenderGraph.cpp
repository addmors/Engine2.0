#include "engine/renderers/rhi/RenderGraph.hpp"

#include <stdexcept>
#include <utility>
#include <algorithm>

namespace engine::rhi
{

    void RenderGraph::import(const Texture &texture, Access initialAccess)
    {
        if (!m_imports.emplace(&texture, initialAccess).second)
        {
            throw std::invalid_argument("Render graph imports the same texture twice");
        }
    }

    void RenderGraph::add(RasterPass pass)
    {
        if (!pass.m_target || !pass.m_target->m_width || !pass.m_target->m_height)
        {
            throw std::invalid_argument("Render graph pass requires a nonempty target: " + pass.m_name);
        }
        m_passes.push_back(std::move(pass));
    }

    void RenderGraph::execute(CommandList &commands) const
    {
        auto states = m_imports;
        for (const auto &pass : m_passes)
        {
            for (const auto &resource : pass.m_resources)
            {
                auto &before = states.at(resource.m_texture);
                // Attachment writes require a dependency even when the layout stays
                // unchanged. Consecutive sampled reads need no barrier.
                if (before != resource.m_access || before != Access::Sampled)
                {
                    commands.transition(*resource.m_texture, before, resource.m_access);
                }
                before = resource.m_access;
            }
            commands.beginRendering(*pass.m_target, pass.m_clear);
            std::ranges::for_each(pass.m_draws, [&](const auto &draw) { rhi::execute(commands, draw); });
            commands.endRendering();
        }
    }

} // namespace engine::rhi
