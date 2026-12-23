set(_target "erhe_licenses")
add_library(${_target} INTERFACE)
add_library(erhe::licenses ALIAS ${_target})
target_include_directories(${_target} INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
