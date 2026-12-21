# Editor code is independent of the demo. Tests only need the settings type.
add_library(candy_editor_settings INTERFACE)
target_include_directories(candy_editor_settings INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(candy_editor_settings INTERFACE engine)

add_executable(candy_editor
    src/main.cpp
    src/Editor.cpp
    src/EditorAssets.cpp
    src/EditorConsole.cpp
    src/EditorDocument.cpp
    src/EditorDialogs.cpp
    src/EditorWorkspace.cpp
    src/EditorHierarchy.cpp
    src/EditorInspector.cpp
    src/EditorViewport.cpp
    src/EditorStyle.cpp
    src/EditorVerification.cpp
)
target_link_libraries(candy_editor PRIVATE candy_editor_settings)
candy_configure_application(candy_editor)
