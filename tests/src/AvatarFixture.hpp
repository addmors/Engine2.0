#pragma once
#include <engine/assets/AssetStore.hpp>

namespace selftest {
inline const std::shared_ptr<const engine::ModelAsset>& avatarFixture()
{
    static const std::shared_ptr<const engine::ModelAsset> asset = [] {
        struct Fixture {
            engine::AssetRegistry m_registry{CANDY_ASSETS_DIR};
            engine::AssetStore m_store{m_registry};
        };
        auto fixture = std::make_shared<Fixture>();
        fixture->m_registry.scan();
        const auto ref = fixture->m_store.model(engine::AssetId::parse("1e8ea83759d2c0afc94224f07b364ade"));
        if (!ref.get()) { throw std::runtime_error(ref.error()); }
        return std::shared_ptr<const engine::ModelAsset>{fixture, ref.get()};
    }();
    return asset;
}
} // namespace selftest
