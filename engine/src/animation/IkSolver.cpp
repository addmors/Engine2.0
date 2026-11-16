#include "engine/animation/IkSolver.hpp"

#include <cmath>

namespace engine {
namespace {

// `v` projected onto the plane perpendicular to `ref` and normalized; when
// `v` is (nearly) parallel to `ref`, any perpendicular to `ref` is returned.
// Same fallback as the ragdoll's helper of the same name — the elbow pole
// degenerates exactly when the animated arm already points at the target.
glm::vec3 orthogonalized(const glm::vec3& v, const glm::vec3& ref)
{
    glm::vec3 out = v - ref * glm::dot(v, ref);
    if (glm::length(out) < 1e-5F) {
        const glm::vec3 helper = std::abs(ref.y) < 0.95F ? glm::vec3{0.0F, 1.0F, 0.0F}
                                                         : glm::vec3{1.0F, 0.0F, 0.0F};
        out = helper - ref * glm::dot(helper, ref);
    }
    return glm::normalize(out);
}

// Short-arc quaternion taking unit vector `from` onto unit vector `to`.
glm::quat rotationBetween(const glm::vec3& from, const glm::vec3& to)
{
    const float d = glm::dot(from, to);
    if (d > 0.9995F) {
        return glm::quat{1.0F, 0.0F, 0.0F, 0.0F};
    }
    if (d < -0.9995F) { // 180 degrees: any axis perpendicular to `from`
        glm::vec3 axis = glm::cross(from, glm::vec3{0.0F, 0.0F, 1.0F});
        axis = glm::length(axis) < 1e-5F ? glm::vec3{1.0F, 0.0F, 0.0F} : glm::normalize(axis);
        return glm::quat{0.0F, axis.x, axis.y, axis.z}; // cos(pi/2) = 0
    }
    return glm::normalize(glm::quat{1.0F + d, glm::cross(from, to)});
}

// Rotates the matrix `m` around the g_m-space `pivot` by `rotation`:
// T(pivot) * R * T(-pivot) * m. Pivoting on a bone node's own origin (= its
// joint) is what makes a limb segment hinge in place instead of orbiting the
// model root.
glm::mat4 rotatedAbout(const glm::mat4& m, const glm::quat& rotation, const glm::vec3& pivot)
{
    glm::mat4 pivotFrame{1.0F};
    pivotFrame[3] = glm::vec4{pivot, 1.0F};
    glm::mat4 pivotInverse{1.0F};
    pivotInverse[3] = glm::vec4{-pivot, 1.0F};
    return pivotFrame * glm::mat4_cast(rotation) * pivotInverse * m;
}

} // namespace

bool TwoBoneIk::attach(const Animator& animator, std::string_view rootBone,
    std::string_view midBone, std::string_view endBone)
{
    m_chain.root = animator.nodeIndexForBone(rootBone);
    m_chain.mid = animator.nodeIndexForBone(midBone);
    m_chain.end = animator.nodeIndexForBone(endBone);
    return attached();
}

glm::mat4 TwoBoneIk::gMToWorldMatrix(const glm::mat4& modelToWorld)
{
    // Same S(100) compensation as composePalette/Ragdoll (the rig's node
    // globals sit under assimp's 0.01 unit wrap).
    static const glm::mat4 toCentimeters = glm::scale(glm::mat4{1.0F}, glm::vec3{100.0F});
    return modelToWorld * toCentimeters;
}

void TwoBoneIk::solve(const Animator& animator, const glm::mat4& modelToWorld,
    const glm::vec3& targetWorld, const float weight, std::vector<Animator::Trs>& outPose,
    const std::optional<glm::quat> endWorldRotation) const
{
    if (!attached() || weight <= 1e-3F
        || outPose.size() != static_cast<size_t>(animator.nodeCount())) {
        return;
    }

    // Globals of the pose the animator currently holds (update() ran this
    // frame). Node origins are the joints: shoulder S, elbow E, wrist W.
    const glm::mat4 gRoot = animator.nodeGlobalTransform(m_chain.root);
    const glm::mat4 gMid = animator.nodeGlobalTransform(m_chain.mid);
    const glm::mat4 gEnd = animator.nodeGlobalTransform(m_chain.end);
    const glm::vec3 shoulder = glm::vec3{gRoot[3]};
    const glm::vec3 elbow = glm::vec3{gMid[3]};
    const glm::vec3 wrist = glm::vec3{gEnd[3]};

    const float upperLength = glm::length(elbow - shoulder);
    const float foreLength = glm::length(wrist - elbow);
    if (upperLength < 1e-5F || foreLength < 1e-5F) {
        return; // degenerate rig data — keep the animated pose
    }

    // World -> g_m (uniform scales only; see the class comment).
    const glm::mat4 back
        = glm::scale(glm::mat4{1.0F}, glm::vec3{0.01F}) * glm::inverse(modelToWorld);
    const glm::vec3 target = glm::vec3{back * glm::vec4{targetWorld, 1.0F}};

    // Reach clamp: never longer than the limb. The standard two-bone result
    // for an unreachable target is full extension AT the target direction.
    const glm::vec3 toTarget = target - shoulder;
    const float reach = glm::length(toTarget);
    if (reach < 1e-5F) {
        return;
    }
    const float span = upperLength + foreLength;
    const float distance
        = glm::clamp(reach, glm::abs(upperLength - foreLength) + 1e-4F, span - 1e-4F);
    const glm::vec3 dir = toTarget / reach;

    // Elbow position: law of cosines around the shoulder, bent along the
    // animated elbow's pole (its offset from the reach axis) — the elbow
    // keeps bending the way the clip bends it instead of snapping to a
    // solver-arbitrary plane.
    const float cosShoulder = glm::clamp(
        (upperLength * upperLength + distance * distance - foreLength * foreLength)
            / (2.0F * upperLength * distance),
        -1.0F, 1.0F);
    const float sinShoulder = glm::sqrt(glm::max(0.0F, 1.0F - cosShoulder * cosShoulder));
    const glm::vec3 bendDir
        = orthogonalized(elbow - shoulder - dir * glm::dot(elbow - shoulder, dir), dir);
    const glm::vec3 elbowNew = shoulder + dir * (upperLength * cosShoulder)
        + bendDir * (upperLength * sinShoulder);

    // Joint deltas as quaternions, pivoted on the joints themselves. The
    // elbow's rotation maps the CURRENT forearm direction onto the desired
    // one (|target - elbowNew| is exactly foreLength by construction), so
    // the wrist lands on the target; its joint then rides to elbowNew.
    const glm::quat shoulderRotation
        = rotationBetween(glm::normalize(elbow - shoulder), glm::normalize(elbowNew - shoulder));
    const glm::quat elbowRotation
        = rotationBetween(glm::normalize(wrist - elbow), glm::normalize(target - elbowNew));

    const glm::mat4 gRootNew = rotatedAbout(gRoot, shoulderRotation, shoulder);
    glm::mat4 gMidNew = rotatedAbout(gMid, elbowRotation, elbow);
    gMidNew[3] = glm::vec4{elbowNew, 1.0F}; // the elbow joint rides the upper arm
    // Wrist: driven onto the target when reachable — and, when the target is
    // beyond the limb, parked at full extension along the reach axis (the
    // same formula; the forearm never stretches, it just points at where the
    // target is).
    const glm::vec3 wristGoal = elbowNew + glm::normalize(target - elbowNew) * foreLength;
    glm::mat4 gEndNew = gEnd;
    gEndNew[3] = glm::vec4{wristGoal, 1.0F};
    if (endWorldRotation) {
        // Foot roll: the end node's new local rotation realizes the caller's
        // g_m-space world orientation relative to the SOLVED mid frame
        // (child world = parent world * child local). The globals sit under
        // assimp's 0.01 unit wrap (composePalette compensates it), so the raw
        // 3x3 of gMidNew is a SCALED rotation: inverting it or quat_cast-ing
        // it directly bakes wrap factors into the result, and the end node's
        // local scale comes out off by ~wrap — the joint stays put while the
        // skinned foot inflates. Work in pure rotations: strip the uniform
        // wrap by column normalization, take the node's own scale from its
        // authored LOCAL matrix (world column lengths are the wrap, not the
        // node scale), then carry the wrap back by composing the new world
        // basis from the mid's RAW basis — inverse(gMidNew) below cancels it
        // exactly: local = R_mid^-1 * R_target * ownScale.
        const glm::mat4 localEndOld = glm::inverse(gMid) * gEnd; // authored T*R*S
        const glm::mat3 ownBasis{localEndOld};
        const glm::vec3 ownScale = {glm::length(ownBasis[0]),
            glm::length(ownBasis[1]), glm::length(ownBasis[2])};

        const glm::mat3 midBasis{gMidNew}; // wrap * R_mid_new
        glm::mat3 midRotation = midBasis;  // pure R_mid_new (uniform wrap -> exact)
        midRotation[0] = glm::normalize(midRotation[0]);
        midRotation[1] = glm::normalize(midRotation[1]);
        midRotation[2] = glm::normalize(midRotation[2]);

        glm::mat3 localBasis
            = glm::transpose(midRotation) * glm::mat3_cast(*endWorldRotation);
        localBasis[0] *= ownScale.x;
        localBasis[1] *= ownScale.y;
        localBasis[2] *= ownScale.z;
        const glm::mat3 newWorldBasis = midBasis * localBasis; // wrap * R_target * S
        for (int column = 0; column < 3; ++column) {
            for (int row = 0; row < 3; ++row) {
                gEndNew[column][row] = newWorldBasis[column][row];
            }
        }
    }

    // Back to node locals (parent frames from the same solution) and blend
    // over the sampled pose by weight — the fade lets IK engage/disengage
    // without popping the crossfades running underneath.
    const int rootParent = animator.nodeParentIndex(m_chain.root);
    const glm::mat4 parentGlobal = rootParent >= 0
        ? animator.nodeGlobalTransform(rootParent)
        : glm::mat4{1.0F};

    const auto writeBlended = [weight, &outPose](int nodeIndex, const glm::mat4& local) {
        Animator::Trs& out = outPose[static_cast<size_t>(nodeIndex)];
        const Animator::Trs solved = Animator::decomposeTrs(local);
        out.translation += (solved.translation - out.translation) * weight;
        out.rotation = glm::slerp(out.rotation, solved.rotation, weight);
        out.scaling += (solved.scaling - out.scaling) * weight;
    };

    writeBlended(m_chain.root, glm::inverse(parentGlobal) * gRootNew);
    writeBlended(m_chain.mid, glm::inverse(gRootNew) * gMidNew);
    writeBlended(m_chain.end, glm::inverse(gMidNew) * gEndNew);
}

} // namespace engine