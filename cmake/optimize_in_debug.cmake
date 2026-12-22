# ERHE_OPTIMIZE_GEOMETRY_IN_DEBUG: -O2 for the heavy geometry code in Debug
# builds (doc/cmake_conventions.md "Dependencies"). Debug information stays and
# NDEBUG is not defined, so asserts and ERHE_VERIFY stay. Not applied with
# MSVC (/RTC1 excludes /O2), sanitizers (their instrumentation wants the
# unoptimized code) or precompiled headers (the PCH is built unoptimized).
set(ERHE_OPTIMIZE_GEOMETRY_ACTIVE OFF)
if (ERHE_OPTIMIZE_GEOMETRY_IN_DEBUG AND (NOT MSVC) AND (NOT ERHE_USE_ASAN) AND (NOT ERHE_USE_UBSAN) AND (NOT ERHE_USE_TSAN) AND (NOT ERHE_USE_PRECOMPILED_HEADERS))
    set(ERHE_OPTIMIZE_GEOMETRY_ACTIVE ON)
endif ()

# Whole target.
function (erhe_optimize_target_in_debug target)
    if ((NOT ERHE_OPTIMIZE_GEOMETRY_ACTIVE) OR (NOT TARGET ${target}))
        return()
    endif ()
    if (XCODE)
        # Xcode drops per-config compile options; its optimization level is a build setting.
        set_target_properties(${target} PROPERTIES "XCODE_ATTRIBUTE_GCC_OPTIMIZATION_LEVEL[variant=Debug]" "2")
    else ()
        target_compile_options(${target} PRIVATE "$<$<CONFIG:Debug>:-O2>")
    endif ()
endfunction ()

# Single sources of a target (paths relative to the calling directory). Xcode
# has no per-source per-config options: those sources keep their Debug flags.
function (erhe_optimize_sources_in_debug)
    if ((NOT ERHE_OPTIMIZE_GEOMETRY_ACTIVE) OR XCODE)
        return()
    endif ()
    set_property(SOURCE ${ARGN} APPEND PROPERTY COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O2>")
endfunction ()
