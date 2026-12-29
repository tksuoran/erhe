# The state of the editor and every action on it; links no graphics, window, ImGui or audio library
set(_target "bfxr_model")
add_library(${_target} STATIC)
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    collection.cpp
    collection.hpp
    sound_output.hpp
    sound_preview.cpp
    sound_preview.hpp
    sound_renderer.cpp
    sound_renderer.hpp
    sound_tab.cpp
    sound_tab.hpp
)

target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(${_target}
    PUBLIC
        erhe::bfxr
    PRIVATE
        erhe::verify
        fmt::fmt
)

erhe_target_settings(${_target} "erhe-executables")

# The sound device, for the executable and a test; bfxr_model does not have it
set(_target "bfxr_audio")
add_library(${_target} STATIC)
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    audio_output.cpp
    audio_output.hpp
    bfxr_log.cpp
    bfxr_log.hpp
    sample_player.cpp
    sample_player.hpp
    sound_output.hpp
)

target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(${_target}
    PRIVATE
        erhe::bfxr
        erhe::log
        miniaudio
)

erhe_target_settings(${_target} "erhe-executables")

# The program
message(STATUS "Configuring executable 'bfxr'.")
set(_target "bfxr")
add_executable(${_target})
erhe_target_sources_grouped(
    ${_target} TREE "${PROJECT_SOURCE_DIR}" FILES
    config/bfxr/erhe_graphics.json
    config/bfxr/logging.json
)
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    about_dialog.cpp
    about_dialog.hpp
    bfxr.cpp
    bfxr.hpp
    command_panel.cpp
    command_panel.hpp
    commands.cpp
    commands.hpp
    file_commands.cpp
    file_commands.hpp
    file_dialog.cpp
    file_dialog.hpp
    main.cpp
    main_window.cpp
    main_window.hpp
    menu_bar.cpp
    menu_bar.hpp
    mix_editor.cpp
    mix_editor.hpp
    morph_editor.cpp
    morph_editor.hpp
    panel_widgets.cpp
    panel_widgets.hpp
    parameter_panel.cpp
    parameter_panel.hpp
    parameter_slider.cpp
    parameter_slider.hpp
    phrase_editor.cpp
    phrase_editor.hpp
    shortcuts.hpp
    sound_list.cpp
    sound_list.hpp
    tab_bar.cpp
    tab_bar.hpp
    template_panel.cpp
    template_panel.hpp
    transition_editor.cpp
    transition_editor.hpp
    volume_panel.cpp
    volume_panel.hpp
    waveform_panel.cpp
    waveform_panel.hpp
    script/input_script.cpp
    script/input_script.hpp
    script/view_summary.cpp
    script/view_summary.hpp
)

# Compiled here, as in the other executables: see src/power_deluxe/CMakeLists.txt
set(_gfx_gen "${CMAKE_BINARY_DIR}/src/erhe/graphics/erhe_graphics/generated")
set(_gfx_ser_sources
    ${_gfx_gen}/graphics_config_serialization.hpp
    ${_gfx_gen}/graphics_config.cpp
    ${_gfx_gen}/opengl_config_serialization.hpp
    ${_gfx_gen}/opengl_config.cpp
    ${_gfx_gen}/vulkan_config_serialization.hpp
    ${_gfx_gen}/vulkan_config.cpp
    ${_gfx_gen}/metal_config_serialization.hpp
    ${_gfx_gen}/metal_config.cpp
)
erhe_codegen_unity(TARGET ${_target} OUTPUT_DIR "${_gfx_gen}" SOURCES ${_gfx_ser_sources})
source_group("codegen generated/graphics" FILES ${_gfx_ser_sources})

if (ERHE_GRAPHICS_API_OPENGL)
    target_link_libraries(${_target} PRIVATE erhe::gl)
endif ()

if (DEFINED ERHE_MALLOC_TARGET)
    target_link_libraries(${_target} PUBLIC ${ERHE_MALLOC_TARGET})
endif ()

target_link_libraries(
    ${_target}
    PRIVATE
        bfxr_audio
        bfxr_model
        cxxopts
        erhe::bfxr
        erhe::codegen
        erhe::file
        erhe::graph
        erhe::graphics
        erhe::imgui
        erhe::log
        erhe::renderer
        erhe::rendergraph
        erhe::verify
        erhe::version
        erhe::window
        fmt::fmt
        imgui
        nlohmann_json::nlohmann_json
)

erhe_target_settings(${_target} "erhe-executables")
erhe_target_windows_manifest(${_target})
erhe_install_program(${_target}
    CONFIG
        erhe_graphics.json
        logging.json
    RESOURCES
        res/fonts/OFL.txt
        res/fonts/SourceCodePro-Semibold.otf
        res/fonts/SourceSansPro-Regular.otf
)

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_subdirectory(test)
endif ()
