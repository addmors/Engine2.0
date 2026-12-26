#include <engine/geometry/Primitives.hpp>
#include "engine/assets/AssetStore.hpp"
#include "engine/renderers/SceneRenderer.hpp"
#include "engine/core/Log.hpp"
#include "../core/AtomicFile.hpp"
#include <yaml-cpp/yaml.h>
#include <fstream>
#include <set>
#include <stdexcept>

namespace engine
{
    namespace
    {
        void validateMaterial(const MaterialDefinition &material)
        {
            const auto inRange = [](float value)
            { return value >= 0 && value <= 1; };
            const auto color = material.m_color;
            if (!inRange(color.r) || !inRange(color.g) || !inRange(color.b) ||
                !inRange(material.m_pbr.metallic) || !inRange(material.m_pbr.roughness))
            {
                throw std::runtime_error("Material color, metallic and roughness must be in [0, 1]");
            }
        }
    }

    MaterialDefinition MaterialDefinition::load(const std::filesystem::path &file)
    {
        std::ifstream input{file, std::ios::binary};
        if (!input)
        {
            throw std::runtime_error("Cannot open material: " + file.string());
        }
        const auto documents = YAML::LoadAll(input);
        if (documents.size() != 1 || !documents.front().IsMap())
        {
            throw std::runtime_error("Expected one material mapping");
        }
        const auto root = documents.front();
        auto fields = std::set<std::string>{"id", "version", "color", "metallic", "roughness", "name", "specular"};
        for (const auto key : materialMapKeys)
        {
            fields.emplace(key);
        }
        for (const auto &entry : root)
        {
            if (fields.erase(entry.first.as<std::string>()) != 1)
            {
                throw std::runtime_error("Unknown or duplicate material field");
            }
        }
        const auto color = root["color"];
        if (root["version"].as<unsigned>() != 1 || !color.IsSequence() || color.size() != 3)
        {
            throw std::runtime_error("Invalid material version or fields");
        }
        MaterialDefinition material{
            {color[0].as<float>(), color[1].as<float>(), color[2].as<float>()},
            {root["metallic"].as<float>(), root["roughness"].as<float>()},
            {}};
        for (size_t i = 0; i < materialMapCount; ++i)
        {
            if (const auto value = root[std::string{materialMapKeys[i]}])
            {
                material.m_maps[i] = AssetId::parse(value.as<std::string>());
            }
        }
        if (root["name"]) { material.m_name = root["name"].as<std::string>(); }
        if (root["specular"]) { material.m_specular = AssetId::parse(root["specular"].as<std::string>()); }
        validateMaterial(material);
        return material;
    }

