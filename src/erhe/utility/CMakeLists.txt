set(_target "erhe_utility")
add_library(${_target})
add_library(erhe::utility ALIAS ${_target})

erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    erhe_utility/align.cpp
    erhe_utility/align.hpp
    erhe_utility/bit_helpers.cpp
    erhe_utility/bit_helpers.hpp
    erhe_utility/debug_label.cpp
    erhe_utility/debug_label.hpp
    erhe_utility/env.cpp
    erhe_utility/env.hpp
    erhe_utility/memory_budget.cpp
    erhe_utility/memory_budget.hpp
    erhe_utility/pimpl_ptr.cpp
    erhe_utility/pimpl_ptr.hpp
    erhe_utility/seeded_random.cpp
    erhe_utility/seeded_random.hpp
    erhe_utility/thread_roles.cpp
    erhe_utility/thread_roles.hpp
)

target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(${_target} PUBLIC erhe::verify)

erhe_target_settings(${_target} "erhe")

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_subdirectory(test)
endif ()
