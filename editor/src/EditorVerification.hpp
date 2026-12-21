#pragma once
#include "EditorEvents.hpp"
#include <imgui.h>
#include <filesystem>

namespace engine
{
    class Window;
    class Renderer;
}
namespace editor::detail
{
    class EditorDocument;
    class EditorViewport;
    class EditorWorkspace;
    class EditorDialogs;
    struct Selection;

    class EditorVerification
    {
    public:
        struct Callbacks
        {
            std::function<void(Command)> request;
            std::function<void()> execute;
            std::function<bool()> quitting;
            EditorEdits edits;
        };
        explicit EditorVerification(Callbacks callbacks) : m_callbacks(std::move(callbacks))
        {
        }
        void start(bool openGl, EditorWorkspace &workspace);
        bool enabled() const
        {
            return m_enabled;
        }
        bool beforeTick(engine::Window &window);
        void beforeFrame(ImGuiID dock, engine::Window &window, EditorDocument &document, Selection &selection,
                         EditorViewport &viewport, EditorWorkspace &workspace, EditorDialogs &dialogs);
        void afterRender(engine::Renderer &renderer) const;
        void afterPresent(const EditorDocument &document, const EditorViewport &viewport);

    private:
        Callbacks m_callbacks;
        bool m_enabled = false;
        unsigned verifyFrame = 0;
        unsigned minimizePhase = 0;
        std::string captureRoot;
    };
}
