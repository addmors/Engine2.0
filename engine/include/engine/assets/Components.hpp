#pragma once
#include "engine/assets/AssetStore.hpp"
#include <memory>

namespace engine {
struct ModelHandle {
    std::shared_ptr<const Model> model;
};

struct SceneSurface {
    AssetRef<TextureAsset> m_albedo;
    AssetRef<MaterialAsset> m_material;
};
struct ModelPlaceholder {
    AssetRef<PrimitiveAsset> m_mesh;
};

} // namespace engine
