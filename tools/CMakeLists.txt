# Offline asset tools. blendmap_gen rebuilds assets/terrain/blendMap.png from
# the CURRENT procedural terrain (see the file header for why it exists).

add_executable(blendmap_gen
    BlendMapGen.cpp
)

target_link_libraries(blendmap_gen PRIVATE
    engine
    stb
    candy_warnings
)

# Default output path is relative to the repo root.
set_target_properties(blendmap_gen PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)

add_executable(model_upgrade ModelUpgrade.cpp)
target_link_libraries(model_upgrade PRIVATE engine candy_warnings)
