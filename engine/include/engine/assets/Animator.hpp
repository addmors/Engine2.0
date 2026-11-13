#pragma once

#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "engine/assets/Model.hpp"

namespace engine {

// Skeletal animation runtime: evaluates animation clips over time and produces
// the final bone palette for GPU skinning. Replaces the 2017
// Skeleton/AnimNode/Bone/MenegerAnimation stack with one linear-time pass.
//
// Supports cross-fading between clips (idle <-> walk blending like the old
// `ourModel.PlayAnimation` + movement-driven switches).
class Animator final {
public:
    // Position-rotation-scale triple shared by the pose pipeline.
    struct Trs {
        glm::vec3 translation{};
        glm::quat rotation{1.0F, 0.0F, 0.0F, 0.0F};
        glm::vec3 scaling{1.0F};
    };

    explicit Animator(const Model& model);

    // Hard switch to the clip at clipIndex (time resets).
    void play(size_t clipIndex, float speed = 1.0F);

    // Smooth cross-fade to another clip over fadeDuration seconds.
    void crossFadeTo(size_t clipIndex, float fadeDuration = 0.25F, float speed = 1.0F);

    // Advances time and recomputes the bone palette. Call once per frame.
    void update(float deltaSeconds);

    // Final skinning matrices, one per bone (index = BoneInfo::id).
    [[nodiscard]] std::span<const glm::mat4> bonePalette() const { return m_palette; }

    [[nodiscard]] size_t clipCount() const { return m_model.animations().size(); }
    [[nodiscard]] size_t currentClip() const { return m_currentClip; }
    [[nodiscard]] float currentTime() const { return m_time; }
    [[nodiscard]] float normalizedTime() const;

    // Lowest vertex Y of the model skinned by the given clip (model/render
    // space), sampled across the whole clip. Walk cycles dip the feet BELOW
    // the bind-pose AABB bottom, so renderers anchor avatars by this value to
    // keep the planted foot exactly on the ground. Uses CPU skinning with the
    // same palette math as the GPU and does not disturb the live pose.
    [[nodiscard]] float clipLowestPoint(size_t clipIndex, int samples = 24) const;

    // ---- External pose driving (ragdoll) -----------------------------------
    // The ragdoll replaces clip sampling with simulated body transforms:
    // snapshotPose() freezes the current node-local pose (the ragdoll seeds
    // its bodies from it and keeps non-physical bones — neck, shoulders,
    // fingers — posed); overridePose() installs an externally built pose and
    // rebuilds the palette through the same composePalette path as update().
    [[nodiscard]] std::vector<Trs> snapshotPose() const { return m_currentPose.nodeTransforms; }
    void overridePose(const std::vector<Trs>& nodeTransforms);

    // Same palette rebuild as overridePose, but keeps any pending cross-fade:
    // it installs an externally EDITED node-local pose without ending
    // m_fadingFrom, so the next update() continues blending where it was.
    // This is the IK pass's commit step: snapshotPose() -> edit the chain
    // nodes -> commitPose(). (overridePose ends the fade because a full
    // ragdoll pose has no meaningful "previous" blend to continue.)
    void commitPose(const std::vector<Trs>& nodeTransforms);

    // Flat-node queries for external pose drivers. Globals live in the
    // assimp-wrapped model space composePalette works in (NOT the centimeter
    // space of the palette — see composePalette for the S(100) compensation).
    [[nodiscard]] int nodeCount() const { return static_cast<int>(m_nodes.size()); }
    [[nodiscard]] int nodeParentIndex(int nodeIndex) const;
    [[nodiscard]] int nodeIndexForBone(std::string_view name) const;
    [[nodiscard]] glm::mat4 nodeGlobalTransform(int nodeIndex) const;

    // Pure-TRS matrix -> position/rotation/scale (assimp node transforms are
    // TRS). A member so the ragdoll's body -> node back-conversion shares the
    // exact same decomposition as the pose pipeline.
    [[nodiscard]] static Trs decomposeTrs(const glm::mat4& matrix);

private:
    // Flattened model node tree: parents always precede children.
    struct FlatNode {
        std::string name;
        int parentIndex = -1;
        Trs staticTransform{};
        int boneId = -1; // -1 when the node is not a skinning bone
    };

    struct Pose {
        std::vector<Trs> nodeTransforms; // index-aligned with m_nodes
    };

    void flattenTree();
    void buildChannelMap(size_t clipIndex);
    void samplePose(const Animation& clip, const std::unordered_map<std::string, size_t>& channels,
        float timeSeconds, Pose& out) const;
    void blendPoses(const Pose& from, const Pose& to, float blendFactor, Pose& out) const;
    void composePalette(const Pose& pose);

    const Model& m_model;

    std::vector<FlatNode> m_nodes;
    std::vector<glm::mat4> m_inverseBind; // by bone id
    std::vector<glm::mat4> m_palette;     // by bone id
    std::vector<glm::mat4> m_globals;     // scratch: per flat node world matrices

    std::vector<std::unordered_map<std::string, size_t>> m_channelMaps; // per clip

    Pose m_currentPose;
    Pose m_fadePose;
    const Animation* m_fadingFrom = nullptr;
    size_t m_fadingFromIndex = 0;
    float m_fadeTime = 0.0F;
    float m_fadeDuration = 0.0F;

    size_t m_currentClip = 0;
    float m_time = 0.0F;
    float m_speed = 1.0F;
};

} // namespace engine
