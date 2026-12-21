#include "engine/renderers/SceneRenderer.hpp"
#include "engine/renderers/Renderer.hpp"
#include "engine/renderers/Components.hpp"
#include "engine/assets/AssetStore.hpp"
#include "engine/scene/Components.hpp"
#include <algorithm>

namespace engine {
void drawSceneResources(Renderer& renderer, const entt::registry& registry)
{
    for (const auto [entity, ref, world] : registry.view<const AssetRef<PrimitiveAsset>, const WorldTransform>().each()) {
        if (const auto* primitive = ref.get(); primitive && primitive->gpu) {
            renderer.draw(InstancedDraw{primitive->gpu, {world.matrix}, glm::vec3{1}});
        }
    }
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

std::vector<EntityId> drawSceneSelection(Renderer& renderer, const entt::registry& registry, EntityId selected)
{
    return drawSceneSelection(renderer, registry, std::span<const EntityId>{&selected, 1});
}

std::vector<EntityId> drawSceneSelection(Renderer& renderer, const entt::registry& registry, std::span<const EntityId> selected, EntityId hovered)
{
    std::vector<EntityId> ids(1);
    for (const auto [entity, id] : registry.view<const EntityId>().each()) {
        const auto* world = registry.try_get<WorldTransform>(entity);
        const auto index = static_cast<uint32_t>(ids.size());
        bool submitted = false;
        const auto submit = [&](MeshHandle mesh, const glm::mat4& model) {
            if (!mesh) { return; }
            renderer.drawSelection({mesh, model, index, std::ranges::find(selected, id) != selected.end(), id == hovered});
            submitted = true;
        };
        if (const auto* ref = registry.try_get<AssetRef<PrimitiveAsset>>(entity); ref && world) {
            if (const auto* asset = ref->get()) { submit(asset->gpu, world->matrix); }
        }
        if (const auto* ref = registry.try_get<AssetRef<ModelAsset>>(entity);
            ref && world && registry.all_of<MeshRenderer>(entity)) {
            if (const auto* asset = ref->get(); asset && !asset->gpu.empty()) {
                submit(asset->gpu.front(), world->matrix);
            }
        }
        if (const auto* ref = registry.try_get<AssetRef<TerrainAsset>>(entity)) {
            if (const auto* asset = ref->get()) {
                const bool ready = std::ranges::all_of(asset->textures, [](const auto& texture) {
                    return texture.get() && texture.get()->gpu;
                });
                if (ready) { submit(asset->gpu, glm::mat4{1}); }
            }
        }
        if (submitted) { ids.push_back(id); }
    }
    renderer.finishSelection();
    return ids;
}
}
