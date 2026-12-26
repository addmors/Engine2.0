#pragma once
#include <engine/assets/AssetStore.hpp>
#include <array>
#include <functional>
#include <imgui.h>

namespace editor::detail
{
    class EditorDocument;

    class EditorAssets
    {
    public:
        void draw(bool &visible, bool locked, EditorDocument &document,
                  const std::function<void(const std::string &)> &message);
        void drawMaterial(EditorDocument &document);
        void applyMaterial(EditorDocument &document) const;
        void select(EditorDocument &document, const engine::AssetId &id);
        const engine::AssetId &selectedMaterial() const { return m_selected; }
        void closeMaterial() { m_selected = {}; }
        engine::MeshDraw materialPreview(EditorDocument &document) const;
        void reset() { m_selected = {}; m_name.fill(0); m_texturePath.fill(0); m_modelPath.fill(0); m_clipPath.fill(0); m_target = {}; m_clip = {}; m_textureFilter.Clear(); }

    private:
        std::array<char, 80> m_name{};
        std::array<char, 512> m_texturePath{}, m_modelPath{}, m_clipPath{};
        ImGuiTextFilter m_textureFilter;
        bool m_textureSrgb = true;
        engine::AssetId m_selected, m_target, m_clip;
        engine::MaterialDefinition m_draft;
    };
}
