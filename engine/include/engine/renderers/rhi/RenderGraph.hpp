#pragma once

#include "engine/renderers/rhi/CommandList.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace engine::rhi {

struct ResourceUse {
    const Texture *m_texture = nullptr;
    Access m_access = Access::Undefined;
};

struct RasterPass {
    std::string m_name;
    const RenderTarget *m_target = nullptr;
    std::vector<ResourceUse> m_resources;
    std::vector<DrawCommand> m_draws;
    ClearValue m_clear;
};

// Ordered raster graph: dependencies follow resource uses in declaration order.
// Owns pass descriptions, borrows backend views and constant data until execute.
// No callbacks, resource lookup functions or implicit feature switches.
class RenderGraph {
  public:
    void import(const Texture &texture, Access initialAccess);
    void add(RasterPass pass);
    // Execute in declaration order. Errors stop execution; earlier commands remain recorded.
    void execute(CommandList &commands) const;

  private:
    std::unordered_map<const Texture *, Access> m_imports;
    std::vector<RasterPass> m_passes;
};

} // namespace engine::rhi
