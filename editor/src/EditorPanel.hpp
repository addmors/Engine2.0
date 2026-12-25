#pragma once

#include <magic_enum/magic_enum.hpp>

namespace editor::detail
{
    // Panel indices are persisted as bit positions in workspace-v1.ini.
    enum Panel
    {
        Viewport,
        Hierarchy,
        Inspector,
        Assets,
        Console
    };
}
