set(_target "erhe_raytrace")
add_library(${_target})
add_library(erhe::raytrace ALIAS ${_target})
if (${ERHE_RAYTRACE_LIBRARY} STREQUAL "embree")
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_raytrace/embree/embree_device.cpp
        erhe_raytrace/embree/embree_device.hpp
        erhe_raytrace/embree/embree_geometry.cpp
        erhe_raytrace/embree/embree_geometry.hpp
        erhe_raytrace/embree/embree_instance.cpp
        erhe_raytrace/embree/embree_instance.hpp
        erhe_raytrace/embree/embree_scene.cpp
        erhe_raytrace/embree/embree_scene.hpp
    )
    set(impl_link_libraries embree)
endif ()
if (${ERHE_RAYTRACE_LIBRARY} STREQUAL "tinybvh")
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_raytrace/tinybvh/tinybvh_geometry.cpp
        erhe_raytrace/tinybvh/tinybvh_geometry.hpp
        erhe_raytrace/tinybvh/tinybvh_instance.cpp
        erhe_raytrace/tinybvh/tinybvh_instance.hpp
        erhe_raytrace/tinybvh/tinybvh_scene.cpp
        erhe_raytrace/tinybvh/tinybvh_scene.hpp
        erhe_raytrace/tinybvh/tinybvh_traversal.hpp
    )
    set(impl_link_libraries tinybvh)
    target_compile_definitions(${_target} PRIVATE ERHE_TINYBVH_LIBRARY_TAG="${ERHE_TINYBVH_GIT_TAG}")
endif ()
if (${ERHE_RAYTRACE_LIBRARY} STREQUAL "bvh")
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_raytrace/bvh/bvh_buffer.cpp
        erhe_raytrace/bvh/bvh_buffer.hpp
        erhe_raytrace/bvh/bvh_geometry.cpp
        erhe_raytrace/bvh/bvh_geometry.hpp
        erhe_raytrace/bvh/bvh_instance.cpp
        erhe_raytrace/bvh/bvh_instance.hpp
        erhe_raytrace/bvh/bvh_scene.cpp
        erhe_raytrace/bvh/bvh_scene.hpp
    )
    set(impl_link_libraries bvh)
    target_compile_definitions(${_target} PRIVATE ERHE_BVH_LIBRARY_TAG="${ERHE_BVH_GIT_TAG}")
    # GCC -O3 reports a -Wstringop-overflow false positive from std::vector
    # insert inlined through bvh::v2::MiniTreeBuilder::Bin::merge (the bvh
    # headers are already a system include; the diagnostic is attributed to
    # libstdc++'s own header, so SYSTEM does not silence it).
    set_source_files_properties(
        erhe_raytrace/bvh/bvh_geometry.cpp
        PROPERTIES COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:GNU>:-Wno-stringop-overflow>"
    )
    # After the set_source_files_properties() above, which replaces the options of bvh_geometry.cpp.
    erhe_optimize_sources_in_debug(
        erhe_raytrace/bvh/bvh_buffer.cpp
        erhe_raytrace/bvh/bvh_geometry.cpp
        erhe_raytrace/bvh/bvh_instance.cpp
        erhe_raytrace/bvh/bvh_scene.cpp
    )
endif ()
if (${ERHE_RAYTRACE_LIBRARY} STREQUAL "none")
    erhe_target_sources_grouped(
        ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        erhe_raytrace/null/null_buffer.cpp
        erhe_raytrace/null/null_buffer.hpp
        erhe_raytrace/null/null_geometry.cpp
        erhe_raytrace/null/null_geometry.hpp
        erhe_raytrace/null/null_instance.cpp
        erhe_raytrace/null/null_instance.hpp
        erhe_raytrace/null/null_scene.cpp
        erhe_raytrace/null/null_scene.hpp
    )
endif ()
erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    erhe_raytrace/igeometry.hpp
    erhe_raytrace/iinstance.hpp
    erhe_raytrace/iscene.hpp
    erhe_raytrace/normal_transform.hpp
    erhe_raytrace/prebuilt_bvh.cpp
    erhe_raytrace/prebuilt_bvh.hpp
    erhe_raytrace/ray.cpp
    erhe_raytrace/ray.hpp
    erhe_raytrace/raytrace_executor.cpp
    erhe_raytrace/raytrace_executor.hpp
    erhe_raytrace/raytrace_log.cpp
    erhe_raytrace/raytrace_log.hpp
)

target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(${_target}
    PUBLIC
        erhe::buffer
        erhe::dataformat
        erhe::file
        erhe::hash
        erhe::geometry
        erhe::math
        erhe::profile
        erhe::verify
    PRIVATE
        ${impl_link_libraries}
        erhe::log
        erhe::time
        fmt::fmt
        glm::glm
)

if (DEFINED ERHE_RAYTRACE_TARGET)
    target_link_libraries(${_target} PUBLIC ${ERHE_RAYTRACE_TARGET})
endif ()

erhe_target_settings(${_target} "erhe")

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_subdirectory(test)
endif ()
