#include "EditorDocument.hpp"
#include <algorithm>
#include <utility>

namespace editor::detail
{
    namespace
    {
        std::vector<engine::EntityId> selectedSubtrees(const engine::Scene &scene, const Selection &selection)
        {
            const auto &registry = scene.registry();
            const std::set<engine::EntityId> selected(selection.ids.begin(), selection.ids.end());
            std::vector<entt::entity> stack;
            for (const auto id : selected)
            {
                const auto entity = scene.findEntity(id);
                if (entity == entt::null) { throw std::runtime_error("Object no longer exists"); }
                auto ancestor = entity;
                bool inherited = false;
                while (const auto *hierarchy = registry.try_get<engine::Hierarchy>(ancestor))
                {
                    ancestor = hierarchy->parent;
                    if (ancestor == entt::null) { break; }
                    if (selected.contains(registry.get<engine::EntityId>(ancestor))) { inherited = true; break; }
                }
                if (!inherited) { stack.push_back(entity); }
            }
            std::vector<engine::EntityId> result;
            while (!stack.empty())
            {
                const auto entity = stack.back();
                stack.pop_back();
                result.push_back(registry.get<engine::EntityId>(entity));
                const auto *hierarchy = registry.try_get<engine::Hierarchy>(entity);
                auto child = hierarchy ? hierarchy->firstChild : entt::null;
                while (child != entt::null)
                {
                    stack.push_back(child);
                    child = registry.get<engine::Hierarchy>(child).next;
                }
            }
            return result;
        }
    }

    ProjectWorld::ProjectWorld(const engine::ProjectContext &source, engine::SceneRenderer &renderer)
        : project(source), registry(source.assetRoot), assets(registry, &renderer)
    {
        registry.scan(true);
        scene.open(project.startupScene, registry, &assets);
    }

    void EditorDocument::undo()
    {
        applyHistory(false);
    }

    void EditorDocument::redo()
    {
        applyHistory(true);
    }

    void EditorDocument::applyHistory(bool redo)
    {
        try
        {
            m_history.travel(m_world->scene.document, redo);
            m_dirty = !m_savedRevision || m_history.revision() != *m_savedRevision;
            if (m_onChanged) { m_onChanged(); }
        }
        catch (const std::exception &error) { message(error.what()); }
    }

    void EditorDocument::deleteSelection(const Selection &selection)
    {
        try
        {
            m_pendingEdits.push_back([this, ids = selectedSubtrees(*m_world->scene.runtime, selection)] {
                m_history.removeEntities(m_world->scene.document, ids);
            });
        }
        catch (const std::exception &error) { message(error.what()); }
    }

    void EditorDocument::duplicateSelection(Selection &selection)
    {
        try
        {
            const auto ids = selectedSubtrees(*m_world->scene.runtime, selection);
            std::map<engine::EntityId, engine::EntityId> remap;
            for (const auto id : ids) { remap.emplace(id, engine::EntityId::generate()); }
            std::vector<engine::EntityDescription> copies;
            Selection next;
            for (const auto id : ids)
            {
                auto copy = *lookup(id);
                copy.id = remap.at(id);
                if (remap.contains(copy.parent)) { copy.parent = remap.at(copy.parent); }
                else { next.click(copy.id, true); }
                copies.push_back(std::move(copy));
            }
            m_pendingEdits.push_back([this, &selection, copies = std::move(copies), next = std::move(next)]() mutable {
                m_history.createEntities(m_world->scene.document, copies);
                selection = std::move(next);
            });
        }
        catch (const std::exception &error) { message(error.what()); }
    }

    void EditorDocument::resetHistory()
    {
        m_history.attach(m_world->scene.runtime.get(), &m_world->assets);
        m_savedRevision = m_history.revision();
        if (m_onReset)
        {
            m_onReset();
        }
        m_pendingEdits.clear();
    }

    void EditorDocument::save()
    {
        m_history.commit(m_world->scene.document);
        m_world->scene.document.save(m_sceneFile, &m_world->registry);
        m_dirty = false;
        m_savedRevision = m_history.revision();
        message("Saved scene: " + m_sceneFile.string());
    }

    EditorDocument::EditorDocument(const engine::ProjectContext &project, engine::SceneRenderer &sourceRenderer)
        : m_renderer(sourceRenderer), m_world(std::make_unique<ProjectWorld>(project, sourceRenderer)),
          m_sceneFile(project.startupScene)
    {
        m_history.attach(m_world->scene.runtime.get(), &m_world->assets);
    }

    const engine::EntityDescription *EditorDocument::lookup(engine::EntityId id) const
    {
        return m_history.lookup(m_world->scene.document, id);
    }

    void EditorDocument::addComponent(engine::EntityId id, engine::ComponentDescription component)
    {
        m_pendingEdits.push_back([this, id, component = std::move(component)] {
            m_history.addComponent(m_world->scene.document, id, component);
        });
    }

    void EditorDocument::removeComponent(engine::EntityId id, std::string type)
    {
        m_pendingEdits.push_back([this, id, type = std::move(type)] {
            m_history.removeComponent(m_world->scene.document, id, type);
        });
    }

    void EditorDocument::setComponent(engine::EntityId id, engine::ComponentDescription component)
    {
        m_pendingEdits.push_back([this, id, component = std::move(component)] {
            m_history.setComponent(m_world->scene.document, id, component);
        });
    }

