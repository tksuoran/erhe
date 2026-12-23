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

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_subdirectory(test)
endif ()
