#pragma once
#include <engine/assets/AssetRegistry.hpp>

namespace editor::detail
{
    class EditorAssets
    {
    public:
        void draw(bool &visible, const engine::AssetRegistry &assets);
    };
}
