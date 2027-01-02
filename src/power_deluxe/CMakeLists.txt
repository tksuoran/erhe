# A seed makes the same map on every platform: MSVC fuses no multiply-add, clang does by default (doc/cmake_conventions.md).
if (NOT MSVC)
    add_compile_options(-ffp-contract=off) # before the subdirectories
endif ()

message(STATUS "Configuring executable 'power_deluxe'.")
add_subdirectory(core)
add_subdirectory(net)
add_subdirectory(play)
if (NOT ERHE_TARGET_OS_ANDROID)
    add_subdirectory(agent)
    add_subdirectory(sim)
endif ()

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_test(
        NAME    test_power_deluxe_android
        COMMAND ${ERHE_PYTHON3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/scripts/test_power_deluxe_android.py"
    )
endif ()

set(_target "power_deluxe")
if (ERHE_TARGET_OS_ANDROID)
    # The Java part of SDL loads libmain.so (doc/android.md "The application is a shared library")
    add_library(${_target} SHARED)
    set_target_properties(${_target} PROPERTIES OUTPUT_NAME "main")
    target_link_libraries(${_target} PRIVATE log android)
    if (ERHE_PACKAGE_BUILD)
        # Packed relocations are read by API 28 and newer
        set(_exports "${CMAKE_CURRENT_SOURCE_DIR}/android_exports.map")
        target_link_options(${_target} PRIVATE "-Wl,--version-script=${_exports}" -Wl,--pack-dyn-relocs=android)
        set_target_properties(${_target} PROPERTIES LINK_DEPENDS "${_exports}")
    endif ()
else ()
    add_executable(${_target})
    if (WIN32)
        target_sources(${_target} PRIVATE icons/power_deluxe.rc)
        target_include_directories(${_target} PRIVATE "$<$<COMPILE_LANGUAGE:RC>:${CMAKE_CURRENT_SOURCE_DIR}/icons>")
        set_property(SOURCE icons/power_deluxe.rc PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/icons/power_deluxe.ico")
    elseif (ERHE_TARGET_OS_LINUX)
        if (NOT ERHE_PACKAGE_BUILD AND NOT CMAKE_CROSSCOMPILING AND ERHE_WINDOW_LIBRARY STREQUAL "sdl")
            option(ERHE_POWER_DELUXE_LAUNCHER "Register the development build in the Linux application menu" ON)
            if (ERHE_POWER_DELUXE_LAUNCHER)
                set(_launcher "${CMAKE_CURRENT_SOURCE_DIR}/icons/install_launcher.py")
                set_property(TARGET ${_target} APPEND PROPERTY LINK_DEPENDS "${_launcher}")
                target_compile_definitions(${_target} PRIVATE POWER_DELUXE_DEV_LAUNCHER)
                add_custom_command(TARGET ${_target} POST_BUILD
                    COMMAND "${ERHE_PYTHON3_EXECUTABLE}" "${_launcher}" --development "$<TARGET_FILE:${_target}>"
                    COMMENT "Registering the Power Deluxe development launcher"
                    VERBATIM
                )
            endif ()
        endif ()
        install(FILES "${ERHE_PACKAGE_SOURCE_DIR}/src/power_deluxe/icons/install_launcher.py" DESTINATION "." COMPONENT power_deluxe)
    endif ()
endif ()

erhe_target_sources_grouped(
    ${_target} TREE "${PROJECT_SOURCE_DIR}" FILES
    config/power_deluxe/erhe_graphics.json
    config/power_deluxe/logging.json
    config/power_deluxe/window.json

    res/power_deluxe/shaders/line.vert
    res/power_deluxe/shaders/line.geom
    res/power_deluxe/shaders/line.frag
    res/power_deluxe/shaders/text.vert
    res/power_deluxe/shaders/text.frag
    res/power_deluxe/shaders/textured.vert
    res/power_deluxe/shaders/textured.frag
    res/power_deluxe/shaders/tile.vert
    res/power_deluxe/shaders/tile.frag
    res/power_deluxe/shaders/zoom.vert
    res/power_deluxe/shaders/zoom.frag
)

erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    power_deluxe.cpp
    power_deluxe.hpp
    power_deluxe_log.cpp
    power_deluxe_log.hpp
    memory_log.cpp
    memory_log.hpp
    power_deluxe_settings.cpp
    power_deluxe_settings.hpp
    how_to_play_window.cpp
    how_to_play_window.hpp
    licenses_window.cpp
    licenses_window.hpp
    game/cities_window.cpp
    game/city_view.hpp
    game/cities_window.hpp
    game/direction_button.cpp
    game/direction_button.hpp
    game/tile_button.cpp
    game/tile_button.hpp
    game/game.cpp
    game/game.hpp
    game/game_window.cpp
    game/game_window.hpp
    game/host_window.cpp
    game/host_window.hpp
    game/join_window.cpp
    game/join_window.hpp
    game/map_presenter.cpp
    game/map_presenter.hpp
    game/hex_info_window.cpp
    game/hex_info_window.hpp
    game/messages_window.cpp
    game/messages_window.hpp
    game/oracle_window.cpp
    game/oracle_window.hpp
    game/replay_window.cpp
    game/replays_window.cpp
    game/replays_window.hpp
    game/replay_window.hpp
    game/reports_window.cpp
    game/reports_window.hpp
    game/product_buttons.cpp
    game/product_buttons.hpp
    game/product_combo.cpp
    game/product_combo.hpp
    game/selection_window.cpp
    game/selection_window.hpp
    game/sound_player.cpp
    game/sound_player.hpp
    game/touch_city.cpp
    game/touch_drag.cpp
    game/touch_panel.cpp
    game/touch_panel.hpp
    game/ui_style.cpp
    game/ui_style.hpp
    game/unit_card.cpp
    game/unit_card.hpp
    game/unit_list.cpp
    game/unit_list.hpp
    game/unit_marks.cpp
    game/unit_marks.hpp
    game/units_window.cpp
    game/units_window.hpp
    android_activity.cpp
    android_activity.hpp
    help_window.cpp
    help_window.hpp
    key_group.cpp
    key_group.hpp
    main.cpp
    manual.cpp
    manual.hpp
    map_icons.cpp
    map_icons.hpp
    map_window.cpp
    map_window.hpp
    menu_window.cpp
    menu_window.hpp
    page_parts.cpp
    page_parts.hpp
    page_window.cpp
    page_window.hpp
    settings_window.cpp
    settings_window.hpp
    svg_icons.cpp
    svg_icons.hpp
    terrain_set_watcher.cpp
    terrain_set_watcher.hpp
    texture_util.cpp
    texture_util.hpp
    tile_renderer.cpp
    tile_renderer.hpp
    touch_icons.hpp
    touch_ui.cpp
    touch_ui.hpp
    ui_scale.cpp
    ui_scale.hpp
    unit_tile_layer.cpp
    unit_tile_layer.hpp
    window_icons.cpp
    window_icons.hpp
    zoom_renderer.cpp
    zoom_renderer.hpp
    map_editor/map_editor.cpp
    map_editor/map_editor.hpp
    map_editor/map_tool_window.cpp
    map_editor/map_tool_window.hpp
    map_editor/terrain_palette_window.cpp
    map_editor/terrain_palette_window.hpp
    script/input_script.cpp
    script/input_script.hpp
    script/view_summary.cpp
    script/view_summary.hpp
    map_generator/biome.cpp
    map_generator/biome.hpp
    map_generator/fbm_noise.cpp
    map_generator/fbm_noise.hpp
    map_generator/fbm_noise_imgui.cpp
    map_generator/map_generator.cpp
    map_generator/map_generator.hpp
    map_generator/simplex_noise.cpp
    map_generator/simplex_noise.hpp
    map_generator/terrain_variation.cpp
    map_generator/terrain_variation.hpp
    map_generator/variations.cpp
    map_generator/variations.hpp
    type_editors/terrain_editor_window.cpp
    type_editors/terrain_editor_window.hpp
    type_editors/terrain_replacement_rule_editor_window.cpp
    type_editors/terrain_replacement_rule_editor_window.hpp
    type_editors/terrain_group_editor_window.cpp
    type_editors/terrain_group_editor_window.hpp
    type_editors/type_editor.cpp
    type_editors/type_editor.hpp
    type_editors/unit_editor_window.cpp
    type_editors/unit_editor_window.hpp
)

# Graphics_config serialize/deserialize must compile here (same target as
# other simdjson users) to avoid ABI mismatch from differing arch flags.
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
        cxxopts
        etl::etl
        erhe::codegen
        erhe::commands
        erhe::file
        erhe::graphics
        erhe::hash
        erhe::imgui
        erhe::licenses
        erhe::log
        erhe::rendergraph
        erhe::text_renderer
        erhe::ui
        erhe::utility
        erhe::verify
        erhe::version
        erhe::window
        power_deluxe_core
        power_deluxe_net
        power_deluxe_play
        imgui
        miniaudio
        nlohmann_json::nlohmann_json
)

