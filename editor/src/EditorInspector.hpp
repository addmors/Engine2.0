#pragma once
#include "EditorEvents.hpp"
#include "Selection.hpp"

namespace editor::detail
{
    class EditorInspector
    {
    public:
        EditorInspector(EditorEdits edits, std::function<void(const engine::AssetId &)> openMaterial)
            : m_edits(std::move(edits)), m_openMaterial(std::move(openMaterial))
        {
        }
        void draw(bool &visible, const engine::SceneDocument &document, const engine::AssetRegistry &assets,
                  const Selection &selection);

    private:
        void contents(const engine::SceneDocument &document, const engine::AssetRegistry &assets,
                      const Selection &selection);
        EditorEdits m_edits;
        std::function<void(const engine::AssetId &)> m_openMaterial;
    };
}
