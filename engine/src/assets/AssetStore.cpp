#include "engine/assets/AssetStore.hpp"
#include "engine/renderers/Renderer.hpp"
#include <stdexcept>

namespace engine {
AssetStore::AssetStore(const AssetRegistry& registry, Renderer* renderer)
    : m_registry(registry), m_renderer(renderer) {}
AssetStore::~AssetStore()
{
    // Explicit close reports device errors. Destruction must still release CPU
    // data on device loss; remaining allocations belong to the renderer.
    try { close(); } catch (...) {}
}

AssetRef<TextureAsset> AssetStore::texture(const AssetId& id)
{
    auto& slot = m_textures[id];
    if (!slot) { slot = std::make_shared<AssetSlot<TextureAsset>>(); }
    if (slot->state != AssetState::Unloaded) { return {id, slot}; }
    slot->state = AssetState::Loading;
    try {
        const auto& record = m_registry.find(id);
        if (record.type != AssetType::Texture) { throw std::runtime_error("Asset type mismatch: expected texture"); }
        auto image = loadImage(m_registry.source(id).string(), 4);
        if (!image) { throw std::runtime_error(image.error().message); }
        slot->data.emplace(TextureAsset{std::move(*image), {}});
        if (m_renderer) {
            slot->data->gpu = m_renderer->createTexture(slot->data->cpu, record.srgb);
            if (!slot->data->gpu) { throw std::runtime_error("Texture upload returned an invalid handle"); }
        }
        slot->state = AssetState::Ready;
    } catch (const std::exception& error) {
        slot->data.reset();
        slot->error = "Asset " + id.string() + ": " + error.what();
        slot->state = AssetState::Failed;
    }
    return {id, slot};
}
AssetRef<ModelAsset> AssetStore::model(const AssetId& id)
{
    auto& slot = m_models[id];
    if (!slot) { slot = std::make_shared<AssetSlot<ModelAsset>>(); }
    if (slot->state != AssetState::Unloaded) { return {id, slot}; }
    slot->state = AssetState::Loading;
    try {
        if (m_registry.find(id).type != AssetType::Model) { throw std::runtime_error("Asset type mismatch: expected model"); }
        auto model = Model::loadFromFile(m_registry.source(id).string());
        if (!model) { throw std::runtime_error(model.error().message); }
        slot->data.emplace(ModelAsset{std::move(*model), {}});
        auto& data = *slot->data;
        data.gpu.reserve(data.cpu.meshes().size());
        if (m_renderer) {
            for (const auto& mesh : data.cpu.meshes()) {
                const auto handle = m_renderer->uploadMesh(mesh);
                if (!handle) { throw std::runtime_error("Mesh upload returned an invalid handle"); }
                data.gpu.push_back(handle);
            }
        }
        slot->state = AssetState::Ready;
    } catch (const std::exception& error) {
        if (m_renderer && slot->data) {
            for (auto handle : slot->data->gpu) { m_renderer->releaseMesh(handle); }
        }
        slot->data.reset();
        slot->error = "Asset " + id.string() + ": " + error.what();
        slot->state = AssetState::Failed;
    }
    return {id, slot};
}
void AssetStore::release(const AssetId& id)
{
    if (const auto it = m_textures.find(id); it != m_textures.end()) {
        auto& slot = *it->second;
        if (slot.data && m_renderer && slot.data->gpu) { m_renderer->releaseTexture(slot.data->gpu); }
        slot = {};
    }
    if (const auto it = m_models.find(id); it != m_models.end()) {
        auto& slot = *it->second;
        if (slot.data && m_renderer) {
            for (auto handle : slot.data->gpu) { m_renderer->releaseMesh(handle); }
        }
        slot = {};
    }
}
void AssetStore::close()
{
    for (const auto& [id, slot] : m_textures) { release(id); }
    for (const auto& [id, slot] : m_models) { release(id); }
    m_textures.clear();
    m_models.clear();
}
} // namespace engine
