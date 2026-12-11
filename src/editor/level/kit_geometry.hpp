#pragma once

#include <memory>
#include <string>
#include <vector>

namespace erhe::geometry { class Geometry; }

namespace editor {

class Kit_parameter_values;

// The whole mesh of the values, every slot. Any thread: the generators read only the values and the library.
[[nodiscard]] auto make_kit_geometry(const Kit_parameter_values& values) -> std::shared_ptr<erhe::geometry::Geometry>;
// One geometry per material slot of the shape (D2.1); returns the problem, empty when every slot has facets. Any thread.
[[nodiscard]] auto make_kit_part_geometries(
    const Kit_parameter_values&                             values,
    std::vector<std::shared_ptr<erhe::geometry::Geometry>>& out_parts
) -> std::string;
// Smooth shapes keep their base rims hard: an edge sharper than this is a crease.
constexpr float c_kit_smooth_crease_angle_degrees = 80.0f;

// Corner normals averaged over the facets around each vertex within the crease angle of the corner's facet.
void set_crease_corner_normals(erhe::geometry::Geometry& geometry, float crease_angle_degrees);

} // namespace editor
