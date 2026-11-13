#pragma once

#include <optional>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "engine/assets/Animator.hpp"

namespace engine {

// Analytic two-bone IK for a skinned humanoid limb over the Animator's flat
// node hierarchy (e.g. RightArm -> RightForeArm -> RightHand). Bullet plays
// no part in the solve — it only feeds clamped targets (see
// PhysicsWorld::clampSphereTarget): "Bullet as a sensor, math as solver".
//
// Space conventions (the cm trap, same mapping as Ragdoll.hpp): node globals
// live in the assimp unit-wrapped palette space g_m, and
//   world = modelToWorld * S(100) * g_m
//   g_m   = S(0.01) * inverse(modelToWorld) * world
// The solver converts the world target into g_m once and works there — the
// mapping is uniform scale + rigid, so angles and length ratios survive the
// round trip and the local TRS back-conversion stays exact.
class TwoBoneIk final {
public:
    // Node indices of the limb: shoulder ("root"), elbow ("mid"), wrist
    // ("end"). A node's origin IS its joint in this rig.
    struct Chain {
        int root = -1;
        int mid = -1;
        int end = -1;
    };

    // Resolves the chain by bone names (the same table the ragdoll's parts
    // use). Returns false when any of the three is missing.
    bool attach(const Animator& animator, std::string_view rootBone,
        std::string_view midBone, std::string_view endBone);

    [[nodiscard]] bool attached() const { return m_chain.root >= 0 && m_chain.mid >= 0 && m_chain.end >= 0; }
    [[nodiscard]] const Chain& chain() const { return m_chain; }

    // Node-palette (g_m) space -> world: world = modelToWorld * S(100) * g_m.
    // Exposed so callers build reach targets from the same conversion the
    // solver uses (no second opinion about units).
    [[nodiscard]] static glm::mat4 gMToWorldMatrix(const glm::mat4& modelToWorld);

    // Solves the chain toward `targetWorld` (world space, ALREADY clamped by
    // the caller) and blends the three chain nodes' new local TRS into
    // `outPose` (a snapshotPose() copy, index-aligned with the flat nodes) by
    // `weight` [0..1]; weight 0 leaves outPose untouched, so the pass is a
    // no-op until faded in. The limb never stretches: unreachable targets
    // park the arm fully extended pointing at the target (the standard
    // two-bone clamp). Reads the animator's CURRENT globals (update() must
    // have run this frame): solve one chain per frame against one snapshot.
    //
    // `endWorldRotation` (optional, g_m space): when set, the END node is
    // oriented to it instead of keeping its animated rotation — the foot's
    // slope roll (FootGrounding plants the ankle on a hillside and the sole
    // plane must follow the contact normal). Blended by the same weight;
    // the animated scale is preserved.
    void solve(const Animator& animator, const glm::mat4& modelToWorld,
        const glm::vec3& targetWorld, float weight, std::vector<Animator::Trs>& outPose,
        std::optional<glm::quat> endWorldRotation = std::nullopt) const;

private:
    Chain m_chain;
};

} // namespace engine