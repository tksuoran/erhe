set(_target "erhe_file")
add_library(${_target})
add_library(erhe::file ALIAS ${_target})

erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    erhe_file/damaged_file.cpp
    erhe_file/damaged_file.hpp
    erhe_file/file.cpp
    erhe_file/file.hpp
    erhe_file/file_log.cpp
    erhe_file/file_log.hpp
    erhe_file/positional_file_reader.cpp
    erhe_file/positional_file_reader.hpp
    erhe_file/program_directories.cpp
    erhe_file/program_directories.hpp
)

target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(${_target}
    PRIVATE
        erhe::defer
        erhe::log
)

if (ERHE_TARGET_OS_ANDROID)
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_file/android_program_files.cpp
        erhe_file/android_program_files.hpp
    )
    # SDL_IOFromFile routes asset paths through AAssetManager on Android.
    target_link_libraries(${_target} PRIVATE SDL3::SDL3-static log)
    if (ERHE_ANDROID_APP STREQUAL "power_deluxe")
        # A package without them is damaged (doc/android.md "Program files").
        target_compile_definitions(${_target} PRIVATE ERHE_ANDROID_PACKAGE_HAS_PROGRAM_FILES)
    endif ()
endif ()

erhe_target_settings(${_target} "erhe")

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_subdirectory(test)
endif ()
