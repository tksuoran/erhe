# ---- Add sources with source groups ----

#[==[
This function combines target_sources and source_group to conveniently add
sources to targets that are grouped.

The target argument is passed as is to target_sources.

The following arguments until FILES will be grouped into ${group_args}.
Please note that empty arguments that would go into ${group_args} cannot be
handled. You may use a slash to put things at root level instead.

Everything after the FILES argument will be processed one by one as follows:

source_group(${group_args} FILES "${arg}")
target_sources("${target}" PRIVATE "${arg}")

As you can see, only the FILES form of source_group is allowed, but this also
means that you cannot group sources with generator expressions in them.
]==]
function(erhe_target_sources_grouped target)
  if(ARGC LESS "4")
    message(FATAL_ERROR "Too few arguments (given: ${ARGC})")
  endif()

  math(EXPR limit "${ARGC} - 1")
  set(idx "${ARGC}")
  set(group_args "")
  set(seen_empty NO)

  foreach(i RANGE 1 "${limit}")
    set(arg "${ARGV${i}}")
    if(arg STREQUAL "FILES")
      math(EXPR idx "${i} + 1")
      break()
    elseif(arg STREQUAL "")
      if(NOT seen_empty)
        message(AUTHOR_WARNING "Empty argument found. This can't be handled.")
        set(seen_empty YES)
      endif()
      continue()
    endif()
    string(REPLACE ";" "\\;" arg "${arg}")
    list(APPEND group_args "${arg}")
  endforeach()

  if(idx EQUAL ARGC)
    message(FATAL_ERROR "Incorrect arguments")
  endif()

  # If TREE is specified, resolve relative file paths against the tree root
  # so that both source_group and target_sources use the same base directory.
  set(_tree_path "")
  list(FIND group_args "TREE" _tree_idx)
  if(NOT _tree_idx EQUAL -1)
    math(EXPR _tree_val_idx "${_tree_idx} + 1")
    list(GET group_args ${_tree_val_idx} _tree_path)
  endif()

  foreach(i RANGE "${idx}" "${limit}")
    set(_file "${ARGV${i}}")
    if(_tree_path AND NOT IS_ABSOLUTE "${_file}")
      set(_file "${_tree_path}/${_file}")
    endif()
    #message("source_group(${group_args} FILES \"${_file}\")")
    source_group(${group_args} FILES "${_file}")
    target_sources("${target}" PRIVATE "${_file}")
  endforeach()
endfunction()

# ---- Download a file with a pinned content hash ----

#[==[
Downloads URI to FILE, unless FILE already exists with the expected SHA256.

The download goes to a temporary file that is only renamed into place once the
content hash matches, so a failed or truncated transfer never leaves a file
behind that would make a later configure skip the download.

Note that file(DOWNLOAD) reports success for HTTP error responses - the body of
an error page is transferred just fine - so the hash is the actual guard here.

DESCRIPTION is used in the progress and error messages.
]==]
function(erhe_download_pinned_file)
  cmake_parse_arguments(PARSE_ARGV 0 _arg "" "URI;FILE;SHA256;DESCRIPTION" "")
  foreach(_required URI FILE SHA256 DESCRIPTION)
    if(NOT _arg_${_required})
      message(FATAL_ERROR "erhe_download_pinned_file: missing ${_required} argument")
    endif()
  endforeach()

  if(EXISTS "${_arg_FILE}")
    file(SHA256 "${_arg_FILE}" _existing_hash)
    if(_existing_hash STREQUAL _arg_SHA256)
      return()
    endif()
    message(STATUS "${_arg_DESCRIPTION} does not match the pinned hash, downloading it again")
  endif()

  message(STATUS "Downloading ${_arg_DESCRIPTION}...")
  set(_temporary_file "${_arg_FILE}.download")
  file(REMOVE "${_temporary_file}")
  file(DOWNLOAD "${_arg_URI}" "${_temporary_file}" STATUS _status SHOW_PROGRESS)
  list(GET _status 0 _status_code)
  list(GET _status 1 _status_string)
  if(NOT _status_code EQUAL 0)
    file(REMOVE "${_temporary_file}")
    message(FATAL_ERROR "Failed to download ${_arg_DESCRIPTION} from ${_arg_URI} : ${_status_string}")
  endif()

  file(SHA256 "${_temporary_file}" _downloaded_hash)
  if(NOT _downloaded_hash STREQUAL _arg_SHA256)
    file(REMOVE "${_temporary_file}")
    message(
      FATAL_ERROR
      "Downloaded ${_arg_DESCRIPTION} from ${_arg_URI} does not match the pinned hash.\n"
      "  Expected SHA256 : ${_arg_SHA256}\n"
      "  Actual SHA256   : ${_downloaded_hash}\n"
      "The server most likely answered with an error page instead of the file."
    )
  endif()

  file(RENAME "${_temporary_file}" "${_arg_FILE}")
endfunction()

# ---- Register a gtest binary that needs no graphics Device ----

#[==[
erhe_add_test(<target> [SHARDS <count>])

Registers the gtest executable <target> with ctest: one ctest test for the
whole binary, or <count> tests "<target>.shard_<index>" that split its cases
(doc/testing.md "Suites"). -DERHE_TESTS_PER_CASE=ON registers every case as
its own ctest test instead.
]==]
function(erhe_add_test target)
  cmake_parse_arguments(PARSE_ARGV 1 _arg "" "SHARDS" "")
  if (ERHE_TESTS_PER_CASE STREQUAL "ON")
    include(GoogleTest)
    erhe_test_discovery_lock(LOCK)
    gtest_discover_tests(${target})
    erhe_test_discovery_lock(RELEASE)
    return()
  endif ()
  if (NOT _arg_SHARDS)
    erhe_add_whole_gtest(${target} ${target})
    set_tests_properties(${target} PROPERTIES TIMEOUT 600)
    return()
  endif ()
  math(EXPR _last "${_arg_SHARDS} - 1")
  foreach (_index RANGE ${_last})
    set(_name "${target}.shard_${_index}")
    erhe_add_whole_gtest(${_name} ${target})
    set_tests_properties(${_name} PROPERTIES
      TIMEOUT     600
      ENVIRONMENT "GTEST_TOTAL_SHARDS=${_arg_SHARDS};GTEST_SHARD_INDEX=${_index}"
    )
  endforeach ()
