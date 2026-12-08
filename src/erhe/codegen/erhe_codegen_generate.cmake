# erhe_codegen_generate.cmake
#
# Provides the erhe_codegen_generate() function for consumers.
# Include this file before any add_subdirectory() that calls erhe_codegen_generate().

find_package(Python3 COMPONENTS Interpreter)
if (NOT ${Python3_FOUND})
    message(FATAL_ERROR "Python3 is needed for erhe_codegen code generation.")
endif()
set(ERHE_PYTHON3_EXECUTABLE "${Python3_EXECUTABLE}" CACHE INTERNAL "Python3 interpreter for erhe_codegen")

# Usage:
#   erhe_codegen_generate(
#       TARGET               <target>           # CMake target that depends on generated code
#       DEFINITIONS_DIR      <path>             # Directory containing .py definition files
#       OUTPUT_DIR           <path>             # Directory where .hpp/.cpp files are generated
#       DEFINITIONS          <file1> <file2>... # Python definition files (IDE grouping only;
#                                                 dependencies come from globbing DEFINITIONS_DIR)
#       OUTPUTS              <file1> <file2>... # Generated files this unit's target compiles.
#                                                 Declaring them as custom-command outputs makes
#                                                 ninja recompile their dependents in the SAME
#                                                 build that regenerated them; without this the
#                                                 rewritten file is an output of no edge, its
#                                                 start-of-build mtime stands, and dependents go
#                                                 stale until the next ninja invocation. Custom
#                                                 commands run with ninja restat, so outputs the
#                                                 generator leaves unchanged do not cascade.
#       EXTRA_DEFINITIONS_DIRS <dir1:prefix1> ... # Optional extra dirs for reference resolution only
#                                                  # Format: "path:include_prefix" or just "path"
#   )
#
# Runs the generator at configure time so files exist for the build system,
# AND adds a build-time custom command that re-runs when .py files change.
# Extra definition directories are loaded for StructRef/EnumRef resolution
# but their types are NOT generated into the output directory.
# Usage:
#   erhe_codegen_source_settings(<file> ...)
#
# Marks erhe_codegen output as GENERATED and compiles its translation units
# unoptimized and without the shared precompiled header, on every compiler
# (doc/erhe/codegen.md "Build settings"). Call it from the directory that
# COMPILES the files: source file properties are directory-scoped.
function(erhe_codegen_source_settings)
    set_source_files_properties(${ARGN} PROPERTIES GENERATED TRUE)

    # Headers appear in these lists too; compile options belong on the units.
    set(_translation_units "")
    foreach (_file IN LISTS ARGN)
        if (_file MATCHES "\\.(c|cc|cpp|cxx)$")
            list(APPEND _translation_units "${_file}")
        endif()
    endforeach()

    if (MSVC)
        set(_unoptimized "/Od")
    else()
        set(_unoptimized "-O0")
    endif()
    if (_translation_units)
        set_source_files_properties(
            ${_translation_units} PROPERTIES
            COMPILE_OPTIONS         "${_unoptimized}"
            SKIP_PRECOMPILE_HEADERS TRUE
        )
    endif()
endfunction()

# Usage:
#   erhe_codegen_unity(TARGET <target> OUTPUT_DIR <dir> SOURCES <file> ...)
#
# Adds the generated SOURCES of OUTPUT_DIR to TARGET (listed for IDEs) and
# compiles them as the one translation unit <dir>/codegen_unity.cpp that the
# generator writes (doc/erhe/codegen.md "Unity translation unit"). SOURCES
# must name every .cpp the generator writes into OUTPUT_DIR.
function(erhe_codegen_unity)
    cmake_parse_arguments(ARG "" "TARGET;OUTPUT_DIR" "SOURCES" ${ARGN})
    set(_unity "${ARG_OUTPUT_DIR}/codegen_unity.cpp")
    set(_units "")
    foreach (_file IN LISTS ARG_SOURCES)
        if (_file MATCHES "\\.(c|cc|cpp|cxx)$")
            list(APPEND _units "${_file}")
        endif()
    endforeach()
    set_source_files_properties(${ARG_SOURCES} PROPERTIES GENERATED TRUE)
    if (_units)
        set_source_files_properties(${_units} PROPERTIES HEADER_FILE_ONLY TRUE)
    endif()
    erhe_codegen_source_settings("${_unity}")
    target_sources(${ARG_TARGET} PRIVATE ${ARG_SOURCES} "${_unity}")
endfunction()

