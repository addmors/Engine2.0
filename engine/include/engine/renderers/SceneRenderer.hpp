#pragma once
#include <entt/entt.hpp>
#include <span>
#include "engine/scene/Descriptions.hpp"

namespace engine {
class Renderer;

// Resolves resource references for the current pass. Unloaded assets are skipped.
// Resource ownership stays in AssetStore; scene entities own instance state.
void drawSceneResources(Renderer& renderer, const entt::registry& registry);
// Returns the ID table matching this viewport image (entry zero is background).
std::vector<EntityId> drawSceneSelection(Renderer& renderer, const entt::registry& registry, EntityId selected);
std::vector<EntityId> drawSceneSelection(Renderer& renderer, const entt::registry& registry, std::span<const EntityId> selected, EntityId hovered = {});
}
