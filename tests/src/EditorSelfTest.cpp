#include "EditorSelfTest.hpp"
#include "WorkspaceSettings.hpp"
#include "SceneCommands.hpp"
#include "ViewportTools.hpp"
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
        history.begin(current); history.apply(current, candidate); history.commit(current);
        history.undo(current);
        if (current != doc || history.canUndo()) { throw std::runtime_error("Group drag was not one Undo"); }
        history.redo(current);
        if (current != candidate) { throw std::runtime_error("Group Redo lost transform"); }
    }
    const auto original = doc;
    glm::mat4 shear{1}; shear[1][0] = 0.4F;
    bool rejected = false;
    try { (void)applyGroupTransform(doc, ids, shear); } catch (const std::exception&) { rejected = true; }
    if (!rejected || doc != original) { throw std::runtime_error("Group shear rejection was not atomic"); }
    engine::Log::info("Group selection and transforms passed: Shift, prune, world delta, hierarchy, shear, Undo/Redo");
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
    camera.yaw = camera.pitch = 0;
    camera.distance = 10;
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
        auto candidate = tools.draw(document, camera, selected, {10, 10}, {900, 650}, inputEnabled, {}, group);
        if (tools.started) { history.begin(document); }
        if (candidate) { history.apply(document, std::move(*candidate)); }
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
    const auto root = std::filesystem::temp_directory_path() / ("candy-editor-test-" + engine::AssetId::generate().string());
    const auto cleanup = [&] { std::error_code ignored; std::filesystem::remove_all(root, ignored); };
    try {
        checkGizmoInteraction();
        checkSelection();
        checkGroupTransform();
        engine::SceneDocument document;
        const auto parent = editor::detail::createEntity(document);
        const auto child = editor::detail::createEntity(document);
        editor::detail::entity(document, child).parent = parent;
        const auto original = document;
        editor::detail::SceneHistory history;
        auto candidate = document;
        const auto copy = editor::detail::duplicateSubtree(candidate, parent);
        history.apply(document, candidate);
        if (document.entities.size() != 4 || !copy) { throw std::runtime_error("Subtree duplicate failed"); }
        history.undo(document);
        if (document != original) { throw std::runtime_error("Undo lost IDs or hierarchy"); }
        history.redo(document);
        if (document != candidate) { throw std::runtime_error("Redo lost IDs or hierarchy"); }
        history.begin(document);
        candidate = document; editor::detail::eraseSubtree(candidate, copy); history.apply(document, candidate);
        candidate = document; editor::detail::createEntity(candidate); history.apply(document, candidate);
        history.commit(document); history.undo(document);
        if (document.entities.size() != 4) { throw std::runtime_error("Drag command was not coalesced"); }
        bool rejected = false;
        try { editor::detail::reparent(document, parent, child); } catch (const std::exception&) { rejected = true; }
        if (!rejected || document.entities.size() != 4) { throw std::runtime_error("Cyclic parent accepted"); }
        engine::SceneDocument transforms;
        const auto rotatedParent = editor::detail::createEntity(transforms);
        const auto object = editor::detail::createEntity(transforms);
        engine::setProperty(editor::detail::entity(transforms, rotatedParent).components.at("Transform"), "rotation", glm::vec3{20, 35, 10});
        engine::setProperty(editor::detail::entity(transforms, object).components.at("Transform"), "position", glm::vec3{3, 4, 5});
        const auto before = editor::detail::worldMatrix(transforms, object);
        editor::detail::reparent(transforms, object, rotatedParent);
        const auto after = editor::detail::worldMatrix(transforms, object);
        for (int column = 0; column < 4; ++column) {
            if (glm::length(before[column] - after[column]) > 0.0001F) { throw std::runtime_error("Reparent changed world transform"); }
        }
        editor::detail::reparent(transforms, object, {});
        engine::setProperty(editor::detail::entity(transforms, rotatedParent).components.at("Transform"), "scale", glm::vec3{2, 1, 3});
        const auto beforeInvalid = transforms;
        rejected = false;
        try { editor::detail::reparent(transforms, object, rotatedParent); } catch (const std::exception&) { rejected = true; }
        if (!rejected || transforms != beforeInvalid) { throw std::runtime_error("Shear rejection modified document"); }
        editor::detail::entity(document, child).components.emplace("Mesh", engine::describe("Mesh"));
        auto& material = editor::detail::entity(document, child).components["Material"];
        material = engine::describe("Material");
        const auto texture = engine::AssetId::generate();
        engine::setProperty(material, "texture", texture);
        const auto withReference = document;
        candidate = document; editor::detail::eraseSubtree(candidate, parent);
        history.apply(document, candidate); history.undo(document);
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
        if (settings.reset || settings.layout != layout || !settings.visible[0] || settings.visible[1] || !settings.visible[2] || settings.visible[3] || !settings.visible[4]) { throw std::runtime_error("Settings roundtrip"); }
        for (const auto& header : {"CandyEditor 2 21 " + std::to_string(Settings::checksum(layout)), std::string{"CandyEditor 1 21 0"}, std::string{"broken"}}) {
            write(header, layout); settings.load(root);
            if (!settings.reset || !settings.layout.empty() || !std::ranges::all_of(settings.visible, [](bool value) { return value; })) { throw std::runtime_error("Corrupt settings fallback"); }
        }
        cleanup(); engine::Log::info("Editor settings CPU selftest passed"); return true;
    } catch (const std::exception& error) {
        cleanup(); engine::Log::error("Editor settings CPU selftest: {}", error.what()); return false;
    }
}
