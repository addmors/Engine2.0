#pragma once
#include <engine/scene/SceneDocument.hpp>
#include <functional>

namespace engine {
class RuntimeWorld final {
public:
    struct Systems {
        std::function<void(float)> fixedUpdate;
        std::function<void(float)> update;
        std::function<void(float)> animation;
    };

    explicit RuntimeWorld(SceneDocument snapshot, AssetStore* assets = nullptr);
    const SceneInstance& instance() const { return m_instance; }
    Scene& scene() { return *m_instance.runtime; }
    bool paused() const { return m_paused; }
    void pause(bool paused) { m_paused = paused; }
    // Input is sampled before advancing. Render the published poses afterwards.
    void advance(float seconds, const Systems& systems = {});
    void step(const Systems& systems = {});

private:
    void tick(float seconds, const Systems& systems);
    SceneInstance m_instance;
    bool m_paused = false;
};

void syncBodyTransforms(Scene& scene);
} // namespace engine
