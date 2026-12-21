#pragma once
#include "EditorEvents.hpp"
#include "Selection.hpp"
#include <engine/assets/AssetStore.hpp>
#include <engine/project/ProjectContext.hpp>
#include <optional>

namespace editor::detail
{
    struct ProjectWorld
    {
        engine::ProjectContext project;
        engine::AssetRegistry registry;
        engine::AssetStore assets;
        engine::SceneInstance scene;
        ProjectWorld(const engine::ProjectContext &source, engine::Renderer &renderer);
    };

    class EditorDocument
    {
    public:
        EditorDocument(const engine::ProjectContext &project, engine::Renderer &renderer);
        std::function<void(const std::string &)> onMessage;
        std::function<void()> onReset;
        std::function<void(const engine::SceneDocument &)> onPublished;
        const engine::SceneDocument &data() const
        {
            return world->scene.document;
        }
        const engine::SceneInstance &scene() const
        {
            return world->scene;
        }
        const engine::AssetRegistry &assets() const
        {
            return world->registry;
        }
        const engine::ProjectContext &project() const
        {
            return world->project;
        }
        const std::filesystem::path &file() const
        {
            return sceneFile;
        }
        bool modified() const
        {
            return dirty;
        }
        bool canUndo() const
        {
            return history.canUndo();
        }
        bool canRedo() const
        {
            return history.canRedo();
        }
        void publish(engine::SceneDocument candidate, bool record = true);
        void change(DocumentEdit operation);
        void replace(engine::SceneDocument candidate)
        {
            editCandidate = std::move(candidate);
        }
        void beginEdit()
        {
            editBegin = true;
        }
        void endEdit()
        {
            editEnd = true;
        }
        void flushEdits(bool interacting);
        void travel(bool redo);
        void deleteSelection(const Selection &selection);
        void duplicateSelection(Selection &selection);
        void create(Selection &selection, const std::string &shape);
        void save();
        void saveAs(const std::filesystem::path &file);
        void newScene();
        void openScene(const std::filesystem::path &file);
        void openProject(const std::filesystem::path &file);

    private:
        void resetHistory();
        void message(const std::string &text) const
        {
            if (onMessage)
            {
                onMessage(text);
            }
        }
        engine::Renderer &renderer;
        std::unique_ptr<ProjectWorld> world;
        std::filesystem::path sceneFile;
        SceneHistory history;
        engine::SceneDocument savedDocument;
        std::optional<engine::SceneDocument> editCandidate;
        bool dirty = false;
        bool editBegin = false, editEnd = false;
    };
}
