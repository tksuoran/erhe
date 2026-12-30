# Install rules and archives of the programs (doc/building.md "Release packages", doc/cmake_conventions.md "Packages")

include(third_party_licenses) # _erhe_link_closure()

set(ERHE_PACKAGE_SOURCE_DIR "${PROJECT_SOURCE_DIR}" CACHE PATH
    "Where the install rules take res/ and config/ from; scripts/package.py names a directory with the files of the commit")

set(ERHE_ANDROID_PROGRAM_FILES "" CACHE FILEPATH "Android: the file that gets the list of what the program reads; Gradle names it")

# Directory options, since mango replaces CMAKE_CXX_FLAGS
set(ERHE_PACKAGE_BUILD OFF CACHE BOOL
    "Build for packages: __FILE__ and debug information name files from the root of the repository, with line numbers and a build ID")
if (ERHE_PACKAGE_BUILD)
    if (CPM_SOURCE_CACHE)
        set(_erhe_source_cache "${CPM_SOURCE_CACHE}")
    else ()
        set(_erhe_source_cache "$ENV{CPM_SOURCE_CACHE}")
    endif ()
endif ()
if (ERHE_PACKAGE_BUILD AND MSVC)
    foreach (_directory IN ITEMS "${PROJECT_SOURCE_DIR}" "${_erhe_source_cache}")
        file(TO_NATIVE_PATH "${_directory}/" _native_directory)
        add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:/d1trimfile:${_native_directory}>")
    endforeach ()
    add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:/Z7>") # as /Zi, without a .pdb that compilers share
    # /DEBUG turns /OPT off and incremental linking on; the program names its .pdb without the directory
    add_link_options(/DEBUG /OPT:REF /OPT:ICF /INCREMENTAL:NO "/PDBALTPATH:%_PDB%")
elseif (ERHE_PACKAGE_BUILD)
    add_compile_options(
        -g1
        "-ffile-prefix-map=${PROJECT_SOURCE_DIR}/="
        "-ffile-prefix-map=${_erhe_source_cache}/=cpm/" # the last one that fits counts
    )
    if (NOT APPLE)
        add_link_options(-Wl,--build-id=sha1)
    endif ()
endif ()

# The C runtime (R8 of doc/plans/releases.md); the install rules take what the program needs
if (ERHE_PACKAGE_BUILD AND MSVC)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
    include(InstallRequiredSystemLibraries)
    if (NOT CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS)
        message(FATAL_ERROR "The DLLs of the C runtime are not found, which a package holds: install the redistributable files of MSVC")
    endif ()
endif ()

#[==[
erhe_install_program(<target>
    CONFIG    <file of config/<target>/> ...
    RESOURCES <directory or file, from the root of the repository> ...
    [EXCLUDE  <directory or file below one of RESOURCES> ...]
    [MAC_ICON <file.icns>]
    [MANUAL]
)

