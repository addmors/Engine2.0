#pragma once
#include <entt/entt.hpp>

namespace engine {
class Renderer;

// Resolves resource references for the current pass. Unloaded assets are skipped.
// Resource ownership stays in AssetStore; scene entities own instance state.
void drawSceneResources(Renderer& renderer, const entt::registry& registry);
}
