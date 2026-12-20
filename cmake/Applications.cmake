# Common build settings for independent engine consumers.
function(candy_configure_application target)
    target_link_libraries(${target} PRIVATE engine candy_warnings)
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(${target} PROPERTIES
        VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    target_compile_definitions(${target} PRIVATE CANDY_ASSETS_DIR="${CMAKE_SOURCE_DIR}/assets")
endfunction()
