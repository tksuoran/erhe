#include "erhe_geometry/operation/deform_simple.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geogram_input.hpp"
#include "erhe_geometry/region_2d.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>

namespace erhe::geometry::operation {

namespace {

// The range and the axes of one deformation. Local coordinates: (along, first, second).
class Deform
{
public:
    Deform(const Deform_options& options, const double low, const double high)
        : m_options{options}
        , m_low    {low}
        , m_high   {high}
    {
        const int axis = static_cast<int>(options.axis);
        m_index[0] = axis;
        if (options.mode == Deform_mode::bend) {
            m_index[1] = static_cast<int>(options.toward);
            m_index[2] = 3 - axis - m_index[1];
            // The third axis completes a right handed frame.
            m_sign = (m_index[1] == ((axis + 1) % 3)) ? 1.0 : -1.0;
        } else if (options.mode == Deform_mode::twist) {
            m_index[1] = (axis + 1) % 3;
            m_index[2] = (axis + 2) % 3;
        } else {
            m_index[1] = (axis == 0) ? 1 : 0;
            m_index[2] = (axis == 2) ? 1 : 2;
        }
        m_curvature = (options.mode == Deform_mode::bend) ? ((options.angle / 360.0) * glm::two_pi<double>() / (high - low)) : 0.0;
    }

    [[nodiscard]] auto to_local(const glm::dvec3& p) const -> glm::dvec3
    {
        return glm::dvec3{p[m_index[0]], p[m_index[1]] - m_options.center[m_index[1]], m_sign * (p[m_index[2]] - m_options.center[m_index[2]])};
    }

    [[nodiscard]] auto to_world(const glm::dvec3& local) const -> glm::dvec3
    {
        glm::dvec3 p{0.0};
        p[m_index[0]] = local.x;
        p[m_index[1]] = local.y + m_options.center[m_index[1]];
        p[m_index[2]] = (m_sign * local.z) + m_options.center[m_index[2]];
        return p;
    }

    // Where a point goes, and the derivative there as seen from inside or outside the range.
    class Moved
    {
    public:
        glm::dvec3 position{0.0};
        glm::dmat3 derivative{1.0};
        bool       is_folded {false};
    };

    [[nodiscard]] auto move(const glm::dvec3& local, const bool is_inside) const -> Moved
    {
        const double at     = std::clamp(local.x, m_low, m_high);
        const double share  = (at - m_low) / (m_high - m_low);
        const double beyond = local.x - at;
        Moved out;
        switch (m_options.mode) {
            case Deform_mode::twist: {
                const glm::dvec2 turn = region_direction((m_options.angle * share) / 360.0);
                const double     rate = is_inside ? ((m_options.angle / 360.0) * glm::two_pi<double>() / (m_high - m_low)) : 0.0;
                const double     u    = (turn.x * local.y) - (turn.y * local.z);
                const double     v    = (turn.y * local.y) + (turn.x * local.z);
                out.position   = glm::dvec3{local.x, u, v};
                out.derivative = glm::dmat3{
                    glm::dvec3{1.0, -rate * v, rate * u},
                    glm::dvec3{0.0, turn.x, turn.y},
                    glm::dvec3{0.0, -turn.y, turn.x}
                };
                break;
            }
            case Deform_mode::taper: {
                const glm::dvec2 scale = glm::dvec2{1.0} + ((m_options.end_scale - glm::dvec2{1.0}) * share);
                const glm::dvec2 rate  = is_inside ? ((m_options.end_scale - glm::dvec2{1.0}) / (m_high - m_low)) : glm::dvec2{0.0};
                out.position   = glm::dvec3{local.x, local.y * scale.x, local.z * scale.y};
                out.derivative = glm::dmat3{
                    glm::dvec3{1.0, rate.x * local.y, rate.y * local.z},
                    glm::dvec3{0.0, scale.x, 0.0},
                    glm::dvec3{0.0, 0.0, scale.y}
                };
                break;
            }
            default: {
                // The line along the axis at the center bends into an arc of the length of the range.
                const glm::dvec2 turn   = region_direction((m_options.angle * share) / 360.0);
                const double     radius = 1.0 / m_curvature;
                const double     c      = turn.x;
                const double     s      = turn.y;
                const double     arm    = radius - local.y;
                out.position = glm::dvec3{m_low + (arm * s) + (beyond * c), radius - (arm * c) + (beyond * s), local.z};
                const double stretch = is_inside ? (1.0 - (m_curvature * local.y)) : 1.0;
                out.derivative = glm::dmat3{
                    glm::dvec3{stretch * c, stretch * s, 0.0},
                    glm::dvec3{-s, c, 0.0},
                    glm::dvec3{0.0, 0.0, 1.0}
                };
                out.is_folded = (1.0 - (m_curvature * local.y)) < 0.0;
                break;
            }
        }
        return out;
    }

