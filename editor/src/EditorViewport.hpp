#pragma once
#include "EditorEvents.hpp"
#include "Selection.hpp"
#include "ViewportTools.hpp"
#include <engine/platform/Window.hpp>
#include <engine/renderers/SceneRenderer.hpp>

namespace editor::detail
{
    class EditorAssets;
    class EditorDocument;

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
        void draw(bool &visible, EditorDocument &document, const Selection &selection, EditorAssets &assets);
        void render(const engine::SceneInstance &scene, const Selection &selection, const engine::MeshDraw *material, bool game = false);
        void startGame() { m_gameCamera = m_camera; cancelCameraDrag(); }
        void drawGame(engine::Input &input, bool paused);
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
        engine::Camera m_camera, m_gameCamera;
        engine::Camera m_materialCamera;
        float m_lightAngle = -35.0F;
        ViewportTools m_tools;
        engine::EntityId m_hoveredObject;
        engine::EntityId m_previewCamera;
        std::vector<engine::EntityId> m_pickingIds;
        int m_viewportWidth = 0, m_viewportHeight = 0;
        bool m_dragging = false;
    };
}
