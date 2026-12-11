#pragma once

#include <memory>
#include <string>
#include <vector>

namespace erhe::geometry { class Geometry; }

namespace editor {

class Kit_parameter_values;

// Which tangents kit geometry gets (doc/editor/level_tools.md "Kit brushes").
enum class Kit_tangents : unsigned int
{
    final   = 0, // MikkTSpace
    preview = 1, // erhe::geometry::Tangent_method::accumulated, for the steps of a drag
    none    = 2  // a collision shape's geometry
};

// Sets the tangents for its lifetime and gives the previous value back at its end.
class Kit_tangents_scope
{
public:
    Kit_tangents_scope(Kit_tangents& target, const Kit_tangents tangents)
        : m_target  {target}
        , m_previous{target}
    {
        target = tangents;
    }
    ~Kit_tangents_scope() noexcept
    {
        m_target = m_previous;
    }
    Kit_tangents_scope(const Kit_tangents_scope&)            = delete;
    Kit_tangents_scope& operator=(const Kit_tangents_scope&) = delete;

private:
    Kit_tangents& m_target;
    Kit_tangents  m_previous;
};

// The whole mesh of the values, every slot. Any thread: the generators read only the values and the library.
[[nodiscard]] auto make_kit_geometry(const Kit_parameter_values& values, Kit_tangents tangents = Kit_tangents::final) -> std::shared_ptr<erhe::geometry::Geometry>;
// One geometry per material slot of the shape (D2.1); returns the problem, empty when every slot has facets. Any thread.
[[nodiscard]] auto make_kit_part_geometries(
    const Kit_parameter_values&                             values,
    std::vector<std::shared_ptr<erhe::geometry::Geometry>>& out_parts,
    Kit_tangents                                            tangents = Kit_tangents::final
) -> std::string;
// Smooth shapes keep their base rims hard: an edge sharper than this is a crease.
constexpr float c_kit_smooth_crease_angle_degrees = 80.0f;

// The crease angle the values' pieces shade with: c_kit_smooth_crease_angle_degrees for Kit_normal_style::smooth, else
// the shape's hard_edge_angle_degrees.
[[nodiscard]] auto get_kit_crease_degrees(const Kit_parameter_values& values) -> float;

// Corner normals averaged over the facets around each vertex within the crease angle of the corner's facet.
void set_crease_corner_normals(erhe::geometry::Geometry& geometry, float crease_angle_degrees);

// Corner tangents from texture coordinate 0, at right angles to the corner normals: runs after they are final.
void set_kit_tangents(erhe::geometry::Geometry& geometry, Kit_tangents tangents);

} // namespace editor
