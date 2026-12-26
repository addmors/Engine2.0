#include "engine/assets/TerrainAsset.hpp"
#include <yaml-cpp/yaml.h>
#include <cmath>
#include <fstream>
#include <set>
#include <stdexcept>

namespace engine {
namespace {
void check(bool ok, const std::string& message)
{
    if (!ok) { throw std::runtime_error("Terrain resource: " + message); }
}
}

TerrainDefinition TerrainDefinition::load(const std::filesystem::path& file)
{
    try {
        std::ifstream input{file};
        check(bool(input), "cannot open " + file.string());
        const auto documents = YAML::LoadAll(input);
        check(documents.size() == 1, "expected one YAML document");
        const auto root = documents.front();
        check(root.IsMap(), "expected mapping");
        const std::set<std::string> allowed{"id", "version", "generator", "resolution", "world_size",
            "plateau_height", "ramp_start_z", "ramp_end_z", "heightmap", "min_height", "max_height", "textures"};
        std::set<std::string> seen;
        for (const auto& field : root) {
            const auto name = field.first.as<std::string>();
            check(allowed.contains(name) && seen.insert(name).second, "unknown or duplicate field: " + name);
        }
        TerrainDefinition result;
        result.version = root["version"].as<unsigned>();
        result.generator = root["generator"].as<std::string>();
        if (root["resolution"]) { result.resolution = root["resolution"].as<unsigned>(); }
        if (root["world_size"]) { result.worldSize = root["world_size"].as<float>(); }
        if (root["plateau_height"]) { result.plateauHeight = root["plateau_height"].as<float>(); }
        if (root["ramp_start_z"]) { result.rampStartZ = root["ramp_start_z"].as<float>(); }
        if (root["ramp_end_z"]) { result.rampEndZ = root["ramp_end_z"].as<float>(); }
        if (root["heightmap"]) { result.heightmap = AssetId::parse(root["heightmap"].as<std::string>()); }
        if (root["min_height"]) { result.minHeight = root["min_height"].as<float>(); }
        if (root["max_height"]) { result.maxHeight = root["max_height"].as<float>(); }
        const auto textures = root["textures"];
        check(textures.IsSequence() && textures.size() == result.textures.size(), "expected five texture IDs");
        for (size_t i = 0; i < result.textures.size(); ++i) {
            result.textures[i] = AssetId::parse(textures[i].as<std::string>());
        }
        result.validate();
        return result;
    } catch (const std::exception& error) {
        throw std::runtime_error("Terrain '" + file.string() + "': " + error.what());
    }
}

void TerrainDefinition::validate() const
{
    check(version == 1, "unsupported version");
    check(generator == "hills" || generator == "ramp" || generator == "heightmap", "unsupported generator");
    check(resolution >= 4 && resolution <= 4096, "resolution must be 4..4096");
    check(std::isfinite(worldSize) && worldSize > 0, "world_size must be positive and finite");
    check(std::isfinite(plateauHeight) && std::isfinite(rampStartZ) && std::isfinite(rampEndZ)
        && rampEndZ < rampStartZ, "invalid ramp parameters");
    check(std::isfinite(minHeight) && std::isfinite(maxHeight) && minHeight <= maxHeight, "invalid height range");
    check(generator != "heightmap" || bool(heightmap), "heightmap ID required");
    check(generator == "heightmap" || !heightmap, "heightmap requires heightmap generator");
    for (const auto& id : textures) { check(bool(id), "texture ID required"); }
}

Terrain TerrainDefinition::build(const AssetRegistry& registry) const
{
    validate();
    if (generator == "hills") { return Terrain::makeHills(resolution, worldSize); }
    if (generator == "ramp") {
        return Terrain::makePlainWithRamp(resolution, worldSize, plateauHeight, rampStartZ, rampEndZ);
    }
    check(registry.find(heightmap).type == AssetType::Texture, "heightmap must reference a texture");
    check(!registry.find(heightmap).srgb, "heightmap requires linear data");
    auto terrain = Terrain::loadFromHeightmap(registry.source(heightmap).string(), worldSize, minHeight, maxHeight);
    check(bool(terrain), terrain ? "" : terrain.error().message);
    check(terrain->resolution() >= 4 && terrain->resolution() <= 4096, "heightmap resolution must be 4..4096");
    return std::move(*terrain);
}
} // namespace engine
