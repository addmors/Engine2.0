#include "Editor.hpp"
#include <engine/assets/AssetStore.hpp>
#include <engine/core/Log.hpp>
#include <engine/platform/Window.hpp>
#include <engine/project/ProjectContext.hpp>
#include <engine/renderers/Camera.hpp>
#include <engine/renderers/Renderer.hpp>
#include <engine/renderers/SceneRenderer.hpp>
#include <engine/scene/SceneDocument.hpp>
#include <engine/ui/Ui.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <sstream>
#include <type_traits>
#include <utility>

namespace editor {
namespace {
constexpr std::array<const char*, 5> panels{"Viewport", "Scene Hierarchy", "Inspector", "Assets", "Console"};
enum class Command { None, New, Open, Project, Save, SaveAs, Exit };
// Temporary fixed workspace, requested while the editor shell is being developed.
constexpr ImGuiDockNodeFlags workspaceFlags = ImGuiDockNodeFlags_NoUndocking
    | ImGuiDockNodeFlags_NoDockingSplit;

constexpr ImVec4 accent{0.98F, 0.48F, 0.38F, 1.0F};
constexpr ImVec4 mint{0.47F, 0.84F, 0.71F, 1.0F};

void applyEditorStyle() {
    auto& style = ImGui::GetStyle();
    style.WindowPadding = {16, 14};
    style.FramePadding = {10, 7};
    style.ItemSpacing = {10, 9};
    style.ItemInnerSpacing = {8, 6};
    style.CellPadding = {8, 7};
    style.IndentSpacing = 18;
    style.ScrollbarSize = 11;
    style.WindowRounding = 7;
    style.ChildRounding = 5;
    style.FrameRounding = 5;
    style.PopupRounding = 7;
    style.ScrollbarRounding = 8;
    style.GrabRounding = 4;
    style.TabRounding = 4;
    style.WindowBorderSize = 1;
    style.FrameBorderSize = 0;
    style.PopupBorderSize = 1;
    style.DockingSeparatorSize = 5;
    auto* colors = style.Colors;
    colors[ImGuiCol_Text] = {0.87F, 0.89F, 0.92F, 1};
    colors[ImGuiCol_TextDisabled] = {0.49F, 0.54F, 0.61F, 1};
    colors[ImGuiCol_WindowBg] = {0.075F, 0.087F, 0.105F, 1};
    colors[ImGuiCol_ChildBg] = {0.065F, 0.076F, 0.093F, 1};
    colors[ImGuiCol_PopupBg] = {0.10F, 0.12F, 0.145F, 0.99F};
    colors[ImGuiCol_Border] = {0.17F, 0.20F, 0.24F, 1};
    colors[ImGuiCol_BorderShadow] = {0, 0, 0, 0};
    colors[ImGuiCol_FrameBg] = {0.12F, 0.145F, 0.175F, 1};
    colors[ImGuiCol_FrameBgHovered] = {0.18F, 0.22F, 0.26F, 1};
    colors[ImGuiCol_FrameBgActive] = {0.22F, 0.27F, 0.31F, 1};
    colors[ImGuiCol_TitleBg] = colors[ImGuiCol_WindowBg];
    colors[ImGuiCol_TitleBgActive] = {0.12F, 0.145F, 0.175F, 1};
    colors[ImGuiCol_TitleBgCollapsed] = colors[ImGuiCol_WindowBg];
    colors[ImGuiCol_MenuBarBg] = {0.055F, 0.065F, 0.08F, 1};
    colors[ImGuiCol_ScrollbarBg] = {0, 0, 0, 0};
    colors[ImGuiCol_ScrollbarGrab] = {0.24F, 0.28F, 0.33F, 1};
    colors[ImGuiCol_ScrollbarGrabHovered] = {0.35F, 0.40F, 0.46F, 1};
    colors[ImGuiCol_ScrollbarGrabActive] = mint;
    colors[ImGuiCol_CheckMark] = mint;
    colors[ImGuiCol_SliderGrab] = mint;
    colors[ImGuiCol_SliderGrabActive] = accent;
    colors[ImGuiCol_Button] = {0.15F, 0.18F, 0.22F, 1};
    colors[ImGuiCol_ButtonHovered] = {0.23F, 0.29F, 0.33F, 1};
    colors[ImGuiCol_ButtonActive] = {0.28F, 0.35F, 0.39F, 1};
    colors[ImGuiCol_Header] = {0.14F, 0.18F, 0.21F, 1};
    colors[ImGuiCol_HeaderHovered] = {0.20F, 0.26F, 0.29F, 1};
    colors[ImGuiCol_HeaderActive] = {0.22F, 0.33F, 0.31F, 1};
    colors[ImGuiCol_Separator] = {0.17F, 0.20F, 0.24F, 1};
    colors[ImGuiCol_SeparatorHovered] = mint;
    colors[ImGuiCol_SeparatorActive] = accent;
    colors[ImGuiCol_ResizeGrip] = {0.47F, 0.84F, 0.71F, 0.15F};
    colors[ImGuiCol_ResizeGripHovered] = mint;
    colors[ImGuiCol_ResizeGripActive] = accent;
    colors[ImGuiCol_Tab] = {0.09F, 0.11F, 0.135F, 1};
    colors[ImGuiCol_TabHovered] = {0.22F, 0.28F, 0.31F, 1};
    colors[ImGuiCol_TabSelected] = {0.17F, 0.22F, 0.25F, 1};
    colors[ImGuiCol_TabSelectedOverline] = mint;
    colors[ImGuiCol_TabDimmed] = colors[ImGuiCol_Tab];
    colors[ImGuiCol_TabDimmedSelected] = {0.12F, 0.15F, 0.18F, 1};
    colors[ImGuiCol_TabDimmedSelectedOverline] = {0.32F, 0.45F, 0.43F, 1};
    colors[ImGuiCol_DockingPreview] = {0.47F, 0.84F, 0.71F, 0.35F};
    colors[ImGuiCol_DockingEmptyBg] = colors[ImGuiCol_MenuBarBg];
    colors[ImGuiCol_TextSelectedBg] = {0.47F, 0.84F, 0.71F, 0.25F};
    colors[ImGuiCol_TableBorderLight] = {0.15F, 0.18F, 0.21F, 1};
    colors[ImGuiCol_TableRowBgAlt] = {1, 1, 1, 0.025F};

    // Use the Windows UI typeface when available; keep ImGui's bundled fallback.
    const std::filesystem::path font = "C:/Windows/Fonts/segoeui.ttf";
    if (std::filesystem::is_regular_file(font)) {
        ImGui::GetIO().FontDefault = ImGui::GetIO().Fonts->AddFontFromFileTTF(font.string().c_str(), 17.0F);
    } else {
        ImFontConfig config;
        config.SizePixels = 17.0F;
        ImGui::GetIO().FontDefault = ImGui::GetIO().Fonts->AddFontDefault(&config);
    }
}

void sectionLabel(const char* text) {
    ImGui::TextColored(mint, "%s", text);
    ImGui::Spacing();
}

struct ProjectWorld {
    engine::ProjectContext project;
    engine::AssetRegistry registry;
    engine::AssetStore assets;
    engine::SceneInstance scene;
    explicit ProjectWorld(const engine::ProjectContext& source, engine::Renderer& renderer)
        : project(source), registry(source.assetRoot), assets(registry, &renderer)
    {
        registry.scan();
        scene.open(project.startupScene, registry, &assets);
    }
};

// Settings are local cache data, never part of the game document.
struct Settings {
    std::filesystem::path file;
    std::array<bool, 5> visible{true, true, true, true, true};
    bool reset = true;
    std::string layout;
    static uint64_t checksum(const std::string& text) {
        uint64_t value = 14695981039346656037ULL;
        for (const unsigned char byte : text) { value = (value ^ byte) * 1099511628211ULL; }
        return value;
    }
    void load(const std::filesystem::path& cache) {
        file = cache / "editor" / "workspace-v1.ini";
        visible.fill(true); reset = true; layout.clear();
        std::ifstream input(file, std::ios::binary);
        if (!input) { return; }
        if (std::filesystem::file_size(file) > 1024 * 1024) { return; }
        std::string header;
        std::getline(input, header);
        std::istringstream fields(header);
        std::string magic; unsigned version = 0, mask = 0; uint64_t sum = 0;
        if (!(fields >> magic >> version >> mask >> sum) || magic != "CandyEditor" || version != 1 || mask > 31) { return; }
        std::string candidate{std::istreambuf_iterator<char>{input}, {}};
        if (candidate.size() > 1024 * 1024 || checksum(candidate) != sum
            || candidate.find("[Docking][Data]") == std::string::npos) { return; }
        for (size_t i = 0; i < visible.size(); ++i) { visible[i] = (mask & (1U << i)) != 0; }
        layout = std::move(candidate); reset = false;
    }
    void save() const {
        size_t length = 0;
        const char* bytes = ImGui::SaveIniSettingsToMemory(&length);
        const std::string data{bytes, length};
        unsigned mask = 0;
        for (size_t i = 0; i < visible.size(); ++i) { if (visible[i]) { mask |= 1U << i; } }
        std::filesystem::create_directories(file.parent_path());
        auto temporary = file; temporary += ".tmp";
        {
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            output << "CandyEditor 1 " << mask << ' ' << checksum(data) << '\n' << data;
            output.flush();
            if (!output) { throw std::runtime_error("Cannot save editor workspace"); }
        }
        // A failed settings write can safely fall back to the default layout.
        std::filesystem::copy_file(temporary, file, std::filesystem::copy_options::overwrite_existing);
        std::filesystem::remove(temporary);
    }
};

class Editor {
public:
    engine::Window& window;
    engine::Ui& ui;
    engine::Renderer& renderer;
    std::unique_ptr<ProjectWorld> world;
    Settings settings;
    engine::Camera camera;
    engine::EntityId selected;
    std::filesystem::path sceneFile;
    bool dirty = false, quitting = false;
    Command pending = Command::None, guarded = Command::None, pathCommand = Command::None;
    std::array<char, 2048> path{};
    std::vector<std::string> messages;
    int viewportWidth = 0, viewportHeight = 0;
    bool dragging = false;
    bool verify = false;
    unsigned verifyFrame = 0;
    std::string captureRoot;

