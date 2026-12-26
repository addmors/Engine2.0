#include "engine/assets/Components.hpp"
#include "engine/renderers/SceneRenderer.hpp"
#include "engine/scene/Descriptions.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include "engine/assets/AssetStore.hpp"
#include "engine/scene/Components.hpp"
#include "engine/scene/systems/TransformSystem.hpp"
#include <algorithm>

namespace engine
{
    namespace
    {
        entt::entity firstWithComponent(const entt::registry &registry, const char *type, EntityId selected = {})
        {
            const EntityDescription *first = nullptr;
            entt::entity match = entt::null;
            for (const auto [entity, description] : registry.view<const EntityDescription>().each())
            {
                if (description.components.contains(type) && (!selected || description.id == selected) &&
                    (!first || description.id < first->id))
                {
                    first = &description;
                    match = entity;
                }
            }
            return match;
        }

        void applyMaterial(MeshDraw &draw, const MaterialAsset &material)
        {
            draw.color = material.m_definition.m_color;
            draw.material = material.m_definition.m_pbr;
            for (size_t i = 0; i < materialMapCount; ++i)
            {
                if (const auto *texture = material.m_maps[i].get()) { draw.m_maps[i] = texture->gpu; }
            }
        }

        MeshDraw surfaceDraw(const entt::registry &registry, entt::entity entity)
        {
            MeshDraw draw;
            draw.model = worldMatrix(registry, entity);
            const auto *surface = registry.try_get<SceneSurface>(entity);
            if (!surface)
            {
                return draw;
            }
            if (const auto *material = surface->m_material.get())
            {
                applyMaterial(draw, *material);
                return draw;
            }
            const auto &components = registry.get<EntityDescription>(entity).components;
            if (const auto it = components.find("Material"); it != components.end())
            {
                const auto &material = it->second;
                draw.color = std::get<glm::vec3>(property(material, "color"));
                draw.material = {std::get<float>(property(material, "metallic")), std::get<float>(property(material, "roughness"))};
                if (const auto *albedo = surface->m_albedo.get())
                {
                    draw.m_maps[static_cast<size_t>(MaterialMap::Albedo)] = albedo->gpu;
                }
            }
            return draw;
        }

        MeshHandle terrainLod(const TerrainChunk &chunk, float nearDistance, glm::vec3 cameraPosition)
        {
            const auto delta = cameraPosition - glm::clamp(cameraPosition, chunk.m_bounds.min, chunk.m_bounds.max);
            const auto distanceSquared = glm::dot(delta, delta);
            const auto nearSquared = nearDistance * nearDistance;
            const size_t lod = distanceSquared < nearSquared ? 0 : distanceSquared < 4 * nearSquared ? 1
                                                                                                     : 2;
            return chunk.m_lods[lod];
        }
    }

    bool applySceneCamera(Environment &environment, const entt::registry &registry, float aspect, EntityId camera)
    {
        const auto entity = firstWithComponent(registry, "Camera", camera);
        if (entity == entt::null)
        {
            return false;
        }
        const auto &description = registry.get<EntityDescription>(entity).components.at("Camera");
        const auto world = worldMatrix(registry, entity);
        environment.cameraPosition = glm::vec3{world[3]};
        environment.view = glm::lookAt(environment.cameraPosition,
                                       environment.cameraPosition - glm::normalize(glm::vec3{world[2]}), glm::normalize(glm::vec3{world[1]}));
        environment.projection = glm::perspective(glm::radians(std::get<float>(property(description, "fov"))), aspect,
                                                  std::get<float>(property(description, "near")), std::get<float>(property(description, "far")));
        return true;
    }

    void applySceneLighting(Environment &environment, const entt::registry &registry)
    {
        const auto light = firstWithComponent(registry, "Light");
        if (light != entt::null)
        {
            const auto &description = registry.get<EntityDescription>(light).components.at("Light");
            environment.sunDirection = -glm::normalize(glm::vec3{worldMatrix(registry, light)[2]});
            environment.sunColor = std::get<glm::vec3>(property(description, "color")) *
                                   std::get<float>(property(description, "intensity"));
        }
        const auto ambient = firstWithComponent(registry, "Environment");
        if (ambient != entt::null)
        {
            const auto &description = registry.get<EntityDescription>(ambient).components.at("Environment");
            environment.ambient = std::get<glm::vec3>(property(description, "ambient"));
        }
    }

    glm::mat4 sceneLightView(glm::vec3 direction, glm::vec3 target)
    {
        direction = glm::normalize(direction);
        const auto up = std::abs(direction.y) > 0.99F ? glm::vec3{0, 0, 1} : glm::vec3{0, 1, 0};
        return glm::lookAt(target - direction * 100.0F, target, up);
    }

