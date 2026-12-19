#pragma once

namespace application {

// Shared bootstrap. Demo owns Game and its panels; editor/player will supply
// their own runtime when those roadmap stages are implemented.
int run(int argc, char* argv[]);

} // namespace application
