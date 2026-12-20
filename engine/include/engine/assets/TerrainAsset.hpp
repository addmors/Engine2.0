#pragma once

#include "engine/assets/AssetRegistry.hpp"
#include "engine/assets/Terrain.hpp"
#include <array>

namespace engine {

// Authoring data. IDs refer to shared resources, never renderer handles.
struct TerrainDefinition {
    unsigned version = 1;
    std::string generator = "hills";
    unsigned resolution = 256;
    float worldSize = 512.0F;
    float plateauHeight = 25.0F;
    float rampStartZ = -60.0F;
    float rampEndZ = -200.0F;
    AssetId heightmap;
    float minHeight = -40.0F;
    float maxHeight = 40.0F;
    std::array<AssetId, 5> textures{}; // blend, background, R, G, B

    [[nodiscard]] static TerrainDefinition load(const std::filesystem::path& file);
    void validate() const;
    [[nodiscard]] Terrain build(const AssetRegistry& registry) const;
};

} // namespace engine
