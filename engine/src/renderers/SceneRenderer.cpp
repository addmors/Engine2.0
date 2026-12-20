#include "engine/renderers/SceneRenderer.hpp"
#include "engine/renderers/Renderer.hpp"
#include "engine/renderers/Components.hpp"
#include "engine/assets/AssetStore.hpp"
#include "engine/scene/Components.hpp"

namespace engine {
void drawSceneResources(Renderer& renderer, const entt::registry& registry)
{
    const auto models = registry.view<const MeshRenderer, const WorldTransform, const AssetRef<ModelAsset>>();
    for (const auto [entity, visual, world, ref] : models.each()) {
        const auto* model = ref.get();
        if (model && !model->gpu.empty()) {
            renderer.draw(InstancedDraw{model->gpu.front(), {world.matrix}, visual.color});
        }
    }
    for (const auto [entity, ref] : registry.view<const AssetRef<TerrainAsset>>().each()) {
        const auto* terrain = ref.get();
        if (!terrain || !terrain->gpu) { continue; }
        TerrainDraw draw{terrain->gpu, {}};
        bool ready = true;
        for (size_t i = 0; i < terrain->textures.size(); ++i) {
            const auto* texture = terrain->textures[i].get();
            if (!texture || !texture->gpu) { ready = false; break; }
            draw.textures[i] = texture->gpu;
        }
        if (ready) { renderer.draw(draw); }
    }
}
}