    Editor(engine::Window& w, engine::Ui& u, engine::Renderer& r, const engine::ProjectContext& project)
        : window(w), ui(u), renderer(r), world(std::make_unique<ProjectWorld>(project, r)), sceneFile(project.startupScene)
    {
        applyEditorStyle();
        ImGui::GetIO().IniFilename = nullptr;
        settings.load(project.cacheRoot);
        settings.reset = true;
        camera.target = {0, 2, 0}; camera.distance = 20;
        message("Opened project: " + project.name);
    }
    void message(const std::string& text) {
        messages.push_back(text); engine::Log::info("Editor: {}", text);
        if (messages.size() > 200) { messages.erase(messages.begin()); }
    }
    void save() {
        world->scene.document.save(sceneFile, &world->registry);
        dirty = false; message("Saved scene: " + sceneFile.string());
    }
    void request(Command command) {
        if (command == Command::New || command == Command::Open || command == Command::Project || command == Command::Exit) {
            if (dirty) { guarded = command; return; }
        }
        pending = command;
    }
    void execute() {
        const Command command = std::exchange(pending, Command::None);
        try {
            if (command == Command::Save && !sceneFile.empty()) { save(); }
            else if (command == Command::New) {
                engine::SceneInstance candidate;
                candidate.document.name = "Untitled";
                candidate.runtime = engine::instantiate(candidate.document.entities, &world->assets);
                world->scene = std::move(candidate); sceneFile.clear(); selected = {}; dirty = true;
            } else if (command == Command::Exit) { quitting = true; }
            else if (command != Command::None) {
                pathCommand = command == Command::Save ? Command::SaveAs : command;
                const auto value = sceneFile.empty() ? world->project.startupScene.string() : sceneFile.string();
                std::fill(path.begin(), path.end(), '\0');
                std::copy_n(value.data(), std::min(value.size(), path.size() - 1), path.data());
            }
        } catch (const std::exception& error) { message(error.what()); }
    }
    void defaultLayout(ImGuiID dock, const ImVec2& size) {
        ImGui::DockBuilderRemoveNode(dock);
        ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace | workspaceFlags);
        ImGui::DockBuilderSetNodeSize(dock, size);
        ImGuiID center = dock;
        const auto left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.20F, nullptr, &center);
        const auto right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.26F, nullptr, &center);
        const auto bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.27F, nullptr, &center);
        ImGui::DockBuilderDockWindow(panels[0], center);
        ImGui::DockBuilderDockWindow(panels[1], left);
        ImGui::DockBuilderDockWindow(panels[2], right);
        ImGui::DockBuilderDockWindow(panels[3], bottom);
        ImGui::DockBuilderDockWindow(panels[4], bottom);
        ImGui::DockBuilderFinish(dock);
        settings.visible.fill(true); settings.reset = false;
    }
    void menu() {
        if (ImGui::BeginMainMenuBar()) {
            ImGui::TextColored(accent, "C A N D Y");
            ImGui::Dummy({12, 0});
            if (ImGui::BeginMenu("File")) {
                if (ImGui::MenuItem("Open Project...", "Ctrl+Shift+O")) { request(Command::Project); }
                ImGui::Separator();
                if (ImGui::MenuItem("New Scene", "Ctrl+N")) { request(Command::New); }
                if (ImGui::MenuItem("Open Scene...", "Ctrl+O")) { request(Command::Open); }
                if (ImGui::MenuItem("Save Scene", "Ctrl+S")) { request(Command::Save); }
                if (ImGui::MenuItem("Save Scene As...", "Ctrl+Shift+S")) { request(Command::SaveAs); }
                ImGui::Separator();
                if (ImGui::MenuItem("Exit", "Alt+F4")) { request(Command::Exit); }
                ImGui::EndMenu();
            }
            for (const auto* title : {"Edit", "Selection"}) {
                if (ImGui::BeginMenu(title)) {
                    ImGui::TextDisabled("Scene editing is available in roadmap item 6");
                    ImGui::MenuItem(title == std::string_view{"Edit"} ? "Undo" : "Duplicate", nullptr, false, false);
                    ImGui::EndMenu();
                }
            }
            if (ImGui::BeginMenu("View")) {
                for (size_t i = 0; i < panels.size(); ++i) { ImGui::MenuItem(panels[i], nullptr, &settings.visible[i]); }
                if (ImGui::MenuItem("Reset Layout")) { settings.reset = true; }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Help")) {
                ImGui::TextUnformatted("Candy Editor | RMB orbit | MMB pan | Wheel zoom");
                ImGui::TextUnformatted("Inspector is read only at this stage.");
                ImGui::EndMenu();
            }
            const float projectWidth = ImGui::CalcTextSize(world->project.name.c_str()).x;
            if (ImGui::GetContentRegionAvail().x > projectWidth + 30) {
                ImGui::SetCursorPosX(ImGui::GetWindowWidth() - projectWidth - 22);
                ImGui::TextDisabled("%s", world->project.name.c_str());
            }
            ImGui::EndMainMenuBar();
        }
        const auto& io = ImGui::GetIO();
        if (!io.WantTextInput && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) && io.KeyCtrl) {
            if (ImGui::IsKeyPressed(ImGuiKey_N, false)) { request(Command::New); }
            if (ImGui::IsKeyPressed(ImGuiKey_O, false)) { request(io.KeyShift ? Command::Project : Command::Open); }
            if (ImGui::IsKeyPressed(ImGuiKey_S, false)) { request(io.KeyShift ? Command::SaveAs : Command::Save); }
        }
    }
    void workspaceBars() {
        const auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings
            | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoScrollbar;
        auto* viewport = ImGui::GetMainViewport();
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{16, 8});
        if (ImGui::BeginViewportSideBar("##SceneToolbar", viewport, ImGuiDir_Up, 46.0F, flags)) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(mint, "SCENE");
            ImGui::SameLine(0, 20);
            ImGui::Text("%s%s", world->scene.document.name.c_str(), dirty ? " *" : "");
            ImGui::SameLine(0, 20);
            ImGui::TextDisabled("%s", dirty ? "Unsaved changes" : "All changes saved");
            const float actionsWidth = 230;
            if (ImGui::GetWindowWidth() - actionsWidth > ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + 20) {
                ImGui::SameLine(ImGui::GetWindowWidth() - actionsWidth);
                if (ImGui::Button("Open", {80, 0})) { request(Command::Open); }
                ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.25F, 0.42F, 0.36F, 1});
                if (ImGui::Button("Save scene", {120, 0})) { request(Command::Save); }
                ImGui::PopStyleColor();
            }
        }
        ImGui::End();
        ImGui::PopStyleVar();
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{16, 5});
        if (ImGui::BeginViewportSideBar("##WorkspaceStatus", viewport, ImGuiDir_Down, 29.0F, flags)) {
            ImGui::TextColored(mint, "EDITOR");
            ImGui::SameLine(0, 22);
            ImGui::TextDisabled("%zu objects", world->scene.document.entities.size());
            ImGui::SameLine(0, 22);
            ImGui::TextDisabled("%zu assets", world->registry.records().size());
            const std::string info = std::string{renderer.viewportFlipped() ? "OpenGL 4.6" : "Vulkan 1.4"}
                + "   /   " + std::to_string(viewportWidth) + " x " + std::to_string(viewportHeight);
            const float infoWidth = ImGui::CalcTextSize(info.c_str()).x;
            if (ImGui::GetWindowWidth() - infoWidth - 18 > ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + 24) {
                ImGui::SameLine(ImGui::GetWindowWidth() - infoWidth - 18);
                ImGui::TextDisabled("%s", info.c_str());
            }
        }
        ImGui::End();
        ImGui::PopStyleVar();
    }
    void dialogs() {
        if (guarded != Command::None && pathCommand == Command::None && !ImGui::IsPopupOpen("Unsaved scene")) { ImGui::OpenPopup("Unsaved scene"); }
        if (ImGui::BeginPopupModal("Unsaved scene", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("Save your scene before continuing?");
            if (ImGui::Button("Save")) {
                try {
                    if (sceneFile.empty()) { pending = Command::SaveAs; ImGui::CloseCurrentPopup(); }
                    else { save(); pending = guarded; guarded = Command::None; ImGui::CloseCurrentPopup(); }
                } catch (const std::exception& error) { message(error.what()); }
            }
            ImGui::SameLine();
            if (ImGui::Button("Discard")) { pending = guarded; guarded = Command::None; ImGui::CloseCurrentPopup(); }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) { guarded = Command::None; ImGui::CloseCurrentPopup(); }
            ImGui::EndPopup();
        }
        if (pathCommand != Command::None && !ImGui::IsPopupOpen("File path")) { ImGui::OpenPopup("File path"); }
        if (ImGui::BeginPopupModal("File path", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted(pathCommand == Command::Project ? "Project file (*.candy.yaml)" : "Scene file (*.scene.yaml)");
            ImGui::TextUnformatted("Enter an absolute path, or a path relative to the current project.");
            ImGui::SetNextItemWidth(620);
            ImGui::InputText("Path", path.data(), path.size());
            if (ImGui::Button("Continue")) {
                try {
                    std::filesystem::path file{path.data()};
                    if (file.empty()) { throw std::runtime_error("Choose a file path"); }
                    if (file.is_relative()) { file = world->project.file.parent_path() / file; }
                    if (pathCommand == Command::Project) {
                        auto candidate = std::make_unique<ProjectWorld>(engine::ProjectContext::load(file), renderer);
                        settings.save();
                        world = std::move(candidate); sceneFile = world->project.startupScene;
                        settings.load(world->project.cacheRoot);
                        ImGui::ClearIniSettings();
                        settings.reset = true;
                        selected = {}; dirty = false;
                    } else if (pathCommand == Command::Open) {
                        world->scene.open(file, world->registry, &world->assets);
                        sceneFile = file; selected = {}; dirty = false;
                    } else {
                        world->scene.document.save(file, &world->registry);
                        sceneFile = file; dirty = false;
                        if (guarded != Command::None) { pending = guarded; guarded = Command::None; }
                    }
                    message("File operation completed: " + file.string());
                    pathCommand = Command::None; ImGui::CloseCurrentPopup();
                } catch (const std::exception& error) { message(error.what()); }
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) { pathCommand = Command::None; ImGui::CloseCurrentPopup(); }
            ImGui::EndPopup();
        }
    }
    std::string entityName(const engine::EntityDescription& entity) const {
        const auto found = entity.components.find("Name");
        return found == entity.components.end() ? entity.id.value.string() : std::get<std::string>(engine::property(found->second, "value"));
    }
    void hierarchy(engine::EntityId parent = {}) {
        for (const auto& entity : world->scene.document.entities) {
            if (entity.parent != parent) { continue; }
            ImGui::PushID(entity.id.value.string().c_str());
            auto flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
            const bool hasChildren = std::ranges::any_of(world->scene.document.entities,
                [&](const auto& child) { return child.parent == entity.id; });
            if (!hasChildren) { flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen; }
            if (entity.id == selected) { flags |= ImGuiTreeNodeFlags_Selected; }
            const bool open = ImGui::TreeNodeEx(entityName(entity).c_str(), flags);
            if (ImGui::IsItemClicked()) { selected = entity.id; }
            const auto marker = entity.components.contains("Terrain") ? ImVec4{0.83F, 0.71F, 0.44F, 1} : mint;
            const auto row = ImGui::GetItemRectMin();
            ImGui::GetWindowDrawList()->AddCircleFilled(
                {ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x - 8, row.y + ImGui::GetTextLineHeight() * 0.5F},
                3.0F, ImGui::ColorConvertFloat4ToU32(marker));
            if (open && hasChildren) { hierarchy(entity.id); ImGui::TreePop(); }
            ImGui::PopID();
        }
    }
    void inspector() {
        for (const auto& entity : world->scene.document.entities) {
            if (entity.id != selected) { continue; }
            sectionLabel("SELECTED OBJECT");
            ImGui::PushFont(nullptr, 23.0F);
            ImGui::TextWrapped("%s", entityName(entity).c_str());
            ImGui::PopFont();
            ImGui::TextDisabled("%zu components  /  Read only", entity.components.size());
            ImGui::TextDisabled("ID  %.8s...", entity.id.value.string().c_str());
            if (ImGui::IsItemHovered()) { ImGui::SetTooltip("%s", entity.id.value.string().c_str()); }
            ImGui::Spacing(); ImGui::Separator(); ImGui::Spacing();
            for (const auto& [name, component] : entity.components) {
                if (!ImGui::CollapsingHeader(name.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) { continue; }
                ImGui::PushID(name.c_str());
                if (!ImGui::BeginTable("Properties", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
                    ImGui::PopID(); continue;
                }
                ImGui::TableSetupColumn("Property", ImGuiTableColumnFlags_WidthStretch, 0.8F);
                ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 1.2F);
                for (const auto& spec : engine::componentSpecs()) {
                    if (spec.name != component.type) { continue; }
                    for (const auto& field : spec.fields) {
                        ImGui::TableNextRow(); ImGui::TableNextColumn();
                        ImGui::TextDisabled("%s", field.name.c_str());
                        if (!field.units.empty() && ImGui::IsItemHovered()) { ImGui::SetTooltip("%s", field.units.c_str()); }
                        ImGui::TableNextColumn();
                        const auto& value = engine::property(component, field.name);
                        std::visit([&](const auto& item) {
                            using T = std::decay_t<decltype(item)>;
                            if constexpr (std::is_same_v<T, glm::vec3>) { ImGui::TextWrapped("%.4g,  %.4g,  %.4g", item.x, item.y, item.z); }
                            else if constexpr (std::is_same_v<T, float>) { ImGui::Text("%.4g", item); }
                            else if constexpr (std::is_same_v<T, engine::AssetId>) {
                                ImGui::TextDisabled(item ? "%.8s..." : "None", item.string().c_str());
                                if (item && ImGui::IsItemHovered()) { ImGui::SetTooltip("%s", item.string().c_str()); }
                            }
                            else { ImGui::TextWrapped("%s", item.c_str()); }
                        }, value);
                    }
                }
                ImGui::EndTable(); ImGui::PopID();
                ImGui::Spacing();
            }
            return;
        }
        ImGui::Dummy({0, 32});
        sectionLabel("NOTHING SELECTED");
        ImGui::TextWrapped("Select an object in the hierarchy to explore its components.");
        ImGui::Spacing();
        ImGui::TextDisabled("Scene properties appear here.");
    }
    void viewport() {
        viewportWidth = viewportHeight = 0;
        if (!settings.visible[0]) { renderer.setViewportSize(0, 0); dragging = false; return; }
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0, 0});
        if (ImGui::Begin(panels[0], &settings.visible[0])) {
            const auto size = ImGui::GetContentRegionAvail();
            const auto scale = ImGui::GetIO().DisplayFramebufferScale;
            viewportWidth = std::clamp(static_cast<int>(size.x * scale.x), 0, 8192);
            viewportHeight = std::clamp(static_cast<int>(size.y * scale.y), 0, 8192);
            renderer.setViewportSize(viewportWidth, viewportHeight);
            if (viewportWidth > 0 && viewportHeight > 0 && renderer.viewportTexture()) {
                const auto uv0 = renderer.viewportFlipped() ? ImVec2{0, 1} : ImVec2{0, 0};
                const auto uv1 = renderer.viewportFlipped() ? ImVec2{1, 0} : ImVec2{1, 1};
                ImGui::Image(static_cast<ImTextureID>(renderer.viewportTexture()), size, uv0, uv1);
                const bool hovered = ImGui::IsItemHovered();
                const auto imageMin = ImGui::GetItemRectMin();
                const auto imageMax = ImGui::GetItemRectMax();
                auto* draw = ImGui::GetWindowDrawList();
                const ImVec2 badgeMin{imageMin.x + 16, imageMin.y + 16};
                draw->AddRectFilled(badgeMin, {badgeMin.x + 144, badgeMin.y + 32}, IM_COL32(16, 22, 28, 225), 5);
                draw->AddCircleFilled({badgeMin.x + 14, badgeMin.y + 16}, 3, ImGui::ColorConvertFloat4ToU32(mint));
                draw->AddText({badgeMin.x + 26, badgeMin.y + 6}, IM_COL32(215, 226, 230, 255), "Perspective");
                if (size.x > 460 && size.y > 100) {
                    constexpr const char* hint = "RMB  Orbit    MMB  Pan    Scroll  Zoom";
                    const auto textSize = ImGui::CalcTextSize(hint);
                    const ImVec2 hintMin{imageMax.x - textSize.x - 30, imageMax.y - 44};
                    draw->AddRectFilled(hintMin, {imageMax.x - 14, imageMax.y - 14}, IM_COL32(16, 22, 28, 210), 5);
                    draw->AddText({hintMin.x + 8, hintMin.y + 5}, IM_COL32(190, 204, 212, 255), hint);
                }
                const auto& io = ImGui::GetIO();
                const bool active = glfwGetWindowAttrib(window.handle(), GLFW_FOCUSED) && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
                if (!active || (!ImGui::IsMouseDown(ImGuiMouseButton_Right) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle))) { dragging = false; }
                if (active && hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle))) {
                    dragging = true; ImGui::SetWindowFocus();
                }
                if (!hovered || !ImGui::IsWindowFocused()) { dragging = false; }
                if (dragging) {
                    if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) { camera.orbitDrag(io.MouseDelta.x, io.MouseDelta.y); }
                    if (ImGui::IsMouseDown(ImGuiMouseButton_Middle)) { camera.panDrag(io.MouseDelta.x, io.MouseDelta.y, camera.distance * 0.0015F); }
                }
                if (active && hovered) { camera.zoomStep(io.MouseWheel); }
            }
        } else { renderer.setViewportSize(0, 0); dragging = false; }
        ImGui::End(); ImGui::PopStyleVar();
    }
    void frame() {
        ui.beginFrame();
        menu();
        workspaceBars();
        const auto* vp = ImGui::GetMainViewport();
        const auto dock = ImGui::GetID("CandyWorkspace");
        if (settings.reset) { defaultLayout(dock, vp->WorkSize); }
        ImGui::DockSpaceOverViewport(dock, vp, workspaceFlags);
        if (verify) {
            if (verifyFrame == 8) {
                const auto* hierarchyWindow = ImGui::FindWindowByName(panels[1]);
                const auto* assetsWindow = ImGui::FindWindowByName(panels[3]);
                if (!hierarchyWindow || !assetsWindow || !hierarchyWindow->DockId || !assetsWindow->DockId) { throw std::runtime_error("Default docking missing"); }
                ImGuiID remaining = hierarchyWindow->DockId;
                const auto extra = ImGui::DockBuilderSplitNode(remaining, ImGuiDir_Down, 0.45F, nullptr, &remaining);
                ImGui::DockBuilderDockWindow(panels[4], extra);
                ImGui::DockBuilderFinish(dock);
                selected = world->scene.document.entities.empty() ? engine::EntityId{} : world->scene.document.entities.front().id;
            }
            if (verifyFrame == 12) { settings.visible[2] = false; }
            if (verifyFrame == 14) { settings.visible[2] = true; }
            if (verifyFrame == 16) { settings.visible[0] = false; }
            if (verifyFrame == 18) { settings.visible[0] = true; }
            if (verifyFrame == 20) { glfwSetWindowSize(window.handle(), 1280, 800); }
            if (verifyFrame == 23) {
                settings.save();
                Settings loaded; loaded.load(world->project.cacheRoot);
                if (loaded.reset || loaded.visible != settings.visible) { throw std::runtime_error("Workspace persistence failed"); }
                ImGui::ClearIniSettings();
                ImGui::LoadIniSettingsFromMemory(loaded.layout.data(), loaded.layout.size());
            }
            if (verifyFrame == 24) {
                const auto original = world->scene.document;
                sceneFile = std::filesystem::absolute(captureRoot) / "saved.scene.yaml";
                request(Command::Save); execute();
                world->scene.open(sceneFile, world->registry, &world->assets);
                if (world->scene.document != original || dirty) { throw std::runtime_error("Editor Save/reopen failed"); }
                request(Command::New); execute();
                if (!dirty || !world->scene.document.entities.empty()) { throw std::runtime_error("New scene failed"); }
                request(Command::Exit);
                if (guarded != Command::Exit || quitting) { throw std::runtime_error("Unsaved document protection failed"); }
                guarded = Command::None;
                sceneFile = std::filesystem::absolute(captureRoot) / "saved.scene.yaml";
                world->scene.open(sceneFile, world->registry, &world->assets); dirty = false;
            }
            if (verifyFrame == 28) { settings.reset = true; }
        }
        for (size_t i = 1; i < panels.size(); ++i) {
            if (!settings.visible[i]) { continue; }
            if (ImGui::Begin(panels[i], &settings.visible[i])) {
                if (i == 1) {
                    sectionLabel("SCENE COLLECTION");
                    ImGui::TextDisabled("%zu objects", world->scene.document.entities.size());
                    ImGui::Spacing(); ImGui::Separator(); ImGui::Spacing();
                    hierarchy();
                }
                if (i == 2) { inspector(); }
                if (i == 3) {
                    sectionLabel("PROJECT ASSETS");
                    if (ImGui::BeginTable("AssetBrowser", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
                        ImGui::TableSetupColumn("Resource", ImGuiTableColumnFlags_WidthStretch);
                        ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 90);
                        for (const auto& [id, record] : world->registry.records()) {
                            ImGui::TableNextRow(); ImGui::TableNextColumn();
                            ImGui::TextUnformatted(record.path.filename().string().c_str());
                            if (ImGui::IsItemHovered()) { ImGui::SetTooltip("%s\n%s", record.path.string().c_str(), id.string().c_str()); }
                            ImGui::TableNextColumn();
                            const char* type = record.type == engine::AssetType::Texture ? "TEXTURE"
                                : record.type == engine::AssetType::Terrain ? "TERRAIN" : "MODEL";
                            ImGui::TextColored(mint, "%s", type);
                        }
                        ImGui::EndTable();
                    }
                }
                if (i == 4) {
                    sectionLabel("SESSION LOG");
                    ImGui::TextDisabled("%zu messages", messages.size());
                    ImGui::Separator(); ImGui::Spacing();
                    for (const auto& text : messages) {
                        ImGui::TextColored(mint, ">"); ImGui::SameLine();
                        ImGui::TextWrapped("%s", text.c_str());
                    }
                }
            }
            ImGui::End();
        }
        viewport(); dialogs();
        camera.update(ImGui::GetIO().DeltaTime);
        engine::Environment environment;
        environment.view = camera.viewMatrix();
        environment.projection = camera.projectionMatrix(viewportHeight > 0 ? static_cast<float>(viewportWidth) / static_cast<float>(viewportHeight) : 1.0F);
        environment.cameraPosition = camera.position();
        renderer.beginFrame(environment);
        if (viewportWidth > 0 && viewportHeight > 0) {
            const auto light = glm::ortho(-40.0F, 40.0F, -40.0F, 40.0F, 1.0F, 300.0F)
                * glm::lookAt(camera.target - glm::normalize(environment.sunDirection) * 100.0F, camera.target, glm::vec3{0, 1, 0});
            renderer.beginShadowPass(light);
            engine::drawSceneResources(renderer, world->scene.runtime->registry());
            renderer.endShadowPass();
            renderer.beginMainPass(); renderer.drawSky();
            engine::drawSceneResources(renderer, world->scene.runtime->registry());
            renderer.endMainPass();
        }
        renderer.beginOverlayPass(); renderer.endOverlayPass();
        renderer.renderUi(ui);
        if (verify && (verifyFrame == 4 || verifyFrame == 11 || verifyFrame == 31)) {
            if (!renderer.saveScreenshot(captureRoot + "/layout-" + std::to_string(verifyFrame) + ".png")) { throw std::runtime_error("Editor screenshot failed"); }
        }
        renderer.present(window);
        if (verify) {
            if ((verifyFrame == 16 || verifyFrame == 17) && (viewportWidth || viewportHeight)) { throw std::runtime_error("Hidden viewport must have no render extent"); }
            if (dirty) { throw std::runtime_error("Workspace changes modified the scene"); }
            ++verifyFrame;
        }
    }
};
}

