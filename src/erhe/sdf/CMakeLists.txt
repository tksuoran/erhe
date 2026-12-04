set(_target "erhe_sdf")
add_library(${_target})
add_library(erhe::sdf ALIAS ${_target})

erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    erhe_sdf/sdf_descriptor.cpp
    erhe_sdf/sdf_descriptor.hpp
    erhe_sdf/sdf_exemplars.cpp
    erhe_sdf/sdf_from_curve.cpp
    erhe_sdf/sdf_function.cpp
    erhe_sdf/sdf_function.hpp
    erhe_sdf/sdf_glsl_emitter.cpp
    erhe_sdf/sdf_glsl_emitter.hpp
    erhe_sdf/sdf_hash.hpp
    erhe_sdf/sdf_operations.cpp
    erhe_sdf/sdf_primitives.cpp
    erhe_sdf/sdf_profiles.cpp
    erhe_sdf/sdf_registration.hpp
    erhe_sdf/sdf_repeat.cpp
)

target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(${_target}
    PUBLIC
        erhe::math
        glm::glm-header-only
    PRIVATE
        erhe::verify
)

erhe_target_settings(${_target} "erhe")

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_subdirectory(test)
endif ()
