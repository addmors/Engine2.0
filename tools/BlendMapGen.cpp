// BlendMapGen.cpp -- regenerates assets/terrain/blendMap.png from the CURRENT
// procedural hills terrain (engine::Terrain::makeHills). The committed PNG was
// painted for the 2017 heightmap and no longer matches: its baked dirt trails
// and rock patches sit where the terrain has none. This tool rebuilds the
// blend weights from the actual height grid instead of hand-painting:
//   r = bare dirt on hillsides (slope),
//   g = dry-grass patches (low-frequency mask over flatish ground),
//   b = rock on peaks and the steepest flanks,
// everything else falls through to the base grass layer (the shader computes
// base = 1 - (r + g + b) itself).
//
// Channel note: the renderer uploads the blend map as sRGB, so raw weights
// must be sRGB-encoded here to survive the automatic linearization on sample.
//
// Usage: blendmap_gen [outPath]  (default assets/terrain/blendMap.png relative
// to the repo root -- the candy debugger working directory).

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include <engine/core/Log.hpp>
#include <engine/assets/Terrain.hpp>

namespace {

float smoothstep(float edge0, float edge1, float value)
{
    const float t = std::clamp((value - edge0) / (edge1 - edge0), 0.0F, 1.0F);
    return t * t * (3.0F - 2.0F * t);
}

// The renderer uploads this texture as SRGB8_ALPHA8, i.e. GL linearizes every
// sampled texel. Encoding the raw weight through the sRGB transfer function
// here makes the sampled weight come back exactly as computed.
float encodeSrgb(float value)
{
    if (value <= 0.0031308F) {
        return 12.92F * value;
    }
    return 1.055F * std::pow(value, 1.0F / 2.4F) - 0.055F;
}

} // namespace

int main(int argc, char** argv)
{
    const std::filesystem::path out = argc > 1
        ? std::filesystem::path{argv[1]}
        : std::filesystem::path{"assets/terrain/blendMap.png"};

    // Supersampled grid: one blend pixel per 0.5 m of terrain (the game's
    // terrain is 256x256 over the same 512 m; the blend map is sampled by uv,
    // so the two resolutions never need to agree).
    constexpr size_t resolution = 1024;
    constexpr float worldSize = 512.0F;
    const engine::Terrain terrain = engine::Terrain::makeHills(resolution, worldSize);

    const float minHeight = terrain.minHeight();
    const float heightRange = std::max(1e-3F, terrain.maxHeight() - minHeight);
    const float cell = worldSize / static_cast<float>(resolution - 1);
    const auto heights = terrain.heights2d();

    std::vector<unsigned char> pixels(resolution * resolution * 3);
    for (size_t iz = 0; iz < resolution; ++iz) {
        for (size_t ix = 0; ix < resolution; ++ix) {
            const float x = static_cast<float>(ix) * cell - worldSize * 0.5F;
            const float z = static_cast<float>(iz) * cell - worldSize * 0.5F;
            const float h = heights[ix, iz];

            // Central-difference slope as 1 - normal.y: 0 on flats, ~0.125 at
            // this terrain's steepest documented grade (~30 deg).
            const size_t ix0 = (ix > 0) ? ix - 1 : ix;
            const size_t ix1 = std::min(ix + 1, resolution - 1);
            const size_t iz0 = (iz > 0) ? iz - 1 : iz;
            const size_t iz1 = std::min(iz + 1, resolution - 1);
            const float dhdx = (heights[ix1, iz] - heights[ix0, iz])
                / (static_cast<float>(ix1 - ix0) * cell);
            const float dhdz = (heights[ix, iz1] - heights[ix, iz0])
                / (static_cast<float>(iz1 - iz0) * cell);
            const float slope = 1.0F - 1.0F / std::sqrt(1.0F + dhdx * dhdx + dhdz * dhdz);

            const float dirt = smoothstep(0.045F, 0.11F, slope);
            const float heightT = (h - minHeight) / heightRange;
            const float rock = std::max(smoothstep(0.72F, 0.90F, heightT),
                smoothstep(0.10F, 0.15F, slope));
            const float patch = 0.5F + 0.5F * std::sin(x * 0.055F + 1.3F) * std::sin(z * 0.047F - 0.7F);
            const float dry = smoothstep(0.62F, 0.85F, patch) * (1.0F - dirt) * (1.0F - rock);

            unsigned char* const pixel = pixels.data() + (iz * resolution + ix) * 3;
            pixel[0] = static_cast<unsigned char>(std::lround(encodeSrgb(dirt) * 255.0F));
            pixel[1] = static_cast<unsigned char>(std::lround(encodeSrgb(dry) * 255.0F));
            pixel[2] = static_cast<unsigned char>(std::lround(encodeSrgb(rock) * 255.0F));
        }
    }

    if (stbi_write_png(out.string().c_str(), static_cast<int>(resolution),
            static_cast<int>(resolution), 3, pixels.data(), static_cast<int>(resolution * 3))
        == 0) {
        engine::Log::error("blendmap_gen: failed to write {}", out.string());
        return 1;
    }
    engine::Log::info("blendmap_gen: wrote {} ({}x{}, heights [{:.2f} .. {:.2f}])",
        out.string(), resolution, resolution, minHeight, terrain.maxHeight());
    return 0;
}
