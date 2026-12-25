set(ERHE_ADDITIONAL_GL_INCLUDES "${PROJECT_SOURCE_DIR}/src/khronos/khronos")

# Globally use fastlink
# or maybe not add_link_options($<$<COMPILE_LANGUAGE:CXX>:/DEBUG:FASTLINK>)

add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/MP>)

# cl 19.52 with /arch:AVX reads 16 bytes for one compared integer: a rare access violation (doc/cmake_conventions.md).
if (CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 19.50)
    add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:/d2pattern-opt-lowered-pre-color->)
endif ()

function (erhe_target_settings_toolchain target)
    target_compile_definitions(${target} PUBLIC $<$<COMPILE_LANGUAGE:CXX>:NOMINMAX>)
    target_compile_definitions(${target} PUBLIC $<$<COMPILE_LANGUAGE:CXX>:_CRT_SECURE_NO_WARNINGS>)
    target_compile_definitions(${target} PUBLIC $<$<COMPILE_LANGUAGE:CXX>:_SILENCE_CXX20_U8PATH_DEPRECATION_WARNING>)
    target_compile_definitions(${target} PUBLIC $<$<COMPILE_LANGUAGE:CXX>:_SILENCE_CXX20_IS_POD_DEPRECATION_WARNING>)

    # Enable Just My Code - which cmake does not seem to set even though
    # Visual Studio has documented it to be enabled by default
    if (NOT ERHE_PACKAGE_BUILD) # with debug information it adds a call to each function
        target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/JMC>)
    endif ()

    # Set warning level 4 and, with ERHE_WARNINGS_AS_ERRORS, warnings as errors
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4>)
    if (ERHE_WARNINGS_AS_ERRORS)
        target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/WX>)
    endif ()

    # Disable unreachable warning (libfmt)
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/wd4702>) # unreachable

    # Treat code included using angle brackets as external, and set warning level 3 for external code.
    # src/CMakeLists.txt clears CMAKE_INCLUDE_SYSTEM_FLAG_CXX_WARNING so CMake's
    # own "-external:W0" injection for SYSTEM includes does not conflict with
    # this (cl warning D9025) -- /external:W3 below is the single external
    # warning level for erhe targets.
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/external:anglebrackets>)
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/external:W3>)

    # Source code is UTF-8
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8>)

    # Allow glm constexpr by disabling SIMD
    target_compile_definitions(${target} PUBLIC $<$<COMPILE_LANGUAGE:CXX>:GLM_FORCE_PURE>)

    # Testing for https://github.com/google/wuffs/issues/151
    #if ("${CMAKE_VS_PLATFORM_NAME}" STREQUAL "x86" OR "${CMAKE_VS_PLATFORM_NAME}" STREQUAL "x64")
    #    #target_compile_options(${target} PUBLIC /arch:AVX512)
    #    message("Enabling /arch:AVX2 for ${target}")
    #    target_compile_options(${target} PUBLIC /arch:AVX2)
    #    #target_compile_options(${target} PUBLIC /arch:AVX)
    #endif()

endfunction()

function (erhe_disable_incremental_linking)
    #set(CMAKE_STATIC_LINKER_FLAGS_RELEASE        "/debug /incremental:no" PARENT_SCOPE)
    #set(CMAKE_STATIC_LINKER_FLAGS_RELWITHDEBINFO "/debug /incremental:no" PARENT_SCOPE)
    #set(CMAKE_SHARED_LINKER_FLAGS_RELEASE        "/debug /incremental:no" PARENT_SCOPE)
    #set(CMAKE_SHARED_LINKER_FLAGS_RELWITHDEBINFO "/debug /incremental:no" PARENT_SCOPE)
    set(CMAKE_EXE_LINKER_FLAGS_DEBUG             "/DEBUG /INCREMENTAL:NO" PARENT_SCOPE)
    set(CMAKE_EXE_LINKER_FLAGS_MINSIZEREL        "/DEBUG /INCREMENTAL:NO" PARENT_SCOPE)
    set(CMAKE_EXE_LINKER_FLAGS_RELEASE           "/DEBUG /INCREMENTAL:NO" PARENT_SCOPE)
    set(CMAKE_EXE_LINKER_FLAGS_RELWITHDEBINFO    "/DEBUG /INCREMENTAL:NO" PARENT_SCOPE)
endfunction (erhe_disable_incremental_linking)

if (ERHE_USE_ASAN)
    erhe_disable_incremental_linking()
    add_compile_options(-fsanitize=address)
    # The reports name source lines, and without debug information cl warns (C5072), an error with /WX
    add_compile_options("$<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:Release,MinSizeRel>>:/Z7>")
    add_link_options("$<$<CONFIG:Release,MinSizeRel>:/DEBUG>")
endif()
if (ERHE_USE_UBSAN)
    message(STATUS "ERHE_USE_UBSAN: MSVC has no UndefinedBehaviorSanitizer; the option is ignored on this toolchain")
endif()

#add_definitions(-DUNICODE -D_UNICODE)

# For geogram
add_definitions(-D_SILENCE_CXX20_ATOMIC_INIT_DEPRECATION_WARNING)

