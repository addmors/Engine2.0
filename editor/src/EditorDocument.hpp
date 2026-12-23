#pragma once
#include "EditorEvents.hpp"
#include "Selection.hpp"
#include "SceneHistory.hpp"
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
        std::function<void()> onChanged;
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
        void addComponent(engine::EntityId id, engine::ComponentDescription component);
        void removeComponent(engine::EntityId id, std::string type);
        void setComponent(engine::EntityId id, engine::ComponentDescription component);
        void reparent(engine::EntityId id, engine::EntityId parent);
        const engine::EntityDescription *lookup(engine::EntityId id) const;
        void beginEdit()
        {
            editBegin = true;
        }
        void endEdit()
        {
            editEnd = true;
        }
        void flushEdits(bool interacting);
        void undo();
        void redo();
        void deleteSelection(const Selection &selection);
        void duplicateSelection(Selection &selection);
        void create(Selection &selection, const std::string &shape);
        void save();
        void saveAs(const std::filesystem::path &file);
        void newScene();
        void openScene(const std::filesystem::path &file);
        void openProject(const std::filesystem::path &file);

    private:
        void applyHistory(bool redo);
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
        mutable SceneHistory history;
        std::optional<size_t> savedRevision = 0;
        std::vector<std::function<void()>> pendingEdits;
        bool dirty = false;
        bool editBegin = false, editEnd = false;
    };
}
