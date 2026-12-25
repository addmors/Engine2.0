#include "EditorSelfTest.hpp"
#include "WorkspaceSettings.hpp"
#include "EditorSceneFixtures.hpp"
#include <engine/scene/systems/TransformSystem.hpp>
#include "ViewportTools.hpp"
#include "GizmoEdits.hpp"
#include "Selection.hpp"
#include <engine/assets/AssetRegistry.hpp>
#include <engine/core/Log.hpp>
#include <algorithm>

namespace {
void checkSelection() {
    engine::SceneDocument doc;
    const auto a = editor::detail::createEntity(doc);
    const auto b = editor::detail::createEntity(doc);
    editor::detail::Selection selection;
    selection.click(a, false);
    selection.click(b, true);
    if (selection.ids.size() != 2 || selection.active != b) { throw std::runtime_error("Shift selection did not add object"); }
    selection.click({}, true);
    if (selection.ids.size() != 2) { throw std::runtime_error("Shift background lost selection"); }
    selection.click(b, true);
    if (selection.ids.size() != 1 || selection.active != a) { throw std::runtime_error("Shift toggle lost active fallback"); }
    selection.click(b, true);
    editor::detail::eraseSubtree(doc, b);
    selection.prune(doc);
    if (selection.ids.size() != 1 || selection.active != a || selection.contains(b)) { throw std::runtime_error("Selection retained deleted object"); }
    selection.click({}, false);
    if (!selection.ids.empty() || selection.active) { throw std::runtime_error("Background did not clear selection"); }
    selection.single(a);
    if (!selection.contains(a) || selection.active != a) { throw std::runtime_error("Single selection failed"); }
    selection.clear();
    if (!selection.ids.empty() || selection.active) { throw std::runtime_error("Selection clear failed"); }
}
void checkGroupTransform() {
    using namespace editor::detail;
    engine::SceneDocument doc;
    const auto parent = createEntity(doc), child = createEntity(doc), other = createEntity(doc);
    entity(doc, child).parent = parent;
    engine::setProperty(entity(doc, child).components.at("Transform"), "position", glm::vec3{1, 0, 0});
    engine::setProperty(entity(doc, other).components.at("Transform"), "position", glm::vec3{3, 1, 0});
    const std::vector ids{parent, child, other};
    const auto close = [](const glm::mat4& a, const glm::mat4& b) {
        for (int c = 0; c < 4; ++c) { for (int r = 0; r < 4; ++r) {
            if (std::abs(a[c][r] - b[c][r]) > 0.0005F) { return false; }
        } }
        return true;
    };
    const std::array deltas{
        glm::translate(glm::mat4{1}, glm::vec3{2, -1, 4}),
        glm::rotate(glm::mat4{1}, 0.6F, glm::vec3{0, 1, 0}),
        glm::scale(glm::mat4{1}, glm::vec3{1.5F})};
    for (const auto& delta : deltas) {
        const auto candidate = applyGroupTransform(doc, ids, delta);
        for (const auto id : ids) {
            if (!close(worldMatrix(candidate, id), delta * worldMatrix(doc, id))) {
                throw std::runtime_error("Group transform lost world delta or transformed child twice");
            }
        }
        if (entity(candidate, child).components != entity(doc, child).components) { throw std::runtime_error("Group transformed inherited child locally"); }
        auto current = doc;
        SceneHistory history;
        history.begin(current); history.edit(current, [&](auto &snapshot) { snapshot = candidate; }); history.commit(current);
        history.undo(current);
        if (current != doc || history.canUndo()) { throw std::runtime_error("Group drag was not one Undo"); }
        history.redo(current);
        if (current != candidate) { throw std::runtime_error("Group Redo lost transform"); }
    }
    auto nested = doc;
    engine::setProperty(entity(nested, parent).components.at("Transform"), "position", glm::vec3{4, 2, -1});
    engine::setProperty(entity(nested, parent).components.at("Transform"), "rotation", glm::vec3{0, 45, 0});
    const auto target = deltas[0] * worldMatrix(nested, entity(nested, child));
    const auto changes = gizmoTransformChanges(nested, entity(nested, child), {}, 0, target);
    if (changes.size() != 1 || changes.front().id != child) {
        throw std::runtime_error("Single gizmo changed the wrong object");
    }
    entity(nested, child) = changes.front();
    if (!close(worldMatrix(nested, entity(nested, child)), target)) {
        throw std::runtime_error("Single gizmo lost the parent transform");
    }
    const auto original = doc;
    glm::mat4 shear{1}; shear[1][0] = 0.4F;
    bool rejected = false;
    try { (void)applyGroupTransform(doc, ids, shear); } catch (const std::exception&) { rejected = true; }
    if (!rejected || doc != original) { throw std::runtime_error("Group shear rejection was not atomic"); }
    engine::Log::info("Group selection and transforms passed: Shift, prune, world delta, hierarchy, shear, Undo/Redo");
}
void checkDeltaHistory() {
    using namespace editor::detail;
    engine::SceneDocument doc;
    const auto id = createEntity(doc);
    const auto original = doc;
    SceneHistory history;
    history.begin(doc);
    for (int step = 1; step <= 3; ++step) {
        auto component = entity(doc, id).components.at("Transform");
        engine::setProperty(component, "position", glm::vec3{float(step), 0, 0});
        history.setComponent(doc, id, component);
    }
    history.commit(doc);
    const auto moved = doc;
    const auto revision = history.revision();
    history.undo(doc);
    if (doc != original || history.canUndo() || history.revision() != 0) { throw std::runtime_error("Gesture Undo failed"); }
    history.redo(doc);
    if (doc != moved || history.revision() != revision) { throw std::runtime_error("Gesture Redo failed"); }
    history.undo(doc);
    history.begin(doc);
    history.setComponent(doc, id, moved.entities[0].components.at("Transform"));
    history.setComponent(doc, id, original.entities[0].components.at("Transform"));
    history.commit(doc);
    if (doc != original || !history.canRedo() || history.revision() != 0) { throw std::runtime_error("No-op gesture lost Redo"); }
    history.setComponent(doc, id, moved.entities[0].components.at("Transform"));
    if (history.canRedo()) { throw std::runtime_error("New edit retained Redo"); }
}
void checkPropertySnapshots() {
    using namespace editor::detail;
    engine::SceneDocument doc;
    const auto id = createEntity(doc);
    auto scene = engine::instantiate(doc.entities);
    SceneHistory history;
    history.attach(scene.get());
    const auto original = doc;
    history.begin(doc);
    history.edit(doc, [&](auto &snapshot) {
        auto &components = entity(snapshot, id).components;
        engine::setProperty(components.at("Transform"), "position", glm::vec3{3, 2, 1});
        engine::setProperty(components.at("Transform"), "scale", glm::vec3{2});
        engine::setProperty(components.at("Name"), "value", std::string{"Changed"});
    });
    history.edit(doc, [&](auto &snapshot) {
        engine::setProperty(entity(snapshot, id).components.at("Transform"), "scale", glm::vec3{1});
    });
    history.commit(doc);
    // An unrelated property changed outside this transaction must survive Undo/Redo.
    auto &transform = entity(doc, id).components.at("Transform");
    engine::setProperty(transform, "scale", glm::vec3{4});
    scene->setComponent(id, transform);
    history.undo(doc);
    auto expected = original;
    engine::setProperty(entity(expected, id).components.at("Transform"), "scale", glm::vec3{4});
    if (doc != expected || history.canUndo()) { throw std::runtime_error("Snapshot Undo overwrote an unchanged property"); }
    history.redo(doc);
    const auto &result = entity(doc, id).components;
    if (engine::property(result.at("Transform"), "scale") != engine::PropertyValue{glm::vec3{4}} ||
        engine::property(result.at("Transform"), "position") != engine::PropertyValue{glm::vec3{3, 2, 1}} ||
        engine::property(result.at("Name"), "value") != engine::PropertyValue{std::string{"Changed"}}) {
        throw std::runtime_error("Snapshot Redo lost mixed property changes");
    }
    const auto beforeFailure = doc;
    const auto revision = history.revision();
    bool rejected = false;
    try {
        history.edit(doc, [&](auto &snapshot) {
            entity(snapshot, id).components.at("Name").properties.at("value") = std::string{"Discarded"};
            throw std::runtime_error("Aborted edit");
        });
    } catch (const std::exception &) { rejected = true; }
    if (!rejected || doc != beforeFailure || history.revision() != revision) {
        throw std::runtime_error("Aborted snapshot edit changed document or history");
    }
    engine::Log::info("Property snapshots passed: mixed components, sparse diff, grouping and aborted edit");
}
void checkHierarchyProperties() {
    using namespace editor::detail;
    engine::SceneDocument doc;
    const auto a = createEntity(doc), b = createEntity(doc);
    const auto group = createEntity(doc), nested = createEntity(doc), leaf = createEntity(doc);
    entity(doc, group).components.erase("Transform");
    entity(doc, nested).components.erase("Transform");
    entity(doc, group).parent = a;
    entity(doc, nested).parent = group;
    entity(doc, leaf).parent = nested;
    engine::setProperty(entity(doc, leaf).components.at("Transform"), "position", glm::vec3{2, 3, 4});
    engine::setProperty(entity(doc, b).components.at("Transform"), "rotation", glm::vec3{20, 35, 10});
    engine::setProperty(entity(doc, b).components.at("Transform"), "scale", glm::vec3{2, 1, 3});
    auto scene = engine::instantiate(doc.entities);
    auto &registry = scene->registry();
    const auto root = scene->findEntity(b), child = scene->findEntity(leaf);
    auto &rootTransform = registry.get<engine::Transform>(root);
    auto &childTransform = registry.get<engine::Transform>(child);
    const auto local = childTransform.modelMatrix();
    const auto snapshot = registry.get<engine::WorldTransform>(child).matrix;
    SceneHistory history;
    history.attach(scene.get());
    auto transform = entity(doc, b).components.at("Transform");
    engine::setProperty(transform, "position", glm::vec3{7, 8, 9});
    history.setComponent(doc, b, transform);
    if (!rootTransform.isDirty()) { throw std::runtime_error("Property edit rebuilt the local matrix eagerly"); }
    const auto before = doc;
    history.reparent(doc, group, b);
    auto expected = before;
    entity(expected, group).parent = b;
    if (doc != expected || !rootTransform.isDirty() || childTransform.isDirty()
        || childTransform.modelMatrix() != local || registry.get<engine::WorldTransform>(child).matrix != snapshot) {
        throw std::runtime_error("Reparent changed properties or rebuilt matrices");
    }
    const auto checkWorld = [&] {
        const auto runtimeWorld = engine::worldMatrix(registry, child);
        const auto authoringWorld = editor::detail::worldMatrix(doc, leaf);
        for (int column = 0; column < 4; ++column) {
            if (glm::length(runtimeWorld[column] - authoringWorld[column]) > 0.0001F) {
                throw std::runtime_error("World matrix skipped a parent or a node without Transform");
            }
        }
    };
    checkWorld();
    history.undo(doc);
    if (doc != before) { throw std::runtime_error("Parent-only Undo changed properties"); }
    checkWorld();
    history.redo(doc);
    if (doc != expected) { throw std::runtime_error("Parent-only Redo changed properties"); }
    checkWorld();
    const auto revision = history.revision();
    history.reparent(doc, group, b);
    if (history.revision() != revision) { throw std::runtime_error("Unchanged parent entered history"); }
    bool rejected = false;
    try { history.reparent(doc, b, leaf); } catch (const std::exception &) { rejected = true; }
    if (!rejected || doc != expected || history.revision() != revision) {
        throw std::runtime_error("Cycle rejection changed properties or history");
    }
    auto name = entity(doc, group).components.at("Name");
    engine::setProperty(name, "value", std::string{"Group without Transform"});
    history.setComponent(doc, group, name);
    if (registry.all_of<engine::Transform>(scene->findEntity(group))) {
        throw std::runtime_error("Unrelated property edit added Transform");
    }
    history.removeComponent(doc, b, "Transform");
    if (registry.all_of<engine::Transform>(root)) { throw std::runtime_error("Transform removal failed"); }
    checkWorld();
    history.undo(doc);
    if (!registry.all_of<engine::Transform>(root)) { throw std::runtime_error("Transform removal Undo failed"); }
    checkWorld();
    history.addComponent(doc, group, transform);
    checkWorld();
    history.undo(doc);
    if (registry.all_of<engine::Transform>(scene->findEntity(group))) {
        throw std::runtime_error("Transform addition Undo failed");
    }
    history.reparent(doc, group, {});
    checkWorld();
    engine::Log::info("Parent-only edits passed: optional Transform, lazy world composition, local caches and Undo/Redo");
}

void checkSceneCommands() {
    using namespace editor::detail;
    engine::SceneDocument doc;
    const auto parent = createEntity(doc), child = createEntity(doc), untouched = createEntity(doc);
    entity(doc, child).parent = parent;
    auto scene = engine::instantiate(doc.entities);
    const auto survivor = scene->findEntity(untouched);
    const auto original = doc;
    SceneHistory history;
    history.attach(scene.get());
    history.removeEntities(doc, {parent, child});
    history.undo(doc);
    if (doc != original || scene->findEntity(untouched) != survivor) { throw std::runtime_error("Subtree Undo lost order or identity"); }
    history.redo(doc);
    history.undo(doc);
    auto camera = engine::describe("Camera");
    history.addComponent(doc, untouched, camera);
    if (!entity(doc, untouched).components.contains("Camera")) { throw std::runtime_error("Add component failed"); }
    history.undo(doc);
    if (entity(doc, untouched).components.contains("Camera")) { throw std::runtime_error("Add component Undo failed"); }
    history.redo(doc);
    const auto beforeRemove = doc;
    history.removeComponent(doc, untouched, "Camera");
    history.undo(doc);
    if (doc != beforeRemove) { throw std::runtime_error("Remove component Undo failed"); }
    history.redo(doc);
    const auto beforeFailure = doc;
    const auto revision = history.revision();
    bool rejected = false;
    try { history.reparent(doc, parent, child); } catch (const std::exception &) { rejected = true; }
    if (!rejected || doc != beforeFailure || history.revision() != revision) { throw std::runtime_error("Invalid parent changed history"); }
    rejected = false;
    try { history.addComponent(doc, untouched, engine::describe("Primitive")); } catch (const std::exception &) { rejected = true; }
    if (!rejected || doc != beforeFailure || history.revision() != revision) { throw std::runtime_error("Failed resource load changed history"); }
    const auto *storage = doc.entities.data();
    const auto *untouchedComponent = &entity(doc, parent).components.at("Name");
    history.begin(doc);
    auto name = entity(doc, untouched).components.at("Name");
    engine::setProperty(name, "value", std::string{"Renamed"});
    history.setComponent(doc, untouched, name);
    auto transform = entity(doc, untouched).components.at("Transform");
    engine::setProperty(transform, "position", glm::vec3{2, 3, 4});
    history.setComponent(doc, untouched, transform);
    history.commit(doc);
    if (doc.entities.data() != storage || &entity(doc, parent).components.at("Name") != untouchedComponent) { throw std::runtime_error("Property edit moved unrelated data"); }
    history.undo(doc);
    if (doc != beforeFailure || scene->findEntity(untouched) != survivor) { throw std::runtime_error("Mixed property Undo failed"); }
    auto parentTransform = entity(doc, parent).components.at("Transform");
    engine::setProperty(parentTransform, "position", glm::vec3{4, 0, 0});
    history.setComponent(doc, parent, parentTransform);
    const auto beforeParent = doc;
    history.reparent(doc, untouched, parent);
    if (glm::vec3(engine::worldMatrix(scene->registry(), survivor)[3]) != glm::vec3{4, 0, 0}
        || entity(doc, untouched).components != entity(beforeParent, untouched).components) {
        throw std::runtime_error("Reparent changed local properties or ignored the new parent");
    }
    const auto reparented = doc;
    history.undo(doc);
    if (doc != beforeParent || scene->registry().get<engine::Hierarchy>(survivor).parent != entt::null) {
        throw std::runtime_error("Reparent Undo did not restore parent");
    }
    history.redo(doc);
    if (doc != reparented || scene->registry().get<engine::Hierarchy>(survivor).parent != scene->findEntity(parent)) {
        throw std::runtime_error("Reparent Redo failed");
    }
    auto other = doc;
    rejected = false;
    try { history.undo(other); } catch (const std::exception &) { rejected = true; }
    if (!rejected || other != doc) { throw std::runtime_error("History crossed scene ownership"); }
    history.clear();
    if (!history.lookup(other, untouched) || history.canUndo() || history.canRedo()) { throw std::runtime_error("History reset failed"); }
    engine::Log::info("Explicit component history passed: live scene, Undo/Redo, failures, grouping and ownership");
}

void checkGizmoInteraction() {
    auto* previous = ImGui::GetCurrentContext();
    auto* context = ImGui::CreateContext();
    struct Cleanup {
        ImGuiContext* current;
        ImGuiContext* previous;
        ~Cleanup() {
            ImGuizmo::Enable(false);
            ImGui::DestroyContext(current);
            ImGui::SetCurrentContext(previous);
            ImGuizmo::SetImGuiContext(previous);
        }
    } cleanup{context, previous};
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1000, 800};
    io.DeltaTime = 1.0F / 60.0F;
    io.ConfigInputTrickleEventQueue = false;
    unsigned char* pixels = nullptr; int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    editor::detail::ViewportTools tools;
    engine::Camera camera;
    camera.m_yaw = camera.m_pitch = 0;
    camera.m_distance = 10;
    engine::SceneDocument document;
    auto selected = editor::detail::createEntity(document);
    const auto original = document;
    editor::detail::SceneHistory history;
    const std::vector<engine::EntityId>* group = nullptr;
    auto frame = [&](ImVec2 mouse, bool down, bool inputEnabled = true) {
        io.AddMousePosEvent(mouse.x, mouse.y);
        io.AddMouseButtonEvent(0, down);
        ImGui::NewFrame();
        tools.beginFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({1000, 800});
        ImGui::Begin("Gizmo test", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        ImGui::Dummy({900, 650});
        const auto manipulated = tools.draw(camera, {selected, {10, 10}, {900, 650}, inputEnabled, {}},
            editor::detail::worldMatrix(document, editor::detail::entity(document, selected)));
        const auto candidate = manipulated ? editor::detail::gizmoTransformChanges(document, editor::detail::entity(document, selected),
            group ? std::span<const engine::EntityId>{*group} : std::span<const engine::EntityId>{},
            tools.mode, *manipulated) : std::vector<engine::EntityDescription>{};
        if (tools.started) { history.begin(document); }
        for (const auto &item : candidate) {
            history.setComponent(document, item.id, item.components.at("Transform"));
        }
        if (tools.finished) { history.commit(document); }
        ImGui::End();
        ImGui::Render();
    };
    const ImVec2 center{460, 335};
    frame(center, false); frame(center, false);
    frame(center, true);
    if (!tools.active || !tools.started || !selected) { throw std::runtime_error("ImGuizmo did not capture the move handle"); }
    frame({500, 335}, true); frame({540, 335}, true);
    frame({540, 335}, false);
    if (tools.active || !tools.finished || document == original || !history.canUndo()) {
        throw std::runtime_error("ImGuizmo drag did not publish and finish");
    }
    const auto moved = document;
    history.undo(document);
    if (document != original || history.canUndo()) { throw std::runtime_error("ImGuizmo drag was not one Undo command"); }
    history.redo(document);
    if (document != moved) { throw std::runtime_error("ImGuizmo Redo changed the result"); }
    for (const int operation : {0, 1, 2}) {
        document = original; history.clear(); tools.mode = operation;
        tools.snap = operation == 0; tools.moveStep = 0.5F;
        tools.local = false;
        frame(center, false); frame(center, false);
        ImVec2 handle = center;
        if (operation == 1) {
            bool found = false;
            // Locate a rotation ring through hit testing, independent of DPI/style.
            for (int offset = 25; offset < 140 && !found; ++offset) {
                handle = {center.x + static_cast<float>(offset), center.y};
                frame(handle, false);
                found = tools.over;
            }
            if (!found) { throw std::runtime_error("ImGuizmo rotation ring missing"); }
        }
        frame(handle, true);
        if (!tools.active || !tools.started) { throw std::runtime_error("ImGuizmo operation did not capture mouse"); }
        const ImVec2 destination{handle.x + 80, handle.y + 45};
        frame(destination, true); frame(destination, false);
        const auto result = document;
        if (result == original || tools.active) { throw std::runtime_error("ImGuizmo operation did not change transform"); }
        if (operation == 0) {
            const auto position = std::get<glm::vec3>(engine::property(editor::detail::entity(document, selected).components.at("Transform"), "position"));
            for (int axis = 0; axis < 3; ++axis) {
                if (std::abs(position[axis] / tools.moveStep - std::round(position[axis] / tools.moveStep)) > 0.001F) {
                    throw std::runtime_error("ImGuizmo translation snap failed");
                }
            }
        }
        history.undo(document);
        if (document != original || history.canUndo()) { throw std::runtime_error("ImGuizmo operation Undo did not restore document"); }
        history.redo(document);
        if (document != result) { throw std::runtime_error("ImGuizmo operation Redo failed"); }
    }
    document = original; history.clear(); tools.mode = 0; tools.snap = false;
    frame(center, false); frame(center, false); frame(center, true);
    frame({500, 335}, true);
    frame({500, 335}, true, false);
    if (tools.active || !tools.finished) { throw std::runtime_error("ImGuizmo did not release on lost focus"); }
    history.undo(document);
    if (document != original) { throw std::runtime_error("Interrupted ImGuizmo drag lost Undo"); }
    frame(center, false);
    const auto other = editor::detail::createEntity(document);
    engine::setProperty(editor::detail::entity(document, other).components.at("Transform"), "position", glm::vec3{3, 0, 0});
    const std::vector groupIds{selected, other};
    group = &groupIds;
    const auto beforeGroupDrag = document;
    history.clear();
    frame(center, false); frame(center, true);
    frame({510, 335}, true); frame({550, 335}, true); frame({550, 335}, false);
    const auto activePosition = editor::detail::worldMatrix(document, selected)[3];
    const auto otherPosition = editor::detail::worldMatrix(document, other)[3];
    if (document == beforeGroupDrag || glm::length(glm::vec3{otherPosition - activePosition} - glm::vec3{3, 0, 0}) > 0.001F) {
        throw std::runtime_error("Group gizmo drag did not preserve relative positions");
    }
    history.undo(document);
    if (document != beforeGroupDrag || history.canUndo()) { throw std::runtime_error("Group gizmo drag was not one Undo"); }
    engine::Log::info("ImGuizmo move/rotate/scale, snap, selection, focus loss and drag Undo/Redo passed without GPU");
}
}

