#pragma once

#include <cmath>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace engine {

// Editor-style orbit camera (Maya / Blender / Unity scene-view conventions)
// following a target (the player):
//
//   RMB drag â€” orbit around the focus point
//   MMB drag â€” pan the focus point in the view plane
//   wheel    â€” dolly, exponential so one notch feels the same at any range
//
// Input only mutates the *desired* state while a drag button is held, so plain
// mouse movement (e.g. reaching toward a UI panel) never moves the scene.
// update(deltaTime) exponentially damps the rendered state toward the desired
// one â€” frame-rate independent â€” replacing the raw 1:1 jitter of the 2017
// always-on mouse look with damped, deliberate motion. The followed target is
// hard-locked by default (targetSmoothing = 0) so the player never slides
// off-center. No globals, no GLFW coupling, pure math.
class Camera final {
public:
    // --- desired state (drive directly or through the input handlers) -------
    glm::vec3 m_target{0.0F};    // focus point the rig follows (the player)
    glm::vec3 m_panOffset{0.0F}; // extra view-plane offset from `target` (pan)
    float m_yaw = 45.0F;         // degrees around the Y axis
    float m_pitch = 25.0F;       // degrees above the horizon
    float m_distance = 8.0F;
    float m_fov = 45.0F;

    // --- tuning ---------------------------------------------------------------
    float m_orbitSpeed = 0.25F;         // degrees per dragged pixel
    float m_zoomSpeed = 0.18F;          // per wheel notch (multiplicative)
    float m_minDistance = 1.5F;
    float m_maxDistance = 150.0F;
    float m_minPitch = -85.0F;          // near-pole clamps keep lookAt stable
    float m_maxPitch = 85.0F;
    // Damp time-constants, seconds: how fast the rendered state catches up
    // with the desired one. Larger = lazier. 0 = hard lock (no damping).
    float m_rotationSmoothing = 0.075F;
    float m_zoomSmoothing = 0.05F;
    float m_panSmoothing = 0.09F;
    // Follow lag behind the moving target. Hard-locked (0) on purpose: any
    // softness here lets the character slide off-center while strafing and
    // the whole rig reads as "running away from the camera". Damping is for
    // your input (orbit/zoom/pan), not for the followed player.
    float m_targetSmoothing = 0.0F;

    // --- input handlers (feed per-frame deltas, only while the drag holds) ---
    void orbitDrag(float deltaX, float deltaY)
    {
        m_yaw -= deltaX * m_orbitSpeed;
        m_pitch += deltaY * m_orbitSpeed; // grab-the-world, as in the old orbit
        m_yaw = wrapDegrees(m_yaw);
        m_pitch = glm::clamp(m_pitch, m_minPitch, m_maxPitch);
    }

    // `worldUnitsPerPixel` â€” view-plane world size of one screen pixel at the
    // focus distance (app-side pinhole math); keeps pan speed tied to zoom.
    void panDrag(float deltaX, float deltaY, float worldUnitsPerPixel)
    {
        // Grab-the-world: dragging right slides the scene right, i.e. the
        // focus point moves left along the view plane (and up for drag down).
        m_panOffset -= right() * (deltaX * worldUnitsPerPixel);
        m_panOffset += up() * (deltaY * worldUnitsPerPixel);
    }

    void zoomStep(float wheelDelta)
    {
        const float scale = std::exp(-wheelDelta * m_zoomSpeed);
        m_distance = glm::clamp(m_distance * scale, m_minDistance, m_maxDistance);
    }

    // Drops the pan offset (F key: frame the followed target again).
    void recenter() { m_panOffset = glm::vec3{0.0F}; }

    // Damps the rendered state toward the desired one; call once per frame
    // with the frame delta in seconds (no-op for dt <= 0).
    void update(float deltaTime)
    {
        if (deltaTime <= 0.0F) {
            return;
        }
        ensureSmoothed();
        m_smoothYaw = dampAngle(m_smoothYaw, m_yaw, m_rotationSmoothing, deltaTime);
        m_smoothPitch += (m_pitch - m_smoothPitch) * dampFactor(m_rotationSmoothing, deltaTime);
        m_smoothDistance += (m_distance - m_smoothDistance) * dampFactor(m_zoomSmoothing, deltaTime);
        m_smoothTarget += (m_target - m_smoothTarget) * dampFactor(m_targetSmoothing, deltaTime);
        m_smoothPanOffset += (m_panOffset - m_smoothPanOffset) * dampFactor(m_panSmoothing, deltaTime);
    }

