#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "engine/assets/Model.hpp"

namespace engine {

// Skeletal animation runtime: evaluates animation clips over time and produces
// the final bone palette for GPU skinning. Replaces the 2017
// Skeleton/AnimNode/Bone/MenegerAnimation stack with one linear-time pass.
//
// Clip switches use the old MenegerAnimation/TransitAnimation recipe: the
// live pose freezes at the switch and glides into the new clip's frame-0
// pose, and the new clip only starts playing once that pull-in finishes
// (idle <-> walk switches like the old `ourModel.PlayAnimation` stack).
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

    // Old-engine transition (MenegerAnimation::resetCur + TransitAnimation):
    // freezes the current pose and glides it into the new clip's frame-0 pose
    // over fadeDuration seconds; the new clip starts playing from its
    // beginning only after the pull-in. Same-clip requests are ignored.
    void crossFadeTo(size_t clipIndex, float fadeDuration = 0.1F, float speed = 1.0F);

    // Advances time and recomputes the bone palette. Call once per frame.
    void update(float deltaSeconds);

    // Final skinning matrices, one per bone (index = BoneInfo::id).
    [[nodiscard]] std::span<const glm::mat4> bonePalette() const { return m_palette; }

    [[nodiscard]] size_t clipCount() const { return m_model.animations().size(); }
    [[nodiscard]] size_t currentClip() const { return m_currentClip; }
    [[nodiscard]] float currentTime() const { return m_time; }
    [[nodiscard]] float normalizedTime() const;
    struct GaitProfile {
        float duration = 0.0F;
        float groundSpeed = 0.0F;
        float leftMinHeight = 0.0F;
        float rightMinHeight = 0.0F;
    };
    // Analyze in-place stance motion without changing the live animation.
    [[nodiscard]] GaitProfile measureGait(size_t clipIndex, float modelScale, int samples = 120) const;
    [[nodiscard]] std::string_view clipName(size_t clipIndex) const;

    // Lowest vertex Y of the model skinned by the given clip (model/render
    // space), sampled across the whole clip. Walk cycles dip the feet BELOW
    // the bind-pose AABB bottom, so renderers anchor avatars by this value to
    // keep the planted foot exactly on the ground. Uses CPU skinning with the
    // same palette math as the GPU and does not disturb the live pose.
    [[nodiscard]] float clipLowestPoint(size_t clipIndex, int samples = 24) const;

    // Current skinned vertices primarily weighted to this bone or its descendants.
    // Used to fit physical shapes to the visible mesh, including heels and toes.
    [[nodiscard]] std::vector<glm::vec3> skinnedVerticesForBone(std::string_view name) const;

    // ---- External pose driving (ragdoll) -----------------------------------
    // The ragdoll replaces clip sampling with simulated body transforms:
    // snapshotPose() freezes the current node-local pose (the ragdoll seeds
    // its bodies from it and keeps non-physical bones — neck, shoulders,
    // fingers — posed); overridePose() installs an externally built pose and
    // rebuilds the palette through the same composePalette path as update().
    [[nodiscard]] std::vector<Trs> snapshotPose() const { return m_currentPose.nodeTransforms; }
    void overridePose(const std::vector<Trs>& nodeTransforms);

    // Same palette rebuild as overridePose, but keeps any pending transit:
    // it installs an externally EDITED node-local pose without ending
    // m_transiting, so the next update() continues the pull-in where it was.
    // This is the IK pass's commit step: snapshotPose() -> edit the chain
    // nodes -> commitPose(). (overridePose ends the transit because a full
    // ragdoll pose has no meaningful "previous" blend to continue.)
    void commitPose(const std::vector<Trs>& nodeTransforms);

    // Flat-node queries for external pose drivers. Globals are in the rig's
    // own node space — the same space as the palette and the vertices (the
    // loader no longer applies assimp's COLLADA unit wrap), so
    // world = modelToWorld * nodeGlobalTransform(i) and no unit factor has to
    // be reapplied anywhere.
    [[nodiscard]] int nodeCount() const { return static_cast<int>(m_nodes.size()); }
    [[nodiscard]] int nodeParentIndex(int nodeIndex) const;
    [[nodiscard]] int nodeIndexForBone(std::string_view name) const;
    [[nodiscard]] glm::mat4 nodeGlobalTransform(int nodeIndex) const;

    // ---- Animation velocity (external drivers) -------------------------------
    // Globals of the PREVIOUS sampled pose plus the real-seconds interval
    // between the two samples: an external driver (the ragdoll) finite-
    // differences per-bone motion from the pair, so bodies seed with the
    // velocities the animation was visibly producing (a waving arm keeps
    // waving). The span is empty when unknown: before the first update(),
    // on a pose right after an override (a ragdoll pose differenced against
    // a clip pose would fabricate motion), or on a zero-dt frame. Valid only
    // until the next update() — the ragdoll consumes it at construction.
    [[nodiscard]] std::span<const glm::mat4> previousGlobals() const { return m_previousGlobals; }
    [[nodiscard]] float previousDeltaSeconds() const { return m_previousDelta; }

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
    // Lazy per-clip mapping flat node index -> channel index. const over a
    // mutable cache so const samplers (clipLowestPoint) populate it too.
    void buildChannelMap(size_t clipIndex) const;
    void samplePose(const Animation& clip, const std::vector<int>& nodeToChannel,
        float timeSeconds, Pose& out) const;
    void blendPoses(const Pose& from, const Pose& to, float blendFactor, Pose& out) const;
    // Node locals -> globals + skinning palette. One space throughout (see
    // the class comment), so the palette is global * inverseBind. Shared by
    // composePalette() and the CPU-skinning sampler so both agree exactly.
    void composePose(const Pose& pose, std::vector<glm::mat4>& globals,
        std::vector<glm::mat4>& palette) const;
    void composePalette(const Pose& pose);

    const Model& m_model;

    std::vector<FlatNode> m_nodes;
    std::vector<glm::mat4> m_inverseBind; // by bone id
    std::vector<glm::mat4> m_palette;     // by bone id
    std::vector<glm::mat4> m_globals;     // scratch: per flat node world matrices

    // Previous sampled pose for external velocity estimates (previousGlobals):
    // the globals as they were BEFORE the last update() recomputed them, plus
    // the real seconds that update advanced the pose by. m_globalsSampled
    // marks m_globals as an actual sample — the constructor's bind pose and a
    // ragdoll's overridden pose are not, and differencing either against a
    // clip pose would fabricate motion.
    std::vector<glm::mat4> m_previousGlobals;
    float m_previousDelta = 0.0F;
    bool m_globalsSampled = false;
    bool m_poseOverridden = false;

    // Lazy per-clip cache: flat node index -> animation channel index, -1 when
    // the node has no channel in that clip. Built on a clip's first use; built
    // maps are exactly m_nodes.size() wide (that doubles as the built flag).
    // mutable: a const sampler (clipLowestPoint) may build its clip's entry.
    mutable std::vector<std::vector<int>> m_channelMaps;

    Pose m_currentPose;
    // Old-engine transition state (TransitAnimation): m_transitFrom is the
    // pose frozen at the switch ("nowPos"), m_transitTo the new clip's
    // frame-0 pose ("zeroPos") held static for the whole pull-in.
    Pose m_transitFrom;
    Pose m_transitTo;
    bool m_transiting = false;
    float m_transitTime = 0.0F;
    float m_transitDuration = 0.0F;

    size_t m_currentClip = 0;
    float m_time = 0.0F;
    float m_speed = 1.0F;
};

} // namespace engine
