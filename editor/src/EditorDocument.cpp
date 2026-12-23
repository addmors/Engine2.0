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

    ProjectWorld::ProjectWorld(const engine::ProjectContext &source, engine::Renderer &renderer)
        : project(source), registry(source.assetRoot), assets(registry, &renderer)
    {
        registry.scan();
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
            history.travel(world->scene.document, redo);
            dirty = !savedRevision || history.revision() != *savedRevision;
            if (onChanged) { onChanged(); }
        }
        catch (const std::exception &error) { message(error.what()); }
    }

    void EditorDocument::deleteSelection(const Selection &selection)
    {
        try
        {
            pendingEdits.push_back([this, ids = selectedSubtrees(*world->scene.runtime, selection)] {
                history.removeEntities(world->scene.document, ids);
            });
        }
        catch (const std::exception &error) { message(error.what()); }
    }

    void EditorDocument::duplicateSelection(Selection &selection)
    {
        try
        {
            const auto ids = selectedSubtrees(*world->scene.runtime, selection);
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
            pendingEdits.push_back([this, &selection, copies = std::move(copies), next = std::move(next)]() mutable {
                history.createEntities(world->scene.document, copies);
                selection = std::move(next);
            });
        }
        catch (const std::exception &error) { message(error.what()); }
    }

    void EditorDocument::resetHistory()
    {
        history.attach(world->scene.runtime.get(), &world->assets);
        savedRevision = history.revision();
        if (onReset)
        {
            onReset();
        }
        pendingEdits.clear();
    }

    void EditorDocument::save()
    {
        history.commit(world->scene.document);
        world->scene.document.save(sceneFile, &world->registry);
        dirty = false;
        savedRevision = history.revision();
        message("Saved scene: " + sceneFile.string());
    }

    EditorDocument::EditorDocument(const engine::ProjectContext &project, engine::Renderer &sourceRenderer)
        : renderer(sourceRenderer), world(std::make_unique<ProjectWorld>(project, sourceRenderer)),
          sceneFile(project.startupScene)
    {
        history.attach(world->scene.runtime.get(), &world->assets);
    }

    const engine::EntityDescription *EditorDocument::lookup(engine::EntityId id) const
    {
        return history.lookup(world->scene.document, id);
    }

    void EditorDocument::addComponent(engine::EntityId id, engine::ComponentDescription component)
    {
        pendingEdits.push_back([this, id, component = std::move(component)] {
            history.addComponent(world->scene.document, id, component);
        });
    }

    void EditorDocument::removeComponent(engine::EntityId id, std::string type)
    {
        pendingEdits.push_back([this, id, type = std::move(type)] {
            history.removeComponent(world->scene.document, id, type);
        });
    }

    void EditorDocument::setComponent(engine::EntityId id, engine::ComponentDescription component)
    {
        pendingEdits.push_back([this, id, component = std::move(component)] {
            history.setComponent(world->scene.document, id, component);
        });
    }

    void EditorDocument::reparent(engine::EntityId id, engine::EntityId parent)
    {
        pendingEdits.push_back([this, id, parent] {
            history.reparent(world->scene.document, id, parent);
        });
    }

    void EditorDocument::flushEdits(bool interacting)
    {
        try
        {
            if (editBegin) { history.begin(world->scene.document); }
            for (auto &edit : pendingEdits)
            {
                try
                {
                    edit();
                    if (onChanged) { onChanged(); }
                }
                catch (const std::exception &error) { message(error.what()); }
            }
            if (editEnd || !interacting) { history.commit(world->scene.document); }
        }
        catch (const std::exception &error) { message(error.what()); }
        pendingEdits.clear();
        dirty = !savedRevision || history.revision() != *savedRevision;
        editBegin = editEnd = false;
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
        pendingEdits.push_back([this, &selection, object = std::move(object)] {
            history.createEntities(world->scene.document, {object});
            selection.single(object.id);
        });
    }

    void EditorDocument::saveAs(const std::filesystem::path &file)
    {
        history.commit(world->scene.document);
        world->scene.document.save(file, &world->registry);
        sceneFile = file;
        savedRevision = history.revision();
        dirty = false;
    }

    void EditorDocument::newScene()
    {
        engine::SceneInstance candidate;
        candidate.document.name = "Untitled";
        candidate.runtime = engine::instantiate(candidate.document.entities, &world->assets);
        world->scene = std::move(candidate);
        sceneFile.clear();
        resetHistory();
        savedRevision.reset();
        dirty = true;
    }

    void EditorDocument::openScene(const std::filesystem::path &file)
    {
        world->scene.open(file, world->registry, &world->assets);
        sceneFile = file;
        dirty = false;
        resetHistory();
    }

    void EditorDocument::openProject(const std::filesystem::path &file)
    {
        auto candidate = std::make_unique<ProjectWorld>(engine::ProjectContext::load(file), renderer);
        world = std::move(candidate);
        sceneFile = world->project.startupScene;
        dirty = false;
        resetHistory();
    }
}
