#pragma once
#include "EditorEvents.hpp"
#include <array>
#include <filesystem>

namespace editor::detail
{
    class EditorDialogs
    {
    public:
        struct Context
        {
            std::filesystem::path sceneFile, projectFile, startupScene;
            bool dirty = false;
        };
        struct Callbacks
        {
            std::function<void()> save, newScene, quit;
            std::function<void(const std::filesystem::path &)> saveAs, openScene, openProject;
            std::function<void(const std::string &)> message;
        };
        explicit EditorDialogs(Callbacks callbacks) : m_callbacks(std::move(callbacks))
        {
        }
        void request(Command command, bool dirty);
        void execute(const Context &context);
        void draw(const Context &context);
        bool guarding(Command command) const
        {
            return guarded == command;
        }
        void cancel()
        {
            pending = guarded = pathCommand = Command::None;
        }

    private:
        Callbacks m_callbacks;
        Command pending = Command::None, guarded = Command::None, pathCommand = Command::None;
        std::array<char, 2048> path{};
    };
}
