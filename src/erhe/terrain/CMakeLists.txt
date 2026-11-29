set(_target "erhe_terrain")
add_library(${_target})
add_library(erhe::terrain ALIAS ${_target})

erhe_target_sources_grouped(
    ${_target} TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    erhe_terrain/area_transport.cpp
    erhe_terrain/area_transport.hpp
    erhe_terrain/cosine_transform.cpp
    erhe_terrain/cosine_transform.hpp
    erhe_terrain/height_grid.cpp
    erhe_terrain/height_grid.hpp
    erhe_terrain/isotropic_map.cpp
    erhe_terrain/isotropic_map.hpp
    erhe_terrain/region_bytes.cpp
    erhe_terrain/region_bytes.hpp
    erhe_terrain/sample_rectangle.hpp
    erhe_terrain/terrain_brush.cpp
    erhe_terrain/terrain_brush.hpp
    erhe_terrain/terrain_color.cpp
    erhe_terrain/terrain_color.hpp
    erhe_terrain/terrain_chunk.cpp
    erhe_terrain/terrain_chunk.hpp
    erhe_terrain/terrain_curvature.cpp
    erhe_terrain/terrain_curvature.hpp
    erhe_terrain/terrain_data.cpp
    erhe_terrain/terrain_density.cpp
    erhe_terrain/terrain_density.hpp
    erhe_terrain/terrain_data.hpp
    erhe_terrain/terrain_fill.cpp
    erhe_terrain/terrain_fill.hpp
    erhe_terrain/terrain_log.cpp
    erhe_terrain/terrain_log.hpp
    erhe_terrain/terrain_raycast.cpp
    erhe_terrain/terrain_raycast.hpp
    erhe_terrain/terrain_resample.cpp
    erhe_terrain/terrain_resample.hpp
    erhe_terrain/terrain_surface.cpp
    erhe_terrain/terrain_surface.hpp
    erhe_terrain/terrain_texture_map.cpp
    erhe_terrain/terrain_texture_map.hpp
    erhe_terrain/terrain_walkability.cpp
    erhe_terrain/terrain_walkability.hpp
)

target_include_directories(${_target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(
    ${_target}
    PUBLIC
        glm::glm-header-only
        erhe::hash
        erhe::log
    PRIVATE
        erhe::verify
)

erhe_target_settings(${_target} "erhe")

if (${ERHE_BUILD_TESTS} STREQUAL "ON")
    add_subdirectory(test)
endif ()
