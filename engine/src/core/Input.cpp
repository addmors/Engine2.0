#include "engine/core/Input.hpp"

#include <GLFW/glfw3.h> // GLFW_PRESS / GLFW_RELEASE / GLFW_REPEAT

namespace engine {

void Input::onKey(int key, int action)
{
    const int k = clampKey(key);
    if (k == 0 && key != 0) {
        return; // out-of-range key (e.g. GLFW_KEY_UNKNOWN = -1)
    }
    if (action == GLFW_PRESS) {
        if (!m_keys[k]) {
            m_pendingPresses.push_back(k); // queue only the true down-edge
        }
        m_keys[k] = true;
    } else if (action == GLFW_RELEASE) {
        if (m_keys[k]) {
            m_pendingReleases.push_back(k); // queue only the true up-edge
        }
        m_keys[k] = false;
    } // Ignore repeats, including those arriving after a focus reset.
}

void Input::onMouseMove(double x, double y)
{
    if (m_firstMouse) {
        m_lastX = x;
        m_lastY = y;
        m_firstMouse = false;
    }
    m_mouseDX += x - m_lastX;
    m_mouseDY += y - m_lastY;
    m_lastX = x;
    m_lastY = y;
    m_mouseX = x;
    m_mouseY = y;
}

void Input::onMouseButton(int button, int action)
{
    if (button >= 0 && button < m_maxMouseButtons) {
        m_mouseButtons[button] = (action != 0);
    }
}

void Input::onScroll(double xoffset, double yoffset)
{
    m_scrollDX += xoffset;
    m_scrollDY += yoffset;
}

void Input::beginFrame()
{
    m_prevKeys = m_keys;
    m_prevMouseButtons = m_mouseButtons;
    m_mouseDX = 0.0;
    m_mouseDY = 0.0;
    m_scrollDX = 0.0;
    m_scrollDY = 0.0;
}

void Input::addActionOnPress(int key, ActionCallback callback)
{
    if (key >= 0 && key < m_maxKeys && callback) {
        m_pressActions[key].push_back(std::move(callback));
    }
}

void Input::addActionOnRelease(int key, ActionCallback callback)
{
    if (key >= 0 && key < m_maxKeys && callback) {
        m_releaseActions[key].push_back(std::move(callback));
    }
}

void Input::resetState()
{
    // Release held actions on the next dispatch, outside the GLFW callback.
    for (int key = 0; key < m_maxKeys; ++key) {
        if (m_keys[key]) { m_pendingReleases.push_back(key); }
    }
    m_keys.fill(false);
    m_mouseButtons.fill(false);
    m_firstMouse = true;
    m_pendingPresses.clear();
    beginFrame();
}

void Input::clearActions()
{
    m_pressActions.clear();
    m_releaseActions.clear();
    m_pendingPresses.clear();
    m_pendingReleases.clear();
}

void Input::dispatchActions()
{
    // std::exchange keeps the dispatch reentrancy-safe: a handler may
    // subscribe more actions or queue new edges without invalidating the
    // loops below — freshly queued edges fire on the next dispatch.
    const std::vector<int> presses = std::exchange(m_pendingPresses, {});
    for (const int key : presses) {
        if (const auto it = m_pressActions.find(key); it != m_pressActions.end()) {
            for (const auto& callback : it->second) {
                callback();
            }
        }
    }
    const std::vector<int> releases = std::exchange(m_pendingReleases, {});
    for (const int key : releases) {
        if (const auto it = m_releaseActions.find(key); it != m_releaseActions.end()) {
            for (const auto& callback : it->second) {
                callback();
            }
        }
    }
}

bool Input::isDown(int key) const
{
    return m_keys[clampKey(key)];
}

bool Input::pressed(int key) const
{
    const int k = clampKey(key);
    return m_keys[k] && !m_prevKeys[k];
}

bool Input::released(int key) const
{
    const int k = clampKey(key);
    return !m_keys[k] && m_prevKeys[k];
}

bool Input::anyKeyDown() const
{
    for (int i = 1; i < m_maxKeys; ++i) {
        if (m_keys[i] && !m_prevKeys[i]) {
            return true;
        }
    }
    return false;
}

bool Input::mouseDown(int button) const
{
    return button >= 0 && button < m_maxMouseButtons && m_mouseButtons[button];
}

bool Input::mousePressed(int button) const
{
    return button >= 0 && button < m_maxMouseButtons && m_mouseButtons[button] && !m_prevMouseButtons[button];
}

} // namespace engine
