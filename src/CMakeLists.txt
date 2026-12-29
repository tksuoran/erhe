# CMakeLists.txt for erhe/src

set(CMAKE_CXX_STANDARD          20)
set(CMAKE_CXX_STANDARD_REQUIRED YES)
set(CMAKE_CXX_EXTENSIONS        NO)

if (MSVC)
    # CMake injects "-external:W0" next to the "-external:I" flags it emits
    # for SYSTEM include directories (Modules/Compiler/MSVC.cmake). Every
    # erhe target then appends /external:W3 (erhe_target_settings_toolchain
    # in cmake/msvc.cmake), which overrides the W0 and makes cl print
    # "D9025: overriding '/external:W0' with '/external:W3'" once per TU.
    # Suppress the injection for this source tree so /external:W3 is the
    # single external warning level here. The CPM dependencies are added
    # from the root scope and keep CMake's default W0; the vendored
    # third-party under src/ (imgui, ...) receives no SYSTEM
    # includes, so this is a no-op for it.
    # The variable is internal before CMake 4 (VS 2022's bundled CMake 3.30
    # reads _CMAKE_INCLUDE_SYSTEM_FLAG_CXX_WARNING); clear both spellings.
    set(CMAKE_INCLUDE_SYSTEM_FLAG_CXX_WARNING "")
    set(_CMAKE_INCLUDE_SYSTEM_FLAG_CXX_WARNING "")
endif ()

if (WIN32)
    # Dependency targets export Windows-version/charset macros PUBLIC to
    # their consumers (mango-core: UNICODE; Tracy under clang: WINVER=0x0A00 +
    # _WIN32_WINNT=0x0A00), so most -- but not all -- targets in this tree
    # compiled with them, while erhe_pch (whose erhe_windows.hpp includes
    # <windows.h>, i.e. sdkddkver.h) did not. clang-cl's PCH validation
    # rightly flags that divergence (-Wclang-cl-pch / -Wmacro-redefined).
    # erhe is not a TCHAR codebase and targets Windows 10+; define the
    # macros uniformly for the whole src/ tree (including the PCH) so every
    # TU preprocesses windows.h the same way.
    add_compile_definitions(UNICODE WINVER=0x0A00 _WIN32_WINNT=0x0A00)
endif ()

if (${ERHE_PROFILE_LIBRARY} STREQUAL "superluminal")
    message(STATUS "Adding subdirectory 'superluminal'.")
    add_subdirectory(superluminal)
endif ()

if (${ERHE_GUI_LIBRARY} STREQUAL "imgui")
    message(STATUS "Adding subdirectory 'imgui'.")
    add_subdirectory(imgui)
    message(STATUS "Adding subdirectory 'imgui_gradient'.")
    add_subdirectory(imgui_gradient)
endif ()

# An Android build has one application (doc/android.md "The application"), a desktop build has all programs
set(_has_editor         ON)
set(_has_power_deluxe       ON)
set(_has_other_programs ON)
if (ERHE_TARGET_OS_ANDROID)
    set(_has_other_programs OFF)
    if (${ERHE_ANDROID_APP} STREQUAL "power_deluxe")
        set(_has_editor OFF)
    else ()
        set(_has_power_deluxe OFF)
    endif ()
endif ()

# The editor uses it with ERHE_AUDIO_LIBRARY, power_deluxe and bfxr always
if ((${ERHE_AUDIO_LIBRARY} STREQUAL "miniaudio") OR (_has_power_deluxe AND (${ERHE_GUI_LIBRARY} STREQUAL "imgui")))
    message(STATUS "Adding subdirectory 'miniaudio'.")
    add_subdirectory(miniaudio)
endif ()

add_subdirectory(rapidjson)
add_subdirectory(RectangleBinPack)
#add_subdirectory(taskflow)
add_subdirectory(tinyexpr)

add_subdirectory(quickhull)

if (ERHE_EXCLUDE_GEOMETRY_FROM_ALL)
    add_subdirectory(erhe EXCLUDE_FROM_ALL) # only what the application links is built
else ()
    add_subdirectory(erhe)
endif ()

if (_has_editor)
    # Headless ARM soak harness for the intermittent main-loop hang
    # (doc/erhe/geogram.md). Built on desktop AND Android -- the
    # corruption is ARM-only, so the useful runs are on-device via `adb shell`.
    add_subdirectory(geogram_soak)

    if (${ERHE_GUI_LIBRARY} STREQUAL "imgui")
        message(STATUS "Adding subdirectory 'editor'.")
        add_subdirectory(editor)
    endif ()
endif ()

if (_has_other_programs)
    add_subdirectory(example)
    add_subdirectory(hello_swap)
endif ()

if (${ERHE_GUI_LIBRARY} STREQUAL "imgui")
    if (_has_power_deluxe)
        message(STATUS "Adding subdirectory 'power_deluxe'.")
        add_subdirectory(power_deluxe)
    endif ()
    if (_has_other_programs)
        message(STATUS "Adding subdirectory 'bfxr'.")
        add_subdirectory(bfxr)
    endif ()
endif ()