    void EditorDocument::reparent(engine::EntityId id, engine::EntityId parent)
    {
        m_pendingEdits.push_back([this, id, parent] {
            m_history.reparent(m_world->scene.document, id, parent);
        });
    }

    void EditorDocument::flushEdits(bool interacting)
    {
        try
        {
            if (m_editBegin) { m_history.begin(m_world->scene.document); }
            for (auto &edit : m_pendingEdits)
            {
                try
                {
                    edit();
                    if (m_onChanged) { m_onChanged(); }
                }
                catch (const std::exception &error) { message(error.what()); }
            }
            if (m_editEnd || !interacting) { m_history.commit(m_world->scene.document); }
        }
        catch (const std::exception &error) { message(error.what()); }
        m_pendingEdits.clear();
        m_dirty = !m_savedRevision || m_history.revision() != *m_savedRevision;
        m_editBegin = m_editEnd = false;
    }

    void EditorDocument::create(Selection &selection, const std::string &shape)
    {
        engine::EntityDescription object;
        for (const auto *type : {"Name", "Transform"}) { object.components.emplace(type, engine::describe(type)); }
        if (!shape.empty())
        {
            auto primitive = engine::describe("Primitive");
            engine::setProperty(primitive, "shape", shape);
            object.components.emplace("Primitive", std::move(primitive));
        }
        m_pendingEdits.push_back([this, &selection, object = std::move(object)] {
            m_history.createEntities(m_world->scene.document, {object});
            selection.single(object.id);
        });
    }

    void EditorDocument::saveAs(const std::filesystem::path &file)
    {
        m_history.commit(m_world->scene.document);
        m_world->scene.document.save(file, &m_world->registry);
        m_sceneFile = file;
        m_savedRevision = m_history.revision();
        m_dirty = false;
    }

    engine::AssetRef<engine::MaterialAsset> EditorDocument::material(const engine::AssetId &id)
    {
        return m_world->assets.material(id);
    }

    engine::AssetId EditorDocument::createMaterial(const std::string &name)
    {
        if (name.empty() || name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_ ") != std::string::npos ||
            name.front() == ' ' || name.back() == ' ')
        {
            throw std::runtime_error("Use letters, digits, spaces, hyphens or underscores for the material name");
        }
        const auto filename = name + ".material.yaml";
        const auto path = project().assetRoot / filename;
        if (std::filesystem::exists(path) || std::filesystem::exists(engine::AssetRegistry::metadata(path)))
        {
            throw std::runtime_error("A material source or metadata file with that name already exists");
        }
        engine::MaterialDefinition{}.save(path);
        try
        {
            return m_world->registry.import(filename, engine::AssetType::Material);
        }
        catch (...)
        {
            std::error_code ignored;
            std::filesystem::remove(path, ignored);
            throw;
        }
    }

    void EditorDocument::importModel(const std::string &path)
    {
        const std::filesystem::path source{std::u8string{path.begin(), path.end()}};
        if (!source.is_absolute()) { throw std::runtime_error("Expected an absolute model path"); }
        const auto id = m_world->registry.importModel(source);
        message("Imported model: " + assets().find(id).path.string());
    }

    void EditorDocument::importAnimations(const engine::AssetId &model, const std::string &path)
    {
        const std::filesystem::path source{std::u8string{path.begin(), path.end()}};
        if (!source.is_absolute()) { throw std::runtime_error("Expected an absolute animation path"); }
        m_world->registry.importAnimations(model, source);
        message("Imported animations for " + assets().find(model).path.string());
    }

    void EditorDocument::attachAnimation(const engine::AssetId &model, const engine::AssetId &clip)
    {
        m_world->registry.attachAnimation(model, clip);
        message("Attached " + assets().find(clip).path.string());
    }

    void EditorDocument::importTexture(const std::string &path, bool srgb)
    {
        const std::filesystem::path source{std::u8string{path.begin(), path.end()}};
        const auto id = m_world->registry.import(source, engine::AssetType::Texture, srgb);
        const auto resource = m_world->assets.texture(id);
        if (!resource.get()) { throw std::runtime_error(resource.error()); }
        message("Imported texture: " + path);
    }

    void EditorDocument::saveMaterial(const engine::AssetId &id, const engine::MaterialDefinition &definition)
    {
        m_world->assets.saveMaterial(id, definition);
        message("Saved material: " + assets().find(id).path.string());
    }

    void EditorDocument::newScene()
    {
        engine::SceneInstance candidate;
        candidate.document.name = "Untitled";
        candidate.runtime = engine::instantiate(candidate.document.entities, &m_world->assets);
        m_world->scene = std::move(candidate);
        m_sceneFile.clear();
        resetHistory();
        m_savedRevision.reset();
        m_dirty = true;
    }

    void EditorDocument::openScene(const std::filesystem::path &file)
    {
        m_world->scene.open(file, m_world->registry, &m_world->assets);
        m_sceneFile = file;
        m_dirty = false;
        resetHistory();
    }

    void EditorDocument::openProject(const std::filesystem::path &file)
    {
        auto candidate = std::make_unique<ProjectWorld>(engine::ProjectContext::load(file), m_renderer);
        m_world = std::move(candidate);
        m_sceneFile = m_world->project.startupScene;
        m_dirty = false;
        resetHistory();
    }
}
