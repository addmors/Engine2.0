#include "EditorDocument.hpp"
#include <algorithm>
#include <utility>

namespace editor::detail
{
    ProjectWorld::ProjectWorld(const engine::ProjectContext &source, engine::Renderer &renderer)
        : project(source), registry(source.assetRoot), assets(registry, &renderer)
    {
        registry.scan();
        scene.open(project.startupScene, registry, &assets);
    }

    void EditorDocument::publish(engine::SceneDocument candidate, bool record)
    {
        try
        {
            std::ranges::sort(candidate.entities, {}, &engine::EntityDescription::id);
            engine::validate(candidate.entities, &world->registry);
            auto runtime = engine::instantiate(candidate.entities, &world->assets);
            if (record)
            {
                history.apply(world->scene.document, candidate);
            }
            else
            {
                world->scene.document = std::move(candidate);
            }
            world->scene.runtime = std::move(runtime);
            if (onPublished)
            {
                onPublished(world->scene.document);
            }
            dirty = world->scene.document != savedDocument;
        }
        catch (const std::exception &error)
        {
            message(error.what());
        }
    }

    void EditorDocument::travel(bool redo)
    {
        auto next = history;
        auto candidate = world->scene.document;
        if (redo)
        {
            next.redo(candidate);
        }
        else
        {
            next.undo(candidate);
        }
        publish(candidate, false);
        if (world->scene.document == candidate)
        {
            history = std::move(next);
        }
    }

    void EditorDocument::deleteSelection(const Selection &selection)
    {
        change([&](auto &doc) {
            for (const auto id : detail::selectionRoots(doc, selection.ids))
            {
                detail::eraseSubtree(doc, id);
            }
        });
    }

    void EditorDocument::duplicateSelection(Selection &selection)
    {
        change([&](auto &doc) {
            const auto roots = detail::selectionRoots(doc, selection.ids);
            detail::Selection copies;
            for (const auto id : roots)
            {
                copies.click(detail::duplicateSubtree(doc, id), true);
            }
            selection = std::move(copies);
        });
    }

    void EditorDocument::resetHistory()
    {
        history.clear();
        if (onReset)
        {
            onReset();
        }
        editCandidate.reset();
        savedDocument = world->scene.document;
    }

    void EditorDocument::save()
    {
        world->scene.document.save(sceneFile, &world->registry);
        savedDocument = world->scene.document;
        dirty = false;
        message("Saved scene: " + sceneFile.string());
    }

    EditorDocument::EditorDocument(const engine::ProjectContext &project, engine::Renderer &sourceRenderer)
        : renderer(sourceRenderer), world(std::make_unique<ProjectWorld>(project, sourceRenderer)),
          sceneFile(project.startupScene), savedDocument(world->scene.document)
    {
    }

    void EditorDocument::change(DocumentEdit operation)
    {
        try
        {
            auto candidate = world->scene.document;
            operation(candidate);
            editCandidate = std::move(candidate);
        }
        catch (const std::exception &error)
        {
            message(error.what());
        }
    }

    void EditorDocument::flushEdits(bool interacting)
    {
        if (editBegin)
        {
            history.begin(world->scene.document);
        }
        if (editCandidate)
        {
            publish(std::move(*editCandidate));
            editCandidate.reset();
        }
        if (editEnd || !interacting)
        {
            history.commit(world->scene.document);
        }
        editBegin = editEnd = false;
    }

    void EditorDocument::create(Selection &selection, const std::string &shape)
    {
        change([&](auto &doc) {
            selection.single(createEntity(doc));
            if (!shape.empty())
            {
                auto primitive = engine::describe("Primitive");
                engine::setProperty(primitive, "shape", shape);
                entity(doc, selection.active).components.emplace("Primitive", std::move(primitive));
            }
        });
    }

    void EditorDocument::saveAs(const std::filesystem::path &file)
    {
        world->scene.document.save(file, &world->registry);
        sceneFile = file;
        savedDocument = world->scene.document;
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
