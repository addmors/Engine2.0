#include "../engine/src/assets/ModelImport.hpp"
#include <engine/assets/AssetStore.hpp>
#include <algorithm>
#include <chrono>
#include <iostream>

namespace fs = std::filesystem;
using namespace engine;

double medianMs(auto load)
{
    using Clock = std::chrono::steady_clock;
    load();
    std::array<double, 5> samples{};
    for (auto& sample : samples) {
        const auto start = Clock::now();
        auto data = load();
        sample = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    }
    std::ranges::sort(samples);
    return samples[2];
}

int main(int argc, char** argv)
try {
    if (argc != 3) {
        std::cerr << "Usage: model_upgrade <v2.model.yaml> <destination asset root>\n";
        return 2;
    }
    const auto path = fs::canonical(argv[1]);
    AssetRegistry legacy{path.parent_path()};
    legacy.scan();
    const auto before = medianMs([&] {
        auto model = readLegacyModel(legacy, path);
        std::vector<ImageData> images;
        for (const auto& material : model.m_materials) {
            for (const auto* name : {&material.diffuse, &material.normal, &material.specular}) {
                if (name->empty()) { continue; }
                auto image = loadImage((model.m_sourceDir / *name).string(), 4);
                if (!image) { throw std::runtime_error(image.error().message); }
                images.push_back(std::move(*image));
            }
        }
        return std::pair{std::move(model), std::move(images)};
    });
    fs::create_directories(argv[2]);
    AssetRegistry destination{argv[2]};
    const auto id = destination.importModel(path);
    const auto after = medianMs([&] {
        auto store = std::make_unique<AssetStore>(destination);
        const auto asset = store->model(id);
        if (!asset.get()) { throw std::runtime_error(asset.error()); }
        return store;
    });
    std::cout << destination.source(id) << " " << id.string()
              << "\nCPU load median (5 warm runs, textures included): "
              << before << " ms -> " << after << " ms\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
