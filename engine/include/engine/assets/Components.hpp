#pragma once
#include "engine/assets/Model.hpp"
#include <memory>

namespace engine {
struct ModelHandle {
    std::shared_ptr<const Model> model;
};

} // namespace engine