    void MaterialDefinition::save(const std::filesystem::path &file) const
    {
        validateMaterial(*this);
        YAML::Emitter out;
        out.SetFloatPrecision(std::numeric_limits<float>::max_digits10);
        out << YAML::BeginMap;
        if (std::filesystem::exists(file))
        {
            const auto previous = YAML::LoadFile(file.string());
            if (previous["id"]) { out << YAML::Key << "id" << YAML::Value << previous["id"]; }
        }
        out << YAML::Key << "version" << YAML::Value << 1
            << YAML::Key << "color" << YAML::Value << YAML::Flow
            << YAML::BeginSeq << m_color.r << m_color.g << m_color.b << YAML::EndSeq
            << YAML::Key << "metallic" << YAML::Value << m_pbr.metallic
            << YAML::Key << "roughness" << YAML::Value << m_pbr.roughness;
        for (size_t i = 0; i < materialMapCount; ++i)
        {
            if (!m_maps[i]) { continue; }
            out << YAML::Key << std::string{materialMapKeys[i]} << YAML::Value << YAML::DoubleQuoted << m_maps[i].string();
        }
        if (!m_name.empty()) { out << YAML::Key << "name" << YAML::Value << m_name; }
        if (m_specular) { out << YAML::Key << "specular" << YAML::Value << m_specular.string(); }
        out << YAML::EndMap;
        if (!out.good())
        {
            throw std::runtime_error(out.GetLastError());
        }
        writeAtomicFile(file, std::string{out.c_str()} + "\n", AssetId::generate().string());
    }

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
    std::array<const TextureAsset*, 3> ModelAsset::skinMaps(size_t material) const
    {
        const auto* asset = m_materials.at(material).get();
        if (!asset) { throw std::runtime_error("Missing skin material"); }
        return {asset->m_maps[static_cast<size_t>(MaterialMap::Albedo)].get(),
                asset->m_maps[static_cast<size_t>(MaterialMap::Normal)].get(), asset->m_specular.get()};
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
            if (m_registry.find(id).type != AssetType::Model ||
                !m_registry.source(id).filename().string().ends_with(".model.yaml"))
            {
                throw std::runtime_error("Expected a Candy .model.yaml resource");
            }
            slot->data.emplace(Model::decode(YAML::LoadFile(m_registry.source(id).string()), m_registry, *this));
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
            releaseModel(*slot);
            slot->error = "Asset " + id.string() + ": " + error.what();
            slot->state = AssetState::Failed;
        }
        return {id, slot};
    }
    MaterialAsset AssetStore::resolveMaterial(const MaterialDefinition &definition)
    {
        MaterialAsset asset{definition, {}, {}};
        if (definition.m_specular)
        {
            if (m_registry.find(definition.m_specular).srgb) { throw std::runtime_error("Expected linear specular map"); }
            asset.m_specular = texture(definition.m_specular);
            if (!asset.m_specular.get()) { throw std::runtime_error(asset.m_specular.error()); }
        }
        for (size_t i = 0; i < materialMapCount; ++i)
        {
            const auto &id = definition.m_maps[i];
            if (!id)
            {
                continue;
            }
            const auto record = m_registry.records().find(id);
            if (i != static_cast<size_t>(MaterialMap::Albedo) &&
                record != m_registry.records().end() && record->second.srgb)
            {
                Log::warn("Material {} map requires a linear texture: {}", materialMapKeys[i], id.string());
                continue;
            }
            asset.m_maps[i] = texture(id);
            if (!asset.m_maps[i].get())
            {
                Log::warn("Material {}: {}", materialMapKeys[i], asset.m_maps[i].error());
            }
        }
        return asset;
    }

    AssetRef<MaterialAsset> AssetStore::material(const AssetId &id)
    {
        auto &slot = m_materials[id];
        if (!slot)
        {
            slot = std::make_shared<AssetSlot<MaterialAsset>>();
        }
        if (slot->state != AssetState::Unloaded)
        {
            return {id, slot};
        }
        try
        {
            if (m_registry.find(id).type != AssetType::Material)
            {
                throw std::runtime_error("Asset type mismatch: expected material");
            }
            slot->data.emplace(resolveMaterial(MaterialDefinition::load(m_registry.source(id))));
            slot->state = AssetState::Ready;
        }
        catch (const std::exception &error)
        {
            slot->error = "Material " + id.string() + ": " + error.what();
            slot->state = AssetState::Failed;
        }
        return {id, slot};
    }

    void AssetStore::saveMaterial(const AssetId &id, const MaterialDefinition &definition)
    {
        if (m_registry.find(id).type != AssetType::Material)
        {
            throw std::runtime_error("Asset type mismatch: expected material");
        }
        validateMaterial(definition);
        auto candidate = resolveMaterial(definition);
        auto &slot = m_materials[id];
        if (!slot)
        {
            slot = std::make_shared<AssetSlot<MaterialAsset>>();
        }
        definition.save(m_registry.source(id));
        slot->data = std::move(candidate);
        slot->state = AssetState::Ready;
        slot->error.clear();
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
            slot->data.emplace(TerrainAsset{std::move(definition), std::move(heights), {}, {}});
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
                const auto cells = static_cast<unsigned>(data.cpu.resolution() - 1);
                const unsigned chunkSize = std::min(cells, std::max(32u, (cells + 7) / 8));
                data.m_lodDistance = data.cpu.worldSize() * (static_cast<float>(chunkSize) / cells) * 1.5F;
                for (unsigned x = 0; x < cells; x += chunkSize)
                {
                    for (unsigned z = 0; z < cells; z += chunkSize)
                    {
                        auto &chunk = data.m_chunks.emplace_back();
                        const glm::uvec2 first{x, z};
                        const auto last = glm::min(first + chunkSize, glm::uvec2{cells});
                        for (unsigned lod = 0; lod < chunk.m_lods.size(); ++lod)
                        {
                            const auto mesh = generateTerrainMesh(data.cpu, first, last, 1u << lod);
                            if (lod == 0)
                            {
                                chunk.m_bounds = mesh.aabb;
                            }
                            chunk.m_lods[lod] = m_renderer->uploadTerrainMesh(mesh);
                            if (!chunk.m_lods[lod])
                            {
                                throw std::runtime_error("Terrain upload returned an invalid handle");
                            }
                        }
                    }
                }
            }
            slot->state = AssetState::Ready;
        }
        catch (const std::exception &error)
        {
            releaseTerrain(*slot);
            slot->error = "Asset " + id.string() + ": " + error.what();
            slot->state = AssetState::Failed;
        }
        return {id, slot};
    }
    void AssetStore::releaseTerrain(AssetSlot<TerrainAsset> &slot)
    {
        if (slot.data && m_renderer)
        {
            for (const auto &chunk : slot.data->m_chunks)
            {
                for (const auto mesh : chunk.m_lods)
                {
                    if (mesh)
                    {
                        m_renderer->releaseMesh(mesh);
                    }
                }
            }
        }
        slot = {};
    }
    void AssetStore::releaseModel(AssetSlot<ModelAsset> &slot)
    {
        if (slot.data && m_renderer)
        {
            for (const auto handle : slot.data->gpu) { m_renderer->releaseMesh(handle); }
        }
        slot = {};
    }
    void AssetStore::release(const AssetId &id)
    {
        if (const auto it = m_materials.find(id); it != m_materials.end())
        {
            *it->second = {};
        }
        // Heightmaps may only have CPU data, without an entry in m_textures.
        const auto record = m_registry.records().find(id);
        if (m_textures.contains(id) || (record != m_registry.records().end() && record->second.type == AssetType::Texture))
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
            releaseModel(*it->second);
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
        m_materials.clear();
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
