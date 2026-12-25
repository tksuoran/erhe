set(_target "erhe_codegen_test")
set(_codegen_out "${CMAKE_CURRENT_BINARY_DIR}/codegen")

add_executable(${_target})

erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    test_damaged_config.cpp
    test_migration.cpp
    test_omit_defaults.cpp
    test_renamed_fields.cpp
    test_version_upgrade.cpp
    test_check.hpp
)

# Generated sources (listed explicitly so CMake knows about them)
set(_generated_sources
    ${_codegen_out}/settings.hpp
    ${_codegen_out}/settings_serialization.hpp
    ${_codegen_out}/settings.cpp
    ${_codegen_out}/demo_params.hpp
    ${_codegen_out}/demo_params_serialization.hpp
    ${_codegen_out}/demo_params.cpp
    ${_codegen_out}/demo_slot.hpp
    ${_codegen_out}/demo_slot_serialization.hpp
    ${_codegen_out}/demo_slot.cpp
    ${_codegen_out}/demo_renamed.hpp
    ${_codegen_out}/demo_renamed_serialization.hpp
    ${_codegen_out}/demo_renamed.cpp
    ${_codegen_out}/blend_mode.hpp
    ${_codegen_out}/blend_mode.cpp
    ${_codegen_out}/color.hpp
    ${_codegen_out}/color_serialization.hpp
    ${_codegen_out}/color.cpp
    ${_codegen_out}/light.hpp
    ${_codegen_out}/light_serialization.hpp
    ${_codegen_out}/light.cpp
    ${_codegen_out}/material.hpp
    ${_codegen_out}/material_serialization.hpp
    ${_codegen_out}/material.cpp
)
erhe_codegen_unity(TARGET ${_target} OUTPUT_DIR "${_codegen_out}" SOURCES ${_generated_sources})

target_include_directories(${_target}
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${_codegen_out}
)

target_link_libraries(${_target}
    PRIVATE
        erhe::codegen
        erhe::file
)

erhe_target_settings(${_target} "erhe")

# A self-checking executable (asserts, exit code 0 on success) rather than a
# gtest suite; ctest runs it like the gtest targets when tests are enabled.
if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_test(NAME ${_target} COMMAND ${_target})
    add_dependencies(erhe_tests ${_target})
endif ()

# Wire up code generation
set(_test_defs "${CMAKE_CURRENT_SOURCE_DIR}/definitions")
# OUTPUTS: see erhe_codegen_generate.cmake - declaring the generated files as
# custom-command outputs makes ninja recompile dependents in the same build.
erhe_codegen_generate(
    TARGET          ${_target}
    DEFINITIONS_DIR "${_test_defs}"
    OUTPUT_DIR      "${_codegen_out}"
    OUTPUTS         ${_generated_sources}
)