bool testSettings() {
    const auto root = std::filesystem::temp_directory_path() / ("candy-editor-test-" + engine::AssetId::generate().string());
    const auto cleanup = [&] { std::error_code ignored; std::filesystem::remove_all(root, ignored); };
    try {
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

int run(engine::Window& window, engine::Ui& ui, engine::Renderer& renderer, const engine::ProjectContext& project, unsigned frameLimit, bool verify) {
    Editor editor{window, ui, renderer, project};
    editor.verify = verify;
    if (verify) {
        editor.captureRoot = renderer.viewportFlipped() ? "artifacts/roadmap-5/gl" : "artifacts/roadmap-5/vulkan";
        std::filesystem::create_directories(editor.captureRoot);
        editor.world->project.cacheRoot = std::filesystem::absolute(editor.captureRoot) / "cache";
        editor.settings.load(editor.world->project.cacheRoot);
        editor.settings.reset = true;
        ImGui::ClearIniSettings();
        frameLimit = 36;
    }
    unsigned frames = 0;
    unsigned minimizePhase = 0;
    while (!editor.quitting) {
        engine::Window::pollEvents();
        if (window.shouldClose()) {
            glfwSetWindowShouldClose(window.handle(), GLFW_FALSE);
            editor.request(Command::Exit);
        }
        editor.execute();
        if (editor.quitting) { break; }
        if (verify && frames == 21 && minimizePhase < 2) {
            if (minimizePhase == 0) {
                glfwIconifyWindow(window.handle());
                minimizePhase = 1;
            } else {
                engine::Window::pollEvents();
                if (!glfwGetWindowAttrib(window.handle(), GLFW_ICONIFIED)) { throw std::runtime_error("Window did not minimize"); }
                glfwRestoreWindow(window.handle());
                minimizePhase = 2;
                engine::Log::info("Editor verification: native minimize/restore; no rendering while minimized");
            }
            editor.dragging = false;
            glfwWaitEventsTimeout(0.05);
            continue;
        }
        const auto [width, height] = window.framebufferSize();
        if (width <= 0 || height <= 0) { editor.dragging = false; glfwWaitEventsTimeout(0.05); continue; }
        renderer.resize(width, height);
        editor.frame();
        ++frames;
        if (frameLimit && frames >= frameLimit) { break; }
    }
    try { editor.settings.save(); } catch (const std::exception& error) { engine::Log::error("{}", error.what()); }
    engine::Log::info("Editor closed after {} frames", frames);
    if (verify) { engine::Log::info("Editor UI verification passed: docking, hide/restore, resize, persistence, reset, document unchanged"); }
    return 0;
}
}