endfunction()

# The results file is named after the ctest test: scripts/ci_run_tests.py
# finds the cases of a test by that name.
function(erhe_add_whole_gtest name target)
  # ctest raises the stack limit; a test gets the one of a program started from a shell. Sanitizers need more.
  set(_launcher "")
  if (UNIX AND NOT ERHE_USE_ASAN AND NOT ERHE_USE_UBSAN AND NOT ERHE_USE_TSAN)
    set(_launcher sh -c "ulimit -S -s 8192 && exec \"$0\" \"$@\"")
  endif ()
  add_test(
    NAME    ${name}
    COMMAND ${_launcher} $<TARGET_FILE:${target}> "--gtest_output=xml:${CMAKE_BINARY_DIR}/test_case_results/${name}.xml"
  )
endfunction()

# ---- Windows application manifest of a program ----

# The UTF-8 code page, on which every path relies (doc/erhe/file.md "Paths on
# Windows"). CMake merges a .manifest source with the one the linker makes.
function(erhe_target_windows_manifest target)
  if (WIN32)
    target_sources(${target} PRIVATE "${PROJECT_SOURCE_DIR}/cmake/windows_executable.manifest")
  endif ()
endfunction()

# ---- Register a test binary that brings up a graphics Device ----

#[==[
erhe_add_gpu_test(<target> [VARIANT <name> ENVIRONMENT <variable>=<value> ...])

Registers the gtest executable <target> with ctest under the label "gpu"
(doc/testing.md "Labels" and "Running").

By default the whole binary is ONE ctest test: every case runs in one
process against one Device, which the shared fixture (Gpu_test,
src/erhe/graphics/test/gpu_test_fixture.hpp) isolates case by case. Each
process pays the window and Device bring-up, so this is the fast mode.

With -DERHE_GPU_TESTS_PER_PROCESS=ON each case is discovered as its own ctest
test (one process per case): slower, but a crash or abort in one case cannot
take the following cases with it. Discovery runs when ctest runs (PRE_TEST,
doc/testing.md "Discovery"), never at build time, since the binary creates a
graphics instance.

The GPU tests and the tests that drive an editor share the lock "gpu_device",
one at a time beside the deviceless tests, and the GPU tests come after the
test editors have exited: an idle editor renders frames and slows them down.

VARIANT registers the same executable once more, as <target>.<name>, with
these environment variables.
]==]
function(erhe_add_gpu_test target)
  cmake_parse_arguments(PARSE_ARGV 1 _arg "" "VARIANT" "ENVIRONMENT")
  set(_name ${target})
  if (_arg_VARIANT)
    set(_name "${target}.${_arg_VARIANT}")
  endif ()
  # Ignored by ctest where the run has no such test.
  set(_editor_stops mcp_server_tests_fixture_mcp_editor_stop mcp_server_tests_fixture_mcp_editor_auth_stop)
  if (ERHE_GPU_TESTS_PER_PROCESS STREQUAL "ON")
    include(GoogleTest)
    set(_variant_names "")
    set(_variant_environment "")
    if (_arg_VARIANT)
      set(_variant_names TEST_SUFFIX ".${_arg_VARIANT}" TEST_LIST "${_name}_tests")
      list(JOIN _arg_ENVIRONMENT "\\;" _environment) # one value for the generated script
      set(_variant_environment ENVIRONMENT "${_environment}")
    endif ()
    erhe_test_discovery_lock(LOCK)
    gtest_discover_tests(${target}
      ${_variant_names}
      DISCOVERY_MODE PRE_TEST
      PROPERTIES LABELS "gpu" RESOURCE_LOCK "gpu_device" ${_variant_environment}
    )
    erhe_test_discovery_lock(RELEASE)
  else ()
    erhe_add_whole_gtest(${_name} ${target})
    # erhe_graphics_gpu_tests takes about 7 s on Metal and 20 s on MoltenVK
    # in a Debug build; the bound leaves room for a slow software Vulkan.
    set_tests_properties(${_name} PROPERTIES
      LABELS "gpu" RESOURCE_LOCK "gpu_device" TIMEOUT 900 DEPENDS "${_editor_stops}" ENVIRONMENT "${_arg_ENVIRONMENT}"
    )
  endif ()
endfunction()

#[==[
Two ctest runs that start together must not write the discovered test list of
a directory at the same time (doc/testing.md "Discovery"). Call
with LOCK before the first gtest_discover_tests() of a directory and with
RELEASE after the last one.
]==]
function(erhe_test_discovery_lock step)
  set(_script "${CMAKE_CURRENT_BINARY_DIR}/erhe_test_discovery_${step}.cmake")
  if (step STREQUAL "LOCK")
    set(_arguments "TIMEOUT 300")
  elseif (step STREQUAL "RELEASE")
    set(_arguments "RELEASE")
  else ()
    message(FATAL_ERROR "erhe_test_discovery_lock: step is LOCK or RELEASE, not '${step}'")
  endif ()
  file(WRITE "${_script}" "file(LOCK \"${CMAKE_CURRENT_BINARY_DIR}/erhe_test_discovery.lock\" ${_arguments})\n")
  set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "${_script}")
endfunction()
