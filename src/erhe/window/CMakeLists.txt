set(_target "erhe_window")
add_library(${_target})
add_library(erhe::window ALIAS ${_target})
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    erhe_window/browser.cpp
    erhe_window/browser.hpp
    erhe_window/clipboard.cpp
    erhe_window/clipboard.hpp
    erhe_window/emulated_screen.cpp
    erhe_window/emulated_screen.hpp
    erhe_window/gesture_recognizer.cpp
    erhe_window/gesture_recognizer.hpp
    erhe_window/renderdoc_capture.cpp
    erhe_window/renderdoc_capture.hpp
    erhe_window/start_failure.cpp
    erhe_window/start_failure.hpp
    erhe_window/window_log.cpp
    erhe_window/window_log.hpp
    erhe_window/window.cpp
    erhe_window/window.hpp
    erhe_window/window_event_handler.cpp
    erhe_window/window_event_handler.hpp
    erhe_window/display_info.hpp
    erhe_window/window_configuration.hpp
)

if (${ERHE_WINDOW_LIBRARY} STREQUAL "glfw")
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_window/glfw_window.cpp
        erhe_window/glfw_window.hpp
    )
endif()

if (${ERHE_WINDOW_LIBRARY} STREQUAL "sdl")
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_window/sdl_window.cpp
        erhe_window/sdl_window.hpp
    )
    if (ERHE_TARGET_OS_LINUX AND ERHE_GRAPHICS_API_VULKAN)
        erhe_target_sources_grouped(
            ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
            erhe_window/sdl_window_x11.cpp
            erhe_window/sdl_window_x11.hpp
        )
    endif()
    if (APPLE)
        # AppKit: the potential EDR headroom of the window's screen (sdl_window_apple.mm)
        erhe_target_sources_grouped(
            ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
            erhe_window/sdl_window_apple.hpp
            erhe_window/sdl_window_apple.mm
        )
        target_link_libraries(${_target} PRIVATE "-framework AppKit")
    endif()
endif()

if (${ERHE_WINDOW_LIBRARY} STREQUAL "none")
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_window/null_window.cpp
        erhe_window/null_window.hpp
    )
endif()

target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

if (ERHE_GRAPHICS_API_OPENGL)
    target_link_libraries(${_target} PRIVATE erhe::gl)
endif ()
if (ERHE_GRAPHICS_API_VULKAN)
    target_link_libraries(${_target} PRIVATE volk::volk)
    if (ERHE_TARGET_OS_LINUX AND (${ERHE_WINDOW_LIBRARY} STREQUAL "sdl"))
        # Xlib: the depth-32 visual for a transparent Vulkan window (sdl_window_x11.cpp)
        find_package(X11 REQUIRED)
        target_link_libraries(${_target} PRIVATE X11::X11)
    endif ()
endif ()

target_link_libraries(
    ${_target}
    PUBLIC
        erhe::time
    PRIVATE
        erhe::log
        erhe::dataformat
        erhe::defer
        erhe::profile
        erhe::utility
        erhe::verify
        fmt::fmt
        glm::glm-header-only
)

if (ERHE_TARGET_OS_ANDROID)
    # clipboard.cpp writes copy_to_clipboard() text to logcat
    target_link_libraries(${_target} PRIVATE log)
endif ()

if (ERHE_TARGET_OS_WINDOWS)
    # Wtsapi32: WTSQuerySessionInformation for Context_window::is_session_locked
    target_link_libraries(${_target} PUBLIC Setupapi.lib Wtsapi32.lib)
endif ()

if (${ERHE_WINDOW_LIBRARY} STREQUAL "glfw")
    target_link_libraries(${_target} PUBLIC glfw)
endif ()
if (${ERHE_WINDOW_LIBRARY} STREQUAL "sdl")
    target_link_libraries(${_target} PUBLIC SDL3::SDL3-static)
endif ()

erhe_target_settings(${_target} "erhe")

# The tests push SDL events into a headless window, which OpenGL does not have.
if ((${ERHE_BUILD_TESTS} STREQUAL "ON") AND (${ERHE_WINDOW_LIBRARY} STREQUAL "sdl") AND NOT ERHE_GRAPHICS_API_OPENGL)
    add_subdirectory(test)
endif ()
