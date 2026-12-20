#include "engine/assets/Terrain.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>

#include "engine/assets/Image.hpp"

namespace engine {

std::expected<Terrain, AssetError> Terrain::loadFromHeightmap(
    std::string_view path, float worldSize, float minHeight, float maxHeight)
{
    auto image = loadImage(path, 1); // single channel (grayscale)
    if (!image) {
        return std::unexpected(image.error());
    }

    Terrain terrain;
    terrain.m_resolution = static_cast<size_t>(image->width);
    terrain.m_worldSize = worldSize;
    terrain.m_minHeight = minHeight;
    terrain.m_maxHeight = maxHeight;
    terrain.m_sourcePath = std::string{path};

    if (image->width != image->height || image->width <= 0) {
        return std::unexpected(AssetError{AssetError::Kind::Unsupported,
            std::format("heightmap must be square, got {}x{}", image->width, image->height)});
    }

    const size_t resolution = terrain.m_resolution;
    terrain.m_heights.resize(resolution * resolution);
    for (size_t i = 0; i < resolution * resolution; ++i) {
        const float normalized = static_cast<float>(image->pixels[i]) / 255.0F;
        terrain.m_heights[i] = minHeight + normalized * (maxHeight - minHeight);
    }

    return terrain;
}

Terrain Terrain::makePlainWithRamp(size_t resolution, float worldSize, float plateauHeight,
    float rampStartZ, float rampEndZ)
{
    Terrain terrain;
    terrain.m_resolution = resolution;
    terrain.m_worldSize = worldSize;
    terrain.m_sourcePath = "<procedural: plain with ramp>";

    const float step = worldSize / static_cast<float>(resolution - 1);
    const float half = worldSize / 2.0F;
    terrain.m_heights.resize(resolution * resolution);

    // Flat plain for z > rampStartZ, one linear ramp up to the plateau. The
    // heights are exact (no image quantization), so heightAt(), the rendered
    // mesh and the physics heightfield agree to the last bit.
    float minH = std::numeric_limits<float>::max();
    float maxH = std::numeric_limits<float>::lowest();
    for (size_t iz = 0; iz < resolution; ++iz) {
        const float z = static_cast<float>(iz) * step - half;
        float height = 0.0F; // plain
        if (z <= rampEndZ) {
            height = plateauHeight; // far plateau
        } else if (z < rampStartZ) {
            const float t = (rampStartZ - z) / (rampStartZ - rampEndZ);
            height = plateauHeight * t; // ramp, 0 -> plateauHeight
        }
        minH = std::min(minH, height);
        maxH = std::max(maxH, height);
        for (size_t ix = 0; ix < resolution; ++ix) {
            terrain.m_heights[iz * resolution + ix] = height;
        }
    }
    // Real data bounds: the physics heightfield body centers on (min+max)/2.
    terrain.m_minHeight = minH;
    terrain.m_maxHeight = maxH;
    return terrain;
}

Terrain Terrain::makeHills(size_t resolution, float worldSize)
{
    Terrain terrain;
    terrain.m_resolution = resolution;
    terrain.m_worldSize = worldSize;
    terrain.m_sourcePath = "<procedural: hills>";

    const float step = worldSize / static_cast<float>(resolution - 1);
    const float half = worldSize / 2.0F;
    terrain.m_heights.resize(resolution * resolution);

    float minH = std::numeric_limits<float>::max();
    float maxH = std::numeric_limits<float>::lowest();
    for (size_t iz = 0; iz < resolution; ++iz) {
        const float z = static_cast<float>(iz) * step - half;
        for (size_t ix = 0; ix < resolution; ++ix) {
            const float x = static_cast<float>(ix) * step - half;

            // Rolling hills â€” three deterministic octaves (wavelengths â‰ˆ
            // 300/140/80 m). Pure sines: C-infinity smooth, so the rendered
            // normals and the heightfield agree and nothing shimmers.
            float height = 4.5F * std::sin(x * 0.021F + 1.7F) * std::cos(z * 0.017F - 0.6F)
                + 2.2F * std::sin(x * 0.043F - 0.8F) * std::sin(z * 0.052F + 2.1F)
                + 0.9F * std::sin((x + z) * 0.087F);

            // The mound NE of spawn: a ~13 m climb to watch the feet work
            // uphill, gaussian so the flanks are a constant walkable grade.
            const float moundDx = x - 60.0F;
            const float moundDz = z + 70.0F;
            height += 13.0F * std::exp(-(moundDx * moundDx + moundDz * moundDz) / (38.0F * 38.0F));

            // The bowl SW of spawn: walking its inside wall exercises
            // downhill / side-slope grounding the opposite way.
            const float bowlDx = x + 70.0F;
            const float bowlDz = z - 60.0F;
            height -= 5.0F * std::exp(-(bowlDx * bowlDx + bowlDz * bowlDz) / (26.0F * 26.0F));

            // Flat spawn apron: height 0 within r = 18 (the avatar and camera
            // start on level ground, exactly like the old plain), blended
            // into the hills by r = 45 with a C1 smoothstep mask.
            const float d = std::sqrt(x * x + z * z);
            const float t = std::clamp((d - 18.0F) / 27.0F, 0.0F, 1.0F);
            height *= t * t * (3.0F - 2.0F * t);

            minH = std::min(minH, height);
            maxH = std::max(maxH, height);
            terrain.m_heights[iz * resolution + ix] = height;
        }
    }
    // Real data bounds: the physics heightfield body centers on (min+max)/2.
    terrain.m_minHeight = minH;
    terrain.m_maxHeight = maxH;
    return terrain;
}

float Terrain::heightAt(float x, float z) const
{
    if (m_heights.empty()) {
        return 0.0F; // default-constructed/failed load: flat void, never crash
    }
    const float half = m_worldSize / 2.0F;
    // Grid space: [0, resolution-1] over the world extent.
    const float fx = (x + half) * (static_cast<float>(m_resolution) - 1.0F) / m_worldSize;
    const float fz = (z + half) * (static_cast<float>(m_resolution) - 1.0F) / m_worldSize;

    const float maxX = static_cast<float>(m_resolution) - 1.0F;
    const float cx = std::clamp(fx, 0.0F, maxX);
    const float cz = std::clamp(fz, 0.0F, maxX);

    const size_t ix0 = static_cast<size_t>(cx);
    const size_t iz0 = static_cast<size_t>(cz);
    const size_t ix1 = std::min(ix0 + 1, m_resolution - 1);
    const size_t iz1 = std::min(iz0 + 1, m_resolution - 1);
    const float tx = cx - static_cast<float>(ix0);
    const float tz = cz - static_cast<float>(iz0);

    const float h00 = m_heights[iz0 * m_resolution + ix0];
    const float h10 = m_heights[iz0 * m_resolution + ix1];
    const float h01 = m_heights[iz1 * m_resolution + ix0];
    const float h11 = m_heights[iz1 * m_resolution + ix1];

    const float h0 = h00 + (h10 - h00) * tx;
    const float h1 = h01 + (h11 - h01) * tx;
    return h0 + (h1 - h0) * tz;
}

glm::vec3 Terrain::normalAt(float x, float z) const
{
    const float step = m_worldSize / static_cast<float>(m_resolution - 1);
    const float heightL = heightAt(x - step, z);
    const float heightR = heightAt(x + step, z);
    const float heightD = heightAt(x, z - step);
    const float heightU = heightAt(x, z + step);
    return glm::normalize(glm::vec3{heightL - heightR, 2.0F * step, heightD - heightU});
}

glm::vec3 Terrain::findScenicSpot() const
{
    const size_t low = m_resolution / 4;
    const size_t high = m_resolution * 3 / 4;
    size_t bestX = m_resolution / 2;
    size_t bestZ = m_resolution / 2;
    float bestHeight = -std::numeric_limits<float>::max();

    for (size_t ix = low; ix < high; ++ix) {
        for (size_t iz = low; iz < high; ++iz) {
            const float height = m_heights[iz * m_resolution + ix];
            if (height > bestHeight) {
                bestHeight = height;
                bestX = ix;
                bestZ = iz;
            }
        }
    }

    const float step = m_worldSize / static_cast<float>(m_resolution - 1);
    const float half = m_worldSize / 2.0F;
    return {static_cast<float>(bestX) * step - half, bestHeight, static_cast<float>(bestZ) * step - half};
}

} // namespace engine
