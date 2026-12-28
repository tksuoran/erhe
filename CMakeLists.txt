# CMakeLists.txt for erhe

# Require out-of-source builds
file(TO_CMAKE_PATH "${PROJECT_BINARY_DIR}/CMakeLists.txt" LOC_PATH)
if (EXISTS "${LOC_PATH}")
    message(FATAL_ERROR "You cannot build in a source directory (or any directory with a CMakeLists.txt file). Please make a build subdirectory. Feel free to remove CMakeCache.txt and CMakeFiles.")
endif ()

cmake_policy(SET CMP0048 NEW) # The `project()` command manages `VERSION `variables.
cmake_policy(SET CMP0072 NEW) # `FindOpenGL` prefers GLVND by default when available.
cmake_policy(SET CMP0075 NEW) # Include file check macros honor `CMAKE_REQUIRED_LIBRARIES`.
cmake_policy(SET CMP0076 NEW) # The `target_sources()` command converts relative paths to absolute.
cmake_policy(SET CMP0079 NEW) # `target_link_libraries()` allows use with targets in other directories.
cmake_policy(SET CMP0091 NEW) # MSVC runtime library flags are selected by an abstraction.
cmake_minimum_required(VERSION 3.16.3 FATAL_ERROR)
set(CMAKE_WARN_DEPRECATED FALSE)

# The oldest macOS the programs run on, the same as in cmake/triplets/*-osx.cmake; read by project()
if (NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "26.0" CACHE STRING "Oldest macOS version the programs run on" FORCE)
endif ()

project(
    erhe
    VERSION      0.1.0
    HOMEPAGE_URL "https://github.com/tksuoran/erhe"
    LANGUAGES    C CXX
)

# Use a persistent source cache so CPM downloads survive --fresh rebuilds.
# Override with -DCPM_SOURCE_CACHE=<path> or the CPM_SOURCE_CACHE env var.
# Must be set before including CPM.cmake, which reads it at include time.
if (NOT CPM_SOURCE_CACHE AND NOT DEFINED ENV{CPM_SOURCE_CACHE})
    set(CPM_SOURCE_CACHE "${PROJECT_SOURCE_DIR}/.cpm_cache" CACHE PATH "CPM source cache directory")
endif()

include(cmake/CPM.cmake)

# Pass -DFETCHCONTENT_FULLY_DISCONNECTED=ON to skip all network access
# when sources are already cached (fastest possible reconfigure).

set_property(GLOBAL PROPERTY USE_FOLDERS ON)
set(ERHE_INCLUDE_ROOT "${PROJECT_SOURCE_DIR}/src")

# Split parts to cmake/
set(CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH} "${CMAKE_CURRENT_LIST_DIR}/cmake")

# Helper function to declare cache variables to control erhe options
macro (set_option variable_name help_text default_value possible_values)
    set("${variable_name}" "${default_value}" CACHE STRING "${help_text}")
    set_property(CACHE ${variable_name} PROPERTY STRINGS "${possible_values}")
endmacro ()

# Options to control which third party libraries are used with erhe
set_option(ERHE_AUDIO_LIBRARY              "Audio library. Either miniaudio or none"                                    "none"     "miniaudio;none")
set_option(ERHE_FONT_RASTERIZATION_LIBRARY "Font rasterization library. Either freetype or none"                        "freetype" "freetype;none")
set_option(ERHE_GLTF_LIBRARY               "GLTF library. Either fastgltf or none"                                      "fastgltf" "fastgltf;none")
set_option(ERHE_GUI_LIBRARY                "GUI library. Either imgui or none"                                          "imgui"    "imgui;none")
set_option(ERHE_GRAPHICS_API               "Graphics library to use with erhe. Either vulkan, opengl, metal, metal4 or none" "vulkan" "opengl;vulkan;metal;metal4;none")
set_option(ERHE_MALLOC_LIBRARY             "Memory allocator library. Either mimalloc, jemalloc or none"                "none"     "mimalloc;jemalloc;none")
set_option(ERHE_PHYSICS_LIBRARY            "Physics library to use with erhe. Either jolt, box3d or none"               "jolt"     "jolt;box3d;none")
set_option(ERHE_PROFILE_LIBRARY            "Profile library to use with erhe. Either nvtx, superluminal, tracy or none" "none"     "nvtx;superluminal;tracy;none")
set_option(ERHE_TRACY_ON_DEMAND            "Tracy records only while a profiler is connected. OFF captures startup"    "ON"       "ON;OFF")
set(ERHE_TRACY_CALLSTACK_DEPTH 32 CACHE STRING "Callstack depth Tracy captures with every function zone; 0 records zones without callstacks (frame-time captures)")
set(ERHE_NSIGHT_GRAPHICS_SDK_DIR "" CACHE PATH "Nsight Graphics SDK include directory (NsightGraphicsSDK/<version>/include); non-empty builds the editor's Nsight GPU Trace / Graphics Capture MCP tools (Vulkan only)")
set_option(ERHE_RAYTRACE_LIBRARY           "Raytrace library to use with erhe. Either embree, bvh, tinybvh or none"     "bvh"      "embree;bvh;tinybvh;none")
set_option(ERHE_SVG_LIBRARY                "SVG loading library. Either plutosvg or none"                               "plutosvg" "plutosvg;none")
set_option(ERHE_TEXT_LAYOUT_LIBRARY        "Text layout library. Either harfbuzz or none"                               "harfbuzz" "harfbuzz;none")
set_option(ERHE_WINDOW_LIBRARY             "Window library to use with erhe. Either glfw, sdl or none"                  "sdl"      "sdl;glfw;none")
set_option(ERHE_XR_LIBRARY                 "XR library to use with erhe. Either openxr, or none"                        "none"     "openxr;none")
set_option(ERHE_TERMINAL_LIBRARY           "Terminal use with erhe. Either cpp-terminal, or none"                       "none"     "cpp-terminal;none")
set_option(ERHE_USD_LIBRARY                "USD library to use with erhe. Either lightusd or none"                      "none"     "lightusd;none")
set_option(ERHE_VOXEL_LIBRARY              "Voxel/SDF library to use with erhe. Either openvdb or none; forced none on Android" "openvdb" "openvdb;none")
set_option(ERHE_USE_PRECOMPILED_HEADERS    "Use precompiled headers in erhe"                                            "OFF"      "ON;OFF")
set_option(ERHE_USE_ASAN                   "Enable AddressSanitizer"                                                    "OFF"      "ON;OFF")
set_option(ERHE_USE_UBSAN                  "Enable UndefinedBehaviorSanitizer (Clang / GCC / AppleClang)"               "OFF"      "ON;OFF")
set_option(ERHE_USE_TSAN                   "Enable ThreadSanitizer (Clang / GCC / AppleClang; not with ASan)"                        "OFF"      "ON;OFF")
set_option(ERHE_WARNINGS_AS_ERRORS         "Compile erhe targets with warnings as errors (MSVC /WX only)"               "ON"       "ON;OFF")
set_option(ERHE_STANDARD_LIBRARY_CHECKS    "The cheap checks of the C++ standard library (index, front, back, iterator ranges) in every configuration" "ON" "ON;OFF")
set_option(ERHE_OPTIMIZE_GEOMETRY_IN_DEBUG  "Compile the heavy geometry code (Geogram, meshoptimizer, erhe_geometry, mesh building, ray tracing shapes) with -O2 in Debug builds, keeping debug info and asserts. Turn OFF to step through it in a debugger" "ON" "ON;OFF")
set_option(ERHE_USE_FPNG                   "Build the fpng image writer (fast PNG save), independent of window lib"     "ON"       "ON;OFF")
set_option(ERHE_BASIS_ENCODER              "Build the Basis Universal encoder (Export's Basis texture items); forced OFF on Android" "ON" "ON;OFF")
set_option(ERHE_SPIRV                      "Enable SPIR-V"                                                              "OFF"      "ON;OFF")
set_option(ERHE_USE_DETOUR                  "Editor navigation mesh with Detour; forced OFF on Android"                 "ON"       "ON;OFF")
set_option(ERHE_USE_RECAST                  "Editor navigation mesh build with Recast (needs ERHE_USE_DETOUR); forced OFF on Android" "ON" "ON;OFF")
set_option(ERHE_BFXR_FOOTSTEPPR            "The synth Footsteppr of bfxr, whose patches have no licence: OFF in a package" "ON"      "ON;OFF")
set_option(ERHE_ANDROID_APP                "The application of an Android build, libmain.so"                            "editor"   "editor;hextiles")
set_option(ERHE_BUILD_TESTS                "Build erhe unit tests"                                                      "OFF"      "ON;OFF")
set_option(ERHE_TESTS_PER_CASE             "Register each case of the deviceless test binaries as its own ctest process" "OFF"       "ON;OFF")
set_option(ERHE_GPU_TESTS_PER_PROCESS       "Register each case of the gpu-labelled test binaries as its own ctest process" "OFF"      "ON;OFF")

if ((${ERHE_BUILD_TESTS} STREQUAL "ON") AND NOT ERHE_BFXR_FOOTSTEPPR)
    message(FATAL_ERROR "ERHE_BUILD_TESTS=ON needs ERHE_BFXR_FOOTSTEPPR=ON: the tests compare every synth of bfxr2.")
endif ()

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    enable_testing()
    # Discover the gtest cases when ctest runs, not as a post-build step of
    # each test executable. MSBuild's Exec task turns any stderr output of a
    # post-build discovery run into a build error even when the run itself
    # succeeds, so anything a test binary prints at startup (Tracy's dbghelp
    # SymInitialize warning does this on CI runners) fails the build.
    set(CMAKE_GTEST_DISCOVER_TESTS_DISCOVERY_MODE PRE_TEST)
    # Builds every test executable (each test CMakeLists adds itself with
    # add_dependencies(erhe_tests <target>)); CI builds this target and then
    # runs ctest. Tests that need a GPU device carry the ctest label "gpu" and
    # tests that drive a running editor carry the label "editor", so a
    # device-less machine runs `ctest -LE "gpu|editor"`.
    add_custom_target(erhe_tests)
endif ()

# TODO fix ERHE_USE_PRECOMPILED_HEADERS

# These are in cmake/ directory
message("Compiler = ${CMAKE_CXX_COMPILER_ID}")
include(${CMAKE_CXX_COMPILER_ID})
include(common_options)
include(functions)
include(package)
include(optimize_in_debug)

if (WIN32)
    message("Detected Windows platform")
    set(ERHE_TARGET_OS_WINDOWS TRUE)
    add_definitions(-DERHE_OS_WINDOWS)
    set(VOLK_STATIC_DEFINES VK_USE_PLATFORM_WIN32_KHR)
elseif (UNIX AND ${CMAKE_SYSTEM_NAME} MATCHES "Linux")
    message("Detected Linux platform")
    set(ERHE_TARGET_OS_LINUX TRUE)
    add_definitions(-DERHE_OS_LINUX)
    set(VOLK_STATIC_DEFINES VK_USE_PLATFORM_WAYLAND_KHR)
