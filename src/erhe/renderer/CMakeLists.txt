# Without erhe::scene, and so without Geogram (doc/erhe/renderer.md "Dependencies")
set(_target "erhe_text_renderer")
add_library(${_target})
add_library(erhe::text_renderer ALIAS ${_target})
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    erhe_renderer/renderer_log.cpp
    erhe_renderer/renderer_log.hpp
    erhe_renderer/text_renderer.cpp
    erhe_renderer/text_renderer.hpp
)
target_link_libraries(
    ${_target}
    PUBLIC
        erhe::graphics
        erhe::log
        erhe::math
        erhe::ui
        glm::glm-header-only
    PRIVATE
        erhe::file
        erhe::profile
        erhe::utility
        erhe::verify
)
target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
erhe_target_settings(${_target} "erhe")

set(_target "erhe_renderer")
add_library(${_target})
add_library(erhe::renderer ALIAS ${_target})
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    erhe_renderer/debug_renderer.cpp
    erhe_renderer/debug_renderer.hpp
    erhe_renderer/debug_renderer_bucket.cpp
    erhe_renderer/debug_renderer_bucket.hpp
    erhe_renderer/primitive_renderer.cpp
    erhe_renderer/primitive_renderer.hpp
)
target_link_libraries(
    ${_target}
    PUBLIC
        etl::etl
        erhe::codegen
        erhe::graphics
        erhe::math
        erhe::scene
        erhe::text_renderer
        erhe::ui
        erhe::verify
    PRIVATE
        erhe::utility
        erhe::file
        erhe::log
        erhe::profile
)

# Visualization_mode enum codegen
set(_renderer_defs "${CMAKE_CURRENT_SOURCE_DIR}/definitions")
set(_renderer_gen  "${CMAKE_CURRENT_BINARY_DIR}/erhe_renderer/generated")

# OUTPUTS: see erhe_codegen_generate.cmake - declaring the generated files as
# custom-command outputs makes ninja recompile dependents in the same build.
set(_renderer_generated
    ${_renderer_gen}/visualization_mode.hpp
    ${_renderer_gen}/visualization_mode.cpp
)
erhe_codegen_generate(
    TARGET          ${_target}
    DEFINITIONS_DIR "${_renderer_defs}"
    OUTPUT_DIR      "${_renderer_gen}"
    OUTPUTS         ${_renderer_generated}
)

# Only the enum header -- serialize/deserialize .cpp compiles in the editor
erhe_codegen_source_settings(${_renderer_gen}/visualization_mode.hpp)
target_sources(${_target} PRIVATE ${_renderer_gen}/visualization_mode.hpp)
source_group("codegen generated" FILES ${_renderer_gen}/visualization_mode.hpp)

target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR})

erhe_target_settings(${_target} "erhe")

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_subdirectory(test)
endif ()
