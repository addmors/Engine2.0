#pragma once
#include "EditorEvents.hpp"
#include "Selection.hpp"
#include "SceneHistory.hpp"
#include <engine/assets/AssetStore.hpp>
#include <engine/project/ProjectContext.hpp>
#include <optional>
#include <engine/scene/RuntimeWorld.hpp>

namespace editor::detail
{
    struct ProjectWorld
    {
        engine::ProjectContext project;
        engine::AssetRegistry registry;
        engine::AssetStore assets;
        engine::SceneInstance scene;
        ProjectWorld(const engine::ProjectContext &source, engine::SceneRenderer &renderer);
    };

    class EditorDocument
    {
    public:
        EditorDocument(const engine::ProjectContext &project, engine::SceneRenderer &renderer);
        std::function<void(const std::string &)> m_onMessage;
        std::function<void()> m_onReset;
        std::function<void()> m_onChanged;
        const engine::SceneDocument &data() const
        {
            return m_world->scene.document;
        }
        const engine::SceneInstance &scene() const
        {
            return m_world->scene;
        }
        const engine::AssetRegistry &assets() const
        {
            return m_world->registry;
        }
        const engine::ProjectContext &project() const
        {
            return m_world->project;
        }
        const std::filesystem::path &file() const
        {
            return m_sceneFile;
        }
        std::unique_ptr<engine::RuntimeWorld> play()
        {
            return std::make_unique<engine::RuntimeWorld>(data(), &m_world->assets);
        }
        bool modified() const
        {
            return m_dirty;
        }
        bool canUndo() const
        {
            return m_history.canUndo();
        }
        bool canRedo() const
        {
            return m_history.canRedo();
        }
        engine::AssetRef<engine::MaterialAsset> material(const engine::AssetId &id);
        engine::AssetRef<engine::TextureAsset> texture(const engine::AssetId &id)
        {
            return m_world->assets.texture(id);
        }
        engine::MeshHandle materialPreviewSphere()
        {
            return m_world->assets.primitive("sphere").get()->gpu;
        }
        engine::AssetId createMaterial(const std::string &name);
        void importModel(const std::string &path);
        void importAnimations(const engine::AssetId &model, const std::string &path);
        void attachAnimation(const engine::AssetId &model, const engine::AssetId &clip);
        void importTexture(const std::string &path, bool srgb);
        void saveMaterial(const engine::AssetId &id, const engine::MaterialDefinition &definition);
        void addComponent(engine::EntityId id, engine::ComponentDescription component);
        void removeComponent(engine::EntityId id, std::string type);
        void setComponent(engine::EntityId id, engine::ComponentDescription component);
        void reparent(engine::EntityId id, engine::EntityId parent);
        const engine::EntityDescription *lookup(engine::EntityId id) const;
        void beginEdit()
        {
            m_editBegin = true;
        }
        void endEdit()
        {
            m_editEnd = true;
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
            if (m_onMessage)
            {
                m_onMessage(text);
            }
        }
        engine::SceneRenderer &m_renderer;
        std::unique_ptr<ProjectWorld> m_world;
        std::filesystem::path m_sceneFile;
        mutable SceneHistory m_history;
        std::optional<size_t> m_savedRevision = 0;
        std::vector<std::function<void()>> m_pendingEdits;
        bool m_dirty = false;
        bool m_editBegin = false, m_editEnd = false;
    };
}
