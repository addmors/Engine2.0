#pragma once
#include "EditorEvents.hpp"
#include "Selection.hpp"

namespace editor::detail
{
    class EditorInspector
    {
    public:
        explicit EditorInspector(EditorEdits edits) : m_edits(std::move(edits))
        {
        }
        void draw(bool &visible, const engine::SceneDocument &document, const engine::AssetRegistry &assets,
                  const Selection &selection);

    private:
        void contents(const engine::SceneDocument &document, const engine::AssetRegistry &assets,
                      const Selection &selection);
        EditorEdits m_edits;
    };
}