    void drawSceneResources(SceneRenderer &renderer, const entt::registry &registry, glm::vec3 cameraPosition)
    {
        for (const auto [entity, ref] : registry.view<const AssetRef<PrimitiveAsset>>().each())
        {
            if (const auto *primitive = ref.get(); primitive && primitive->gpu)
            {
                auto draw = surfaceDraw(registry, entity);
                draw.mesh = primitive->gpu;
                renderer.draw(draw);
            }
        }

        for (const auto [entity, ref] : registry.view<const AssetRef<ModelAsset>>().each())
        {
            if (const auto *model = ref.get())
            {
                const auto surface = surfaceDraw(registry, entity);
                const bool useImported = !registry.all_of<SceneSurface>(entity);
                for (size_t i = 0; i < model->gpu.size(); ++i)
                {
                    auto draw = surface;
                    draw.mesh = model->gpu[i];
                    const auto material = model->cpu.meshes()[i].materialIndex;
                    if (useImported)
                    {
                        if (const auto *asset = model->m_materials.at(material).get()) { applyMaterial(draw, *asset); }
                    }
                    renderer.draw(draw);
                }
            }
        }
        for (const auto [entity, placeholder] : registry.view<const ModelPlaceholder>().each())
        {
            if (const auto *mesh = placeholder.m_mesh.get(); mesh && mesh->gpu)
            {
                renderer.draw(MeshDraw{mesh->gpu, worldMatrix(registry, entity), {1.0F, 0.0F, 1.0F}});
            }
        }
        for (const auto [entity, ref] : registry.view<const AssetRef<TerrainAsset>>().each())
        {
            const auto *terrain = ref.get();
            if (!terrain || terrain->m_chunks.empty())
            {
                continue;
            }
            TerrainDraw draw{};
            bool ready = true;
            for (size_t i = 0; i < terrain->textures.size(); ++i)
            {
                const auto *texture = terrain->textures[i].get();
                if (!texture || !texture->gpu)
                {
                    ready = false;
                    break;
                }
                draw.textures[i] = texture->gpu;
            }
            if (!ready)
            {
                continue;
            }
            for (const auto &chunk : terrain->m_chunks)
            {
                draw.mesh = terrainLod(chunk, terrain->m_lodDistance, cameraPosition);
                renderer.draw(draw);
            }
        }
    }

    std::vector<EntityId> drawSceneSelection(SceneRenderer &renderer, const entt::registry &registry, EntityId selected)
    {
        return drawSceneSelection(renderer, registry, std::span<const EntityId>{&selected, 1});
    }

    std::vector<EntityId> drawSceneSelection(SceneRenderer &renderer, const entt::registry &registry,
                                             std::span<const EntityId> selected, EntityId hovered, glm::vec3 cameraPosition)
    {
        std::vector<EntityId> ids(1);
        for (const auto [entity, id] : registry.view<const EntityId>().each())
        {
            const auto index = static_cast<uint32_t>(ids.size());
            bool submitted = false;
            const auto submit = [&](MeshHandle mesh, const glm::mat4 &model)
            {
                if (!mesh)
                {
                    return;
                }
                renderer.drawSelection({mesh, model, index, std::ranges::find(selected, id) != selected.end(), id == hovered});
                submitted = true;
            };
            if (const auto *ref = registry.try_get<AssetRef<PrimitiveAsset>>(entity))
            {
                if (const auto *asset = ref->get())
                {
                    submit(asset->gpu, worldMatrix(registry, entity));
                }
            }
            if (const auto *ref = registry.try_get<AssetRef<ModelAsset>>(entity))
            {
                if (const auto *asset = ref->get())
                {
                    const auto model = worldMatrix(registry, entity);
                    for (const auto mesh : asset->gpu)
                    {
                        submit(mesh, model);
                    }
                }
            }
            if (const auto *placeholder = registry.try_get<ModelPlaceholder>(entity))
            {
                if (const auto *mesh = placeholder->m_mesh.get())
                {
                    submit(mesh->gpu, worldMatrix(registry, entity));
                }
            }
            if (const auto *ref = registry.try_get<AssetRef<TerrainAsset>>(entity))
            {
                if (const auto *asset = ref->get())
                {
                    const bool ready = std::ranges::all_of(asset->textures, [](const auto &texture)
                                                           { return texture.get() && texture.get()->gpu; });
                    if (ready)
                    {
                        for (const auto &chunk : asset->m_chunks)
                        {
                            submit(terrainLod(chunk, asset->m_lodDistance, cameraPosition), glm::mat4{1});
                        }
                    }
                }
            }
            if (submitted)
            {
                ids.push_back(id);
            }
        }
        renderer.finishSelection();
        return ids;
    }
}