    // The normal of the surface turns by the cofactor matrix of the derivative.
    [[nodiscard]] auto turn_normal(const Moved& moved, const glm::dvec3& world_normal) const -> glm::dvec3
    {
        const glm::dvec3 n{world_normal[m_index[0]], world_normal[m_index[1]], m_sign * world_normal[m_index[2]]};
        const glm::dmat3& j = moved.derivative;
        const glm::dvec3 turned = (n.x * glm::cross(j[1], j[2])) + (n.y * glm::cross(j[2], j[0])) + (n.z * glm::cross(j[0], j[1]));
        const double     length = glm::length(turned);
        if (!(length > 0.0)) {
            return glm::dvec3{0.0};
        }
        glm::dvec3 out{0.0};
        out[m_index[0]] = turned.x / length;
        out[m_index[1]] = turned.y / length;
        out[m_index[2]] = m_sign * turned.z / length;
        return out;
    }

private:
    const Deform_options& m_options;
    double                m_low      {0.0};
    double                m_high     {1.0};
    double                m_sign     {1.0}; // of the third local axis
    double                m_curvature{0.0};
    int                   m_index[3] {0, 1, 2};
};

[[nodiscard]] auto check_input(const Geometry& source, const Deform_options& options) -> std::string
{
    if (!std::isfinite(options.angle)) {
        return "The angle is not finite";
    }
    if (!std::isfinite(options.center.x) || !std::isfinite(options.center.y) || !std::isfinite(options.center.z)) {
        return "The center is not finite";
    }
    if ((options.mode == Deform_mode::taper) && (!(options.end_scale.x > 0.0) || !(options.end_scale.y > 0.0) || !std::isfinite(options.end_scale.x) || !std::isfinite(options.end_scale.y))) {
        return "The scale at the end takes more than 0";
    }
    if ((options.mode == Deform_mode::bend) && (options.toward == options.axis)) {
        return "A bend takes a direction that is not its axis";
    }
    if ((options.cuts < 0) || (options.cuts > c_max_deform_cuts)) {
        return fmt::format("The cuts are {}; they take 0 to {}", options.cuts, c_max_deform_cuts);
    }
    if (options.limits.has_value() && !(std::isfinite(options.limits->first) && std::isfinite(options.limits->second) && (options.limits->first < options.limits->second))) {
        return fmt::format("The limits are {} to {}; the low one takes less than the high one", options.limits->first, options.limits->second);
    }
    if (find_non_finite_vertex(source.get_mesh()) != GEO::NO_INDEX) {
        return "The mesh has a point that is not finite";
    }
    return {};
}

[[nodiscard]] auto to_float(const glm::dvec3& v) -> GEO::vec3f
{
    return GEO::vec3f{static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}

} // anonymous namespace

auto is_identity(const Deform_options& options) -> bool
{
    return (options.mode == Deform_mode::taper) ? (options.end_scale == glm::dvec2{1.0, 1.0}) : (options.angle == 0.0);
}

void deform_simple(const Geometry& source, Geometry& destination, const Deform_options& options, Deform_result* const result)
{
    Deform_result report;
    report.refusal = check_input(source, options);

    const GEO::Mesh& source_mesh = source.get_mesh();
    double low  = 0.0;
    double high = 0.0;
    if (report.refusal.empty()) {
        if (options.limits.has_value()) {
            low  = options.limits->first;
            high = options.limits->second;
        } else {
            const int axis = static_cast<int>(options.axis);
            for (const GEO::index_t vertex : source_mesh.vertices) {
                const double height = get_pointf(source_mesh.vertices, vertex)[axis];
                low  = (vertex == 0) ? height : std::min(low,  height);
                high = (vertex == 0) ? height : std::max(high, height);
            }
            if (!(high > low) && !is_identity(options)) {
                report.refusal = "The mesh has no length along the axis";
            }
        }
    }
    if (!report.refusal.empty() || is_identity(options)) {
        if (report.refusal.empty()) {
            destination.copy_with_transform(source, GEO::create_scaling_matrix(1.0f));
            for (const GEO::index_t facet : source_mesh.facets) {
                report.source_facets.push_back(facet);
            }
        }
        if (result != nullptr) {
            *result = std::move(report);
        }
        return;
    }

    if (options.cuts > 0) {
        std::vector<double> positions;
        positions.reserve(static_cast<std::size_t>(options.cuts) + 2);
        for (int i = 0; i <= (options.cuts + 1); ++i) {
            positions.push_back(low + ((high - low) * (static_cast<double>(i) / static_cast<double>(options.cuts + 1))));
        }
        Slice_result slices;
        slice(source, destination, options.axis, positions, &slices);
        report.source_facets = std::move(slices.source_facets);
    } else {
        destination.copy_with_transform(source, GEO::create_scaling_matrix(1.0f));
        for (const GEO::index_t facet : source_mesh.facets) {
            report.source_facets.push_back(facet);
        }
    }

    const Deform     deform{options, low, high};
    GEO::Mesh&       mesh       = destination.get_mesh();
    Mesh_attributes& attributes = destination.get_attributes();

    // Normals first: they are found from where the points are now. A facet is inside the range or beyond it.
    for (const GEO::index_t facet : mesh.facets) {
        double middle = 0.0;
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            middle += get_pointf(mesh.vertices, mesh.facet_corners.vertex(corner))[static_cast<int>(options.axis)];
        }
        middle /= static_cast<double>(mesh.facets.nb_corners(facet));
        const bool is_inside = (middle > low) && (middle < high);
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const std::optional<GEO::vec3f> normal = attributes.corner_normal.try_get(corner);
            if (normal.has_value()) {
                const GEO::vec3f    p     = get_pointf(mesh.vertices, mesh.facet_corners.vertex(corner));
                const Deform::Moved moved = deform.move(deform.to_local(glm::dvec3{p.x, p.y, p.z}), is_inside);
                const GEO::vec3f    n     = normal.value();
                attributes.corner_normal.set(corner, to_float(deform.turn_normal(moved, glm::dvec3{n.x, n.y, n.z})));
            }
            attributes.corner_tangent  .unset(corner);
            attributes.corner_bitangent.unset(corner);
        }
        attributes.facet_normal   .unset(facet);
        attributes.facet_tangent  .unset(facet);
        attributes.facet_bitangent.unset(facet);
    }
    for (const GEO::index_t vertex : mesh.vertices) {
        const GEO::vec3f    p     = get_pointf(mesh.vertices, vertex);
        const Deform::Moved moved = deform.move(deform.to_local(glm::dvec3{p.x, p.y, p.z}), true);
        report.folded_vertex_count += moved.is_folded ? 1 : 0;
        set_pointf(mesh.vertices, vertex, to_float(deform.to_world(moved.position)));
        attributes.vertex_normal.unset(vertex);
    }
    destination.process({.flags = Geometry::process_flag_compute_facet_centroids});
    if (result != nullptr) {
        *result = std::move(report);
    }
}

} // namespace erhe::geometry::operation