function(erhe_codegen_generate)
    cmake_parse_arguments(ARG "" "TARGET;DEFINITIONS_DIR;OUTPUT_DIR;ORDER_TARGET" "DEFINITIONS;OUTPUTS;EXTRA_DEFINITIONS_DIRS" ${ARGN})

    # Guard: detect stale generated files left in (or accidentally copied into)
    # the source tree at the mirror of OUTPUT_DIR. Consumers typically include
    # via "<lib>/generated/<name>.hpp" and both the source and build dirs are
    # on the include path; the source dir is usually listed first, so stale
    # in-tree files silently shadow freshly generated output.
    string(FIND "${ARG_OUTPUT_DIR}" "${CMAKE_CURRENT_BINARY_DIR}" _bin_prefix_idx)
    if (_bin_prefix_idx EQUAL 0)
        string(REPLACE
            "${CMAKE_CURRENT_BINARY_DIR}"
            "${CMAKE_CURRENT_SOURCE_DIR}"
            _stale_mirror
            "${ARG_OUTPUT_DIR}")
        if (EXISTS "${_stale_mirror}")
            message(FATAL_ERROR
                "erhe_codegen: stale generated directory exists in source tree:\n"
                "    ${_stale_mirror}\n"
                "These files shadow freshly generated output in "
                "${ARG_OUTPUT_DIR}. Delete the stale directory and reconfigure.")
        endif()
    endif()

    set(_codegen_dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    set(GENERATOR_SCRIPT "${_codegen_dir}/generate.py")

    # Run at configure time so generated files exist immediately
    message(STATUS "erhe_codegen: generating C++ from ${ARG_DEFINITIONS_DIR}")
    execute_process(
        COMMAND "${ERHE_PYTHON3_EXECUTABLE}" "${GENERATOR_SCRIPT}"
            "${ARG_DEFINITIONS_DIR}"
            "${ARG_OUTPUT_DIR}"
            ${ARG_EXTRA_DEFINITIONS_DIRS}
        RESULT_VARIABLE _codegen_result
        OUTPUT_VARIABLE _codegen_output
        ERROR_VARIABLE  _codegen_error
    )
    if (_codegen_result)
        message(FATAL_ERROR "erhe_codegen generation failed (exit code ${_codegen_result}):\nstdout: ${_codegen_output}\nstderr: ${_codegen_error}\nCommand: ${ERHE_PYTHON3_EXECUTABLE} ${GENERATOR_SCRIPT} ${ARG_DEFINITIONS_DIR} ${ARG_OUTPUT_DIR}")
    endif()

    # Generator source files (listed explicitly -- no globbing)
    set(_gen_files
        "${_codegen_dir}/generate.py"
        "${_codegen_dir}/erhe_codegen/__init__.py"
        "${_codegen_dir}/erhe_codegen/emit_cpp.py"
        "${_codegen_dir}/erhe_codegen/emit_enum.py"
        "${_codegen_dir}/erhe_codegen/emit_hpp.py"
        "${_codegen_dir}/erhe_codegen/emit_reflect.py"
        "${_codegen_dir}/erhe_codegen/schema.py"
        "${_codegen_dir}/erhe_codegen/types.py"
    )

    # Build-time command: re-runs generator when any .py file changes. The
    # generator scans the whole DEFINITIONS_DIR, so depend on a glob of it
    # (CONFIGURE_DEPENDS) rather than the explicit DEFINITIONS list - a newly
    # added definition file must become a dependency without a manual edit.
    file(GLOB _definition_files CONFIGURE_DEPENDS "${ARG_DEFINITIONS_DIR}/*.py")
    if (NOT ARG_DEFINITIONS)
        set(ARG_DEFINITIONS ${_definition_files})
    endif()
    # The always-touched stamp keeps the command clean between runs even
    # though the generator leaves unchanged output files' mtimes alone.
    set(_stamp "${ARG_OUTPUT_DIR}/.codegen_stamp")
    add_custom_command(
        OUTPUT  "${_stamp}" "${ARG_OUTPUT_DIR}/codegen_unity.cpp" ${ARG_OUTPUTS}
        COMMAND "${ERHE_PYTHON3_EXECUTABLE}" "${GENERATOR_SCRIPT}"
                "${ARG_DEFINITIONS_DIR}"
                "${ARG_OUTPUT_DIR}"
                ${ARG_EXTRA_DEFINITIONS_DIRS}
        COMMAND "${CMAKE_COMMAND}" -E touch "${_stamp}"
        DEPENDS ${_definition_files} ${_gen_files}
        COMMENT "erhe_codegen: regenerating from ${ARG_DEFINITIONS_DIR}"
    )
    set_source_files_properties("${_stamp}" PROPERTIES GENERATED TRUE)
    target_sources(${ARG_TARGET} PRIVATE "${_stamp}" ${ARG_DEFINITIONS})

    # ORDER_TARGET: a target that only runs the generator, for consumers that
    # compile the generated headers without linking ARG_TARGET.
    if (ARG_ORDER_TARGET)
        add_custom_target(${ARG_ORDER_TARGET} DEPENDS "${_stamp}" ${ARG_OUTPUTS})
        add_dependencies(${ARG_TARGET} ${ARG_ORDER_TARGET})
    endif()

    # Organize in IDE: definitions go under their source tree, stamp is hidden
    source_group(TREE "${ARG_DEFINITIONS_DIR}" PREFIX "codegen definitions" FILES ${ARG_DEFINITIONS})
    source_group("codegen" FILES "${_stamp}")
endfunction()