Installs a program as the component <target>, which holds nothing else, and writes <build>/CPack_<target>.cmake, with
which cpack makes its archive. The package has src/<target>/README.txt in its top directory. MANUAL: the program opens
doc/manual.html beside res/ and config/, which is doc/<target>/manual.html of the directory of scripts/package.py.
On Android it only writes the list of the files that the program reads (doc/android.md "Program files").
]==]
function (erhe_install_program target)
    cmake_parse_arguments(PARSE_ARGV 1 _arg "MANUAL" "MAC_ICON" "CONFIG;RESOURCES;EXCLUDE")
    if (ERHE_TARGET_OS_ANDROID)
        if (ERHE_ANDROID_PROGRAM_FILES)
            list(TRANSFORM _arg_CONFIG    PREPEND "include config/${target}/")
            list(TRANSFORM _arg_RESOURCES PREPEND "include ")
            list(TRANSFORM _arg_EXCLUDE   PREPEND "exclude ")
            list(JOIN _arg_CONFIG    "\n" _config)
            list(JOIN _arg_RESOURCES "\n" _resources)
            list(JOIN _arg_EXCLUDE   "\n" _excluded)
            file(WRITE "${ERHE_ANDROID_PROGRAM_FILES}"
                "program ${target}\n${_config}\n${_resources}\n${_excluded}\nnotices ${CMAKE_BINARY_DIR}/THIRD_PARTY_NOTICES_${target}.txt\n")
        endif ()
        return ()
    endif ()

    # The layout. On macOS the program of the build tree stays a plain file, and the install makes the bundle.
    if (APPLE)
        set(_program_directory  "${target}.app/Contents/MacOS")
        set(_library_directory  "${target}.app/Contents/Frameworks")
        set(_resource_directory "${target}.app/Contents/Resources")
        set(_run_path           "@executable_path/../Frameworks")
        set(_library_run_path   "@loader_path")
        set(_platform           "macos")
    else ()
        set(_program_directory  ".")
        set(_library_directory  ".")
        set(_resource_directory ".")
        set(_run_path           "$ORIGIN")
        set(_library_run_path   "$ORIGIN")
        set(_platform           "linux")
        if (WIN32)
            set(_platform "windows")
        endif ()
    endif ()

    # The program and the shared libraries that the build makes for it. install(RUNTIME_DEPENDENCY_SET) leaves out
    # what is a target of the build.
    set_target_properties(${target} PROPERTIES INSTALL_RPATH "${_run_path}")
    install(TARGETS ${target} RUNTIME DESTINATION "${_program_directory}" COMPONENT ${target})
    _erhe_link_closure(${target} _closure)
    set(_library_files "")
    foreach (_library IN LISTS _closure)
        get_target_property(_type ${_library} TYPE)
        get_target_property(_is_imported ${_library} IMPORTED)
        get_target_property(_aliased ${_library} ALIASED_TARGET)
        if ((NOT _type STREQUAL "SHARED_LIBRARY") OR _is_imported OR _aliased)
            continue ()
        endif ()
        # INSTALL_NAME_DIR is of macOS: geogram names /usr/local/lib, and then every program looks for it there
        set_target_properties(${_library} PROPERTIES INSTALL_RPATH "${_library_run_path}" INSTALL_NAME_DIR "@rpath")
        if (ERHE_PACKAGE_BUILD AND MSVC) # beside the DLL, where scripts/package.py takes it; oneTBB has a directory of its own
            set_target_properties(${_library} PROPERTIES PDB_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/bin/Release")
        endif ()
        install(TARGETS ${_library}
            LIBRARY DESTINATION "${_library_directory}" COMPONENT ${target} NAMELINK_SKIP
            RUNTIME DESTINATION "${_program_directory}" COMPONENT ${target}
        )
        list(APPEND _library_files "$<TARGET_FILE_NAME:${_library}>")
        if (NOT WIN32)
            list(APPEND _library_files "$<TARGET_SONAME_FILE_NAME:${_library}>")
        endif ()
    endforeach ()
    if (WIN32)
        set(_installed_directory "${_program_directory}")
        if (ERHE_PACKAGE_BUILD)
            install(FILES ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} DESTINATION "${_program_directory}" COMPONENT ${target})
            foreach (_path IN LISTS CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS)
                get_filename_component(_name "${_path}" NAME)
                list(APPEND _library_files "${_name}")
            endforeach ()
        endif ()
    else ()
        set(_installed_directory "${_library_directory}")
    endif ()

    # What the program does not need leaves the package again: a DLL of the C runtime, and a library of which it uses
    # nothing, which the linker leaves out with --as-needed, the default of the GCC of Ubuntu
    string(REGEX REPLACE "([][+.*()^$?|\\\\])" "\\\\\\1" _build_directory "${CMAKE_BINARY_DIR}")
    if (WIN32)
        # By name, since a walk through the libraries of Windows takes a minute. Names compare in lower case.
        get_filename_component(_compiler_directory "${CMAKE_CXX_COMPILER}" DIRECTORY)
        set(_dependency_tool "
            set(CMAKE_GET_RUNTIME_DEPENDENCIES_TOOL    dumpbin)
            set(CMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND \"${_compiler_directory}/dumpbin.exe\")
        ")
        string(REPLACE ";" "|" _library_expression "${_library_files}")
        string(REPLACE "." "[.]" _library_expression "${_library_expression}")
        set(_dependency_filter "PRE_INCLUDE_REGEXES \"^(${_library_expression})$\" PRE_EXCLUDE_REGEXES [==[.*]==]")
    else ()
        set(_dependency_tool "")
        set(_dependency_filter "POST_INCLUDE_REGEXES [==[^${_build_directory}/]==] POST_EXCLUDE_REGEXES [==[.*]==]")
    endif ()
    install(CODE "
        ${_dependency_tool}
        file(GET_RUNTIME_DEPENDENCIES
            EXECUTABLES                \"$<TARGET_FILE:${target}>\"
            RESOLVED_DEPENDENCIES_VAR   _needed
            UNRESOLVED_DEPENDENCIES_VAR _unresolved
            ${_dependency_filter}
        )
        set(_needed_names)
        if (WIN32) # a DLL that this machine has not installed is needed too
            list(APPEND _needed \${_unresolved})
            list(TRANSFORM _needed TOLOWER)
        endif ()
        foreach (_path IN LISTS _needed)
            file(REAL_PATH \"\${_path}\" _real_path)
            foreach (_file IN ITEMS \"\${_path}\" \"\${_real_path}\")
                get_filename_component(_name \"\${_file}\" NAME)
                list(APPEND _needed_names \"\${_name}\")
            endforeach ()
        endforeach ()
        foreach (_name IN ITEMS ${_library_files})
            list(FIND _needed_names \"\${_name}\" _index)
            if (_index EQUAL -1)
                file(REMOVE \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${_installed_directory}/\${_name}\")
            endif ()
        endforeach ()
    " COMPONENT ${target})

    # What the program reads
    set(_directory_permissions OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
    set(_exclusions "")
    foreach (_path IN LISTS _arg_EXCLUDE)
        if (NOT EXISTS "${PROJECT_SOURCE_DIR}/${_path}")
            message(FATAL_ERROR "erhe_install_program(${target}): there is no ${_path}")
        endif ()
        string(REGEX REPLACE "([][+.*()^$?|\\\\])" "\\\\\\1" _expression "${_path}")
        list(APPEND _exclusions REGEX "/${_expression}$" EXCLUDE)
    endforeach ()
    list(TRANSFORM _arg_CONFIG PREPEND "config/${target}/")
    foreach (_path IN LISTS _arg_CONFIG _arg_RESOURCES)
        if (IS_DIRECTORY "${PROJECT_SOURCE_DIR}/${_path}")
            install(DIRECTORY "${ERHE_PACKAGE_SOURCE_DIR}/${_path}/"
                DESTINATION           "${_resource_directory}/${_path}"
                COMPONENT             ${target}
                DIRECTORY_PERMISSIONS ${_directory_permissions}
                ${_exclusions}
            )
        elseif (EXISTS "${PROJECT_SOURCE_DIR}/${_path}")
            get_filename_component(_parent "${_path}" DIRECTORY)
            install(FILES "${ERHE_PACKAGE_SOURCE_DIR}/${_path}" DESTINATION "${_resource_directory}/${_parent}" COMPONENT ${target})
        else ()
            message(FATAL_ERROR "erhe_install_program(${target}): there is no ${_path}")
        endif ()
    endforeach ()

    # Texts. The repository has no manual.html, so an install without scripts/package.py goes without it.
    if (_arg_MANUAL)
        install(FILES "${ERHE_PACKAGE_SOURCE_DIR}/doc/${target}/manual.html" DESTINATION "${_resource_directory}/doc" COMPONENT ${target} OPTIONAL)
    endif ()
    # Beside the bundle on macOS, to be read before the program is opened
    install(FILES "${ERHE_PACKAGE_SOURCE_DIR}/src/${target}/README.txt" DESTINATION "." COMPONENT ${target})
    install(FILES "${ERHE_PACKAGE_SOURCE_DIR}/src/erhe/LICENSE"
        DESTINATION "${_resource_directory}" COMPONENT ${target} RENAME LICENSE.txt)

    # The marker of a package (doc/erhe/file.md "Program directories"), with what the program says of itself, and the
    # notices with the commit that is in it
    install(CODE "
        execute_process(
            COMMAND         \"$<TARGET_FILE:${target}>\" --version
            OUTPUT_VARIABLE _version_line
            RESULT_VARIABLE _result
        )
        if (NOT _result EQUAL 0)
            message(FATAL_ERROR \"${target} --version failed: \${_result}\")
        endif ()
        file(WRITE \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${_resource_directory}/erhe_package.txt\" \"\${_version_line}\")
        if (NOT _version_line MATCHES \"\\\\((.+)\\\\)\")
            message(FATAL_ERROR \"${target} --version names no commit: \${_version_line}\")
        endif ()
        set(_commit \"\${CMAKE_MATCH_1}\")
        file(READ \"${CMAKE_BINARY_DIR}/THIRD_PARTY_NOTICES_${target}.txt\" _notices)
        string(REPLACE \"@ERHE_COMMIT@\" \"\${_commit}\" _notices \"\${_notices}\")
        file(WRITE \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${_resource_directory}/THIRD_PARTY_NOTICES.txt\" \"\${_notices}\")
    " COMPONENT ${target})

    # The bundle. The signature comes last: it covers every file, and a strip or a new run path breaks an earlier one.
    if (APPLE)
        set(_icon_entry "")
        if (_arg_MAC_ICON)
            get_filename_component(_icon_name "${_arg_MAC_ICON}" NAME)
            set(_icon_entry "<key>CFBundleIconFile</key><string>${_icon_name}</string>")
            install(FILES "${ERHE_PACKAGE_SOURCE_DIR}/${_arg_MAC_ICON}" DESTINATION "${_resource_directory}" COMPONENT ${target})
        endif ()
        configure_file("${PROJECT_SOURCE_DIR}/cmake/Info.plist.in" "${CMAKE_BINARY_DIR}/Info_${target}.plist" @ONLY)
        install(FILES "${CMAKE_BINARY_DIR}/Info_${target}.plist"
            DESTINATION "${target}.app/Contents" COMPONENT ${target} RENAME Info.plist)
        install(CODE "
            set(_bundle \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${target}.app\")
            file(GLOB _libraries \"\${_bundle}/Contents/Frameworks/*.dylib\")
            foreach (_path IN LISTS _libraries ITEMS \"\${_bundle}\")
                if (NOT IS_SYMLINK \"\${_path}\")
                    execute_process(
                        COMMAND         codesign --force --sign - --timestamp=none \"\${_path}\"
                        ERROR_VARIABLE  _output
                        RESULT_VARIABLE _result
                    )
                    if (NOT _result EQUAL 0)
                        message(FATAL_ERROR \"codesign of \${_path} failed: \${_output}\")
                    endif ()
                endif ()
            endforeach ()
        " COMPONENT ${target})
    endif ()

    # The archive
    string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" _processor)
    if (_processor STREQUAL "amd64")
        set(_processor "x86_64")
    endif ()
    set(CPACK_PACKAGE_FILE_NAME "${target}-${PROJECT_VERSION}-${_platform}-${_processor}")
    set(CPACK_GENERATOR "ZIP")
    if (_platform STREQUAL "linux")
        set(CPACK_GENERATOR "TGZ")
    endif ()
    set(CPACK_COMPONENTS_ALL                         ${target})
    set(CPACK_ARCHIVE_COMPONENT_INSTALL              ON)
    set(CPACK_COMPONENTS_GROUPING                    ALL_COMPONENTS_IN_ONE) # so that the name has no component
    set(CPACK_COMPONENT_INCLUDE_TOPLEVEL_DIRECTORY   ON)
    set(CPACK_INSTALL_DEFAULT_DIRECTORY_PERMISSIONS  ${_directory_permissions})
    set(CPACK_STRIP_FILES                            ON)
    set(CPACK_PACKAGE_DIRECTORY                      "${CMAKE_BINARY_DIR}/cpack/${target}") # programs can be packed side by side
    set(CPACK_OUTPUT_CONFIG_FILE                     "${CMAKE_BINARY_DIR}/CPack_${target}.cmake")
    set(CPACK_SOURCE_OUTPUT_CONFIG_FILE              "${CMAKE_BINARY_DIR}/CPack_${target}_source.cmake")
    include(CPack)
endfunction ()
