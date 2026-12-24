#pragma once
#include "EditorEvents.hpp"
#include "Selection.hpp"
#include "ViewportTools.hpp"
#include <engine/platform/Window.hpp>
#include <engine/renderers/SceneRenderer.hpp>

namespace editor::detail
{
    class EditorViewport
    {
    public:
        struct Callbacks
        {
            EditorEdits edits;
            std::function<void(engine::EntityId, bool)> select;
        };
        EditorViewport(engine::Window &window, engine::SceneRenderer &renderer, Callbacks callbacks);
        void beginFrame();
        void draw(bool &visible, const engine::SceneDocument &document, const Selection &selection);
        void render(const engine::SceneInstance &scene, const Selection &selection);
        void stop();
        void cancelCameraDrag()
        {
            m_dragging = false;
        }
        bool manipulating() const
        {
            return m_tools.active;
        }
        int width() const
        {
            return m_viewportWidth;
        }
        int height() const
        {
            return m_viewportHeight;
        }

    private:
        engine::Window &m_window;
        engine::SceneRenderer &m_renderer;
        Callbacks m_callbacks;
        engine::Camera m_camera;
        ViewportTools m_tools;
        engine::EntityId m_hoveredObject;
        std::vector<engine::EntityId> m_pickingIds;
        int m_viewportWidth = 0, m_viewportHeight = 0;
        bool m_dragging = false;
    };
}