elseif (${CMAKE_SYSTEM_NAME} STREQUAL "Darwin")
    message("Detected Apple OSX")
    set(ERHE_TARGET_OS_OSX TRUE)
    set(VOLK_STATIC_DEFINES VK_USE_PLATFORM_MACOS_MVK)
    add_definitions(-DERHE_OS_MACOS)
    # Ad-hoc code signing so that all executables can run without manual codesign
    set(CMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO")
    set(CMAKE_XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "")
    # Xcode defaults -O0 to libc++ hardening "debug", whose tree invariant walk
    # on every std::set / std::map insert and erase makes Debug builds unusably
    # slow (SPIR-V optimizer: minutes per module); "extensive" keeps the checks.
    set(CMAKE_XCODE_ATTRIBUTE_CLANG_CXX_STANDARD_LIBRARY_HARDENING[variant=Debug] "extensive")
    if (ERHE_STANDARD_LIBRARY_CHECKS)
        set(CMAKE_XCODE_ATTRIBUTE_CLANG_CXX_STANDARD_LIBRARY_HARDENING "fast")
    endif ()
elseif (${CMAKE_SYSTEM_NAME} STREQUAL "Android")
    message("Detected Android platform")
    set(ERHE_TARGET_OS_ANDROID TRUE)
    add_definitions(-DERHE_OS_ANDROID)
    set(VOLK_STATIC_DEFINES VK_USE_PLATFORM_ANDROID_KHR)
else ()
    message(FATAL_ERROR "OS not supported ${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
endif ()

if (MSVC)
    # The 8 MB of a main thread on macOS and Linux. The Windows default of 1 MB does not hold
    # a deep texture graph composition in a Debug build (doc/erhe/texgen.md).
    add_link_options("/STACK:8388608")
endif ()

# On Android, force a known-good subset of options. OpenGL is desktop-only,
# Embree is x86-only, and mimalloc / jemalloc / Tracy are not yet ported.
#
# OpenXR is enabled only for the `quest` Gradle product flavor (Meta Quest 3),
# selected via -DERHE_ANDROID_FLAVOR=quest forwarded by Gradle. The Khronos
# OpenXR-SDK loader (already CPM-fetched for desktop) builds cleanly on the
# NDK toolchain and produces a libopenxr_loader.so packaged into the APK.
if (ERHE_TARGET_OS_ANDROID)
    set(ERHE_GRAPHICS_API "vulkan"  CACHE STRING "" FORCE)
    set(ERHE_WINDOW_LIBRARY   "sdl"     CACHE STRING "" FORCE)
    if (ERHE_ANDROID_FLAVOR STREQUAL "quest")
        set(ERHE_XR_LIBRARY "openxr" CACHE STRING "" FORCE)
        # No Quest-only define here today. ERHE_TARGET_QUEST_STANDALONE
        # used to be set on this branch, but had zero references in the
        # tree. Re-add it (or a successor name) if a Quest-only code
        # path needs it; for the current call sites, gating on ANDROID
        # + __aarch64__ in C/C++ is sufficient.
    else ()
        set(ERHE_XR_LIBRARY "none"   CACHE STRING "" FORCE)
    endif ()
    if (ERHE_ANDROID_APP STREQUAL "hextiles")
        # Hextiles draws tiles and text: no scene, physics or model files.
        set(ERHE_AUDIO_LIBRARY    "none" CACHE STRING "" FORCE) # the editor's; hextiles has miniaudio always
        set(ERHE_GLTF_LIBRARY     "none" CACHE STRING "" FORCE)
        set(ERHE_PHYSICS_LIBRARY  "none" CACHE STRING "" FORCE)
        set(ERHE_RAYTRACE_LIBRARY "none" CACHE STRING "" FORCE)
        set(ERHE_USD_LIBRARY      "none" CACHE STRING "" FORCE)
    elseif (ERHE_ANDROID_APP STREQUAL "editor")
        set(ERHE_RAYTRACE_LIBRARY "bvh"  CACHE STRING "" FORCE)
    else ()
        message(FATAL_ERROR "ERHE_ANDROID_APP is \"${ERHE_ANDROID_APP}\"; it is editor or hextiles.")
    endif ()
    set(ERHE_PROFILE_LIBRARY  "none"    CACHE STRING "" FORCE)
    set(ERHE_MALLOC_LIBRARY   "none"    CACHE STRING "" FORCE)
    set(ERHE_USE_ASAN         OFF       CACHE BOOL   "" FORCE)
    set(ERHE_USE_UBSAN        OFF       CACHE BOOL   "" FORCE)
    set(ERHE_USE_TSAN         OFF       CACHE BOOL   "" FORCE)
    # The device never encodes: Export, which makes Basis texture items, runs on the desktop.
    set(ERHE_BASIS_ENCODER    OFF       CACHE STRING "" FORCE)
    set(ERHE_USE_DETOUR       OFF       CACHE STRING "" FORCE)
    set(ERHE_USE_RECAST       OFF       CACHE STRING "" FORCE)
    # OpenVDB needs CMake >= 3.24; the Gradle build runs the SDK's CMake 3.22.
    set(ERHE_VOXEL_LIBRARY    "none"    CACHE STRING "" FORCE)
endif ()

if (ERHE_USE_RECAST AND NOT ERHE_USE_DETOUR)
    message(FATAL_ERROR "ERHE_USE_RECAST=ON needs ERHE_USE_DETOUR=ON: the Recast build produces a Detour navigation mesh.")
endif ()

if (${ERHE_PHYSICS_LIBRARY} STREQUAL "jolt")
    include(JoltPhysicsCompatibility)
endif ()

# For every target, the dependencies too. A library ignores the macros of the others; Xcode passes its own (above).
if (ERHE_STANDARD_LIBRARY_CHECKS AND NOT XCODE)
    add_compile_definitions(
        _LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_FAST
        _GLIBCXX_ASSERTIONS=1
        _MSVC_STL_HARDENING=1
    )
endif ()

# GCC and Clang fuse multiply-adds by default, MSVC does not; float results must match between compilers (doc/cmake_conventions.md).
if (NOT MSVC)
    add_compile_options(-ffp-contract=off)
elseif (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options("/clang:-ffp-contract=off")
endif ()

# Every executable and shared library of the build, erhe's and the
# dependencies', lands in one directory: <build>/bin, plus a <Config>
# subdirectory under multi-config generators (Visual Studio, Xcode). Windows
# has no rpath, so this is what lets executables find shared libraries such as
# oneTBB's DLL. Set before any dependency is added so their targets inherit it.
# Android is excluded: the Gradle toolchain sets CMAKE_LIBRARY_OUTPUT_DIRECTORY
# to where the APK packaging collects libmain.so.
if (NOT ERHE_TARGET_OS_ANDROID)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
endif ()

# Dependencies
message("Fetching dependencies")

# Voxel/SDF library (OpenVDB + TBB). This block runs before the Geogram
# CPMAddPackage below on purpose: it defines the TBB::tbb target, and
# Geogram's GEOGRAM_WITH_TBB support adopts an existing TBB::tbb target
# (its cmake/onetbb.cmake early-returns) instead of fetching its own copy.
# See doc/plans/geometry_graph/openvdb_sdf.md.
set(ERHE_GEOGRAM_WITH_TBB OFF)
if (${ERHE_VOXEL_LIBRARY} STREQUAL "openvdb")
    if (CMAKE_VERSION VERSION_LESS 3.24)
        message(FATAL_ERROR "ERHE_VOXEL_LIBRARY=openvdb requires CMake >= 3.24 (required by OpenVDB itself and by the find_package(TBB) redirection below).")
    endif ()
    if (MSVC AND NOT CMAKE_MSVC_RUNTIME_LIBRARY)
        # OpenVDB's static-library configuration force-switches to the static
        # MSVC runtime (/MT) when CMAKE_MSVC_RUNTIME_LIBRARY is unset -- and
        # does so with PUBLIC compile options, poisoning every consumer. Pin
        # CMake's default (/MD) explicitly so OpenVDB leaves the runtime
        # selection alone. (JoltPhysicsCompatibility.cmake sets the same
        # value, but only when ERHE_PHYSICS_LIBRARY=jolt.)
        set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
    endif ()
endif ()

# Shared oneTBB via CPM, providing the TBB::tbb / tbb targets. OpenVDB needs
# it (mandatory dependency). Geogram needs it on Linux regardless of
# GEOGRAM_WITH_TBB: its src/lib/geogram/CMakeLists.txt links the bare name
# "tbb" for parallel STL on every Linux build, which resolves to this target
# when it exists and to the system libtbb otherwise. erhe does not depend on
# a system TBB package, so the target is always defined there.
set(ERHE_FETCH_ONETBB OFF)
if ((${ERHE_VOXEL_LIBRARY} STREQUAL "openvdb") OR (CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    set(ERHE_FETCH_ONETBB ON)
endif ()
if (ERHE_FETCH_ONETBB)
    # oneTBB supports only the dynamic library configuration; a static build warns at
    # configure time. BUILD_SHARED_LIBS is saved/restored around the package
    # because oneTBB keys shared-vs-static off it. Its DLL is redirected
    # into the shared output directory with every executable.
    set(ERHE_SAVED_BUILD_SHARED_LIBS ${BUILD_SHARED_LIBS})
    set(BUILD_SHARED_LIBS ON)
    CPMAddPackage(
        NAME              oneTBB
        VERSION           2023.3.0
        GIT_TAG           v2023.3.0
        GIT_SHALLOW       TRUE
        GITHUB_REPOSITORY uxlfoundation/oneTBB
        OPTIONS
            "TBB_TEST OFF"
            "TBB_EXAMPLES OFF"
            "TBB_STRICT OFF"
            "TBBMALLOC_BUILD OFF"
            "TCM_BUILD OFF" # it would link an installed HWLOC
            "TBB_INSTALL ON" # OpenVDB's export set needs tbb in an export set
    )
    set(BUILD_SHARED_LIBS ${ERHE_SAVED_BUILD_SHARED_LIBS})
    unset(ERHE_SAVED_BUILD_SHARED_LIBS)
    if (NOT TARGET TBB::tbb)
        message(FATAL_ERROR "oneTBB did not define the TBB::tbb target")
    endif ()
    # oneTBB overrides CMAKE_<type>_OUTPUT_DIRECTORY[_<CONFIG>] in its own
    # directory scope (<build>/<compiler>_<arch>_<config>); put its binaries
    # back into the shared output directory.
    if (DEFINED CMAKE_RUNTIME_OUTPUT_DIRECTORY)
        set_target_properties(tbb PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
            LIBRARY_OUTPUT_DIRECTORY "${CMAKE_LIBRARY_OUTPUT_DIRECTORY}"
        )
        foreach (erhe_tbb_config IN LISTS CMAKE_CONFIGURATION_TYPES)
            string(TOUPPER ${erhe_tbb_config} erhe_tbb_config_upper)
            set_target_properties(tbb PROPERTIES
                RUNTIME_OUTPUT_DIRECTORY_${erhe_tbb_config_upper} "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${erhe_tbb_config}"
                LIBRARY_OUTPUT_DIRECTORY_${erhe_tbb_config_upper} "${CMAKE_LIBRARY_OUTPUT_DIRECTORY}/${erhe_tbb_config}"
            )
        endforeach ()
    endif ()
    # Consumers link the CMake target explicitly, so the MSVC auto-linking
    # pragmas in the oneTBB headers (tbb12.lib / tbb12_debug.lib by bare name,
    # no library path) must not fire. Same define Geogram's onetbb.cmake applies.
    target_compile_definitions(tbb PUBLIC __TBB_NO_IMPLICIT_LINKAGE=1)
endif ()

if (${ERHE_VOXEL_LIBRARY} STREQUAL "openvdb")
    # OpenVDB calls find_package(TBB REQUIRED) instead of checking for an
    # existing target. Satisfy it with a find_package redirection (CMake
    # >= 3.24) that resolves to the build-tree targets defined above.
    file(WRITE "${CMAKE_FIND_PACKAGE_REDIRECTS_DIR}/tbb-config.cmake"
[=[
if (NOT TARGET TBB::tbb)
    message(FATAL_ERROR "tbb-config.cmake redirect: the TBB::tbb target is not defined")
endif ()
set(TBB_VERSION 2023.3.0)
set(TBB_FOUND TRUE)
foreach (erhe_tbb_component IN LISTS TBB_FIND_COMPONENTS)
    set(TBB_${erhe_tbb_component}_FOUND TRUE)
endforeach ()
]=])
    file(WRITE "${CMAKE_FIND_PACKAGE_REDIRECTS_DIR}/tbb-config-version.cmake"
[=[
set(PACKAGE_VERSION 2023.3.0)
set(PACKAGE_VERSION_COMPATIBLE TRUE)
if (PACKAGE_FIND_VERSION STREQUAL PACKAGE_VERSION)
    set(PACKAGE_VERSION_EXACT TRUE)
endif ()
]=])
    set(ERHE_GEOGRAM_WITH_TBB ON)

    # Static OpenVDB core in its minimal configuration: TBB is the only
    # dependency (delayed loading OFF drops Boost; ZLib/Zstd only compress
    # .vdb files). The fork tag is upstream master f28614d90 (releases
    # v13.1.0..v14.0.0 break as a subproject; the first release with upstream
    # PR #2416 fixes that) plus one commit that sizes the PNanoVDB.h grid type
    # tables by PNANOVDB_GRID_TYPE_END + 1, which GLSL needs. A release with
    # both obsoletes the fork. doc/erhe/voxel.md "NanoVDB".
    CPMAddPackage(
        NAME              openvdb
        VERSION           14.0.0
        GIT_TAG           erhe-2026-12-04
        GIT_SHALLOW       TRUE
        GITHUB_REPOSITORY tksuoran/openvdb
        OPTIONS
            "OPENVDB_ABI_VERSION_NUMBER 14" # else a tree configured with v13 keeps ABI 13 cached
            "OPENVDB_BUILD_CORE ON"
            "OPENVDB_CORE_SHARED OFF"
            "OPENVDB_CORE_STATIC ON"
            "OPENVDB_BUILD_BINARIES OFF"
            "OPENVDB_BUILD_UNITTESTS OFF"
            "OPENVDB_BUILD_DOCS OFF"
            "OPENVDB_BUILD_NANOVDB ON" # header-only nanovdb target; doc/erhe/voxel.md "NanoVDB"
            "NANOVDB_USE_OPENVDB ON"
            "NANOVDB_USE_TBB ON"
            "NANOVDB_BUILD_TOOLS OFF"
            "NANOVDB_BUILD_UNITTESTS OFF"
            "NANOVDB_BUILD_EXAMPLES OFF"
            "NANOVDB_BUILD_PYTHON_MODULE OFF"
            "NANOVDB_USE_BLOSC OFF"
            "NANOVDB_USE_ZLIB OFF"
            "NANOVDB_USE_CUDA OFF"
            "NANOVDB_USE_INTRINSICS OFF"
            "OPENVDB_USE_DELAYED_LOADING OFF"
            "OPENVDB_ENABLE_RPATH OFF"
            "OPENVDB_ENABLE_UNINSTALL OFF"
            "OPENVDB_CXX_STRICT OFF"
            "CONCURRENT_MALLOC None"
            "USE_ZLIB OFF"
            "USE_ZSTD OFF"
            "USE_IMATH_HALF OFF"
            "USE_EXPLICIT_INSTANTIATION OFF"
            "USE_CCACHE OFF"
            "USE_PKGCONFIG OFF"
    )

    # The vendored PNanoVDB.h must match the pinned OpenVDB source (doc/erhe/voxel.md "NanoVDB").
    set(_pnanovdb_vendored "${CMAKE_CURRENT_SOURCE_DIR}/res/shaders/pnanovdb/PNanoVDB.h")
    set(_pnanovdb_pinned   "${openvdb_SOURCE_DIR}/nanovdb/nanovdb/PNanoVDB.h")
    file(SHA256 "${_pnanovdb_vendored}" _pnanovdb_vendored_sha)
    file(SHA256 "${_pnanovdb_pinned}"   _pnanovdb_pinned_sha)
    if (NOT (_pnanovdb_vendored_sha STREQUAL _pnanovdb_pinned_sha))
        message(FATAL_ERROR "Vendored PNanoVDB.h differs from the pinned OpenVDB source:\n  vendored: ${_pnanovdb_vendored}\n  pinned:   ${_pnanovdb_pinned}\nCopy the pinned file over the vendored one.")
    endif ()
    message(STATUS "Erhe configured to use OpenVDB for voxels/SDF.")
    add_definitions(-DERHE_VOXEL_LIBRARY_OPENVDB)
else ()
    message(STATUS "Erhe configured to disable voxels/SDF.")
    add_definitions(-DERHE_VOXEL_LIBRARY_NONE)
endif ()

if(CMAKE_SYSTEM_NAME MATCHES Linux)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES x86_64)
        if(CMAKE_CXX_COMPILER_ID MATCHES "GNU")
            set(VORPALINE_PLATFORM "Linux64-gcc-dynamic")
        elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            set(VORPALINE_PLATFORM "Linux64-clang-dynamic")
        endif()
    else()
        if(CMAKE_CXX_COMPILER_ID MATCHES "GNU")
            set(VORPALINE_PLATFORM "Linux64-nonx86-gcc-dynamic")
        elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            set(VORPALINE_PLATFORM "Linux64-nonx86-clang-dynamic")
        endif()
    endif()
elseif(CMAKE_SYSTEM_NAME MATCHES Darwin)
    set(VORPALINE_PLATFORM "Darwin-clang-dynamic")
elseif(CMAKE_SYSTEM_NAME MATCHES Windows)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU")
        set(VORPALINE_PLATFORM "Win64-gcc" CACHE STRING "")
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "MSVC")
        set(VORPALINE_PLATFORM "Win-vs-generic" CACHE STRING "")
    endif()
elseif(CMAKE_SYSTEM_NAME MATCHES Android)
    # The geogram fork ships an "Android-generic" platform definition. The
    # arm64/gcc/dynamic variants are not present; use the generic profile.
    set(VORPALINE_PLATFORM "Android-generic")
endif()

# Geogram needs Android API 33, and hextiles, for API 29, does not link it (doc/android.md "The application").
set(ERHE_EXCLUDE_GEOMETRY_FROM_ALL NO)
if (ERHE_TARGET_OS_ANDROID AND (ERHE_ANDROID_APP STREQUAL "hextiles"))
    set(ERHE_EXCLUDE_GEOMETRY_FROM_ALL YES)
endif ()

CPMAddPackage(
    NAME              geogram
    # The tksuoran fork carries a stable tag plus erhe's local patches.
    # erhe-2026-12-24 is upstream main 1be32a4f (2026-12-20, 1.10.3-rc) plus
    # three commits, each with its own branch in the fork, for upstreaming:
    # - warnings/tbb-thread-manager: TBBThreadManager overrides
    # - warnings/tbb-system-includes (#400): TBB headers as system headers
    # - fixes/thread-current (#420): Thread::current() left pointing to a
    #   deleted thread with TBB, a use after free in Repair, Boolean and hulls
    # When upstream has them, an upstream tag can replace the fork.
    #
    # Pin a TAG, not a raw commit SHA. GIT_SHALLOW clones with
    # "--depth 1 --no-single-branch", which fetches branch tips and tag refs
    # only - a pinned SHA is reachable just while it happens to still be a tip.
    # It stopped being the tip on 2026-08-16 and every cold-cache CI job failed
    # with "fatal: unable to read tree". Upstream cannot be tagged by us, hence
    # the fork.
    GIT_TAG           erhe-2026-12-24
    GIT_SHALLOW       TRUE
    GITHUB_REPOSITORY tksuoran/geogram
    EXCLUDE_FROM_ALL  ${ERHE_EXCLUDE_GEOMETRY_FROM_ALL}
    # An upstream release tag would work here too (VERSION 1.9.8 +
    # GITHUB_REPOSITORY BrunoLevy/geogram); erhe tracks main because the fixes
    # it needs are not in a release yet.
    OPTIONS
                  "VORPALINE_PLATFORM ${VORPALINE_PLATFORM}"
                   "GEOGRAM_SUB_BUILD ON"
               "GEOGRAM_WITH_GRAPHICS OFF"
        "GEOGRAM_WITH_LEGACY_NUMERICS OFF"
                "GEOGRAM_WITH_HLBFGS OFF"
                 "GEOGRAM_WITH_TETGEN OFF"
               "GEOGRAM_WITH_TRIANGLE OFF"
                    "GEOGRAM_WITH_LUA OFF"
                    "GEOGRAM_LIB_ONLY ON"
                    "GEOGRAM_WITH_FPG ON"
            "GEOGRAM_USE_SYSTEM_GLFW3 OFF"
              "GEOGRAM_WITH_GARGANTUA OFF"
                    "GEOGRAM_WITH_TBB ${ERHE_GEOGRAM_WITH_TBB}"
)

# Geogram's exact geometric predicates REQUIRE that the compiler not fuse their
# arithmetic into FMAs: an FMA changes the rounding of a near-zero orientation
# determinant (and breaks Shewchuk's error-free transformations in the
# multi-precision expansions) -- it "would break exact predicates" in geogram's
# own words. Geogram's Linux platform files set -frounding-math -ffp-contract=off
# for exactly this, but its Android-generic / Darwin platform configs are empty
# and omit it. So on clang (arm64 especially) the default -ffp-contract=on fuses
# the predicates and Geogram's Delaunay locate_inexact() walk loops forever on
# degenerate input (a cone's coplanar base ring) -- the intermittent, ARM-only
# main-loop hang (reproduced headless ~2/10 on arm64, 0/30 on x86/MSVC which does
# not contract by default). Restore geogram's intended flag on every non-MSVC
# compiler. See doc/erhe/geogram.md.
if (NOT MSVC)
    foreach (geo_target geogram geogram_third_party geogram_num_3rdparty)
        if (TARGET ${geo_target})
            target_compile_options(${geo_target} PRIVATE -ffp-contract=off)
        endif ()
    endforeach ()
endif ()

# Geogram's OpenNL calls its matrix destructors through a pointer of the base type, which every platform's calling convention allows.
if (ERHE_USE_UBSAN)
    foreach (geo_target geogram geogram_third_party geogram_num_3rdparty)
        if (TARGET ${geo_target})
            target_compile_options(${geo_target} PRIVATE -fno-sanitize=function)
        endif ()
    endforeach ()
endif ()

# Geogram is the heavy part of geometry evaluation (ERHE_OPTIMIZE_GEOMETRY_IN_DEBUG).
foreach (geo_target geogram geogram_third_party geogram_num_3rdparty)
    erhe_optimize_target_in_debug(${geo_target})
endforeach ()

# Geogram's bundled triangle C code fails under GCC 15's C23 default
# (https://github.com/BrunoLevy/geogram/issues/257); only geogram gets gnu99.
if (CMAKE_C_COMPILER_ID STREQUAL "GNU")
    foreach (geo_target geogram geogram_third_party geogram_num_3rdparty)
        if (TARGET ${geo_target})
            # Geogram uses OpenMP with GCC only; without it the program does not need libgomp of the system.
            target_compile_options(${geo_target} PRIVATE -fno-openmp)
            target_link_options   (${geo_target} PRIVATE -fno-openmp)
            target_compile_options(${geo_target} PRIVATE "$<$<COMPILE_LANGUAGE:C>:-std=gnu99>")
        endif ()
    endforeach ()
endif ()

if (geogram_SOURCE_DIR AND EXISTS "${geogram_SOURCE_DIR}/.git")
    execute_process(
        COMMAND git rev-parse HEAD
        WORKING_DIRECTORY "${geogram_SOURCE_DIR}"
        OUTPUT_VARIABLE ERHE_GEOGRAM_GIT_COMMIT
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
else()
    set(ERHE_GEOGRAM_GIT_COMMIT "unknown")
endif()
add_definitions(-DERHE_GEOGRAM_GIT_COMMIT="${ERHE_GEOGRAM_GIT_COMMIT}")

# cpptrace fetches zstd without a hash; the first declaration of a name is the one that counts.
include(FetchContent)
FetchContent_Declare(
    zstd
    URL                        https://github.com/facebook/zstd/releases/download/v1.6.0/zstd-1.6.0.tar.gz
    URL_HASH                   SHA256=2ba599ae2a257976278e7e71e998433a387bfd18aa7b78678229fd5d84f5e9b8
    SOURCE_SUBDIR              build/cmake
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
CPMAddPackage(
    NAME              cpptrace
    GIT_TAG           v1.0.4
    VERSION           1.0.4
    GIT_SHALLOW       TRUE
    GITHUB_REPOSITORY jeremy-rifkin/cpptrace
)

CPMAddPackage(
    NAME              fmt
    GIT_TAG           12.2.1
    VERSION           12.2.1
    GIT_SHALLOW       TRUE
    GITHUB_REPOSITORY fmtlib/fmt
)

CPMAddPackage(
    NAME              spdlog
    # Branch v1.x at the commit that takes fmt 12.2.1: release 1.17.0 uses what
    # fmt 12.2 deprecates. Return to a release after 1.17.0.
    GIT_TAG           4cdad319689ffcb86f904b0ce5182ef8577d4678
    GITHUB_REPOSITORY gabime/spdlog
    OPTIONS "SPDLOG_FMT_EXTERNAL ON"
)

# The pin is the GitHub archive of the master commit of 2026-12-26, ahead of
# v1.0.5, fetched by URL like flip below.
CPMAddPackage(
    NAME              concurrentqueue
    URL               https://github.com/cameron314/concurrentqueue/archive/7b1c1bb6789455e210e56a28891d3925de8cfafc.tar.gz
    URL_HASH          SHA256=577cce2792d7df9c299e4df0cd851ea9386e655ed0173f2f0370aacbb04c16dc
)

CPMAddPackage(
    NAME              cxxopts 
    VERSION           3.3.1
    GIT_SHALLOW       TRUE
    GITHUB_REPOSITORY jarro2783/cxxopts
)

CPMAddPackage(
    NAME              etl
    VERSION           20.50.1
    GIT_TAG           20.50.1
    GIT_SHALLOW       TRUE
    GITHUB_REPOSITORY ETLCPP/etl
)

CPMAddPackage(
    NAME              glm
    VERSION           1.0.3
    GIT_TAG           1.0.3
    GIT_SHALLOW       TRUE
    GITHUB_REPOSITORY g-truc/glm
)
# Enable GLM_GTX_component_wise
add_definitions(-DGLM_ENABLE_EXPERIMENTAL)

# Force ERHE_SPIRV on for Metal and Vulkan before the glslang fetch
if (${ERHE_GRAPHICS_API} STREQUAL "metal" OR ${ERHE_GRAPHICS_API} STREQUAL "metal4" OR ${ERHE_GRAPHICS_API} STREQUAL "vulkan")
    set(ERHE_SPIRV "ON" CACHE STRING "Enable SPIR-V" FORCE)
endif ()

if (ERHE_SPIRV)
    # SPIRV-Tools for the optimizer (glslang ENABLE_OPT; erhe::graphics runs
    # spirv-opt's performance passes when Graphics_config::spirv_optimization
    # is on, doc/erhe/graphics.md "SPIR-V optimization"). SPIRV-Tools is
    # pinned at upstream 19e35eae (merge-return use-after-free fix #6885;
    # Debug builds assert in MergeReturnPass on standard.frag), ahead of the
    # known_good.json of the glslang commit below and of any release (v2026.4
    # lacks it); SPIRV-Headers is the revision that commit's DEPS names. Move
    # back to glslang's known_good pair once it includes the fix.
    CPMAddPackage(
        NAME              SPIRV-Headers
        GITHUB_REPOSITORY KhronosGroup/SPIRV-Headers
        GIT_TAG           cb42dec3830d3ac67fa449ecdc0c0f73d5e74498
        OPTIONS
            "SPIRV_HEADERS_ENABLE_TESTS OFF"
            "SPIRV_HEADERS_ENABLE_INSTALL OFF"
    )
    CPMAddPackage(
        NAME              SPIRV-Tools
        GITHUB_REPOSITORY KhronosGroup/SPIRV-Tools
        GIT_TAG           19e35eae1ab1574f31704ac002d77cbad6a064aa
        OPTIONS
            "SPIRV-Headers_SOURCE_DIR ${SPIRV-Headers_SOURCE_DIR}"
            "SPIRV_SKIP_TESTS ON"
            "SPIRV_SKIP_EXECUTABLES ON"
            "SPIRV_WERROR OFF"
            "SKIP_SPIRV_TOOLS_INSTALL ON"
            "SPIRV_TOOLS_BUILD_STATIC ON"
            "ENABLE_RTTI ON"
    )
    # At this pin SPIRV-Tools-shared and SPIRV-Tools-static both carry the
    # build-version.inc custom command with no dependency between them, which
    # the Xcode "new build system" refuses at generate time. Upstream fixed it
    # in KhronosGroup/SPIRV-Tools 342d3e5d26d0 (spirv-tools-build-version
    # target, after vulkan-sdk-1.4.363.0); drop this once the pin includes it.
    if (CMAKE_GENERATOR STREQUAL "Xcode")
        add_dependencies(SPIRV-Tools-shared SPIRV-Tools-static)
    endif ()
    CPMAddPackage(
        NAME              glslang
        VERSION           16.3.0
        # erhe integration branch of glslang (branch `erhe` in tksuoran/glslang =
        # upstream main + downstream fixes), carrying two fixes for upstream bugs in
        # NonSemantic.Shader.DebugInfo emission that spirv-val rejects under
        # VUID-VkShaderModuleCreateInfo-pCode-08737 (strict on Mesa KosmicKrisp /
        # Vulkan-on-Metal; merely tolerated by desktop drivers):
        #   1. Builder::createConstVariable passes the OpConstantComposite id as the
        #      Variable operand of DebugGlobalVariable. Affects every compute shader
        #      (synthesised gl_WorkGroupSize) plus any file-scope const composite
        #      array. See doc/reference/glslang_bug_report_debugglobalvariable.md.
        #   2. makeMemberDebugType emits a DebugTypeMember Column that refers to the
        #      original (pre-preprocessing) source and can exceed the embedded
        #      DebugSource line length (KhronosGroup/glslang #3862, exposed by the
        #      DebugSource line/column check added in SPIRV-Tools #5986 / Vulkan SDK
        #      1.4.350); now emits column 0 like every other DebugInfo instruction.
        # The fork (rather than a CPM PATCHES patch) keeps the build free of any host
        # `patch` invocation - see the fork rule in
        # doc/cmake_conventions.md. Move back to KhronosGroup/glslang and bump the tag once upstream
        # ships both fixes.
        GIT_TAG           6ee8c2531efcf16e1531d7a1259dd7100c1db020
        GITHUB_REPOSITORY tksuoran/glslang
        OPTIONS
                      "GLSLANG_TESTS OFF"
             "GLSLANG_ENABLE_INSTALL OFF"
                       "ENABLE_SPIRV ON"
                 "ENABLE_SPVREMAPPER OFF"
            "ENABLE_GLSLANG_BINARIES OFF"
                  "ENABLE_GLSLANG_JS OFF"
                        "ENABLE_HLSL OFF"
                        "ENABLE_RTTI ON"
                  "ENABLE_EXCEPTIONS ON"
                         "ENABLE_OPT ON"
                         "ENABLE_PCH ${ERHE_USE_PRECOMPILED_HEADERS}"
    )
    add_definitions(-DERHE_SPIRV)
endif ()

if (${ERHE_GRAPHICS_API} STREQUAL "opengl")
    if (APPLE)
        message(FATAL_ERROR "OpenGL backend is not supported on Apple platforms; use metal or vulkan")
    endif()
    message(STATUS "Erhe configured to use OpenGL as graphics API.")
    set(ERHE_GRAPHICS_API_OPENGL TRUE)
    add_definitions(-DERHE_GRAPHICS_API_OPENGL)
    find_package(OpenGL REQUIRED)
elseif (${ERHE_GRAPHICS_API} STREQUAL "vulkan")
    message(STATUS "Erhe configured to use vulkan as graphics API.")
    set(ERHE_GRAPHICS_API_VULKAN TRUE)
    add_definitions(-DERHE_GRAPHICS_API_VULKAN)
    # Empty-valued (-D...=) rather than plain -D (which defines it to 1):
    # SDL's vulkan sources do their own valueless "#define VK_NO_PROTOTYPES"
    # and clang warns -Wmacro-redefined when the two definitions differ.
    # Every consumer tests it with #ifdef/defined(), never its value.
    add_definitions(-DVK_NO_PROTOTYPES=)
    CPMAddPackage(
        NAME              Vulkan-Headers
        GIT_TAG           vulkan-sdk-1.4.357.0
        GIT_SHALLOW       TRUE
        GITHUB_REPOSITORY KhronosGroup/Vulkan-Headers
    )
    # Plain path to the CPM Vulkan headers, for dependencies that want an
    # include directory rather than the Vulkan::Headers target (whose
    # INTERFACE_INCLUDE_DIRECTORIES is a $<BUILD_INTERFACE:...> genex).
    # Consumed by the OpenXR-SDK fetch further down.
    set(ERHE_VULKAN_HEADERS_INCLUDE_DIR "${Vulkan-Headers_SOURCE_DIR}/include")
    CPMAddPackage(
        NAME              VulkanMemoryAllocator
        VERSION           3.3.0
        GIT_SHALLOW       TRUE
        GITHUB_REPOSITORY GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator
    )
    # Treat VMA's interface include dir as SYSTEM so vk_mem_alloc.h (included
    # by erhe_graphics TUs) does not spill clang -Wnullability-completeness
    # noise into erhe builds. INTERFACE_SYSTEM_INCLUDE_DIRECTORIES instead of
    # the SYSTEM target property because the latter needs CMake >= 3.25 and the
    # Android (Quest) build runs the NDK's CMake 3.22, where it is silently
    # ignored and the warnings come back.
    get_target_property(_vma_interface_includes VulkanMemoryAllocator INTERFACE_INCLUDE_DIRECTORIES)
    set_target_properties(VulkanMemoryAllocator PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_vma_interface_includes}")
    set(VOLK_STATIC_DEFINES VK_NO_PROTOTYPES CACHE STRING "" FORCE)
    # Force volk to use the CPM-fetched Vulkan-Headers instead of an installed
    # Vulkan SDK ($ENV{VULKAN_SDK}) or whatever find_package(Vulkan) locates.
    # This is volk's highest-priority lookup (see VOLK_PULL_IN_VULKAN logic).
    set(VULKAN_HEADERS_INSTALL_DIR "${Vulkan-Headers_SOURCE_DIR}" CACHE PATH "Use CPM Vulkan-Headers" FORCE)
    CPMAddPackage(
        NAME              volk
        GIT_TAG           vulkan-sdk-1.4.357.0
        GIT_SHALLOW       TRUE
        GITHUB_REPOSITORY zeux/volk
    )
elseif ((${ERHE_GRAPHICS_API} STREQUAL "metal") OR (${ERHE_GRAPHICS_API} STREQUAL "metal4"))
    if (NOT APPLE)
        message(FATAL_ERROR "Metal backends are only available on Apple platforms (macOS, iOS)")
    endif()
    # ERHE_GRAPHICS_API_METAL names the Metal family (shared by the metal and
    # metal4 backends: shader path, window flag, every "is this Metal" site);
    # ERHE_GRAPHICS_API_METAL4 additionally selects the Metal 4 backend
    # (src/erhe/graphics/erhe_graphics/metal4/, doc/erhe/metal4_backend.md).
    set(ERHE_GRAPHICS_API_METAL TRUE)
    add_definitions(-DERHE_GRAPHICS_API_METAL)
    if (${ERHE_GRAPHICS_API} STREQUAL "metal4")
        message(STATUS "Erhe configured to use Metal 4 as graphics API.")
        set(ERHE_GRAPHICS_API_METAL4 TRUE)
        add_definitions(-DERHE_GRAPHICS_API_METAL4)
    else ()
        message(STATUS "Erhe configured to use Metal as graphics API.")
    endif ()
    CPMAddPackage(
        NAME              metal-cpp
        GITHUB_REPOSITORY bkaradzic/metal-cpp
        GIT_TAG           c9727bc9468a90d7ea8fc89d5ee03b8d8992a570 # branch metal-cpp_27
    )
    # Fork: upstream SPIRV-Cross emits the helpers for `precise` arithmetic
    # as [[clang::optnone]] functions, which Apple's compiler cannot inline
    # (about 4x the forward pass cost on Bistro). Branch
    # msl-inline-precise-helpers emits them inline with scoped fp pragmas
    # from MSL 3.2 (doc/erhe/metal_backend.md "Precise arithmetic"). Return
    # to KhronosGroup/SPIRV-Cross once an upstream release has the change.
    CPMAddPackage(
        NAME              SPIRV-Cross
        GITHUB_REPOSITORY tksuoran/SPIRV-Cross
        GIT_TAG           5dbbf6da16b69387b624b82834bbffcefc33fcfa
    )
elseif (${ERHE_GRAPHICS_API} STREQUAL "none")
    message(STATUS "Erhe configured to use null graphics backend (headless).")
    set(ERHE_GRAPHICS_API_NONE TRUE)
    add_definitions(-DERHE_GRAPHICS_API_NONE)
endif ()

# LIBRARY_ASTC OFF: mango's vendored astcenc would duplicate erhe's astcenc symbols.
if (ERHE_GRAPHICS_API_VULKAN)
    set(ERHE_MANGO_VULKAN_CODEC ON)
else ()
    set(ERHE_MANGO_VULKAN_CODEC OFF)
endif ()
CPMAddPackage(
    NAME              mango
    GITHUB_REPOSITORY tksuoran/mango
    GIT_TAG           14878026b8a801bb0ad0f1a260a3b45f8e5dfe89 # branch storage-buffer-range: upstream 6fd95d49 + FMT_UNICODE guard + vulkan_api NOMINMAX + block kernels header + ASTC High kernel header + maxStorageBufferRange
    OPTIONS
        "LIBRARY_ZLIB OFF"
        "LIBRARY_ZSTD OFF"
        "LIBRARY_DEFLATE OFF"
        "LIBRARY_LCMS2 OFF"
        "MANGO_BUILD_OPENGL OFF"
        "MANGO_BUILD_VULKAN OFF"
        "MANGO_BUILD_VULKAN_CODEC ${ERHE_MANGO_VULKAN_CODEC}"
        "MANGO_BUILD_IMPORT3D OFF"
        "MANGO_BUILD_EXAMPLES OFF"
        "MANGO_BUILD_TOOLS OFF"
        "MANGO_BUILD_TESTS OFF"
        "MANGO_INSTALL OFF"
        "MANGO_VULKAN_HEADER <volk.h>"
        "MANGO_VULKAN_TARGET volk"
        "MANGO_VMA_IMPLEMENTATION OFF"
        "LIBRARY_BZIP2 OFF"
        "LIBRARY_LZ4 OFF"
        "LIBRARY_LZMA OFF"
        "LIBRARY_LZFSE OFF"
        "LIBRARY_ISAL OFF"
        "LIBRARY_ASTC OFF"
        "LIBRARY_FREETYPE OFF"
        "LIBRARY_HARFBUZZ OFF"
        "IMAGE_FORMAT_IFF OFF"
        "IMAGE_FORMAT_EXR OFF"
        "IMAGE_FORMAT_TIFF OFF"
        "IMAGE_FORMAT_PSD OFF"
        "IMAGE_FORMAT_JXR OFF"
        "IMAGE_FORMAT_JXL OFF"
        "IMAGE_FORMAT_JP2 OFF"
        "IMAGE_FORMAT_WEBP OFF"
        "IMAGE_FORMAT_WP2 OFF"
        "IMAGE_FORMAT_AVIF OFF"
        "IMAGE_FORMAT_HEIF OFF"
        "IMAGE_FORMAT_CAMERA OFF"
        "IMAGE_FORMAT_RETRO OFF"
        "IMAGE_FORMAT_KTX2 OFF"
)
# The unrar sources in mango use a class whose type information no object of the library has.
if (ERHE_USE_UBSAN)
    foreach (mango_target mango-core mango-image mango-vulkan-codec)
        if (TARGET ${mango_target})
            target_compile_options(${mango_target} PRIVATE -fno-sanitize=vptr)
        endif ()
    endforeach ()
endif ()
if (ERHE_TARGET_OS_ANDROID)
    # mango's cpuinfo.cpp includes <cpu-features.h> (doc/android.md).
    set(ERHE_ANDROID_CPUFEATURES_DIR "${ANDROID_NDK}/sources/android/cpufeatures")
    target_sources(mango-core PRIVATE "${ERHE_ANDROID_CPUFEATURES_DIR}/cpu-features.c")
    target_include_directories(mango-core PRIVATE "${ERHE_ANDROID_CPUFEATURES_DIR}")
endif ()

CPMAddPackage(
    NAME              nlohmann_json
    VERSION           3.12.0
    GIT_SHALLOW       TRUE
    GITHUB_REPOSITORY nlohmann/json
)

# OpenSSL: TLS for erhe::net and for httplib's HTTPS client (the editor's asset fetch)
include(vcpkg)

CPMAddPackage(
    NAME              httplib
    VERSION           0.73.0
    GIT_SHALLOW       TRUE
    GITHUB_REPOSITORY yhirose/cpp-httplib
    OPTIONS
        # The MCP server is a local HTTP/JSON server and uses no content
        # compression. httplib's *_IF_AVAILABLE knobs (default ON) opportunistically
        # enable an optional dependency whenever a matching target already exists in
        # the build tree. cpptrace vendors zstd (which creates the
        # zstd::libzstd target), so httplib enabled zstd support and propagated
        # CPPHTTPLIB_ZSTD_SUPPORT to the editor target -- but cpptrace's zstd headers
        # are not on the editor's include path on the Android/Quest NDK build, so
        # <zstd.h> was not found. Disable the zstd/brotli auto-enable so httplib's
        # feature set does not depend on incidentally-present vendored targets.
        "HTTPLIB_USE_ZSTD_IF_AVAILABLE OFF"
        "HTTPLIB_USE_BROTLI_IF_AVAILABLE OFF"
        # It calls find_package(OpenSSL), which does not see the targets
        # of cmake/vcpkg.cmake; the header-only target takes them directly, below.
        "HTTPLIB_USE_OPENSSL_IF_AVAILABLE OFF"
        # Its install export would have to name the OpenSSL targets too.
        "HTTPLIB_INSTALL OFF"
)
target_link_libraries(httplib INTERFACE OpenSSL::SSL)
target_compile_definitions(httplib INTERFACE CPPHTTPLIB_OPENSSL_SUPPORT)
if (APPLE)
    # Root certificates come from the macOS keychain.
    target_link_libraries(httplib INTERFACE "-framework CoreFoundation" "-framework Security")
    target_compile_definitions(httplib INTERFACE CPPHTTPLIB_USE_CERTS_FROM_MACOSX_KEYCHAIN)
endif ()

# Zip archive extraction for the editor's asset fetch.
CPMAddPackage(
    NAME              miniz
    VERSION           3.1.2
    GIT_TAG           3.1.2
    GIT_SHALLOW       TRUE
    GITHUB_REPOSITORY richgel999/miniz
    OPTIONS
        "BUILD_EXAMPLES OFF"
        "BUILD_FUZZERS OFF"
        "BUILD_TESTS OFF"
        "INSTALL_PROJECT OFF"
)
# erhe calls the mz_ API only; the zlib-named aliases would collide with zlib
# headers that other dependencies (httplib on Linux) include.
target_compile_definitions(miniz PUBLIC MINIZ_NO_ZLIB_COMPATIBLE_NAMES)

include(vscode)
vscode_support()

if (${ERHE_WINDOW_LIBRARY} STREQUAL "sdl")
    # SDL is pinned to a snapshot tag (or commit) on the "erhe" branch of
    # the tksuoran/SDL fork. That branch carries erhe's android-project/
    # changes as commits on top of upstream SDL; erhe's android-project/
    # directory is a mirror of the branch's android-project/ at exactly the
    # pinned ref, kept in sync by scripts/update_sdl.py (which is also the
    # only supported way to change this pin). To update SDL: rebase the erhe
    # branch in the fork onto the desired upstream ref, push the branch plus
    # a snapshot tag, then run "py -3 scripts/update_sdl.py --tag <tag>".
    # See doc/android.md, section "Updating SDL".
    set(ERHE_SDL_GIT_TAG "erhe-snapshot-2026-08-14-2")
    CPMAddPackage(
        NAME              sdl
        GIT_TAG           ${ERHE_SDL_GIT_TAG}
        GIT_SHALLOW       FALSE
        GITHUB_REPOSITORY tksuoran/SDL
        OPTIONS
                    "SDL_STATIC ON"
            "SDL_STATIC_DEFAULT ON"
              "SDL3_MAINPROJECT OFF"
                  "SDL_OPENGLES OFF"
                    "SDL_OPENVR OFF"
                     "SDL_AUDIO OFF"
                    "SDL_RENDER OFF"
    )
    # Drift guard: android-project/ must be the mirror of the SDL commit
    # CPM just fetched; if they disagree the Java shim and the SDL3 C
    # library can diverge, which surfaces as a "SDL C/Java version
    # mismatch" dialog at app launch on Android. SDL_SYNC_COMMIT is
    # written by scripts/update_sdl.py together with ERHE_SDL_GIT_TAG:
    # line 1 is the pin value verbatim (tag name or commit hash), line 2
    # is "commit: <hash>" naming the commit the pin resolves to.
    file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/android-project/SDL_SYNC_COMMIT" ERHE_SDL_SYNC_LINES)
    list(GET ERHE_SDL_SYNC_LINES 0 ERHE_SDL_SYNC_PIN)
    list(GET ERHE_SDL_SYNC_LINES 1 ERHE_SDL_SYNC_COMMIT_LINE)
    string(REPLACE "commit: " "" ERHE_SDL_SYNC_HASH "${ERHE_SDL_SYNC_COMMIT_LINE}")
    if (NOT ERHE_SDL_SYNC_PIN STREQUAL ERHE_SDL_GIT_TAG)
        message(FATAL_ERROR
            "SDL pin mismatch: ERHE_SDL_GIT_TAG (${ERHE_SDL_GIT_TAG}) does not match "
            "android-project/SDL_SYNC_COMMIT (${ERHE_SDL_SYNC_PIN}). The android-project/ "
            "mirror and the SDL C library would diverge. Do not edit the pin by hand; "
            "run: py -3 scripts/update_sdl.py")
    endif ()
    if (EXISTS "${sdl_SOURCE_DIR}/.git")
        execute_process(
            COMMAND git rev-parse HEAD
            WORKING_DIRECTORY "${sdl_SOURCE_DIR}"
            OUTPUT_VARIABLE ERHE_SDL_CHECKOUT_HASH
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        if (NOT ERHE_SDL_CHECKOUT_HASH STREQUAL ERHE_SDL_SYNC_HASH)
            message(FATAL_ERROR
                "SDL drift: the CPM SDL checkout is at ${ERHE_SDL_CHECKOUT_HASH} but "
                "android-project/ was synced from ${ERHE_SDL_SYNC_HASH} "
                "(android-project/SDL_SYNC_COMMIT). The Java shim and the SDL3 C library "
                "would diverge. Run: py -3 scripts/update_sdl.py")
        endif ()
    endif ()
    message(STATUS "Erhe configured to use SDL for window system integration.")
    add_definitions(-DERHE_WINDOW_LIBRARY_SDL)
elseif (${ERHE_WINDOW_LIBRARY} STREQUAL "glfw")
    CPMAddPackage(
        NAME              glfw
        VERSION           3.4
        GIT_TAG           3.4
        GIT_SHALLOW       TRUE
        GITHUB_REPOSITORY glfw/glfw
        OPTIONS
              "BUILD_SHARED_LIBS OFF"
            "GLFW_BUILD_EXAMPLES OFF"
               "GLFW_BUILD_TESTS OFF"
                "GLFW_BUILD_DOCS OFF"
                   "GLFW_INSTALL OFF"
             "GLFW_VULKAN_STATIC OFF"
    )
    message(STATUS "Erhe configured to use glfw for window system integration.")
    add_definitions(-DERHE_WINDOW_LIBRARY_GLFW)
else ()
    message(STATUS "Erhe configured to disable window system integration.")
    add_definitions(-DERHE_WINDOW_LIBRARY_NONE)
endif ()

# fpng (https://github.com/richgel999/fpng) is a very fast PNG reader/writer
# used by the erhe::graphics image writer. It is a single source file with no
# external dependencies and is independent of ERHE_WINDOW_LIBRARY, so headless
# builds can save PNGs too. Fetched download-only; fpng.cpp is compiled into
# erhe::graphics directly (see src/erhe/graphics/CMakeLists.txt).
if (ERHE_USE_FPNG)
    CPMAddPackage(
        NAME              fpng # the archive of a commit, as recastnavigation below
        URL               https://github.com/richgel999/fpng/archive/925796543b9d26b8edfcdcecd94c1dac280f29fc.tar.gz
        URL_HASH          SHA256=471cefb6240b4fa84317d9b8820aac302ae00ed833a5386861b912144e63165b
        DOWNLOAD_ONLY     YES
    )
    add_definitions(-DERHE_USE_FPNG)
    message(STATUS "Erhe configured to build the fpng image writer (fast PNG save).")
endif ()

# SQLite (https://sqlite.org, public domain) is the container of
# erhe::asset_store. Fetched download-only as the official amalgamation;
# sqlite3.c is compiled into erhe::asset_store directly (see
# src/erhe/asset_store/CMakeLists.txt). The hash is the SHA3-256 the SQLite
# download page publishes.
CPMAddPackage(
    NAME              sqlite3
    VERSION           3.55.0
    URL               https://www.sqlite.org/2026/sqlite-amalgamation-3550000.zip
    URL_HASH          SHA3_256=d1ae05ff834bde94ce8d795034d3727ea12fae09711b96703539ba580b824214
    DOWNLOAD_ONLY     YES
)

# xxHash (https://github.com/Cyan4973/xxHash, BSD-2-Clause) provides XXH3-128
# for erhe::asset_store keys and content hashes. Fetched download-only;
# xxhash.c is compiled into erhe::asset_store directly.
CPMAddPackage(
    NAME              xxhash
    VERSION           0.8.4
    GIT_TAG           v0.8.4
    GIT_SHALLOW       TRUE
    GITHUB_REPOSITORY Cyan4973/xxHash
    DOWNLOAD_ONLY     YES
)

# One googletest for every test directory; each test CMakeLists links
# GTest::gtest and registers with erhe_add_test() or erhe_add_gpu_test().
if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    CPMAddPackage(
        NAME              googletest
        VERSION           1.16.0
        GIT_SHALLOW       TRUE
        GITHUB_REPOSITORY google/googletest
        OPTIONS
            "BUILD_GMOCK OFF"
            "INSTALL_GTEST OFF"
    )
endif ()

# NVIDIA FLIP (https://github.com/NVlabs/flip, BSD-3) is the image difference
# metric of the GPU tests' golden image assertions. Only the single header
# src/cpp/FLIP.h is used, and only by erhe_gpu_test_support
# (src/erhe/graphics/test/gpu_test_flip.cpp); no erhe::* library depends on it.
# NVlabs/flip has no tags or releases, so the pin is the GitHub archive of a
# main commit (2025-11-07) fetched by URL - an archive URL serves any commit
# forever, unlike a shallow git clone of a raw SHA (see the geogram comment).
if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    CPMAddPackage(
        NAME          flip
        URL           https://github.com/NVlabs/flip/archive/b475eb4bf394ab877c42166c9eb0a84a02cc5b14.tar.gz
        URL_HASH      SHA256=576e9ed6e9674da8eb5af59f20abea7ce0c0d7c1f533b61cb97df4cdc71b7782
        DOWNLOAD_ONLY YES
    )
endif ()

# basis_universal provides the transcoder for KTX2 / Basis supercompressed
# textures (glTF KHR_texture_basisu images, e.g. the OpenXR
# XR_FB_render_model controller models). Fetched download-only; the
# transcoder source (plus its bundled zstd, needed for zstd-supercompressed
# KTX2 payloads) is compiled into erhe::graphics directly (see
# src/erhe/graphics/CMakeLists.txt), and with ERHE_BASIS_ENCODER the encoder
# sources too (Export's Basis texture items) - the repo's own CMake also
# builds its tools, which erhe does not need.
CPMAddPackage(
    NAME              basis_universal
    # Fork tksuoran/basis_universal branch erhe_msvc_popcount: v2_50 plus
    # #include <bit> in encoder/basisu_astc_ldr_fencode.h (MSVC C2039 on
    # std::popcount). The first upstream release with that include obsoletes it.
    # v1_60 fails to compile on the NDK (ambiguous safe_shift_left overloads).
    GIT_TAG           3cab8c5fe204805fae32cfdefdf1b35c5e2745e5
    GITHUB_REPOSITORY tksuoran/basis_universal
    DOWNLOAD_ONLY     YES
)

# astc-encoder (ARM, Apache-2.0) decodes raw ASTC 4x4 KTX2 images (the
# "Save for Quest" glTF textures, ERHE_texture_ktx2) to RGBA8 on devices
# without ASTC sampling support. Fetched download-only; only the decoder
# sources are compiled into erhe::graphics (ASTCENC_DECOMPRESS_ONLY, see
# src/erhe/graphics/CMakeLists.txt) - the repo's own CMake builds the
# encoder CLI per ISA, which erhe does not need.
CPMAddPackage(
    NAME              astcenc
    GIT_TAG           5.3.0
    GIT_SHALLOW       TRUE
    GITHUB_REPOSITORY ARM-software/astc-encoder
    DOWNLOAD_ONLY     YES
)

# avir (https://github.com/avaneev/avir, MIT) provides LANCIR, the Lanczos
# image resizer used for the mip levels of the texture graph's compressed and
# exported bakes (doc/erhe/graphics.md "Image reduction"). Fetched
# download-only; the single header lancir.h is included by
# src/erhe/graphics/erhe_graphics/image_encoder.cpp alone.
CPMAddPackage(
    NAME              avir
    GIT_TAG           3.1
    GIT_SHALLOW       TRUE
    GITHUB_REPOSITORY avaneev/avir
    DOWNLOAD_ONLY     YES
)

# dds_image (https://github.com/spnda/dds_image) is a small header-only DDS
# reader used by the erhe::graphics DDS image loader (glTF MSFT_texture_dds
# images, e.g. the niagara_bistro BC7 textures). Fetched download-only; the
# header is included by src/erhe/graphics/erhe_graphics/image_loader_dds.cpp.
CPMAddPackage(
    NAME              dds_image
    # main 2026-08-14 (no tagged releases): the archive of a commit, as recastnavigation below
    URL               https://github.com/spnda/dds_image/archive/0afae978314b2b536b74635bab74f3f9432526a5.tar.gz
    URL_HASH          SHA256=c2564b7023bfef0f38f3f0d96bc40840a16de72e12c4f633092cf0e9dca965ea
    DOWNLOAD_ONLY     YES
)

if (ERHE_USE_DETOUR OR ERHE_USE_RECAST)
    CPMAddPackage(
        NAME              recastnavigation
        # main 2026-06; last release v1.6.0 (2023) predates CMake 3.5+ minimum requirement.
        # The archive of the commit: a shallow clone has it only while it is the newest of its branch.
        URL               https://github.com/recastnavigation/recastnavigation/archive/9f4ce64458dfae86e1239c525ddc219c4e9e06f1.tar.gz
        URL_HASH          SHA256=7dfd8cffc2e2a725b40cfc0ebf89686502ddbfd24619a5481acdf52255618ec2
        OPTIONS
                "RECASTNAVIGATION_DEMO OFF"
               "RECASTNAVIGATION_TESTS OFF"
            "RECASTNAVIGATION_EXAMPLES OFF"
    )
    # Recast and Detour headers as SYSTEM (as Taskflow below): they are not clean at erhe's warning level.
    foreach (_recast_target Recast Detour)
        get_target_property(_recast_interface_includes ${_recast_target} INTERFACE_INCLUDE_DIRECTORIES)
        set_target_properties(${_recast_target} PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_recast_interface_includes}")
    endforeach ()
    # The editor subclasses rcContext; with -fno-rtti Recast does not emit rcContext's typeinfo (its key function is in Recast.cpp).
    if ((TARGET Recast) AND NOT MSVC)
        get_target_property(_recast_compile_options Recast COMPILE_OPTIONS)
        list(REMOVE_ITEM _recast_compile_options -fno-rtti)
        set_target_properties(Recast PROPERTIES COMPILE_OPTIONS "${_recast_compile_options}")
    endif ()
    message(STATUS "Erhe configured to use recastnavigation (ERHE_USE_DETOUR=${ERHE_USE_DETOUR}, ERHE_USE_RECAST=${ERHE_USE_RECAST}).")
else ()
    message(STATUS "Erhe configured without navigation meshes.")
endif ()

CPMAddPackage(
    NAME              simdjson
    # fastgltf links this target in place of its own download, so the process has one simdjson.
    VERSION           5.6.0
    GIT_SHALLOW       TRUE
    GITHUB_REPOSITORY simdjson/simdjson
    OPTIONS
        # simdjson defaults to C++17 but adds <bit> to its PCH whenever the
        # header exists, which MSVC's STL reports as STL4038 below C++20.
        # erhe is C++20 throughout; build simdjson the same way.
        "SIMDJSON_CXX_STANDARD 20"
)
# simdjson headers are third-party: warnings in them are not reported in the targets that include them.
get_target_property(_simdjson_interface_includes simdjson INTERFACE_INCLUDE_DIRECTORIES)
set_target_properties(simdjson PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_simdjson_interface_includes}")

CPMAddPackage(
    NAME              meshoptimizer
    GIT_TAG           v1.3
    VERSION           1.3
    GIT_SHALLOW       TRUE
    GITHUB_REPOSITORY zeux/meshoptimizer
    OPTIONS
        "MESHOPT_BUILD_DEMO OFF"
        "MESHOPT_BUILD_GLTFPACK OFF"
        "MESHOPT_INSTALL OFF"
)

erhe_optimize_target_in_debug(meshoptimizer)

CPMAddPackage(
    NAME              wuffs
    GIT_TAG           d78e136370711c9a2938f4d044634ede9821bb5c # v0.4.0-alpha.13
    GITHUB_REPOSITORY google/wuffs
)

# USD library. LightUSD is the in-editor USD reader/writer (see
# doc/erhe/usd_compatibility_design.md, step L1); erhe::usd is the only erhe library
# that includes its headers. OpenUSD stays a schema and validation reference,
# never a build dependency. With ERHE_USD_LIBRARY=none nothing below is
# fetched, configured, built or linked.
if (${ERHE_USD_LIBRARY} STREQUAL "lightusd")
    # Added through add_subdirectory, LightUSD sets no standard of its own:
    # its `set(CMAKE_CXX_STANDARD ...)` runs only when it is the top-level
    # project, and it documents that the parent project names the standard.
    # The erhe root scope names none (src/CMakeLists.txt sets C++20 for the
    # erhe tree only), so without this LightUSD compiles at the compiler
    # default -- C++14 for clang-cl, where <variant> is then missing and
    # core/property.hh does not compile. C++20 is the erhe standard, and
    # naming the same one on both sides of the link keeps the vendored
    # nonstd:: types (which pick their implementation from __cplusplus) at one
    # definition across erhe::usd and LightUSD.
    set(ERHE_SAVED_CXX_STANDARD          "${CMAKE_CXX_STANDARD}")
    set(ERHE_SAVED_CXX_STANDARD_REQUIRED "${CMAKE_CXX_STANDARD_REQUIRED}")
    set(ERHE_SAVED_CXX_EXTENSIONS        "${CMAKE_CXX_EXTENSIONS}")
    set(CMAKE_CXX_STANDARD          20)
    set(CMAKE_CXX_STANDARD_REQUIRED YES)
    set(CMAKE_CXX_EXTENSIONS        NO)
    CPMAddPackage(
        NAME              LightUSD
        # erhe fork of lighttransport/LightUSD, carrying MSVC / Visual Studio
        # 2026 build fixes, Tydra behavior fixes, USDA parse fixes and writer
        # type conformance that upstream does not have yet (branch erhe-fixes;
        # doc/erhe/usd.md names what each one is). Pinned to a tag on
        # that branch rather than to the branch name, so the build does not
        # move when the branch does. Drop the fork once an upstream release
        # carries the same fixes.
        GIT_TAG           erhe-2026-09-14d
        GIT_SHALLOW       FALSE
        #GITHUB_REPOSITORY lighttransport/LightUSD
        GITHUB_REPOSITORY tksuoran/LightUSD
        OPTIONS
            # Tydra (the renderer-friendly scene converter) and the
            # composition cache are what erhe wants; every other optional
            # module is off. The image, audio, texture-tool and file-format
            # modules pull in vendored copies of libraries erhe already
            # compiles (fpng, meshoptimizer, zstd), which would collide at
            # link time, and none of them is on the path from a USD file to
            # an erhe scene.
            "LIGHTUSD_WITH_TYDRA ON"
            "LIGHTUSD_WITH_PCP ON"
            # Does not compile Tydra's stb_image decoder out (LightUSD's
            # CMake leaves the NO_BUILTIN define commented out); the render
            # scene converter is run with load_texture_assets off instead
            # (src/erhe/usd/erhe_usd/usd_import.cpp), so no texel is read.
            "LIGHTUSD_WITH_BUILTIN_IMAGE_LOADER OFF"
            "LIGHTUSD_USE_WUFFS_IMAGE_LOADER OFF"
            "LIGHTUSD_WITH_NANOIMAGE OFF"
            "LIGHTUSD_WITH_FPNGE OFF"
            "LIGHTUSD_WITH_TIFF OFF"
            "LIGHTUSD_WITH_EXR OFF"
            "LIGHTUSD_WITH_COLORIO OFF"
            "LIGHTUSD_WITH_TEXTOOLS OFF"
            "LIGHTUSD_WITH_AUDIO OFF"
            "LIGHTUSD_WITH_USDMTLX OFF"
            "LIGHTUSD_WITH_USDOBJ OFF"
            "LIGHTUSD_WITH_USDFBX OFF"
            "LIGHTUSD_WITH_USDVOX OFF"
            # Tydra's RenderSceneConverter calls usdVol::ReadVDBFromMemory
            # unconditionally (ConvertVolume in tydra/render-data.cc), so a
            # link that pulls that translation unit needs the usdVol module
            # even though erhe imports no volumes. It is on for that reason
            # alone; drop it when upstream guards the call.
            "LIGHTUSD_WITH_USDVOL ON"
            "LIGHTUSD_WITH_USD_TO_GLTF OFF"
            "LIGHTUSD_WITH_MESHOPT OFF"
            "LIGHTUSD_WITH_GEOGRAM OFF"
            "LIGHTUSD_WITH_ZSTD_COMPRESSION OFF"
            "LIGHTUSD_WITH_MCP_SERVER OFF"
            "LIGHTUSD_WITH_QJS OFF"
            "LIGHTUSD_WITH_WAMR OFF"
            "LIGHTUSD_WITH_REMOTERY OFF"
            "LIGHTUSD_WITH_C_API OFF"
            "LIGHTUSD_WITH_PXR_COMPAT_API OFF"
            "LIGHTUSD_ENABLE_NLOHMANN_JSON_COMPAT OFF"
            "LIGHTUSD_BUILD_TESTS OFF"
            "LIGHTUSD_BUILD_EXAMPLES OFF"
            "LIGHTUSD_BUILD_TOOLS OFF"
            "LIGHTUSD_BUILD_BENCHMARKS OFF"
            "LIGHTUSD_USE_CCACHE OFF"
            # erhe is an exceptions build, and LightUSD compiles either way.
            "LIGHTUSD_CXX_EXCEPTIONS ON"
            # RTTI stays on: LightUSD uses none either way, and turning it off
            # appends /GR- over the /GR that CMake's default MSVC flags
            # already carry, which cl reports as D9025 once per TU.
            "LIGHTUSD_CXX_RTTI ON"
            # LightUSD selects -Weverything for itself on any clang (clang-cl
            # included) and is not clean under it; erhe does not fix warnings
            # in a dependency, so its -Werror is off here for the same reason
            # the other CPM dependencies keep erhe's /W4 /WX out of their
            # sources.
            "LIGHTUSD_NO_WERROR ON"
    )
    # Restore, leaving each variable unset when it was unset before: an empty
    # CMAKE_CXX_STANDARD is not the same as no CMAKE_CXX_STANDARD, and the
    # dependencies configured after this one reject it (target_compile_features).
    foreach (ERHE_SAVED_VARIABLE CXX_STANDARD CXX_STANDARD_REQUIRED CXX_EXTENSIONS)
        if (ERHE_SAVED_${ERHE_SAVED_VARIABLE} STREQUAL "")
            unset(CMAKE_${ERHE_SAVED_VARIABLE})
        else ()
            set(CMAKE_${ERHE_SAVED_VARIABLE} "${ERHE_SAVED_${ERHE_SAVED_VARIABLE}}")
        endif ()
        unset(ERHE_SAVED_${ERHE_SAVED_VARIABLE})
    endforeach ()
    unset(ERHE_SAVED_VARIABLE)
    add_definitions(-DERHE_USD_LIBRARY_LIGHTUSD)
    # LightUSD keeps its include directory PRIVATE to its own targets, so the
    # one erhe library that includes its headers names the directory itself
    # (as a SYSTEM include, since those headers are not clean at erhe's
    # warning level). See src/erhe/usd/CMakeLists.txt.
    set(ERHE_LIGHTUSD_INCLUDE_DIR "${LightUSD_SOURCE_DIR}/src")
    message(STATUS "Erhe configured to use LightUSD for USD.")
else ()
    add_definitions(-DERHE_USD_LIBRARY_NONE)
    message(STATUS "Erhe configured to disable USD.")
endif ()

# CPMAddPackage(
#     NAME              reflect-cpp
#     GIT_SHALLOW       TRUE
#     GIT_TAG           main
#     GITHUB_REPOSITORY getml/reflect-cpp
# )

CPMAddPackage(
    NAME              taskflow
    VERSION           4.1.0
    GIT_SHALLOW       TRUE
    GITHUB_REPOSITORY taskflow/taskflow
    OPTIONS
           "TF_BUILD_TESTS OFF"
        "TF_BUILD_EXAMPLES OFF"
)
# Treat taskflow's interface include dir as SYSTEM (as VulkanMemoryAllocator
# above): its headers are not clean at the warning level erhe targets compile
# at with ERHE_WARNINGS_AS_ERRORS (Xcode 27: -Wshorten-64-to-32 in tfprof.hpp).
get_target_property(_taskflow_interface_includes Taskflow INTERFACE_INCLUDE_DIRECTORIES)
set_target_properties(Taskflow PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_taskflow_interface_includes}")

if (${ERHE_TERMINAL_LIBRARY} STREQUAL "cpp-terminal")
    # Pinned to the last commit (2023-03-18) before cpp-terminal replaced
    # base.hpp and the Terminal(bool, bool, bool) constructor that
    # src/editor/net_test.cpp uses; the only tag (v0.1.0) is older still.
    CPMAddPackage(
        NAME     cpp-terminal
        URL      https://github.com/jupyter-xeus/cpp-terminal/archive/52f1768cb6f3acc709c1c0a7add73f39bf74ee98.tar.gz
        URL_HASH SHA256=a43eb3983fa27536e262d6fd5f3ba87e4bb788637ee7c0061f1b0d7dac7de0df
    )
    message(STATUS "Erhe configured to use cpp-terminal.")
    add_definitions(-DERHE_TERMINAL_LIBRARY_CPP_TERMINAL)
else ()
    message(STATUS "Erhe configured not use terminal library / to use standard IO as terminal.")
    add_definitions(-DERHE_TERMINAL_LIBRARY_NONE)
endif ()

if (${ERHE_AUDIO_LIBRARY} STREQUAL "miniaudio")
    message(STATUS "Erhe configured to use miniaudio for audio.")
    add_definitions(-DERHE_AUDIO_LIBRARY_MINIAUDIO)
else ()
    message(STATUS "Erhe configured to disable audio.")
    add_definitions(-DERHE_AUDIO_LIBRARY_NONE)
endif ()

if (${ERHE_SVG_LIBRARY} STREQUAL "plutosvg")
    # plutosvg takes an installed plutovg before its own copy.
    set(CMAKE_DISABLE_FIND_PACKAGE_plutovg TRUE)
    CPMAddPackage(
        NAME              plutosvg
        VERSION           0.0.8
        GIT_SHALLOW       TRUE
        GITHUB_REPOSITORY sammycage/plutosvg
    )
    message(STATUS "Erhe configured to use plutosvg for SVG.")
    add_definitions(-DERHE_SVG_LIBRARY_PLUTOSVG)
else ()
    message(STATUS "Erhe configured to disable SVG.")
    add_definitions(-DERHE_SVG_LIBRARY_NONE)
endif ()

if (${ERHE_GLTF_LIBRARY} STREQUAL "fastgltf")
    # fastgltf links this target; without it, it links an installed simdutf.
    CPMAddPackage(
        NAME              simdutf
        VERSION           9.6.0
        GIT_TAG           v9.6.0
        GIT_SHALLOW       TRUE
        GITHUB_REPOSITORY simdutf/simdutf
        SYSTEM            TRUE
        OPTIONS
            "SIMDUTF_TESTS OFF"
            "SIMDUTF_TOOLS OFF"
            "SIMDUTF_ICONV OFF"
    )
    CPMAddPackage(
        NAME              fastgltf
        # erhe fork of upstream fastgltf 1.0 carrying (a) KHR_physics_rigid_bodies
        # field defaults and infinite-maxForce omission, (b) a subset of the glTF 2.1
        # proposal (KhronosGroup/glTF#2585): unified "files" array, "externalAssets" +
        # Node::externalAssetIndex, minVersion handling, (c) generic extension
        # passthrough callbacks (ExtensionsParseCallback / ExtensionsWriteCallback,
        # the enabler for erhe's ERHE_* vendor extensions), (d) glTF 2.1 unique
        # IDs (uid property on top-level objects; KhronosGroup/glTF#2597) and
        # (e) a linear prettyPrintJson (spnda/fastgltf#184; the text save of a
        # scene took seconds in the quadratic one).
        # Branch erhe-rebase of the fork.
        VERSION           1.0.1
        GIT_TAG           erhe-2026-12-12
        GITHUB_REPOSITORY tksuoran/fastgltf
        OPTIONS
            "FASTGLTF_ENABLE_INSTALL OFF"
    )
    message(STATUS "Erhe configured to use fastgltf for glTF.")
    add_definitions(-DERHE_GLTF_LIBRARY_FASTGLTF)
else ()
    message(STATUS "Erhe configured to disable glTF.")
    add_definitions(-DERHE_GLTF_LIBRARY_NONE)
endif ()

if (${ERHE_PROFILE_LIBRARY} STREQUAL "nvtx")
    CPMAddPackage(
        NAME              nvtx
        VERSION           3.5.0
        GIT_SHALLOW       TRUE
        GITHUB_REPOSITORY NVIDIA/NVTX
    )
    message(STATUS "Erhe configured to use nvtx for profiling.")
    add_definitions(-DERHE_PROFILE_LIBRARY_NVTX)
    set(ERHE_PROFILE_TARGET nvtx3-cpp) # CACHE STRING "" FORCE)
elseif (${ERHE_PROFILE_LIBRARY} STREQUAL "tracy")
    CPMAddPackage(
        NAME              tracy
        VERSION           0.14.1
        GITHUB_REPOSITORY wolfpld/tracy
        OPTIONS
            # Tracy master defaults TRACY_ENABLE OFF; v0.13.1 defaulted it ON.
            # erhe relied on that default, so enable it explicitly -- otherwise
            # ERHE_PROFILE_LIBRARY=tracy compiles in no profiling and the
            # TracyClient INTERFACE stops defining TRACY_ENABLE for consumers
            # (e.g. editor.cpp's #if TRACY_ENABLE block, which then trips
            # /W4 /WX on an unused variable under MSVC).
            "TRACY_ENABLE ON"
            # ON: the client records only while a profiler is connected, so a
            # run without one costs nothing. OFF: the client records from
            # process start and buffers until a profiler connects, which is
            # what a startup profile needs (memory grows while unconnected).
            "TRACY_ON_DEMAND ${ERHE_TRACY_ON_DEMAND}"
            # Bind the client's listen socket (TCP 8086+) to loopback only.
            # The default binds the wildcard address, which makes Windows
            # Defender Firewall prompt for every binary that links
            # TracyClient - including each erhe_<name>_tests executable.
            # The Tracy GUI must then run on the same machine.
            "TRACY_ONLY_LOCALHOST ON"
    )
    message(STATUS "Erhe configured to use Tracy for profiling.")
    add_definitions(-DERHE_PROFILE_LIBRARY_TRACY)
    add_definitions(-DERHE_TRACY_CALLSTACK_DEPTH=${ERHE_TRACY_CALLSTACK_DEPTH})
    set(ERHE_PROFILE_TARGET Tracy::TracyClient) # CACHE STRING "" FORCE)
elseif (${ERHE_PROFILE_LIBRARY} STREQUAL "superluminal")
    message(STATUS "Erhe configured to use Superluminal for profiling.")
    add_definitions(-DERHE_PROFILE_LIBRARY_SUPERLUMINAL)
    set(ERHE_PROFILE_TARGET superluminal)
else ()
    message(STATUS "Erhe configured to use disable for instrumented profiling.")
    add_definitions(-DERHE_PROFILE_LIBRARY_NONE)
endif ()

if (${ERHE_MALLOC_LIBRARY} STREQUAL "mimalloc")
    if (${ERHE_PROFILE_LIBRARY} STREQUAL "tracy")
        CPMAddPackage(
            NAME              mimalloc
            GIT_TAG           d1dc01e7030fe9732a84d960f4977805c890b40b # branch tracy
            GITHUB_REPOSITORY tksuoran/mimalloc
            OPTIONS
                "MI_OVERRIDE OFF"
                "MI_WIN_REDIRECT OFF"
                "MI_BUILD_SHARED OFF"
                "MI_BUILD_STATIC ON"
                "MI_BUILD_OBJECT OFF"
                "MI_BUILD_TESTS OFF"
                "MI_TRACK_TRACY ON"
        )
        message(STATUS "Erhe configured to use mimalloc with Tracy tracking.")
    else ()
        CPMAddPackage(
            NAME              mimalloc
            GIT_TAG           d1dc01e7030fe9732a84d960f4977805c890b40b # branch tracy
            GITHUB_REPOSITORY tksuoran/mimalloc
            OPTIONS
                "MI_OVERRIDE ON"
        )
        message(STATUS "Erhe configured to use mimalloc without tracking.")
    endif ()
    add_definitions(-DERHE_MALLOC_LIBRARY_MIMALLOC)
    set(ERHE_MALLOC_TARGET mimalloc-static)
elseif (${ERHE_MALLOC_LIBRARY} STREQUAL "jemalloc")
    include(jemalloc)
    message(STATUS "Erhe configured to use jemalloc.")
    add_definitions(-DERHE_MALLOC_LIBRARY_JEMALLOC)
    set(ERHE_MALLOC_TARGET erhe_jemalloc)
else ()
    message(STATUS "Erhe configured to use the default memory allocator.")
    add_definitions(-DERHE_MALLOC_LIBRARY_NONE)
endif ()

if (${ERHE_GUI_LIBRARY} STREQUAL "imgui")
    message(STATUS "Erhe configured to use ImGui for GUI.")
    add_definitions(-DERHE_GUI_LIBRARY_IMGUI)
else ()
    message(STATUS "Erhe configured to disable GUI.")
    add_definitions(-DERHE_GUI_LIBRARY_NONE)
endif ()

if (${ERHE_FONT_RASTERIZATION_LIBRARY} STREQUAL "freetype")
    CPMAddPackage(
        NAME              freetype
        VERSION           2.14.3
        GIT_TAG           VER-2-14-3
        GIT_SHALLOW       TRUE
        GITHUB_REPOSITORY freetype/freetype
        OPTIONS
            # FreeType links (or, for HarfBuzz, loads at run time) those of these that the
            # machine has installed. The fonts of erhe need none; gzip has a built-in copy.
            "FT_DISABLE_ZLIB ON"
            "FT_DISABLE_BZIP2 ON"
            "FT_DISABLE_PNG ON"
            "FT_DISABLE_HARFBUZZ ON"
            "FT_DISABLE_BROTLI ON"
    )
    message(STATUS "Erhe configured to use freetype for font rasterization.")
    add_definitions(-DERHE_FONT_RASTERIZATION_LIBRARY_FREETYPE)
else ()
    message(STATUS "Erhe configured to disable font rasterization.")
    add_definitions(-DERHE_FONT_RASTERIZATION_LIBRARY_NONE)
endif ()

if (${ERHE_TEXT_LAYOUT_LIBRARY} STREQUAL "harfbuzz")
    CPMAddPackage(
        NAME              harfbuzz
        GIT_TAG           14.2.0
        GIT_SHALLOW       TRUE
        GITHUB_REPOSITORY harfbuzz/harfbuzz
        OPTIONS
            # Not used by erhe, and it links an installed libpng.
            "HB_BUILD_RASTER OFF"
    )
    message(STATUS "Erhe configured to use harfbuzz for text layout.")
    add_definitions(-DERHE_TEXT_LAYOUT_LIBRARY_HARFBUZZ)
elseif (NOT ${ERHE_TEXT_LAYOUT_LIBRARY} STREQUAL "none")
    message(FATAL_ERROR "ERHE_TEXT_LAYOUT_LIBRARY=${ERHE_TEXT_LAYOUT_LIBRARY}: the values are harfbuzz and none.")
else ()
    message(STATUS "Erhe configured to disable text layout.")
    add_definitions(-DERHE_TEXT_LAYOUT_LIBRARY_NONE)
endif ()

if (${ERHE_RAYTRACE_LIBRARY} STREQUAL "embree")
    CPMAddPackage(
        NAME              embree
        VERSION           4.4.1
        GITHUB_REPOSITORY RenderKit/embree
        OPTIONS
            "EMBREE_ISPC_SUPPORT OFF"
            "EMBREE_TUTORIALS OFF"
            "EMBREE_TESTING_INTENSITY 0"
            "EMBREE_TASKING_SYSTEM INTERNAL"
            "EMBREE_STATIC_LIB ON"
    )
    message(STATUS "Erhe configured to use Embree for raytracing.")
    add_definitions(-DERHE_RAYTRACE_LIBRARY_EMBREE)
    set(ERHE_RAYTRACE_TARGET embree)
elseif (${ERHE_RAYTRACE_LIBRARY} STREQUAL "bvh")
    # The pin is also the library tag of stored BVHs (Raytrace BVH items):
    # erhe_raytrace receives it as the ERHE_BVH_LIBRARY_TAG compile
    # definition (src/erhe/raytrace/CMakeLists.txt).
    # At least ad9f7ee: ThreadPool::TaskGroup::remaining_ guarded by the pool
    # mutex (before it a worker read a waiter's returned stack TaskGroup).
    set(ERHE_BVH_GIT_TAG ad9f7ee3fa54014cef8e789a8d45a3c2e7a117d0)
    CPMAddPackage(
        NAME              bvh
        GIT_TAG           ${ERHE_BVH_GIT_TAG}
        #GIT_TAG           master
        GITHUB_REPOSITORY madmann91/bvh
    )
    message(STATUS "Erhe configured to use bvh for raytracing.")
    add_definitions(-DERHE_RAYTRACE_LIBRARY_BVH)
    set(ERHE_RAYTRACE_TARGET bvh)
elseif (${ERHE_RAYTRACE_LIBRARY} STREQUAL "tinybvh")
    # The pin is also the library tag of stored BVHs, as for bvh above
    # (ERHE_TINYBVH_LIBRARY_TAG).
    set(ERHE_TINYBVH_GIT_TAG c9be3103cc9693b456b0a0353927c11cac7d710f)
    CPMAddPackage(
        NAME              tinybvh
        GIT_TAG           ${ERHE_TINYBVH_GIT_TAG}
        GITHUB_REPOSITORY jbikker/tinybvh
        DOWNLOAD_ONLY     YES
    )
    if (tinybvh_ADDED)
        add_library(tinybvh INTERFACE)
        target_include_directories(tinybvh INTERFACE "${tinybvh_SOURCE_DIR}")
    endif()
    message(STATUS "Erhe configured to use tinybvh for raytracing.")
    add_definitions(-DERHE_RAYTRACE_LIBRARY_TINYBVH)
    set(ERHE_RAYTRACE_TARGET tinybvh)
else ()
    message(STATUS "Erhe configured to disable raytracing.")
    add_definitions(-DERHE_RAYTRACE_LIBRARY_NONE)
endif ()
if (bvh_SOURCE_DIR AND EXISTS "${bvh_SOURCE_DIR}/.git")
    execute_process(
        COMMAND git rev-parse HEAD
        WORKING_DIRECTORY "${bvh_SOURCE_DIR}"
        OUTPUT_VARIABLE ERHE_BVH_GIT_COMMIT
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
else()
    set(ERHE_BVH_GIT_COMMIT "unknown")
endif()
add_definitions(-DERHE_BVH_GIT_COMMIT="${ERHE_BVH_GIT_COMMIT}")

if (${ERHE_PHYSICS_LIBRARY} STREQUAL "jolt")
    CPMAddPackage(
        NAME              JoltPhysics
        GIT_TAG           v5.6.0
        GITHUB_REPOSITORY jrouwe/JoltPhysics
        DOWNLOAD_ONLY     YES
    )
    if (JoltPhysics_ADDED)
        set(OVERRIDE_CXX_FLAGS OFF)
        # Jolt's ENABLE_ALL_WARNINGS (default ON) adds /Wall /WX in its native
        # Build/CMakeLists.txt. Under clang-cl, /Wall maps to -Weverything and
        # /WX to -Werror, so warnings its in-source JPH_SUPPRESS_WARNING pragmas
        # do not cover (e.g. -Wpadded on Jolt's own structs) become fatal. cl.exe
        # is unaffected (the pragmas cover its C-numbered warnings) and other
        # compilers want the warnings, so disable Jolt's warnings-as-errors for
        # clang-cl (the MSVC-ABI clang driver) only.
        if (CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
            set(ENABLE_ALL_WARNINGS OFF)
        endif ()
        set(CROSS_PLATFORM_DETERMINISTIC ON)
        set(INTERPROCEDURAL_OPTIMIZATION OFF)
        set(FLOATING_POINT_EXCEPTIONS_ENABLED ON)
        set(CPP_EXCEPTIONS_ENABLED ON)
        set(CPP_RTTI_ENABLED ON)
        set(ENABLE_INSTALL OFF)
        set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF)
        # Jolt 5.6 compute backends (all default ON) are unused by erhe; the
        # Vulkan one also breaks builds where find_package(Vulkan) succeeds but
        # glslc/dxc is absent (e.g. Android CI: Jolt derives its dxc path from
        # Vulkan_GLSLC_EXECUTABLE, yielding a "...-NOTFOUND" compile command for
        # its hair-skinning shaders). Revisit enabling these if erhe ever wants
        # Jolt's GPU/CPU compute features (e.g. hair/soft body skinning).
        set(JPH_USE_DX12 OFF)
        set(JPH_USE_VK OFF)
        set(JPH_USE_MTL OFF)
        set(JPH_USE_CPU_COMPUTE OFF)
        add_subdirectory(${JoltPhysics_SOURCE_DIR}/Build ${JoltPhysics_BINARY_DIR})
    endif ()
    message(STATUS "Erhe configured to use jolt for physics.")
    add_definitions(-DERHE_PHYSICS_LIBRARY_JOLT)
elseif (${ERHE_PHYSICS_LIBRARY} STREQUAL "box3d")
    CPMAddPackage(
        NAME              box3d
        GIT_TAG           5643cd81ff07fd0497e3bfcdf04f6425cc8a2e7f
        GITHUB_REPOSITORY erincatto/box3d
        DOWNLOAD_ONLY     YES
    )
    if (box3d_ADDED)
        # Box3D gates its samples, unit tests, benchmarks and docs behind
        # PROJECT_IS_TOP_LEVEL, so add_subdirectory() here builds only the
        # box3d library target. These options are declared before that gate,
        # so they must be forced into the cache ahead of add_subdirectory().
        set(BOX3D_DISABLE_SIMD             OFF CACHE BOOL "" FORCE)
        set(BOX3D_COMPILE_WARNING_AS_ERROR OFF CACHE BOOL "" FORCE)
        set(BOX3D_DOUBLE_PRECISION         OFF CACHE BOOL "" FORCE)
        set(BOX3D_SANITIZE                 OFF CACHE BOOL "" FORCE)
        add_subdirectory(${box3d_SOURCE_DIR} ${box3d_BINARY_DIR})
    endif ()
    message(STATUS "Erhe configured to use box3d for physics.")
    add_definitions(-DERHE_PHYSICS_LIBRARY_BOX3D)
elseif (${ERHE_PHYSICS_LIBRARY} STREQUAL "none")
    message(STATUS "Erhe configured to disable physics.")
    add_definitions(-DERHE_PHYSICS_LIBRARY_NONE)
else ()
    message(FATAL_ERROR "Unknown ERHE_PHYSICS_LIBRARY: ${ERHE_PHYSICS_LIBRARY}")
endif ()

if (${ERHE_XR_LIBRARY} STREQUAL "openxr")
    # erhe fork of OpenXR-SDK-Source release-1.1.59 (branch
    # erhe-validation-aliased-extensions) patches the core_validation API
    # layer's codegen so that aliased XrStructureType values (e.g.
    # XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR = XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR)
    # accept any one of the alias-introducing extensions, not just the
    # canonical one. Without this, enabling only XR_KHR_vulkan_enable2 and
    # passing XrGraphicsBindingVulkan2KHR triggers a spurious
    # VUID-xrStructureTypeToString-value-parameter that any "warnings are
    # fatal" debug callback escalates to an abort. Not present upstream. The
    # fork (rather than a CPM PATCHES patch) keeps the build free of any host
    # `patch` invocation - see the fork rule in
    # doc/cmake_conventions.md. Move back to KhronosGroup/OpenXR-SDK-Source and bump the tag
    # once upstream carries the fix.
    #
    # The fork additionally adds OPENXR_VULKAN_INCLUDE_DIR, used below.
    #
    # Pin a TAG, not a raw commit SHA. GIT_SHALLOW clones with
    # --depth 1 --branch <ref>, which git only accepts for a named ref.
    CPMAddPackage(
        NAME              OpenXR-SDK
        VERSION           1.1.59
        GIT_TAG           erhe-2026-08-17
        GITHUB_REPOSITORY tksuoran/OpenXR-SDK-Source
        GIT_SHALLOW       TRUE
        OPTIONS
            "BUILD_API_LAYERS ON"
            "BUILD_TESTS OFF"
            # OpenXR only needs the Vulkan *headers* (its loader and API
            # layers include vulkan/vulkan.h; nothing links vulkan-1). Hand it
            # the CPM-fetched Vulkan-Headers so it does not call
            # find_package(Vulkan) and drag in an installed Vulkan SDK, whose
            # version would be unrelated to the headers the rest of erhe
            # compiles against. Empty for non-Vulkan graphics backends, where
            # the fork falls back to find_package(Vulkan) as upstream does.
            "OPENXR_VULKAN_INCLUDE_DIR ${ERHE_VULKAN_HEADERS_INCLUDE_DIR}"
    )
    message(STATUS "Erhe configured to use OpenXR for XR.")
    add_definitions(-DERHE_XR_LIBRARY_OPENXR)
else ()
    message(STATUS "Erhe configured to disable XR.")
    add_definitions(-DERHE_XR_LIBRARY_NONE)
endif ()

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

add_subdirectory(src)

# After every target is defined: the notices follow the link graph
erhe_third_party_licenses()

if (MSVC)
    set_property(DIRECTORY ${PROJECT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT "editor")
endif ()
