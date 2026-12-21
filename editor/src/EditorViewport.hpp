#pragma once
#include "EditorEvents.hpp"
#include "ViewportTools.hpp"
#include <engine/platform/Window.hpp>
#include <engine/renderers/Renderer.hpp>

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
        EditorViewport(engine::Window &window, engine::Renderer &renderer, Callbacks callbacks);
        void beginFrame();
        void draw(bool &visible, const engine::SceneDocument &document, const Selection &selection);
        void render(const engine::SceneInstance &scene, const Selection &selection);
        void stop();
        void cancelCameraDrag()
        {
            dragging = false;
        }
        bool manipulating() const
        {
            return tools.active;
        }
        int width() const
        {
            return viewportWidth;
        }
        int height() const
        {
            return viewportHeight;
        }
        void setToolMode(int mode)
        {
            tools.mode = mode;
        }

    private:
        engine::Window &window;
        engine::Renderer &renderer;
        Callbacks m_callbacks;
        engine::Camera camera;
        ViewportTools tools;
        engine::EntityId hoveredObject;
        std::vector<engine::EntityId> pickingIds;
        int viewportWidth = 0, viewportHeight = 0;
        bool dragging = false;
    };
}
