#include <engine/geometry/Primitives.hpp>
#include "engine/assets/AssetStore.hpp"
#include "engine/renderers/SceneRenderer.hpp"
#include <stdexcept>
#include "engine/geometry/Primitives.hpp"

namespace engine
{
    AssetStore::AssetStore(const AssetRegistry &registry, SceneRenderer *renderer)
        : m_registry(registry), m_renderer(renderer) {}
    AssetStore::~AssetStore()
    {
        // Explicit close reports device errors. Destruction must still release CPU
        // data on device loss; remaining allocations belong to the renderer.
        try
        {
            close();
        }
        catch (...)
        {
        }
    }

    AssetRef<TextureAsset> AssetStore::texture(const AssetId &id)
    {
        auto &slot = m_textures[id];
        if (!slot)
        {
            slot = std::make_shared<AssetSlot<TextureAsset>>();
        }
        if (slot->state != AssetState::Unloaded)
        {
            return {id, slot};
        }
        slot->state = AssetState::Loading;
        try
        {
            const auto &record = m_registry.find(id);
            if (record.type != AssetType::Texture)
            {
                throw std::runtime_error("Asset type mismatch: expected texture");
            }
            auto image = loadImage(m_registry.source(id).string(), 4);
            if (!image)
            {
                throw std::runtime_error(image.error().message);
            }
            slot->data.emplace(TextureAsset{std::move(*image), {}});
            if (m_renderer)
            {
                slot->data->gpu = m_renderer->createTexture(slot->data->cpu, record.srgb);
                if (!slot->data->gpu)
                {
                    throw std::runtime_error("Texture upload returned an invalid handle");
                }
            }
            slot->state = AssetState::Ready;
        }
        catch (const std::exception &error)
        {
            slot->data.reset();
            slot->error = "Asset " + id.string() + ": " + error.what();
            slot->state = AssetState::Failed;
        }
        return {id, slot};
    }
    AssetRef<ModelAsset> AssetStore::model(const AssetId &id)
    {
        auto &slot = m_models[id];
        if (!slot)
        {
            slot = std::make_shared<AssetSlot<ModelAsset>>();
        }
        if (slot->state != AssetState::Unloaded)
        {
            return {id, slot};
        }
        slot->state = AssetState::Loading;
        try
        {
            if (m_registry.find(id).type != AssetType::Model)
            {
                throw std::runtime_error("Asset type mismatch: expected model");
            }
            auto model = Model::loadFromFile(m_registry.source(id).string());
            if (!model)
            {
                throw std::runtime_error(model.error().message);
            }
            slot->data.emplace(ModelAsset{std::move(*model), {}});
            auto &data = *slot->data;
            data.gpu.reserve(data.cpu.meshes().size());
            if (m_renderer)
            {
                for (const auto &mesh : data.cpu.meshes())
                {
                    const auto handle = m_renderer->uploadMesh(mesh);
                    if (!handle)
                    {
                        throw std::runtime_error("Mesh upload returned an invalid handle");
                    }
                    data.gpu.push_back(handle);
                }
            }
            slot->state = AssetState::Ready;
        }
        catch (const std::exception &error)
        {
            if (m_renderer && slot->data)
            {
                for (auto handle : slot->data->gpu)
                {
                    m_renderer->releaseMesh(handle);
                }
            }
            slot->data.reset();
            slot->error = "Asset " + id.string() + ": " + error.what();
            slot->state = AssetState::Failed;
        }
        return {id, slot};
    }
    AssetRef<TerrainAsset> AssetStore::terrain(const AssetId &id)
    {
        auto &slot = m_terrains[id];
        if (!slot)
        {
            slot = std::make_shared<AssetSlot<TerrainAsset>>();
        }
        if (slot->state != AssetState::Unloaded)
        {
            return {id, slot};
        }
        slot->state = AssetState::Loading;
        try
        {
            if (m_registry.find(id).type != AssetType::Terrain)
            {
                throw std::runtime_error("Asset type mismatch: expected terrain");
            }
            auto definition = TerrainDefinition::load(m_registry.source(id));
            auto heights = definition.build(m_registry);
            auto mesh = generateTerrainMesh(heights);
            slot->data.emplace(TerrainAsset{std::move(definition), std::move(heights), std::move(mesh), {}, {}});
            auto &data = *slot->data;
            for (size_t i = 0; i < data.textures.size(); ++i)
            {
                data.textures[i] = texture(data.definition.textures[i]);
                if (!data.textures[i].get())
                {
                    throw std::runtime_error(data.textures[i].error());
                }
            }
            if (m_renderer)
            {
                data.gpu = m_renderer->uploadMesh(data.mesh);
                if (!data.gpu)
                {
                    throw std::runtime_error("Terrain upload returned an invalid handle");
                }
            }
            slot->state = AssetState::Ready;
        }
        catch (const std::exception &error)
        {
            if (m_renderer && slot->data && slot->data->gpu)
            {
                m_renderer->releaseMesh(slot->data->gpu);
            }
            slot->data.reset();
            slot->error = "Asset " + id.string() + ": " + error.what();
            slot->state = AssetState::Failed;
        }
        return {id, slot};
    }
    void AssetStore::releaseTerrain(AssetSlot<TerrainAsset> &slot)
    {
        if (slot.data && m_renderer && slot.data->gpu)
        {
            m_renderer->releaseMesh(slot.data->gpu);
        }
        slot = {};
    }
    void AssetStore::release(const AssetId &id)
    {
        // Heightmaps may only have CPU data, without an entry in m_textures.
        const auto record = m_registry.records().find(id);
        if (m_textures.contains(id)
            || (record != m_registry.records().end() && record->second.type == AssetType::Texture))
        {
            // Invalidate dependents before releasing their texture handles.
            for (const auto &[terrainId, terrainSlot] : m_terrains)
            {
                if (!terrainSlot->data)
                {
                    continue;
                }
                bool dependent = terrainSlot->data->definition.heightmap == id;
                for (const auto &ref : terrainSlot->data->textures)
                {
                    if (ref.id() == id)
                    {
                        dependent = true;
                        break;
                    }
                }
                if (dependent)
                {
                    releaseTerrain(*terrainSlot);
                }
            }
        }
        if (const auto it = m_terrains.find(id); it != m_terrains.end())
        {
            releaseTerrain(*it->second);
        }
        if (const auto it = m_textures.find(id); it != m_textures.end())
        {
            auto &slot = *it->second;
            if (slot.data && m_renderer && slot.data->gpu)
            {
                m_renderer->releaseTexture(slot.data->gpu);
            }
            slot = {};
        }
        if (const auto it = m_models.find(id); it != m_models.end())
        {
            auto &slot = *it->second;
            if (slot.data && m_renderer)
            {
                for (auto handle : slot.data->gpu)
                {
                    m_renderer->releaseMesh(handle);
                }
            }
            slot = {};
        }
    }
    AssetRef<PrimitiveAsset> AssetStore::primitive(const std::string &shape)
    {
        if (shape != "box" && shape != "sphere" && shape != "cylinder")
        {
            throw std::runtime_error("Unknown primitive shape");
        }
        auto &slot = m_primitives[shape];
        if (!slot)
        {
            slot = std::make_shared<AssetSlot<PrimitiveAsset>>();
        }
        if (slot->state == AssetState::Ready)
        {
            return {{}, slot};
        }
        auto mesh = shape == "box"      ? makeBoxMesh(glm::vec3{0.5F})
                    : shape == "sphere" ? makeSphereMesh(0.5F)
                                        : makeCylinderMesh(0.5F, 0.5F);
        const auto gpu = m_renderer ? m_renderer->uploadMesh(mesh) : MeshHandle{};
        if (m_renderer && !gpu)
        {
            throw std::runtime_error("Primitive upload failed");
        }
        slot->data.emplace(PrimitiveAsset{std::move(mesh), gpu});
        slot->state = AssetState::Ready;
        return {{}, slot};
    }
    void AssetStore::close()
    {
        for (auto &[shape, slot] : m_primitives)
        {
            if (slot->data && m_renderer && slot->data->gpu)
            {
                m_renderer->releaseMesh(slot->data->gpu);
            }
            *slot = {};
        }
        m_primitives.clear();
        for (const auto &[id, slot] : m_terrains)
        {
            release(id);
        }
        for (const auto &[id, slot] : m_textures)
        {
            release(id);
        }
        for (const auto &[id, slot] : m_models)
        {
            release(id);
        }
        m_terrains.clear();
        m_textures.clear();
        m_models.clear();
    }
} // namespace engine
