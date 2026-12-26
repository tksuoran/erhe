set(_target "erhe_imgui")
add_library(${_target})
add_library(erhe::imgui ALIAS ${_target})
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    erhe_imgui/clip_scissor.cpp
    erhe_imgui/clip_scissor.hpp
    erhe_imgui/finger_mouse.cpp
    erhe_imgui/finger_mouse.hpp
    erhe_imgui/flow_toolbar.cpp
    erhe_imgui/flow_toolbar.hpp
    erhe_imgui/imgui_helpers.cpp
    erhe_imgui/imgui_helpers.hpp
    erhe_imgui/imgui_log.cpp
    erhe_imgui/imgui_log.hpp
    erhe_imgui/imgui_renderer.cpp
    erhe_imgui/imgui_renderer.hpp
    erhe_imgui/imgui_host.cpp
    erhe_imgui/imgui_host.hpp
    erhe_imgui/imgui_item_recorder.cpp
    erhe_imgui/imgui_item_recorder.hpp
    erhe_imgui/imgui_window.cpp
    erhe_imgui/imgui_window.hpp
    erhe_imgui/imgui_windows.cpp
    erhe_imgui/imgui_windows.hpp
    erhe_imgui/input_script.cpp
    erhe_imgui/input_script.hpp
    erhe_imgui/scoped_imgui_context.cpp
    erhe_imgui/scoped_imgui_context.hpp
    erhe_imgui/script_input.cpp
    erhe_imgui/script_input.hpp
    erhe_imgui/ui_layout_scaler.cpp
    erhe_imgui/ui_layout_scaler.hpp
    erhe_imgui/window_imgui_host.cpp
    erhe_imgui/window_imgui_host.hpp

    erhe_imgui/crude_json.cpp
    erhe_imgui/crude_json.h
    erhe_imgui/imgui_bezier_math.h
    erhe_imgui/imgui_bezier_math.inl
    erhe_imgui/imgui_canvas.cpp
    erhe_imgui/imgui_canvas.h
    erhe_imgui/imgui_extra_math.h
    erhe_imgui/imgui_extra_math.inl
    erhe_imgui/imgui_node_editor.cpp
    erhe_imgui/imgui_node_editor.h
    erhe_imgui/imgui_node_editor_api.cpp
    erhe_imgui/imgui_node_editor_internal.h
    erhe_imgui/imgui_node_editor_internal.inl

    erhe_imgui/windows/framebuffer_window.cpp
    erhe_imgui/windows/framebuffer_window.hpp
    erhe_imgui/windows/log_window.cpp
    erhe_imgui/windows/log_window.hpp
    erhe_imgui/windows/performance_window.cpp
    erhe_imgui/windows/performance_window.hpp
    erhe_imgui/windows/pipelines.cpp
    erhe_imgui/windows/pipelines.hpp
    erhe_imgui/windows/graph.cpp
    erhe_imgui/windows/graph.hpp
    erhe_imgui/windows/graph_plotter.cpp
    erhe_imgui/windows/graph_plotter.hpp
)

target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR})

# TODO Get rid of this dependency - for user clip enable/disable
if (ERHE_GRAPHICS_API_OPENGL)
    target_link_libraries(${_target} PRIVATE erhe::gl)
endif ()

target_link_libraries(${_target}
    PUBLIC
        fmt::fmt
        erhe::commands
        erhe::graphics
        erhe::log
        erhe::math
        erhe::rendergraph
        erhe::window
        glm::glm-header-only
        imgui
        nlohmann_json::nlohmann_json
        erhe::profile
        erhe::utility
    PRIVATE
        erhe::codegen
        erhe::file
        erhe::time
)

target_link_libraries(${_target} PUBLIC mango-core)

# Codegen for window visibility config
set(_imgui_defs "${CMAKE_CURRENT_SOURCE_DIR}/definitions")
set(_imgui_gen  "${CMAKE_CURRENT_BINARY_DIR}/erhe_imgui/generated")

set(_imgui_codegen_sources
    ${_imgui_gen}/logging_config.hpp
    ${_imgui_gen}/logging_config_serialization.hpp
    ${_imgui_gen}/logging_config.cpp
    ${_imgui_gen}/windows_visibility_config.hpp
    ${_imgui_gen}/windows_visibility_config_serialization.hpp
    ${_imgui_gen}/windows_visibility_config.cpp
)
# OUTPUTS: see erhe_codegen_generate.cmake - declaring the generated files as
# custom-command outputs makes ninja recompile dependents in the same build.
erhe_codegen_generate(
    TARGET          ${_target}
    DEFINITIONS_DIR "${_imgui_defs}"
    OUTPUT_DIR      "${_imgui_gen}"
    OUTPUTS         ${_imgui_codegen_sources}
)
erhe_codegen_unity(TARGET ${_target} OUTPUT_DIR "${_imgui_gen}" SOURCES ${_imgui_codegen_sources})
source_group("codegen generated" FILES ${_imgui_codegen_sources})

erhe_target_settings(${_target} "erhe")

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_subdirectory(test)
endif ()