if (${ERHE_SVG_LIBRARY} STREQUAL "plutosvg")
    target_link_libraries(${_target} PRIVATE plutosvg)
endif ()

target_include_directories(${_target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

set_target_properties(
    ${_target} PROPERTIES
    CXX_STANDARD          20
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS        NO
)

erhe_target_settings(${_target} "erhe-executables")
erhe_target_windows_manifest(${_target})
erhe_install_program(${_target}
    MAC_ICON src/power_deluxe/icons/power_deluxe.icns
    CONFIG
        erhe_graphics.json
        logging.json
        window_imgui_host_imgui.ini # the default layout; without it the windows lie on each other
        windows.json
    RESOURCES
        res/fonts/MaterialDesignIcons-LICENSE.txt
        res/fonts/OFL.txt
        res/fonts/SourceCodePro-Semibold.otf
        res/fonts/SourceSansPro-Regular.otf
        res/fonts/SourceSansPro-Semibold.otf      # of the touch interface
        res/fonts/materialdesignicons-webfont.ttf # of the touch interface
        res/power_deluxe
        res/shaders/text.frag
        res/shaders/text.vert
    EXCLUDE
        res/power_deluxe/images                # nothing reads them
        res/power_deluxe/shaders/font.frag     # this and the shaders below: no renderer loads them
        res/power_deluxe/shaders/font.vert
        res/power_deluxe/shaders/line.frag
        res/power_deluxe/shaders/line.geom
        res/power_deluxe/shaders/line.vert
        res/power_deluxe/shaders/text.frag     # text is drawn with res/shaders/text.*
        res/power_deluxe/shaders/text.vert
        res/power_deluxe/shaders/textured.frag
        res/power_deluxe/shaders/textured.vert
        res/power_deluxe/store                 # old versions
    MANUAL
)
