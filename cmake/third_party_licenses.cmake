# Collects what the configured build contains and has scripts/third_party_licenses.py check it
# against cmake/third_party_licenses.json (doc/cmake_conventions.md "Third-party licences").

# Names of every target in the link closure of "root", aliases both as written and resolved
function(_erhe_link_closure root out_variable)
    set(_queue ${root})
    set(_seen ${root})
    while (_queue)
        list(POP_FRONT _queue _current)
        foreach (_property LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
            get_target_property(_items ${_current} ${_property})
            if (NOT _items)
                continue()
            endif ()
            string(REGEX MATCHALL "[A-Za-z0-9_.+-]+(::[A-Za-z0-9_.+-]+)*" _tokens "${_items}")
            foreach (_token IN LISTS _tokens)
                if (NOT TARGET ${_token})
                    continue()
                endif ()
                get_target_property(_aliased ${_token} ALIASED_TARGET)
                if (_aliased)
                    list(APPEND _seen ${_token})
                    set(_token ${_aliased})
                endif ()
                if (NOT _token IN_LIST _seen)
                    list(APPEND _seen ${_token})
                    list(APPEND _queue ${_token})
                endif ()
            endforeach ()
        endforeach ()
    endwhile ()
    list(REMOVE_DUPLICATES _seen)
    set(${out_variable} "${_seen}" PARENT_SCOPE)
endfunction ()

function(_erhe_subdirectories directory out_variable)
    set(_result)
    get_property(_children DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach (_child IN LISTS _children)
        _erhe_subdirectories("${_child}" _grandchildren)
        list(APPEND _result "${_child}" ${_grandchildren})
    endforeach ()
    set(${out_variable} "${_result}" PARENT_SCOPE)
endfunction ()

# Call after every target is defined
function(erhe_third_party_licenses)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)

    set(_script "${PROJECT_SOURCE_DIR}/scripts/third_party_licenses.py")
    set(_table  "${PROJECT_SOURCE_DIR}/cmake/third_party_licenses.json")

    # One "key<TAB>values" line each; CMake can not write JSON escapes by itself
    set(_context "")
    foreach (_program editor power_deluxe bfxr)
        if (TARGET ${_program})
            _erhe_link_closure(${_program} _closure)
            string(APPEND _context "program\t${_program}\t${_closure}\n")
        endif ()
    endforeach ()

    foreach (_package IN LISTS CPM_PACKAGES)
        string(APPEND _context "package\t${_package}\t${CPM_PACKAGE_${_package}_SOURCE_DIR}\n")
    endforeach ()

    file(GLOB _fetched LIST_DIRECTORIES true "${CMAKE_BINARY_DIR}/_deps/*-src")
    foreach (_directory IN LISTS _fetched)
        get_filename_component(_name "${_directory}" NAME)
        string(REGEX REPLACE "-src$" "" _name "${_name}")
        string(APPEND _context "fetched\t${_name}\t${_directory}\n")
    endforeach ()

    string(APPEND _context "vcpkg\t${CMAKE_BINARY_DIR}/vcpkg_installed\n")

    _erhe_subdirectories("${PROJECT_SOURCE_DIR}" _directories)
    foreach (_directory IN LISTS _directories)
        file(RELATIVE_PATH _relative "${PROJECT_SOURCE_DIR}" "${_directory}")
        if (_relative MATCHES "^src/")
            string(APPEND _context "directory\t${_relative}\n")
        endif ()
    endforeach ()

    set(_context_file "${CMAKE_BINARY_DIR}/licenses/context.txt")
    file(WRITE "${_context_file}" "${_context}")

    execute_process(
        COMMAND ${Python3_EXECUTABLE} "${_script}"
            --configure "${_context_file}"
            --output "${CMAKE_BINARY_DIR}"
        RESULT_VARIABLE _result
    )
    if (NOT _result EQUAL 0)
        message(FATAL_ERROR "Third-party licences: see the messages above (doc/cmake_conventions.md \"Third-party licences\").")
    endif ()

    set_property(DIRECTORY "${PROJECT_SOURCE_DIR}" APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_script}" "${_table}")

    # The programs that show their licences (erhe_licenses/licenses.hpp)
    foreach (_program editor power_deluxe)
        if (TARGET ${_program})
            target_sources(${_program} PRIVATE "${CMAKE_BINARY_DIR}/licenses/${_program}_licenses.cpp")
        endif ()
    endforeach ()
endfunction ()