bool selftest::runEditorSettings() {
    using editor::detail::Settings;
    using enum editor::detail::Panel;
    const auto root = std::filesystem::temp_directory_path() / ("candy-editor-test-" + engine::AssetId::generate().string());
    const auto cleanup = [&] { std::error_code ignored; std::filesystem::remove_all(root, ignored); };
    try {
        checkGizmoInteraction();
        checkSelection();
        checkGroupTransform();
        checkDeltaHistory();
        checkPropertySnapshots();
        checkHierarchyProperties();
        checkSceneCommands();
        engine::SceneDocument document;
        const auto parent = editor::detail::createEntity(document);
        const auto child = editor::detail::createEntity(document);
        editor::detail::entity(document, child).parent = parent;
        const auto original = document;
        editor::detail::SceneHistory history;
        auto candidate = document;
        const auto copy = editor::detail::duplicateSubtree(candidate, parent);
        history.createEntities(document, {candidate.entities[2], candidate.entities[3]});
        if (document.entities.size() != 4 || !copy) { throw std::runtime_error("Subtree duplicate failed"); }
        history.undo(document);
        if (document != original) { throw std::runtime_error("Undo lost IDs or hierarchy"); }
        history.redo(document);
        if (document != candidate) { throw std::runtime_error("Redo lost IDs or hierarchy"); }
        history.begin(document);
        history.removeEntities(document, {copy, document.entities[3].id});
        candidate = document; editor::detail::createEntity(candidate); history.createEntities(document, {candidate.entities.back()});
        history.commit(document); history.undo(document); history.undo(document);
        if (document.entities.size() != 4) { throw std::runtime_error("Drag command was not coalesced"); }
        bool rejected = false;
        try { editor::detail::reparent(document, parent, child); } catch (const std::exception&) { rejected = true; }
        if (!rejected || document.entities.size() != 4) { throw std::runtime_error("Cyclic parent accepted"); }
        engine::SceneDocument transforms;
        const auto rotatedParent = editor::detail::createEntity(transforms);
        const auto object = editor::detail::createEntity(transforms);
        engine::setProperty(editor::detail::entity(transforms, rotatedParent).components.at("Transform"), "rotation", glm::vec3{20, 35, 10});
        engine::setProperty(editor::detail::entity(transforms, object).components.at("Transform"), "position", glm::vec3{3, 4, 5});
        const auto before = editor::detail::entity(transforms, object).components;
        editor::detail::reparent(transforms, object, rotatedParent);
        if (editor::detail::entity(transforms, object).components != before) {
            throw std::runtime_error("Reparent changed local properties");
        }
        editor::detail::reparent(transforms, object, {});
        engine::setProperty(editor::detail::entity(transforms, rotatedParent).components.at("Transform"), "scale", glm::vec3{2, 1, 3});
        editor::detail::reparent(transforms, object, rotatedParent);
        if (editor::detail::entity(transforms, object).components != before) {
            throw std::runtime_error("Nonuniform parent scale changed local properties");
        }
        editor::detail::entity(document, child).components.emplace("Mesh", engine::describe("Mesh"));
        auto& material = editor::detail::entity(document, child).components["Material"];
        material = engine::describe("Material");
        const auto texture = engine::AssetId::generate();
        engine::setProperty(material, "texture", texture);
        const auto withReference = document;
        candidate = document; editor::detail::eraseSubtree(candidate, parent);
        history.removeEntities(document, {parent, child}); history.undo(document);
        if (document != withReference || std::get<engine::AssetId>(engine::property(editor::detail::entity(document, child).components.at("Material"), "texture")) != texture) {
            throw std::runtime_error("Delete undo lost asset reference");
        }
        std::filesystem::create_directories(root);
        std::ranges::sort(document.entities, {}, &engine::EntityDescription::id);
        document.save(root / "commands.scene.yaml");
        if (engine::SceneDocument::load(root / "commands.scene.yaml") != document) { throw std::runtime_error("Command serialization lost data"); }
        engine::AssetRegistry registry{root};
        engine::AssetStore store{registry};
        const auto first = store.primitive("box");
        const auto second = store.primitive("box");
        if (!first.get() || first.get() != second.get()) { throw std::runtime_error("Primitive cache did not share data"); }
        store.close();
        if (first.get() || second.get()) { throw std::runtime_error("Primitive close retained live references"); }
        if (!store.primitive("sphere").get()) { throw std::runtime_error("Primitive reload failed"); }
        Settings settings;
        settings.load(root);
        if (!settings.reset || !std::ranges::all_of(settings.visible, [](bool value) { return value; })) { throw std::runtime_error("Missing settings fallback"); }
        std::filesystem::create_directories(settings.file.parent_path());
        const std::string layout = "[Window][Viewport]\nPos=0,20\nSize=800,600\n\n[Docking][Data]\nDockSpace ID=0x12345678 Pos=0,20 Size=800,600 CentralNode=1\n";
        const auto write = [&](const std::string& header, const std::string& data) {
            std::ofstream output(settings.file, std::ios::binary | std::ios::trunc); output << header << '\n' << data;
        };
        write("CandyEditor 1 21 " + std::to_string(Settings::checksum(layout)), layout);
        settings.load(root);
        if (settings.reset || settings.layout != layout ||
            !settings.visible[Viewport] || settings.visible[Hierarchy] ||
            !settings.visible[Inspector] || settings.visible[Assets] || !settings.visible[Console])
        {
            throw std::runtime_error("Settings roundtrip");
        }
        for (const auto& header : {"CandyEditor 2 21 " + std::to_string(Settings::checksum(layout)), std::string{"CandyEditor 1 21 0"}, std::string{"broken"}}) {
            write(header, layout); settings.load(root);
            if (!settings.reset || !settings.layout.empty() || !std::ranges::all_of(settings.visible, [](bool value) { return value; })) { throw std::runtime_error("Corrupt settings fallback"); }
        }
        cleanup(); engine::Log::info("Editor settings CPU selftest passed"); return true;
    } catch (const std::exception& error) {
        cleanup(); engine::Log::error("Editor settings CPU selftest: {}", error.what()); return false;
    }
}
