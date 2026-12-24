#pragma once

#include <memory>
#include <stdexcept>
#include <limits>
#include "engine/animation/Animator.hpp"
#include "engine/animation/IkSolver.hpp"
#include "engine/physics/PhysicsWorld.hpp"
#include "engine/physics/Ragdoll.hpp"
#include "engine/geometry/Aabb.hpp"
#include "engine/renderers/SceneRenderer.hpp"
#include <glm/gtc/matrix_transform.hpp>

namespace engine {

// Model and pose drivers outlive every draw; packets copy each palette independently.
class SkinnedSceneFixture {
public:
    explicit SkinnedSceneFixture(SceneRenderer& renderer)
    {
        auto loaded = Model::loadFromFile("assets/objects/dragon/ganfaul_m_aure.dae");
        if (!loaded) { throw std::runtime_error(loaded.error().message); }
        m_model = std::make_unique<Model>(std::move(*loaded));
        for (const auto* clip : {"Idle.dae", "Walking.dae"}) {
            auto result = m_model->loadAnimations(std::string{"assets/objects/dragon/"} + clip);
            if (!result) { throw std::runtime_error(result.error().message); }
        }
        m_first = std::make_unique<Animator>(*m_model);
        m_second = std::make_unique<Animator>(*m_model);
        m_second->play(2);
        m_second->update(0.43F);
        for (const auto& mesh : m_model->meshes()) { m_meshes.push_back(renderer.uploadMesh(mesh)); }
        m_textures = {renderer.createTextureFromFile("assets/objects/dragon/textures/Ganfaul_diffuse.png", true),
            renderer.createTextureFromFile("assets/objects/dragon/textures/Ganfaul_normal.png"),
            renderer.createTextureFromFile("assets/objects/dragon/textures/Ganfaul_specular.png")};
        for (auto texture : m_textures) { if (!texture) { throw std::runtime_error("Skinned fixture texture failed"); } }
        const auto bounds = generateAabb(*m_model);
        const float scale = 3.8F / (2.0F * glm::max(bounds.halfExtents.x,
            glm::max(bounds.halfExtents.y, bounds.halfExtents.z)));
        m_fit = glm::scale(glm::mat4{1}, glm::vec3{scale}) * glm::translate(glm::mat4{1}, -bounds.center);
        if (!m_ik.attach(*m_first, "RightArm", "RightForeArm", "RightHand")) {
            throw std::runtime_error("Skinned fixture IK chain missing");
        }
    }

    void validateRejectedDraws(SceneRenderer& renderer)
    {
        const auto rejects = [](const auto& operation) {
            bool rejected = false;
            try { operation(); } catch (const std::runtime_error&) { rejected = true; }
            if (!rejected) { throw std::runtime_error("Invalid skinning input was accepted"); }
        };
        SkinnedDraw draw{m_meshes.front(), glm::mat4{1}, m_textures, {}};
        rejects([&] { renderer.draw(draw); });
        draw.bones.resize(129, glm::mat4{1});
        rejects([&] { renderer.draw(draw); });
        Mesh probe;
        probe.vertices.resize(3);
        probe.indices = {0,1,2};
        probe.vertices[0].boneWeights[0] = 1.0F;
        for (int id : {-1,128}) {
            probe.vertices[0].boneIds[0] = id;
            rejects([&] { (void)renderer.uploadMesh(probe); });
        }
        probe.vertices[0].boneIds[0] = 2;
        for (float weight : {-0.1F, std::numeric_limits<float>::quiet_NaN()}) {
            probe.vertices[0].boneWeights[0] = weight;
            rejects([&] { (void)renderer.uploadMesh(probe); });
        }
        probe.vertices[0].boneWeights[0] = 1.0F;
        draw.mesh = renderer.uploadMesh(probe);
        draw.bones.resize(2);
        rejects([&] { renderer.draw(draw); });
        draw.bones.resize(3, glm::mat4{1});
        draw.bones[0][0][0] = std::numeric_limits<float>::quiet_NaN();
        rejects([&] { renderer.draw(draw); });
    }

    Environment environment(float aspect) const
    {
        Environment result;
        result.cameraPosition = {0, 1.5F, 10};
        result.view = glm::lookAt(result.cameraPosition, glm::vec3{0}, glm::vec3{0,1,0});
        result.projection = glm::perspective(glm::radians(45.0F), aspect, 0.1F, 100.0F);
        return result;
    }

    void draw(SceneRenderer& renderer, unsigned frame, bool advance = true)
    {
        const glm::mat4 left = glm::translate(glm::mat4{1}, {-2.2F,0,0}) * m_fit;
        const glm::mat4 right = glm::translate(glm::mat4{1}, {2.2F,0,0}) * m_fit;
        // Shadow and main must consume exactly the same pose.
        if (advance) {
            if (frame == 30) { m_first->play(2); }
            if (frame >= 30 && frame < 90) { m_first->update(1.0F/60.0F); }
            m_second->update(1.0F/60.0F);
            if (frame >= 60 && frame < 90) {
                auto pose = m_first->snapshotPose();
                const auto wrist = glm::vec3{left * m_first->nodeGlobalTransform(m_ik.chain().end) * glm::vec4{0,0,0,1}};
                m_ik.solve(*m_first, left, wrist + glm::vec3{0.6F,0.5F,0.3F}, 1.0F, pose);
                m_first->commitPose(pose);
            }
            if (frame == 90) {
                m_ragdoll = std::make_unique<Ragdoll>(m_physics, *m_first, left, false);
                if (!m_ragdoll->valid()) { throw std::runtime_error("Skinned fixture ragdoll failed"); }
            }
            if (frame >= 90) { m_physics.step(1.0F/60.0F); m_ragdoll->update(); }
        }
        for (auto mesh : m_meshes) {
            const auto a = m_first->bonePalette();
            SkinnedDraw owned{mesh, left, m_textures, {a.begin(), a.end()}};
            renderer.draw(owned);
            // Deliberately overwrite caller storage after submission; queued data must own a copy.
            std::fill(owned.bones.begin(), owned.bones.end(), glm::mat4{0});
            const auto b = m_second->bonePalette();
            renderer.draw(SkinnedDraw{mesh, right, m_textures, {b.begin(), b.end()}});
        }
    }
private:
    std::unique_ptr<Model> m_model;
    std::unique_ptr<Animator> m_first, m_second;
    PhysicsWorld m_physics;
    std::unique_ptr<Ragdoll> m_ragdoll;
    TwoBoneIk m_ik;
    std::vector<MeshHandle> m_meshes;
    std::array<TextureHandle,3> m_textures{};
    glm::mat4 m_fit{1};
};
} // namespace engine
