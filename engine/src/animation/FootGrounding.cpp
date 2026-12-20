// FootGrounding.cpp -- the legs' share of the IK pass (see FootGrounding.hpp).
// Mirror of ArmReach.cpp: the sensor sweep through PhysicsWorld::clampSphereTarget,
// the analytic two-bone solve blended into the freshly sampled clips, one
// snapshot/commit pair per frame. The feet run without a key: the one-way
// sensor contract (lift a buried foot, never pull an airborne one down) is
// what lets the walk cycle keep playing underneath.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <optional>
#include <string_view>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <engine/animation/Animator.hpp>
#include <engine/assets/Model.hpp>
#include <engine/core/Log.hpp>
#include <engine/physics/PhysicsWorld.hpp>

#include <engine/animation/FootGrounding.hpp>

namespace engine {
namespace {

// Lowercased substring test (capsuleFitFromRig's bone-name matching).
bool contains(std::string_view where, std::string_view what)
{
    const auto found = std::search(where.begin(), where.end(), what.begin(), what.end(),
        [](char a, char b) {
            return std::tolower(static_cast<unsigned char>(a))
                == std::tolower(static_cast<unsigned char>(b));
        });
    return found != where.end();
}

// Short-arc quaternion taking unit vector `from` onto unit vector `to`.
// Local copy of the IkSolver helper (file-local there; the foot roll needs
// the same degenerate fallback) — the codebase keeps such helpers per file
// (see the ragdoll's own copy of `orthogonalized`).
glm::quat rotationBetween(const glm::vec3& from, const glm::vec3& to)
{
    const float d = glm::dot(from, to);
    if (d > 0.9995F) {
        return glm::quat{1.0F, 0.0F, 0.0F, 0.0F};
    }
    if (d < -0.9995F) { // 180 degrees: any axis perpendicular to `from`
        glm::vec3 axis = glm::cross(from, glm::vec3{0.0F, 0.0F, 1.0F});
        axis = glm::length(axis) < 1e-5F ? glm::vec3{1.0F, 0.0F, 0.0F} : glm::normalize(axis);
        return glm::quat{0.0F, axis.x, axis.y, axis.z};
    }
    return glm::normalize(glm::quat{1.0F + d, glm::cross(from, to)});
}

// Pure rotation of the avatar's modelToWorld (translate * yaw * uniform
// fit-scale): the columns of a uniformly scaled basis are the rotated axes,
// so column normalization recovers the rotation exactly. quat_cast on the
// RAW matrix would bake the fit scale into the quaternion.
glm::mat3 orthonormalized(const glm::mat4& modelToWorld)
{
    glm::mat3 rotation{modelToWorld};
    rotation[0] = glm::normalize(rotation[0]);
    rotation[1] = glm::normalize(rotation[1]);
    rotation[2] = glm::normalize(rotation[2]);
    return rotation;
}

} // namespace

bool FootGrounding::attach(const engine::Animator& animator, const engine::Model& model,
    const float scale, const float bindBottomY)
{
    // Leg chains: hip -> knee -> ankle, the ragdoll part table's names.
    const bool chainsOk = m_left.ik.attach(animator, "LeftUpLeg", "LeftLeg", "LeftFoot")
        && m_right.ik.attach(animator, "RightUpLeg", "RightLeg", "RightFoot");

    // Max leg reach (world meters) for the per-frame reach guard in
    // updateFoot: a node's origin IS its joint in this rig, so the hip->knee
    // and knee->ankle distances are the bone lengths and pose-independent —
    // measured once here on whatever pose the animator holds at attach time.
    // The globals are in the rig's node space (centimeters); `scale` is the
    // avatar's draw scale, the same factor modelToWorld carries.
    for (Foot* foot : {&m_left, &m_right}) {
        const engine::TwoBoneIk::Chain chain = foot->ik.chain();
        const glm::vec3 root{animator.nodeGlobalTransform(chain.root)[3]};
        const glm::vec3 mid{animator.nodeGlobalTransform(chain.mid)[3]};
        const glm::vec3 end{animator.nodeGlobalTransform(chain.end)[3]};
        foot->span = (glm::length(mid - root) + glm::length(end - mid)) * scale;
    }
    engine::Log::info("footGrounding: leg spans {:.3f} / {:.3f} m",
        m_left.span, m_right.span);

    // Sole geometry from the BIND skeleton. offsetMatrix maps mesh space ->
    // bone space, so its inverse is the bone's bind global in the model's
    // centimeter space (the same relation capsuleFitFromRig reads positions
    // from). The skinned sole is the model's lowest point (the AABB bottom
    // the fit anchors by); in the standing bind the sole points straight
    // down in mesh space, so the Foot-local direction is its bind inverse.
    float soleOffset = 0.0F;
    int footBones = 0;
    for (const auto& [name, info] : model.bones()) {
        if (!contains(name, "foot") && !contains(name, "ankle")) {
            continue;
        }
        const glm::mat4 bindGlobal = glm::inverse(info.offsetMatrix);
        const float bindY = glm::vec3{bindGlobal[3]}.y;
        // Both feet share one offset; the higher ankle is the conservative
        // one (its sole sits higher, so the plant never leaves it sunken).
        soleOffset = glm::max(soleOffset, (bindY - bindBottomY) * scale);
        const glm::vec3 soleDir = glm::normalize(glm::vec3{
            glm::inverse(bindGlobal) * glm::vec4{0.0F, -1.0F, 0.0F, 0.0F}});
        if (contains(name, "left")) {
            m_left.soleDirLocal = soleDir;
        } else if (contains(name, "right")) {
            m_right.soleDirLocal = soleDir;
        }
        ++footBones;
    }

    m_tuning.soleOffset = soleOffset > 1e-3F ? soleOffset : m_tuning.soleOffset;
    if (!chainsOk || footBones == 0) {
        engine::Log::warn("footGrounding: leg chains or foot bones not found — pass stays off");
        m_attached = false;
        return false;
    }
    engine::Log::info("footGrounding: chains ok, sole offset {:.3f} m ({} foot bones)",
        m_tuning.soleOffset, footBones);
    m_attached = true;
    return true;
}

void FootGrounding::resetForRagdoll()
{
    m_left.weight = 0.0F;
    m_right.weight = 0.0F;
    m_left.lifting = false;
    m_right.lifting = false;
    m_left.hasPrev = false;
    m_right.hasPrev = false;
    m_left.ridedOut = false;
    m_right.ridedOut = false;
    m_tuning.leftWeight = 0.0F;
    m_tuning.rightWeight = 0.0F;
    m_tuning.leftPlanted = false;
    m_tuning.rightPlanted = false;
}

void FootGrounding::update(engine::Animator& animator, const glm::mat4& modelToWorld,
    engine::PhysicsWorld* physics, const float deltaSeconds, const bool walking)
{
    if (!m_attached || !m_tuning.enabled) {
        return;
    }
    updateFoot(animator, modelToWorld, physics, deltaSeconds, walking, m_left, m_tuning.leftWeight,
        m_tuning.leftPlanted, m_tuning.leftPlant);
    updateFoot(animator, modelToWorld, physics, deltaSeconds, walking, m_right, m_tuning.rightWeight,
        m_tuning.rightPlanted, m_tuning.rightPlant);
}

void FootGrounding::updateFoot(engine::Animator& animator, const glm::mat4& modelToWorld,
    engine::PhysicsWorld* physics, const float deltaSeconds, const bool walking, Foot& foot, float& weightOut,
    bool& plantedOut, glm::vec3& plantOut)
{
    // Animated ankle, world meters (node space * modelToWorld — the same
    // conversion the solver and ArmReach use).
    const glm::mat4& g2w = modelToWorld;
    const int end = foot.ik.chain().end;
    const glm::vec3 ankle = glm::vec3{g2w * animator.nodeGlobalTransform(end)[3]};

    // The swing gate reads the clip's LOCAL foot rise: the ankle's WORLD
    // velocity mixes the gait with the body's own motion (a descending body
    // can carry a rising swing foot DOWN in world space), so subtract the
    // anchor's vertical velocity. Raw deltaSeconds — the capped dt would
    // inflate the estimate across a hitch frame; a hitch refusing one plant
    // frame is harmless.
    const float anchorY = modelToWorld[3].y;
    const float ankleVelY = foot.hasPrev
        ? (ankle.y - foot.prevAnkleY) / glm::max(deltaSeconds, 1e-4F)
        : 0.0F;
    const float anchorVelY = foot.hasPrev
        ? (anchorY - foot.prevAnchorY) / glm::max(deltaSeconds, 1e-4F)
        : 0.0F;
    foot.prevAnkleY = ankle.y;
    foot.prevAnchorY = anchorY;
    foot.hasPrev = true;

    // The two-way sensor: drop a sole-radius sphere from just above the
    // animated ankle down to plantBand below it. Radius = soleOffset, so the
    // clamped CENTER is exactly an ankle's height above the contact surface
    // (skin + radius / n.y, slope-aware) — the sole plane lands on the
    // terrain, not the ankle joint. A buried foot is lifted; a foot the
    // surface passes within the band (the capsule anchor rests at ONE
    // contact point, so on a slope the down-slope foot floats) is pressed
    // down onto it; a swing foot beyond the band finds nothing and passes
    // through. Props under the foot catch the sweep (the player's own
    // capsule ghost is kinematic -> transparent).
    const glm::vec3 from{ankle.x, ankle.y + m_tuning.sweepLift, ankle.z};
    const glm::vec3 to{ankle.x, ankle.y - m_tuning.plantBand, ankle.z};
    const engine::PhysicsWorld::TargetClamp clamp = physics
        ? physics->clampSphereTarget(from, to, m_tuning.soleOffset)
        : engine::PhysicsWorld::TargetClamp{};

    // Effective frame time, capped: the game clock is raw, and one hitch
    // (alt-tab, shader stall, window drag) can deliver 0.2-1.0 s at once —
    // an uncapped dt would let the fades complete and the lift step meters
    // in that single frame, i.e. exactly the teleport this pass exists to
    // prevent. Treat anything past 1/30 s as one 1/30 frame; the ramp and
    // fades continue over the following frames instead.
    const float dt = glm::min(glm::max(deltaSeconds, 1e-4F), 1.0F / 30.0F);

    // Slope roll: the Foot node's sole direction (bind local -Y) is steered
    // onto the contact normal as the minimal rotation from the animated
    // orientation (the clip's own foot pose survives; only the up-righting
    // roll is added). Wall-like contacts (n.y <= minNormalY) leave the
    // foot's orientation alone — there is no "sole" to align there.
    std::optional<glm::quat> roll;
    // An UNclamped sweep's `to` sits plantBand below the animated ankle now —
    // the free foot's target must stay the clip's own ankle, or every
    // fade-out would press the foot band-deep into the ground (the unplanted
    // "never pulled down" contract the selftest holds).
    // Swing gate (the descent stomp/jerk fix): a plant must never fight the
    // clip's own swing. Mid-swing the clip lifts the foot locally at up to
    // ~1 m/s: planting then either PRESSES a rising swing foot (on a descent
    // the press band catches the leading, down-slope foot — the stomp; idle
    // has no swing, which is why the complaint is walk-only) or keeps a
    // TOE-OFF's trailing foot glued to ground the body is descending away
    // from — the lift-ride grows the stretch until the stride steps off it
    // and the glued foot slams down after (measured on the descent's plateau
    // edge: lift +0.58 m growing 5 cm/frame at w=1.00). Above pressVelMax
    // the plant is refused ENTIRELY — press and lift alike — and the clip's
    // own swing carries the foot. A stance foot's local rise is ~0 (the clip
    // holds it planted), so real burial lifts are untouched.
    const bool swinging = walking && (ankleVelY - anchorVelY) > m_tuning.pressVelMax;
    // A stationary turn has no next gait swing to unlock a released foot.
    // Keep sampling support as yaw moves each ankle across the slope.
    if (swinging || !walking) {
        foot.ridedOut = false; // the clip swung the foot: the next stance may plant
    }
    const bool sensed = clamp.clamped && !swinging && !foot.ridedOut;
    glm::vec3 ankleTarget = sensed ? clamp.position : ankle;
    if (sensed && clamp.hitNormal.y > m_tuning.minNormalY) {
        const glm::mat3 toWorld = orthonormalized(modelToWorld);
        // quat_cast needs a PURE rotation: the node globals carry the rig's
        // uniform scale (the Maya root's 100), so quat_cast on the raw basis
        // yields a non-unit quaternion whose mat3_cast re-magnifies by |q|^2 —
        // bake nothing, orthonormalize first (exact for the uniform scale;
        // same trick as modelToWorld).
        const glm::quat gEndRotation
            = glm::quat_cast(orthonormalized(animator.nodeGlobalTransform(end)));
        const glm::vec3 soleDirGm = glm::normalize(gEndRotation * foot.soleDirLocal);
        const glm::vec3 normalGm = glm::transpose(toWorld) * clamp.hitNormal;
        // The clip drives the foot through toe-offs and heel strikes where
        // the sole is INTENTIONALLY off the normal — a full alignment there
        // swings the free edge through the floor. Only a gentle up-righting
        // is ours to add: cap the delta rotation, blend the rest back out.
        // Align the sole's down direction with the surface's INWARD normal
        // (down into the ground): aligning with +normal would demand a ~180
        // deg flip, whose short-arc axis is undefined for anti-parallel
        // vectors — the foot would twist on a noise-driven fallback axis.
        glm::quat delta = rotationBetween(soleDirGm, -normalGm);
        const float mismatch
            = glm::acos(glm::clamp(glm::dot(soleDirGm, -normalGm), -1.0F, 1.0F));
        // Slope-aware cap: maxRoll protects the clip's intentional toe-offs
        // and heel strikes on LEVEL ground, but on steep ground the clip's
        // level-authored foot pose is simply wrong by the slope's angle —
        // capping there leaves the ~12 cm sole lever poked into the face by
        // sin(slope)*lever (6-10 cm at 40 deg: skinned feet buried to the
        // ankle). Steep ground lets the roll up-right the sole EXACTLY onto
        // the contact plane — never past it: an over-rotate swings the ankle
        // lever beyond the face normal and the ankle's vertical clearance
        // dips under the 2 cm sole contract. Level ground keeps the tuned
        // cap and the clip's intentional sole angles.
        const float slope = glm::acos(glm::clamp(clamp.hitNormal.y, -1.0F, 1.0F));
        const float rollCap = glm::max(m_tuning.maxRoll, slope);
        if (mismatch > rollCap) {
            delta = glm::slerp(glm::quat{1.0F, 0.0F, 0.0F, 0.0F}, delta,
                rollCap / glm::max(mismatch, 1e-5F));
        }
        roll = delta * gEndRotation;
        foot.lastRoll = *roll;
        foot.rolled = true;

        // The ankle target STAYS at the sensor's clamp position. The rolled
        // sole plane (normal n after the full-alignment roll, 0.09 below the
        // ankle along n) then passes exactly through the touch point:
        // (contact - ankleTarget) . n = -0.09 — no pivot compensation is
        // needed, and any would shift the target off the sensor's XZ (an
        // early version rotated a lever about the contact and drifted the
        // target 5-6 cm whenever the delta was CAPPED — every mid-swing
        // re-engage — tripping the 5 cm ankle XZ contract at frame 141).
    }

    // Roll freeze: a foot losing its contact (or hitting a wall-like one)
    // while still blended in must not snap its orientation back to the clip
    // in ONE frame — the weight (0.12 s fade) decays far slower than that,
    // and on steep ground the rolled-sole -> clip-pose flip swings the sole
    // lever through the terrain (the skinned sink the selftest caught at
    // frame 128). Hold the last plant's roll; the solve's weight blend is
    // what eases it out as the fade completes.
    if (!roll.has_value() && foot.rolled) {
        roll = foot.lastRoll;
    }

    // Rate-limited approach: the sensor's contact correction — the burial
    // LIFT and the band's press-down alike — moves vertically at liftRate
    // m/s instead of snapping in one frame — crossing onto rising ground at
    // the stride's far point, a prop edge or a spurious heightfield sweep
    // hit would otherwise teleport the foot 10-30 cm in a single frame (the
    // in-game hop). XZ follows exactly (the vertical sweep never asks for
    // XZ; the roll's up-slope shift is ~2 cm), and the ramp STARTS at the
    // animated ankle, so engage itself never pops. The swing's own vertical
    // motion is slower than the ramp, so a plant never falls behind.
    // Contact bookkeeping shared by the rate limiter's lost-contact release
    // and the reach guard below: both turn this frame's plant off, and both
    // keep `foot.target` LIVE — a released plant must EASE its target home at
    // a bounded per-frame step instead of snapping it to the clip's ankle in
    // one frame (that snap, depth-charged by the band's press-down, was the
    // release pop the walk-forward hop contract caught at frame 65).
    bool planted = sensed;
    if (sensed) {
        if (!foot.lifting) {
            foot.target = ankle; // a fresh plant arms from the animated ankle
            foot.lifting = true;
        }
        // Directional speeds: the burial LIFT rises at liftRate (fast
        // un-burial), everything DOWNWARD — the band's press-down and a
        // pressed target following dropping ground — descends at the softer
        // pressRate: a plant must read as a weight shift, not a stamp.
        const float upStep = m_tuning.liftRate * dt;
        const float downStep = m_tuning.pressRate * dt;
        foot.target.x = ankleTarget.x;
        foot.target.z = ankleTarget.z;
        const float dy = ankleTarget.y - foot.target.y;
        foot.target.y += dy > 0.0F ? glm::min(dy, upStep) : glm::max(dy, -downStep);
        // Rising ground that outruns the lift ramp (the game's 8 m/s on the
        // steep heightmap faces rises ~11 cm/frame vs liftRate's 6.7): the
        // lagging target sinks UNDER the surface and the solve then PRESSES
        // the foot into the hillside (the soleAbove breach the selftest
        // caught at frame 131 — the mirror image of the hop). The contact is
        // simply lost at that rate: release (the weight fade below lifts the
        // foot back out smoothly) and let the swing carry the step; the next
        // sensor drop re-engages from the live target — no snap.
        if (foot.target.y < clamp.position.y - 0.02F) {
            planted = false;
            ++m_tuning.guardReleases;
        }
        ankleTarget = foot.target;
    } else if (foot.lifting) {
        // A released plant's live target eases home to the clip's ankle at
        // the SOFT press rate in BOTH directions — the return is a handover
        // back into the clip, not a correction, and on a descent it descends
        // onto ground that keeps dropping (a fast return here re-stamps the
        // foot). XZ snaps to the clip (the vertical ramp never asks for XZ);
        // the weight fade-out carries the solve there smoothly; once the
        // weight is gone the state dies below.
        const float step = m_tuning.pressRate * dt;
        foot.target.x = ankle.x;
        foot.target.z = ankle.z;
        const float dy = ankle.y - foot.target.y;
        foot.target.y += dy > 0.0F ? glm::min(dy, step) : glm::max(dy, -step);
        ankleTarget = foot.target;
    }

    // Ride guard — the descent's stance-foot release + anti-flap stick. On a
    // descent every stance foot sits on ground the body is descending away
    // from: the level-authored clip sinks that foot into the slope and the
    // sensor's lift rides it up ALL STANCE LONG (relative growth ~7 cm/frame
    // at 8 m/s on a 29 deg face — measured +0.83 m and still climbing at
    // w=1.00 on the descent's plateau edge: a cartoon leg-kick). Two release
    // conditions, one per ride class:
    //   - rideCap: the LIFT class (the target above the clip's ankle) — the
    //     un-burial ride must never levitate the foot beyond rideCap above
    //     the clip's pose. The leg is still bending there; the solve's reach
    //     is never hit.
    //   - span*0.97: the PRESS class (the target below the ankle, the
    //     ascent's far point where rising ground outruns the ramp) — release
    //     a frame before the solve starts parking the wrist on its reach
    //     sphere.
    // AND STICK either release — foot.ridedOut blocks any re-plant until the
    // clip's own swing lifts the foot (the swing gate clears it; it also
    // survives the weight's death below, or the w=0 reset would re-plant
    // mid-stance and the flap would return). The released target eases home
    // at pressRate through the fade and the clip's swing carries the step.
    if (sensed) {
        const glm::vec3 hip
            = glm::vec3{g2w * animator.nodeGlobalTransform(foot.ik.chain().root)[3]};
        const bool overReach = walking && glm::length(ankleTarget - hip) > foot.span * 0.97F;
        const bool rideOut = ankleTarget.y - ankle.y > m_tuning.rideCap;
        if (overReach || rideOut) {
            if (overReach) {
                // The PRESS class (the target below the ankle, over-extended):
                // un-stretch to the shortest reachable answer — one frame
                // before the solve would start parking the wrist on its
                // reach sphere.
                const glm::vec3 toClamp = clamp.position - hip;
                ankleTarget = hip
                    + toClamp * (foot.span * 0.97F / glm::length(toClamp));
                foot.target = ankleTarget;
            }
            // The RIDE class keeps its LIVE target: re-assigning it to the
            // current clamp position (the press class's un-stretch) would
            // SNAP the target to wherever the surface has drifted since the
            // ride locked on — on a descent the stance XZ's surface drops
            // ~0.35 m over the ride (the one-frame hop the descent contract
            // caught at frame 48). The unplanted branch eases the live
            // target home instead.
            // The roll is left standing either way (the freeze above keeps
            // it through the fade-out): dropping it here would snap the sole
            // mid-blend.
            planted = false;
            foot.ridedOut = true;
            ++m_tuning.guardReleases;
        }
    }

    // Weight fade AFTER the target decision, so the reach guard's release
    // outranks this frame's engage fade (otherwise engage+release in one
    // frame would net-climb the weight while over-extended). Short fade-IN:
    // the engage's rotation snap spreads over ~2-3 frames; the fade-OUT
    // eases the release (and any over-extension handover) back into the
    // clip, which is what keeps the guard's handover pop-free: the foot
    // blends from the lagged plant point to the clip over fadeTime.
    const float fadeStep = dt / glm::max(m_tuning.fadeTime, 1e-3F);
    const float weightTarget = planted ? 1.0F : 0.0F;
    if (weightTarget > foot.weight) {
        const float inStep = dt / glm::max(m_tuning.fadeIn, 1e-3F);
        foot.weight = glm::min(foot.weight + inStep, weightTarget);
    } else {
        foot.weight = glm::max(foot.weight - fadeStep, weightTarget);
    }

    weightOut = foot.weight;
    plantedOut = planted;
    plantOut = clamp.position;
    if (foot.weight <= 1e-3F) {
        foot.lifting = false; // fully released — the next plant re-arms
        foot.rolled = false;  // the frozen roll dies with the plant
        return; // nothing to fix — the pass is a no-op, the clip keeps playing
    }

    std::vector<engine::Animator::Trs> pose = animator.snapshotPose();
    foot.ik.solve(animator, modelToWorld, ankleTarget, foot.weight, pose, roll);
    animator.commitPose(pose);
}

} // namespace engine
