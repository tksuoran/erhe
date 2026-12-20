set(_target "miniaudio")

set(source_list
    miniaudio.h
    miniaudio.c
)

add_library(${_target} ${source_list})

target_include_directories(${_target} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

if (UNIX AND NOT APPLE)
    find_package(Threads REQUIRED)
    target_link_libraries(${_target} PRIVATE Threads::Threads ${CMAKE_DL_LIBS} m)
endif ()

if (APPLE)
    # miniaudio opens the frameworks by a relative path, which dlopen() of macOS 27 does not find
    target_compile_definitions(${_target} PUBLIC MA_NO_RUNTIME_LINKING)
    target_link_libraries(${_target} PRIVATE "-framework CoreFoundation" "-framework CoreAudio" "-framework AudioToolbox")
endif ()

foreach(source IN LISTS source_list)
    get_filename_component(source_path "${source}" PATH)
    string(REPLACE "/" "\\" source_path_msvc "${source_path}")
    source_group("${source_path_msvc}" FILES "${source}")
endforeach()
