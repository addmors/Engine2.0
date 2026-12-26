#pragma once

#include "engine/assets/AssetRegistry.hpp"
#include "engine/assets/Image.hpp"
#include "engine/assets/Model.hpp"
#include "engine/assets/TerrainAsset.hpp"
#include "engine/renderers/RenderTypes.hpp"
#include <memory>
#include <optional>
#include <string_view>

namespace engine {
class SceneRenderer;
enum class AssetState { Unloaded, Loading, Ready, Failed };
struct TextureAsset {
    ImageData cpu;
    TextureHandle gpu;
};
struct PrimitiveAsset {
    Mesh cpu;
    MeshHandle gpu;
};
template<class T> struct AssetSlot {
    AssetState state = AssetState::Unloaded;
    std::string error;
    std::optional<T> data;
};

// Non-owning, lifetime-checked references. Access only on the store/render thread.
// Pointers remain valid until release/close/destruction, never across those calls.
template<class T> class AssetRef final {
public:
    AssetRef() = default;
    [[nodiscard]] AssetId id() const { return m_id; }
    [[nodiscard]] AssetState state() const {
        const auto slot = m_slot.lock();
        return slot ? slot->state : AssetState::Unloaded;
    }
    [[nodiscard]] const T* get() const {
        const auto slot = m_slot.lock();
        return slot && slot->state == AssetState::Ready ? &*slot->data : nullptr;
    }
    [[nodiscard]] std::string error() const {
        const auto slot = m_slot.lock();
        return slot ? slot->error : std::string{};
    }
private:
    friend class AssetStore;
    AssetRef(AssetId id, const std::shared_ptr<AssetSlot<T>>& slot) : m_id(id), m_slot(slot) {}
    AssetId m_id;
    std::weak_ptr<AssetSlot<T>> m_slot;
};

inline constexpr std::array<std::string_view, materialMapCount> materialMapKeys{
    "albedo", "normal", "metallic_map", "roughness_map", "occlusion"
};

struct MaterialDefinition {
    glm::vec3 m_color{1.0F};
    PbrMaterial m_pbr{0.0F, 0.5F};
    std::array<AssetId, materialMapCount> m_maps;

    std::string m_name;
    AssetId m_specular;

    static MaterialDefinition load(const std::filesystem::path& file);
    void save(const std::filesystem::path& file) const;
};

struct MaterialAsset {
    MaterialDefinition m_definition;
    std::array<AssetRef<TextureAsset>, materialMapCount> m_maps;
    AssetRef<TextureAsset> m_specular;
};

struct ModelAsset {
    Model cpu;
    std::vector<MeshHandle> gpu;
    std::vector<AssetRef<MaterialAsset>> m_materials;
    [[nodiscard]] std::array<const TextureAsset*, 3> skinMaps(size_t material) const;
};

struct TerrainChunk {
    MeshAabb m_bounds;
    std::array<MeshHandle, 3> m_lods{};
};

struct TerrainAsset {
    TerrainDefinition definition;
    Terrain cpu;
    std::vector<TerrainChunk> m_chunks;
    std::array<AssetRef<TextureAsset>, 5> textures;
    float m_lodDistance = 0;
};

// Project resource owner. Registry and renderer/context must outlive this object.
// nullptr selects CPU-only loading. No hidden global cache or background work.
class AssetStore final {
public:
    explicit AssetStore(const AssetRegistry& registry, SceneRenderer* renderer = nullptr);
    ~AssetStore();
    AssetStore(const AssetStore&) = delete;
    AssetStore& operator=(const AssetStore&) = delete;
    [[nodiscard]] AssetRef<TextureAsset> texture(const AssetId& id);
    [[nodiscard]] AssetRef<ModelAsset> model(const AssetId& id);
    [[nodiscard]] AssetRef<MaterialAsset> material(const AssetId& id);
    void saveMaterial(const AssetId& id, const MaterialDefinition& definition);
    [[nodiscard]] AssetRef<TerrainAsset> terrain(const AssetId& id);
    [[nodiscard]] AssetRef<PrimitiveAsset> primitive(const std::string& shape);
    void release(const AssetId& id);
    void close(); // Call between frames, after present; invalidates all references.
private:
    MaterialAsset resolveMaterial(const MaterialDefinition& definition);
    void releaseTerrain(AssetSlot<TerrainAsset>& slot);
    void releaseModel(AssetSlot<ModelAsset>& slot);
    std::map<std::string, std::shared_ptr<AssetSlot<PrimitiveAsset>>> m_primitives;
    const AssetRegistry& m_registry;
    SceneRenderer* m_renderer;
    std::map<AssetId, std::shared_ptr<AssetSlot<TextureAsset>>> m_textures;
    std::map<AssetId, std::shared_ptr<AssetSlot<ModelAsset>>> m_models;
    std::map<AssetId, std::shared_ptr<AssetSlot<MaterialAsset>>> m_materials;
    std::map<AssetId, std::shared_ptr<AssetSlot<TerrainAsset>>> m_terrains;
};
} // namespace engine
