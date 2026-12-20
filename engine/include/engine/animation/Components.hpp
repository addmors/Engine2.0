#pragma once
#include "engine/animation/Animator.hpp"
#include <memory>

namespace engine {
struct AnimatorC {
    std::unique_ptr<Animator> animator;
};

} // namespace engine