    // --- rendered state (post-damping; this is what is on screen) -----------

    // Effective look-at point: the followed target plus the pan offset.
    [[nodiscard]] glm::vec3 focusPoint() const
    {
        ensureSmoothed();
        return m_smoothTarget + m_smoothPanOffset;
    }

    // Yaw the view is rendered with â€” for anything that must match the screen
    // (e.g. the avatar facing the camera while the rig is still settling).
    [[nodiscard]] float renderedYaw() const
    {
        ensureSmoothed();
        return m_smoothYaw;
    }

    [[nodiscard]] glm::vec3 position() const
    {
        ensureSmoothed();
        const float yawRad = glm::radians(m_smoothYaw);
        const float pitchRad = glm::radians(m_smoothPitch);
        const float horizontal = m_smoothDistance * std::cos(pitchRad);
        return focusPoint() + glm::vec3{
            horizontal * std::sin(yawRad),
            m_smoothDistance * std::sin(pitchRad),
            horizontal * std::cos(yawRad),
        };
    }

    // Horizontal look direction (focus - camera, flattened) for player movement.
    [[nodiscard]] glm::vec3 forward() const
    {
        const float yawRad = glm::radians(renderedYaw());
        return glm::normalize(glm::vec3{-std::sin(yawRad), 0.0F, -std::cos(yawRad)});
    }

    [[nodiscard]] glm::vec3 right() const
    {
        const float yawRad = glm::radians(renderedYaw());
        return glm::normalize(glm::vec3{std::cos(yawRad), 0.0F, -std::sin(yawRad)});
    }

    // Full view-plane up vector (pitch-dependent) â€” used by panning.
    [[nodiscard]] glm::vec3 up() const
    {
        return glm::normalize(glm::cross(right(), glm::normalize(focusPoint() - position())));
    }

    [[nodiscard]] glm::mat4 viewMatrix() const
    {
        return glm::lookAt(position(), focusPoint(), glm::vec3{0.0F, 1.0F, 0.0F});
    }

    [[nodiscard]] glm::mat4 projectionMatrix(float aspectRatio) const
    {
        return glm::perspective(glm::radians(m_fov), aspectRatio, 0.1F, 1000.0F);
    }

private:
    // Rendered (damped) state. Mutable: lazily snapped to the desired state on
    // the first read, so constructing the camera and assigning fields directly
    // (selftests, setup) yields correct matrices without a forced update().
    mutable glm::vec3 m_smoothTarget{0.0F};
    mutable glm::vec3 m_smoothPanOffset{0.0F};
    mutable float m_smoothYaw = m_yaw;
    mutable float m_smoothPitch = m_pitch;
    mutable float m_smoothDistance = m_distance;
    mutable bool m_smoothedValid = false;

    void ensureSmoothed() const
    {
        if (!m_smoothedValid) {
            m_smoothTarget = m_target;
            m_smoothPanOffset = m_panOffset;
            m_smoothYaw = m_yaw;
            m_smoothPitch = m_pitch;
            m_smoothDistance = m_distance;
            m_smoothedValid = true;
        }
    }

    // Frame-rate independent exponential damp: 1 - exp(-dt / tau).
    // tau <= 0 means hard lock: the rendered state snaps to the desired one.
    [[nodiscard]] static float dampFactor(float tau, float deltaTime)
    {
        if (tau <= 0.0F) {
            return 1.0F;
        }
        return 1.0F - std::exp(-deltaTime / tau);
    }

    // Damps an angle along the shortest arc, so a desired yaw wrapping
    // 359 -> 1 damps forward instead of spinning the long way round.
    [[nodiscard]] static float dampAngle(float current, float desired, float tau, float deltaTime)
    {
        const float delta = wrapDegrees(desired - current + 180.0F) - 180.0F; // [-180, 180)
        return wrapDegrees(current + delta * dampFactor(tau, deltaTime));
    }

    // Wraps any angle into [0, 360).
    [[nodiscard]] static float wrapDegrees(float degrees)
    {
        return std::fmod(std::fmod(degrees, 360.0F) + 360.0F, 360.0F);
    }
};

} // namespace engine
