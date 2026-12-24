#include "level/kit_shape_checks.hpp"

#include "level/kit_geometry.hpp"
#include "level/kit_mesh_builder.hpp"

#include "erhe_geometry/geometry.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <unordered_map>
#include <utility>

namespace editor {

namespace {

auto read_positions(const GEO::Mesh& mesh) -> std::vector<glm::vec3>
{
    std::vector<glm::vec3> positions(mesh.vertices.nb());
    for (GEO::index_t v = 0, end = mesh.vertices.nb(); v < end; ++v) {
        const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, v);
        positions[v] = glm::vec3{p.x, p.y, p.z};
    }
    return positions;
}

auto facet_corners(const GEO::Mesh& mesh, const GEO::index_t facet) -> std::vector<uint32_t>
{
    std::vector<uint32_t> corners;
    for (GEO::index_t lv = 0, end = mesh.facets.nb_vertices(facet); lv < end; ++lv) {
        corners.push_back(mesh.facets.vertex(facet, lv));
    }
    return corners;
}

// Twice the area vector of a polygon (Newell), relative to its first corner so a small facet far from the origin keeps its precision.
auto newell_normal(const std::vector<glm::vec3>& positions, const std::vector<uint32_t>& corners) -> glm::vec3
{
    const glm::vec3 origin = positions[corners.front()];
    glm::vec3 sum{0.0f};
    for (std::size_t i = 0, n = corners.size(); i < n; ++i) {
        sum += glm::cross(positions[corners[i]] - origin, positions[corners[(i + 1) % n]] - origin);
    }
    return sum;
}

void get_bounds(const std::vector<glm::vec3>& positions, glm::vec3& out_min, glm::vec3& out_max)
{
    out_min = glm::vec3{0.0f};
    out_max = glm::vec3{0.0f};
    if (positions.empty()) {
        return;
    }
    out_min = positions.front();
    out_max = positions.front();
    for (const glm::vec3& p : positions) {
        out_min = glm::min(out_min, p);
        out_max = glm::max(out_max, p);
    }
}

auto bits_of(const glm::vec3& p) -> std::array<uint32_t, 3>
{
    std::array<uint32_t, 3> bits{};
    std::memcpy(bits.data(), &p, sizeof(float) * 3);
    return bits;
}

class Union_find
{
public:
    explicit Union_find(const std::size_t count) : m_parent(count)
    {
        std::iota(m_parent.begin(), m_parent.end(), std::size_t{0});
    }
    auto find(std::size_t i) -> std::size_t
    {
        while (m_parent[i] != i) {
            m_parent[i] = m_parent[m_parent[i]];
            i = m_parent[i];
        }
        return i;
    }
    void unite(const std::size_t a, const std::size_t b)
    {
        m_parent[find(a)] = find(b);
    }
private:
    std::vector<std::size_t> m_parent;
};

// The first two vertices whose positions differ and are within the distance, of one body where bodies are given.
auto find_near_miss(const std::vector<glm::vec3>& positions, const std::span<const std::size_t> bodies, const glm::vec3& bounds_min, const float distance) -> std::optional<std::pair<uint32_t, uint32_t>>
{
    using Cell = std::array<int, 3>;
    std::map<Cell, std::vector<uint32_t>> cells;
    const auto get_cell = [&](const glm::vec3& p) {
        const glm::dvec3 cell = glm::floor(glm::dvec3{p - bounds_min} / (4.0 * static_cast<double>(distance)));
        return Cell{static_cast<int>(cell.x), static_cast<int>(cell.y), static_cast<int>(cell.z)};
    };
    for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
        const glm::vec3& p     = positions[i];
        const Cell       first = get_cell(p - glm::vec3{distance});
        const Cell       last  = get_cell(p + glm::vec3{distance});
        for (int x = first[0]; x <= last[0]; ++x) {
            for (int y = first[1]; y <= last[1]; ++y) {
                for (int z = first[2]; z <= last[2]; ++z) {
                    const std::map<Cell, std::vector<uint32_t>>::const_iterator cell = cells.find(Cell{x, y, z});
                    if (cell == cells.end()) {
                        continue;
                    }
                    for (const uint32_t other : cell->second) {
                        if (!bodies.empty() && (bodies[other] != bodies[i])) {
                            continue;
                        }
                        if ((glm::distance(positions[other], p) <= distance) && (bits_of(positions[other]) != bits_of(p))) {
                            return std::make_pair(other, static_cast<uint32_t>(i));
                        }
                    }
                }
            }
        }
        cells[get_cell(p)].push_back(static_cast<uint32_t>(i));
    }
    return {};
}

} // anonymous namespace

auto Kit_mesh_report::is_valid() const -> bool
{
    return problems.empty();
}

auto count_kit_triangles(const GEO::Mesh& mesh) -> unsigned int
{
    unsigned int count = 0;
    for (GEO::index_t f = 0, end = mesh.facets.nb(); f < end; ++f) {
        count += mesh.facets.nb_vertices(f) - 2;
    }
    return count;
}

auto get_kit_near_miss_shapes() -> std::span<const std::string_view>
{
    static constexpr std::string_view c_shapes[] = {
        "nature.bamboo", "nature.leaf_plant", "nature.palm_shrub"
    };
    return c_shapes;
}

auto describe_kit_mesh_problem(const Kit_mesh_report& report) -> std::string
{
    if (report.facet_count == 0) {
        return "the geometry has no faces";
    }
    if (report.open_edges > 0) {
        return fmt::format("the geometry is open at {} edges, where a part is closed all around", report.open_edges);
    }
    if (report.folds > 0) {
        return fmt::format("the faces meet themselves at {} edges and points; a Mesh Boolean node joins bodies that touch", report.folds);
    }
    if (report.doubled_points > 0) {
        return "two points are at one place or almost; a Mesh Boolean node joins bodies that touch";
    }
    if (report.degenerate_facets > 0) {
        return fmt::format("{} faces are too thin: they have almost no area, or a side of almost no length", report.degenerate_facets);
    }
    if (report.uneven_facets > 0) {
        return fmt::format("{} faces are not flat; put a Triangulate node before it", report.uneven_facets);
    }
    if (report.concave_facets > 0) {
        return fmt::format("{} faces have a corner that is straight or points inward; put a Triangulate node before it", report.concave_facets);
    }
    if (report.inward_bodies > 0) {
        return "the faces look inward; put a Reverse node before it";
    }
    return {};
}

auto check_kit_mesh(const GEO::Mesh& mesh, const Kit_mesh_kind mesh_kind, const Kit_near_miss near_miss) -> Kit_mesh_report
{
    const bool closed = (mesh_kind == Kit_mesh_kind::solid);
    Kit_mesh_report report;
    const std::vector<glm::vec3> positions = read_positions(mesh);
    report.vertex_count   = static_cast<unsigned int>(positions.size());
    report.facet_count    = mesh.facets.nb();
    report.triangle_count = count_kit_triangles(mesh);
    get_bounds(positions, report.bounds_min, report.bounds_max);
    const glm::vec3 extent_vector = report.bounds_max - report.bounds_min;
    const float     extent        = std::max(1.0f, std::max(extent_vector.x, std::max(extent_vector.y, extent_vector.z)));
    const float     length_tolerance = c_kit_near_miss_distance * extent;

    if ((report.vertex_count == 0) || (report.facet_count == 0)) {
        report.problems.push_back("mesh is empty");
        return report;
    }
    for (const glm::vec3& p : positions) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            report.problems.push_back("vertex position is not finite");
            return report;
        }
    }

    std::map<std::pair<uint32_t, uint32_t>, uint32_t> edge_facet;
    std::vector<std::vector<std::pair<uint32_t, uint32_t>>> vertex_fans(positions.size()); // (previous, next) per corner
    std::set<std::vector<uint32_t>> facet_sets;
    std::vector<uint32_t> vertex_use(positions.size(), 0);

    for (GEO::index_t f = 0; f < report.facet_count; ++f) {
        const std::vector<uint32_t> corners = facet_corners(mesh, f);
        const std::size_t           n       = corners.size();
        if (n < 3) {
            ++report.degenerate_facets;
            report.problems.push_back(fmt::format("facet {} has {} corners", f, n));
            continue;
        }
        std::vector<uint32_t> sorted = corners;
        std::sort(sorted.begin(), sorted.end());
        if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end()) {
            ++report.degenerate_facets;
            report.problems.push_back(fmt::format("facet {} uses a vertex twice", f));
            continue;
        }
        if (!facet_sets.insert(sorted).second) {
            ++report.folds;
            report.problems.push_back(fmt::format("facet {} duplicates another facet", f));
        }

        const glm::vec3 normal = newell_normal(positions, corners);
        const float     area   = 0.5f * glm::length(normal);
        if (area <= 1.0e-9f * extent * extent) {
            ++report.degenerate_facets;
            report.problems.push_back(fmt::format("facet {} is degenerate (area {})", f, area));
            continue;
        }
        const glm::vec3 unit_normal = glm::normalize(normal);
        const glm::vec3 p0          = positions[corners[0]];
        for (std::size_t i = 0; i < n; ++i) {
            const glm::vec3 previous = positions[corners[(i + n - 1) % n]];
            const glm::vec3 current  = positions[corners[i]];
            const glm::vec3 next     = positions[corners[(i + 1) % n]];
            const glm::vec3 e0       = current - previous;
            const glm::vec3 e1       = next - current;
            const float     l0       = glm::length(e0);
            const float     l1       = glm::length(e1);
            if ((l0 <= length_tolerance) || (l1 <= length_tolerance)) {
                ++report.degenerate_facets;
                report.problems.push_back(fmt::format("facet {} has an edge shorter than {}", f, length_tolerance));
                break;
            }
            if (glm::dot(glm::cross(e0, e1), unit_normal) <= (1.0e-6f * l0 * l1)) {
                ++((n == 3) ? report.degenerate_facets : report.concave_facets); // of a triangle: a corner of almost no angle
                report.problems.push_back(fmt::format("facet {} is not strictly convex at corner {}", f, i));
                break;
            }
            if (std::abs(glm::dot(current - p0, unit_normal)) > length_tolerance) {
                ++report.uneven_facets;
                report.problems.push_back(fmt::format("facet {} is not planar", f));
                break;
            }
        }
        for (std::size_t i = 0; i < n; ++i) {
            const uint32_t a = corners[i];
            const uint32_t b = corners[(i + 1) % n];
            ++vertex_use[a];
            if (!edge_facet.emplace(std::make_pair(a, b), f).second) {
                ++report.folds;
                report.problems.push_back(fmt::format("edge {} -> {} is used twice in the same direction", a, b));
            }
            vertex_fans[a].emplace_back(corners[(i + n - 1) % n], b);
        }
    }

    for (const std::pair<const std::pair<uint32_t, uint32_t>, uint32_t>& entry : edge_facet) {
        if (closed && !edge_facet.contains(std::make_pair(entry.first.second, entry.first.first))) {
            if (report.open_edges == 0) {
                report.problems.push_back(fmt::format("edge {} -> {} is open", entry.first.first, entry.first.second));
            }
            ++report.open_edges;
        }
    }

    for (std::size_t v = 0, end = positions.size(); v < end; ++v) {
        if (vertex_use[v] == 0) {
            report.problems.push_back(fmt::format("vertex {} is unused", v));
            continue;
        }
        // Around a manifold vertex the corners form one cycle: each corner's next vertex is the following corner's previous.
        // On a surface's boundary they form one chain instead, from the corner whose previous vertex no corner leads to.
        const std::vector<std::pair<uint32_t, uint32_t>>& fan = vertex_fans[v];
        uint32_t start = fan.front().first;
        if (!closed) {
            for (const std::pair<uint32_t, uint32_t>& corner : fan) {
                const bool reached = std::any_of(fan.begin(), fan.end(), [&corner](const std::pair<uint32_t, uint32_t>& c) { return c.second == corner.first; });
                if (!reached) {
                    start = corner.first;
                    break;
                }
            }
        }
        uint32_t    current = start;
        std::size_t steps   = 0;
        do {
            const std::vector<std::pair<uint32_t, uint32_t>>::const_iterator it = std::find_if(
                fan.begin(), fan.end(), [current](const std::pair<uint32_t, uint32_t>& c) { return c.first == current; }
            );
            if (it == fan.end()) {
                break;
            }
            current = it->second;
            ++steps;
        } while ((current != start) && (steps <= fan.size()));
        const bool cycle = (current == start);
        const bool chain = !closed && !cycle && std::none_of(fan.begin(), fan.end(), [current](const std::pair<uint32_t, uint32_t>& c) { return c.first == current; });
        if ((!cycle && !chain) || (steps != fan.size())) {
            ++report.folds;
            report.problems.push_back(fmt::format("vertex {} is not manifold", v));
        }
    }

    std::set<std::array<uint32_t, 3>> position_bits;
    for (const glm::vec3& p : positions) {
        if (!position_bits.insert(bits_of(p)).second) {
            ++report.doubled_points;
            report.problems.push_back(fmt::format("two vertices share position ({}, {}, {})", p.x, p.y, p.z));
            break;
        }
    }

    Union_find components{report.facet_count};
    for (const std::pair<const std::pair<uint32_t, uint32_t>, uint32_t>& entry : edge_facet) {
        const std::map<std::pair<uint32_t, uint32_t>, uint32_t>::const_iterator twin = edge_facet.find(std::make_pair(entry.first.second, entry.first.first));
        if (twin != edge_facet.end()) {
            components.unite(entry.second, twin->second);
        }
    }

    std::vector<std::size_t> vertex_bodies;
    if (near_miss == Kit_near_miss::allowed_between_bodies) {
        vertex_bodies.resize(positions.size(), 0);
        for (GEO::index_t f = 0; f < report.facet_count; ++f) {
            for (const uint32_t v : facet_corners(mesh, f)) {
                vertex_bodies[v] = components.find(f);
            }
        }
    }
    if (const std::optional<std::pair<uint32_t, uint32_t>> pair = find_near_miss(positions, vertex_bodies, report.bounds_min, length_tolerance); pair.has_value()) {
        ++report.doubled_points;
        report.problems.push_back(fmt::format(
            "vertices {} and {} are {} apart, which is neither one position nor two",
            pair->first, pair->second, glm::distance(positions[pair->first], positions[pair->second])
        ));
    }

    std::map<std::size_t, double> component_volume;
    for (GEO::index_t f = 0; f < report.facet_count; ++f) {
        const std::vector<uint32_t> corners = facet_corners(mesh, f);
        double volume = 0.0;
        for (std::size_t i = 1; i + 1 < corners.size(); ++i) {
            const glm::dvec3 a{positions[corners[0]]};
            const glm::dvec3 b{positions[corners[i]]};
            const glm::dvec3 c{positions[corners[i + 1]]};
            volume += glm::dot(a, glm::cross(b, c)) / 6.0;
        }
        component_volume[components.find(f)] += volume;
    }
    report.component_count = static_cast<unsigned int>(component_volume.size());
    for (const std::pair<const std::size_t, double>& entry : component_volume) {
        if (closed && (entry.second <= 0.0)) {
            ++report.inward_bodies;
            report.problems.push_back(fmt::format("a component has volume {}: winding is not outward", entry.second));
        }
    }
    return report;
}

auto check_kit_seam_side(const GEO::Mesh& mesh, const Kit_side side) -> std::string
{
    const std::vector<glm::vec3> positions = read_positions(mesh);
    glm::vec3 bounds_min{};
    glm::vec3 bounds_max{};
    get_bounds(positions, bounds_min, bounds_max);
    const int   axis      = static_cast<int>(side) / 2;
    const bool  positive  = (static_cast<int>(side) % 2) == 1;
    const float plane     = positive ? bounds_max[axis] : bounds_min[axis];
    const float sign      = positive ? 1.0f : -1.0f;
    const glm::vec3 size  = bounds_max - bounds_min;
    const float rectangle = size[(axis + 1) % 3] * size[(axis + 2) % 3];
    const float tolerance = 1.0e-5f * std::max(1.0f, std::max(size.x, std::max(size.y, size.z)));

    double covered = 0.0;
    for (GEO::index_t f = 0, end = mesh.facets.nb(); f < end; ++f) {
        const std::vector<uint32_t> corners = facet_corners(mesh, f);
        const bool on_plane = std::all_of(corners.begin(), corners.end(), [&](const uint32_t v) {
            return std::abs(positions[v][axis] - plane) <= tolerance;
        });
        if (!on_plane) {
            continue;
        }
        const glm::vec3 normal = newell_normal(positions, corners);
        if ((normal[axis] * sign) <= 0.0f) {
            continue;
        }
        covered += 0.5 * static_cast<double>(glm::length(normal));
    }
    if (std::abs(covered - static_cast<double>(rectangle)) > (1.0e-4 * static_cast<double>(rectangle))) {
        return fmt::format("seam side {}: facets cover {} of the side's {}", c_str(side), covered, rectangle);
    }
    return {};
}

auto check_kit_origin(const GEO::Mesh& mesh, const Kit_origin_rule rule) -> std::string
{
    const std::vector<glm::vec3> positions = read_positions(mesh);
    glm::vec3 bounds_min{};
    glm::vec3 bounds_max{};
    get_bounds(positions, bounds_min, bounds_max);
    const glm::vec3 size      = bounds_max - bounds_min;
    const float     tolerance = 1.0e-5f * std::max(1.0f, std::max(size.x, std::max(size.y, size.z)));
    if (std::abs(bounds_min.y) > tolerance) {
        return fmt::format("base is at y = {}, not 0", bounds_min.y);
    }
    glm::vec2  base_min{std::numeric_limits<float>::max()};
    glm::vec2  base_max{std::numeric_limits<float>::lowest()};
    glm::dvec2 base_sum{0.0};
    double     base_count{0.0};
    for (const glm::vec3& p : positions) {
        if (p.y <= tolerance) {
            base_min = glm::min(base_min, glm::vec2{p.x, p.z});
            base_max = glm::max(base_max, glm::vec2{p.x, p.z});
            base_sum += glm::dvec2{p.x, p.z};
            base_count += 1.0;
        }
    }
    if (rule == Kit_origin_rule::base_center) {
        const glm::vec2 center{base_sum / base_count};
        if ((std::abs(center.x) > tolerance) || (std::abs(center.y) > tolerance)) {
            return fmt::format("base center is at x = {}, z = {}, not at the origin", center.x, center.y);
        }
    } else if (rule == Kit_origin_rule::bounds_contain_origin) {
        if ((bounds_min.x >= 0.0f) || (bounds_max.x <= 0.0f) || (bounds_min.z >= 0.0f) || (bounds_max.z <= 0.0f)) {
            return "the bounds do not contain the origin";
        }
    } else {
        if ((base_min.x >= 0.0f) || (base_max.x <= 0.0f) || (base_min.y >= 0.0f) || (base_max.y <= 0.0f)) {
            return "the base does not contain the origin";
        }
    }
    return {};
}

auto kit_meshes_equal(const GEO::Mesh& lhs, const GEO::Mesh& rhs) -> bool
{
    if ((lhs.vertices.nb() != rhs.vertices.nb()) || (lhs.facets.nb() != rhs.facets.nb())) {
        return false;
    }
    for (GEO::index_t v = 0, end = lhs.vertices.nb(); v < end; ++v) {
        const GEO::vec3f a = erhe::geometry::get_pointf(lhs.vertices, v);
        const GEO::vec3f b = erhe::geometry::get_pointf(rhs.vertices, v);
        if (bits_of(glm::vec3{a.x, a.y, a.z}) != bits_of(glm::vec3{b.x, b.y, b.z})) {
            return false;
        }
    }
    for (GEO::index_t f = 0, end = lhs.facets.nb(); f < end; ++f) {
        if (facet_corners(lhs, f) != facet_corners(rhs, f)) {
            return false;
        }
    }
    return true;
}

auto check_kit_shape(const Kit_parameter_values& values) -> Kit_mesh_report
{
    GEO::Mesh mesh{3, true};
    return check_kit_shape(values, mesh);
}

auto check_kit_shape(const Kit_parameter_values& values, GEO::Mesh& mesh) -> Kit_mesh_report
{
    const Kit_shape_definition* shape = values.get_shape();
    if ((shape == nullptr) || !shape->generator) {
        Kit_mesh_report report;
        report.problems.push_back("values have no shape with a generator");
        return report;
    }
    shape->generator(values, mesh);
    const std::span<const std::string_view> near_miss_shapes = get_kit_near_miss_shapes();
    const bool      allows_near_miss = std::ranges::find(near_miss_shapes, shape->id) != near_miss_shapes.end();
    Kit_mesh_report report           = check_kit_mesh(mesh, shape->mesh_kind, allows_near_miss ? Kit_near_miss::allowed_between_bodies : Kit_near_miss::refused);
    if (!report.problems.empty()) {
        return report;
    }
    if (shape->get_seam_sides) {
        for (const Kit_side side : shape->get_seam_sides(values)) {
            std::string problem = check_kit_seam_side(mesh, side);
            if (!problem.empty()) {
                report.problems.push_back(std::move(problem));
            }
        }
    }
    const Kit_origin_rule rule = (shape->randomness == Kit_randomness::seeded) ? Kit_origin_rule::base_contains_origin : shape->origin_rule;
    std::string origin_problem = check_kit_origin(mesh, rule);
    if (!origin_problem.empty()) {
        report.problems.push_back(std::move(origin_problem));
    }
    return report;
}

namespace {

constexpr std::size_t c_texcoord_problem_limit = 8;

void add_texcoord_problem(Kit_texcoord_report& report, std::string text)
{
    if (report.problems.size() < c_texcoord_problem_limit) {
        report.problems.push_back(std::move(text));
    }
}

// Texture coordinate 0 of every corner of every facet, in facet order (corner_offsets[f] + local corner); empty
// optional where the corner has none or a non-finite one.
class Facet_texcoords
{
public:
    explicit Facet_texcoords(const GEO::Mesh& mesh)
    {
        corner_offsets.reserve(mesh.facets.nb() + 1);
        GEO::AttributesManager& attributes = const_cast<GEO::Mesh&>(mesh).facet_corners.attributes();
        const bool defined = attributes.is_defined(erhe::geometry::Attribute_descriptors::s_texcoord_0.present_name);
        std::optional<erhe::geometry::Attribute_present<GEO::vec2f>> texcoord;
        if (defined) {
            texcoord.emplace(attributes, erhe::geometry::Attribute_descriptors::s_texcoord_0);
        }
        for (GEO::index_t f = 0, end = mesh.facets.nb(); f < end; ++f) {
            corner_offsets.push_back(static_cast<uint32_t>(values.size()));
            for (GEO::index_t c = 0, count = mesh.facets.nb_vertices(f); c < count; ++c) {
                const GEO::index_t corner = mesh.facets.corner(f, c);
                if (texcoord.has_value() && texcoord->has(corner)) {
                    const GEO::vec2f t = texcoord->get(corner);
                    if (std::isfinite(t.x) && std::isfinite(t.y)) {
                        values.push_back(glm::vec2{t.x, t.y});
                        present.push_back(true);
                        continue;
                    }
                }
                values.push_back(glm::vec2{0.0f});
                present.push_back(false);
            }
        }
        corner_offsets.push_back(static_cast<uint32_t>(values.size()));
    }

    [[nodiscard]] auto get(const GEO::index_t facet, const GEO::index_t local_corner) const -> glm::vec2
    {
        return values[corner_offsets[facet] + local_corner];
    }
    [[nodiscard]] auto has(const GEO::index_t facet, const GEO::index_t local_corner) const -> bool
    {
        return present[corner_offsets[facet] + local_corner];
    }

    std::vector<uint32_t>  corner_offsets;
    std::vector<glm::vec2> values;
    std::vector<bool>      present;
};

// The corner normals the generator gave (Kit_mesh_builder::write()), per corner; none where absent.
class Corner_normals
{
public:
    explicit Corner_normals(const GEO::Mesh& mesh)
    {
        GEO::AttributesManager& attributes = const_cast<GEO::Mesh&>(mesh).facet_corners.attributes();
        if (attributes.is_defined(erhe::geometry::Attribute_descriptors::s_normal.present_name)) {
            normal.emplace(attributes, erhe::geometry::Attribute_descriptors::s_normal);
        }
    }

    [[nodiscard]] auto get(const GEO::Mesh& mesh, const GEO::index_t facet, const GEO::index_t local_corner) const -> std::optional<glm::vec3>
    {
        if (!normal.has_value()) {
            return std::nullopt;
        }
        const GEO::index_t corner = mesh.facets.corner(facet, local_corner);
        if (!normal->has(corner)) {
            return std::nullopt;
        }
        const GEO::vec3f n = normal->get(corner);
        return glm::vec3{n.x, n.y, n.z};
    }

    std::optional<erhe::geometry::Attribute_present<GEO::vec3f>> normal;
};

// The signed area of the polygon in texture space (counter-clockwise positive, u right and v up) and the squared diagonal of its bounds.
void get_uv_area(const Facet_texcoords& texcoords, const GEO::index_t facet, const GEO::index_t count, float& out_area, float& out_diagonal_squared)
{
    double     area = 0.0;
    glm::vec2  lo   = texcoords.get(facet, 0);
    glm::vec2  hi   = lo;
    const glm::vec2 origin = lo;
    for (GEO::index_t c = 0; c < count; ++c) {
        const glm::dvec2 a = glm::dvec2{texcoords.get(facet, c) - origin};
        const glm::dvec2 b = glm::dvec2{texcoords.get(facet, (c + 1) % count) - origin};
        area += (a.x * b.y) - (a.y * b.x);
        lo = glm::min(lo, texcoords.get(facet, c));
        hi = glm::max(hi, texcoords.get(facet, c));
    }
    out_area             = static_cast<float>(0.5 * area);
    out_diagonal_squared = glm::dot(hi - lo, hi - lo);
}

// dP/du and dP/dv of the triangle (a, b, c) of the facet's local corners; false when it has no texture-space area.
auto get_triangle_gradient(
    const std::vector<glm::vec3>& positions,
    const GEO::Mesh&              mesh,
    const Facet_texcoords&        texcoords,
    const GEO::index_t            facet,
    const std::array<GEO::index_t, 3>& corners,
    glm::dvec3&                   out_pu,
    glm::dvec3&                   out_pv
) -> bool
{
    const glm::vec3  p0  = positions[mesh.facets.vertex(facet, corners[0])];
    const glm::vec2  t0  = texcoords.get(facet, corners[0]);
    const glm::dvec3 e1  = glm::dvec3{positions[mesh.facets.vertex(facet, corners[1])] - p0};
    const glm::dvec3 e2  = glm::dvec3{positions[mesh.facets.vertex(facet, corners[2])] - p0};
    const glm::dvec2 d1  = glm::dvec2{texcoords.get(facet, corners[1]) - t0};
    const glm::dvec2 d2  = glm::dvec2{texcoords.get(facet, corners[2]) - t0};
    const double     det = (d1.x * d2.y) - (d1.y * d2.x);
    if (std::abs(det) <= (1.0e-9 * (glm::dot(d1, d1) + glm::dot(d2, d2)))) {
        return false;
    }
    // [Pu Pv] = [e1 e2] * inverse([d1 d2])
    out_pu = ((e1 * d2.y) - (e2 * d1.y)) / det;
    out_pv = ((e2 * d1.x) - (e1 * d2.x)) / det;
    return true;
}

// dP/du and dP/dv of the first fan triangle with texture-space area; false when there is none.
auto get_uv_gradient(
    const std::vector<glm::vec3>& positions,
    const GEO::Mesh&              mesh,
    const Facet_texcoords&        texcoords,
    const GEO::index_t            facet,
    glm::dvec3&                   out_pu,
    glm::dvec3&                   out_pv
) -> bool
{
    const GEO::index_t count = mesh.facets.nb_vertices(facet);
    for (GEO::index_t c = 1; (c + 1) < count; ++c) {
        if (get_triangle_gradient(positions, mesh, texcoords, facet, {0, c, c + 1}, out_pu, out_pv)) {
            return true;
        }
    }
    return false;
}

// Metres per unit of texture coordinate along u and v (the lengths of dP/du and dP/dv) over the corner triangles
// (previous, corner, next) of a facet: the least and the most per direction, and the largest |cos| between dP/du and
// dP/dv. A tapered facet differs between its corners; a triangle has one gradient.
class Facet_density
{
public:
    glm::vec2 narrowest{std::numeric_limits<float>::max()};
    glm::vec2 widest   {0.0f};
    float     shear    {0.0f};
};

// False when no corner triangle has texture-space area.
auto get_facet_density(
    const std::vector<glm::vec3>& positions,
    const GEO::Mesh&              mesh,
    const Facet_texcoords&        texcoords,
    const GEO::index_t            facet,
    Facet_density&                out_density
) -> bool
{
    const GEO::index_t count = mesh.facets.nb_vertices(facet);
    bool               found = false;
    for (GEO::index_t c = 0; c < count; ++c) {
        glm::dvec3 pu{0.0};
        glm::dvec3 pv{0.0};
        if (!get_triangle_gradient(positions, mesh, texcoords, facet, {(c + count - 1) % count, c, (c + 1) % count}, pu, pv)) {
            continue;
        }
        const glm::vec2 metres{static_cast<float>(glm::length(pu)), static_cast<float>(glm::length(pv))};
        out_density.narrowest = glm::min(out_density.narrowest, metres);
        out_density.widest    = glm::max(out_density.widest,    metres);
        const double lengths = glm::length(pu) * glm::length(pv);
        if (lengths > 0.0) {
            out_density.shear = std::max(out_density.shear, static_cast<float>(std::abs(glm::dot(pu, pv)) / lengths));
        }
        found = true;
    }
    return found;
}

auto near_value(const glm::vec2& a, const glm::vec2& b, const float tolerance) -> bool
{
    const float scale = std::max({1.0f, std::abs(a.x), std::abs(a.y), std::abs(b.x), std::abs(b.y)});
    return (std::abs(a.x - b.x) <= (tolerance * scale)) && (std::abs(a.y - b.y) <= (tolerance * scale));
}

class Edge_use
{
public:
    GEO::index_t facet;
    GEO::index_t local_corner; // the edge runs from this corner to the next
};

} // anonymous namespace

namespace {

// The ends of an edge that two facets use, as corners of each facet, and the coordinates there.
class Edge_texcoords
{
public:
    std::array<GEO::index_t, 2> corners_first {};
    std::array<GEO::index_t, 2> corners_second{};
    glm::vec2                   a0{0.0f}; // the first facet's, at the edge's two ends
    glm::vec2                   a1{0.0f};
    glm::vec2                   b0{0.0f}; // the second facet's, at the same ends
    glm::vec2                   b1{0.0f};
};

auto get_edge_texcoords(const GEO::Mesh& mesh, const Facet_texcoords& texcoords, const Edge_use& first, const Edge_use& second) -> Edge_texcoords
{
    Edge_texcoords     edge;
    const GEO::index_t count_first  = mesh.facets.nb_vertices(first.facet);
    const GEO::index_t count_second = mesh.facets.nb_vertices(second.facet);
    edge.corners_first = {first.local_corner, (first.local_corner + 1) % count_first};
    for (std::size_t end = 0; end < 2; ++end) {
        const GEO::index_t vertex = mesh.facets.vertex(first.facet, edge.corners_first[end]);
        edge.corners_second[end] = ((mesh.facets.vertex(second.facet, second.local_corner) == vertex) ? second.local_corner : ((second.local_corner + 1) % count_second));
    }
    edge.a0 = texcoords.get(first.facet,  edge.corners_first [0]);
    edge.a1 = texcoords.get(first.facet,  edge.corners_first [1]);
    edge.b0 = texcoords.get(second.facet, edge.corners_second[0]);
    edge.b1 = texcoords.get(second.facet, edge.corners_second[1]);
    return edge;
}

enum class Edge_map : unsigned int {
    continuous = 0, // the coordinates agree at both ends
    seam_u,         // one translation at both ends along u (around a surface around an axis)
    seam_v,         // one translation at both ends along v (around an `along` member)
    broken
};

// A seam's translation in tiles goes to out_tiles.
auto get_edge_map(const Edge_texcoords& edge, float& out_tiles) -> Edge_map
{
    if (near_value(edge.a0, edge.b0, c_kit_texcoord_continuity) && near_value(edge.a1, edge.b1, c_kit_texcoord_continuity)) {
        return Edge_map::continuous;
    }
    const glm::vec2 shift0 = edge.b0 - edge.a0;
    const glm::vec2 shift1 = edge.b1 - edge.a1;
    const bool along_u = std::abs(shift0.y) <= (c_kit_texcoord_continuity * std::max(1.0f, std::abs(edge.a0.y)));
    const bool along_v = std::abs(shift0.x) <= (c_kit_texcoord_continuity * std::max(1.0f, std::abs(edge.a0.x)));
    if (near_value(shift0, shift1, c_kit_texcoord_continuity) && (along_u || along_v)) {
        out_tiles = along_u ? shift0.x : shift0.y;
        return along_u ? Edge_map::seam_u : Edge_map::seam_v;
    }
    return Edge_map::broken;
}

auto is_near(const float a, const float b) -> bool
{
    return std::abs(a - b) <= (c_kit_texcoord_continuity * std::max({1.0f, std::abs(a), std::abs(b)}));
}

auto find_root(std::vector<uint32_t>& parents, uint32_t f) -> uint32_t
{
    while (parents[f] != f) {
        parents[f] = parents[parents[f]];
        f          = parents[f];
    }
    return f;
}

} // anonymous namespace

auto Kit_texcoord_report::failure_count() const -> unsigned int
{
    return setup + missing + zero_area + mirrored + density + discontinuous + tangents + detail_bounds;
}

auto Kit_texcoord_report::is_valid() const -> bool
{
    return failure_count() == 0;
}

auto check_kit_texcoords(const GEO::Mesh& mesh, const float crease_degrees) -> Kit_texcoord_report
{
    Kit_texcoord_report report;
    report.facet_count = mesh.facets.nb();
    const std::vector<glm::vec3> positions = read_positions(mesh);
    const Facet_texcoords        texcoords{mesh};
    const Corner_normals         corner_normals{mesh};
    std::vector<uint32_t>         slots;
    std::vector<Kit_texture_kind> kinds;
    std::vector<glm::vec2>        periods;
    read_kit_facet_slots          (mesh, slots);
    read_kit_facet_texture_kinds  (mesh, kinds);
    read_kit_facet_texture_periods(mesh, periods);

    const auto add_density_problem = [&report](const GEO::index_t f, const Facet_density& density) {
        add_texcoord_problem(
            report,
            fmt::format(
                "K4 facet {} has {} x {} metres per tile at its widest, {} x {} at its narrowest, shear {}",
                f, density.widest.x, density.widest.y, density.narrowest.x, density.narrowest.y, density.shear
            )
        );
    };

    std::vector<bool>                         facet_has_texcoords(mesh.facets.nb(), true);
    std::vector<glm::vec3>                    facet_normals(mesh.facets.nb(), glm::vec3{0.0f});
    std::vector<std::optional<Facet_density>> metric_densities(mesh.facets.nb()); // judged by component below
    for (GEO::index_t f = 0, end = mesh.facets.nb(); f < end; ++f) {
        const GEO::index_t count = mesh.facets.nb_vertices(f);
        for (GEO::index_t c = 0; c < count; ++c) {
            if (!texcoords.has(f, c)) {
                ++report.missing;
                facet_has_texcoords[f] = false;
            }
        }
        if (!facet_has_texcoords[f]) {
            add_texcoord_problem(report, fmt::format("K1 facet {} has a corner without a finite texture coordinate", f));
        }
        const glm::vec3 n = newell_normal(positions, facet_corners(mesh, f));
        const float     length = glm::length(n);
        facet_normals[f] = (length > 0.0f) ? (n / length) : glm::vec3{0.0f};

        if (!facet_has_texcoords[f]) {
            continue;
        }
        float area                = 0.0f;
        float diagonal_squared    = 0.0f;
        get_uv_area(texcoords, f, count, area, diagonal_squared);
        if (std::abs(area) <= (c_kit_texcoord_zero_area * diagonal_squared)) {
            ++report.zero_area;
            add_texcoord_problem(report, fmt::format("K2 facet {} has no area in texture space", f));
            continue;
        }
        // Flat maps and map_fitted() put v against the outward side's up: an unmirrored facet winds clockwise in texture space.
        if (area > 0.0f) {
            ++report.mirrored;
            add_texcoord_problem(report, fmt::format("K3 facet {} is mirrored (uv area {})", f, area));
        }
        const Kit_texture_kind kind = kinds[f];
        if (kind == Kit_texture_kind::fitted) {
            continue;
        }
        Facet_density density;
        if (!get_facet_density(positions, mesh, texcoords, f, density)) {
            continue;
        }
        if (kind != Kit_texture_kind::planar) {
            metric_densities[f] = density;
            continue;
        }
        // A planar facet is the same at every corner.
        const glm::vec2 widest    = density.widest    / c_kit_metres_per_tile;
        const glm::vec2 narrowest = density.narrowest / c_kit_metres_per_tile;
        const bool      extreme   = std::max(widest.x, widest.y) > c_kit_texcoord_extreme_factor;
        bool            outside   = extreme || (density.shear > c_kit_texcoord_planar_shear);
        for (const glm::vec2& ratio : {widest, narrowest}) {
            outside = outside || (std::abs(ratio.x - 1.0f) > c_kit_texcoord_planar_density) || (std::abs(ratio.y - 1.0f) > c_kit_texcoord_planar_density);
        }
        if (extreme) {
            ++report.extreme_stretch;
        }
        if (outside) {
            ++report.density;
            add_density_problem(f, density);
        }
    }

    std::unordered_map<uint64_t, std::vector<Edge_use>> edges;
    std::vector<std::vector<Edge_use>>                   vertex_corners(mesh.vertices.nb());
    for (GEO::index_t f = 0, end = mesh.facets.nb(); f < end; ++f) {
        const GEO::index_t count = mesh.facets.nb_vertices(f);
        for (GEO::index_t c = 0; c < count; ++c) {
            const uint64_t a = mesh.facets.vertex(f, c);
            const uint64_t b = mesh.facets.vertex(f, (c + 1) % count);
            edges[(std::min(a, b) << 32) | std::max(a, b)].push_back(Edge_use{f, c});
            vertex_corners[mesh.facets.vertex(f, c)].push_back(Edge_use{f, c});
        }
    }

    // K4 of the metric facets: a facet denser than the tile is taper only where its component, the metric
    // facets joined by continuous or seam edges, has a facet within the factor of the tile in each dense direction.
    std::vector<uint32_t> parents(mesh.facets.nb());
    std::iota(parents.begin(), parents.end(), 0u);
    for (const auto& [key, uses] : edges) {
        if ((uses.size() != 2) || !metric_densities[uses[0].facet].has_value() || !metric_densities[uses[1].facet].has_value()) {
            continue;
        }
        float tiles = 0.0f;
        if (get_edge_map(get_edge_texcoords(mesh, texcoords, uses[0], uses[1]), tiles) != Edge_map::broken) {
            parents[find_root(parents, uses[0].facet)] = find_root(parents, uses[1].facet);
        }
    }
    std::vector<glm::vec2> component_widest(mesh.facets.nb(), glm::vec2{0.0f}); // per root, tiles
    for (GEO::index_t f = 0, end = mesh.facets.nb(); f < end; ++f) {
        if (metric_densities[f].has_value()) {
            glm::vec2& widest = component_widest[find_root(parents, f)];
            widest = glm::max(widest, metric_densities[f]->widest / c_kit_metres_per_tile);
        }
    }
    for (GEO::index_t f = 0, end = mesh.facets.nb(); f < end; ++f) {
        if (!metric_densities[f].has_value()) {
            continue;
        }
        // judged at the widest edge.
        const Facet_density& density   = metric_densities[f].value();
        const glm::vec2      widest    = density.widest    / c_kit_metres_per_tile;
        const glm::vec2      narrowest = density.narrowest / c_kit_metres_per_tile;
        const glm::vec2      reach     = component_widest[find_root(parents, f)];
        const float          high      = std::max(widest.x, widest.y);
        const bool           extreme   = high > c_kit_texcoord_extreme_factor;
        const bool           dense_u   = widest.x < (1.0f / c_kit_texcoord_metric_factor);
        const bool           dense_v   = widest.y < (1.0f / c_kit_texcoord_metric_factor);
        const bool           reach_u   = reach.x >= (1.0f / c_kit_texcoord_metric_factor);
        const bool           reach_v   = reach.y >= (1.0f / c_kit_texcoord_metric_factor);
        // Denser in a direction where no facet of the component reaches the tile fails, at any ratio.
        const bool           too_dense = (dense_u && !reach_u) || (dense_v && !reach_v);
        const bool           outside   = extreme || (high > c_kit_texcoord_metric_factor) || too_dense;
        if (
            ((dense_u || dense_v) && !too_dense) ||
            (widest.x > (c_kit_texcoord_taper_factor * narrowest.x)) ||
            (widest.y > (c_kit_texcoord_taper_factor * narrowest.y))
        ) {
            ++report.taper;
        }
        if (extreme) {
            ++report.extreme_stretch;
        }
        if (outside) {
            ++report.density;
            add_density_problem(f, density);
        }
    }

    // edges used by exactly two facets of one slot whatever the shading: the generator's corner normals agree
    // at both ends, or the facet normals are within the crease angle and no corner normals disagree.
    const float cos_limit = std::cos(glm::radians(crease_degrees));
    // A fan apex (a pole): triangle corners sharing the along coordinate, each strictly within its base edge's
    // around range, the base edges chaining into one ring or run. Returns the coordinate around.
    const auto get_apex_axis = [&](const GEO::index_t v) -> std::optional<int> {
        const std::vector<Edge_use>& corners = vertex_corners[v];
        if (corners.size() < 3) {
            return std::nullopt;
        }
        glm::vec2 lo{std::numeric_limits<float>::max()};
        glm::vec2 hi{std::numeric_limits<float>::lowest()};
        for (const Edge_use& corner : corners) {
            if ((mesh.facets.nb_vertices(corner.facet) != 3) || !facet_has_texcoords[corner.facet]) {
                return std::nullopt;
            }
            lo = glm::min(lo, texcoords.get(corner.facet, corner.local_corner));
            hi = glm::max(hi, texcoords.get(corner.facet, corner.local_corner));
        }
        const glm::vec2 span   = hi - lo;
        const float     scale  = std::max({1.0f, std::abs(lo.x), std::abs(lo.y), std::abs(hi.x), std::abs(hi.y)});
        const bool      same_u = span.x <= (c_kit_texcoord_continuity * scale);
        const bool      same_v = span.y <= (c_kit_texcoord_continuity * scale);
        if (same_u == same_v) {
            return std::nullopt;
        }
        const int axis = same_v ? 0 : 1; // the coordinate around
        std::vector<std::array<GEO::index_t, 2>> links; // each base edge from the corner after the apex to the one before
        for (const Edge_use& corner : corners) {
            const GEO::index_t next  = (corner.local_corner + 1) % 3;
            const GEO::index_t prev  = (corner.local_corner + 2) % 3;
            const float        apex  = texcoords.get(corner.facet, corner.local_corner)[axis];
            const float        base0 = texcoords.get(corner.facet, next)[axis];
            const float        base1 = texcoords.get(corner.facet, prev)[axis];
            const float        tol   = c_kit_texcoord_continuity * std::max({1.0f, std::abs(base0), std::abs(base1)});
            if (!((apex > (std::min(base0, base1) + tol)) && (apex < (std::max(base0, base1) - tol)))) {
                return std::nullopt;
            }
            links.push_back({mesh.facets.vertex(corner.facet, next), mesh.facets.vertex(corner.facet, prev)});
        }
        // One chain: no vertex starts or ends two links, and the walk from the start (any link on a ring) takes them all.
        std::unordered_map<GEO::index_t, GEO::index_t> following;
        std::set<GEO::index_t>                         link_ends;
        for (const std::array<GEO::index_t, 2>& link : links) {
            if (!following.emplace(link[0], link[1]).second || !link_ends.insert(link[1]).second) {
                return std::nullopt;
            }
        }
        GEO::index_t start = links.front()[0];
        for (const std::array<GEO::index_t, 2>& link : links) {
            if (link_ends.count(link[0]) == 0) {
                start = link[0];
            }
        }
        std::size_t  visited = 0;
        GEO::index_t at      = start;
        for (std::unordered_map<GEO::index_t, GEO::index_t>::const_iterator i = following.find(at); (i != following.end()) && (visited < links.size()); i = following.find(at)) {
            at = i->second;
            ++visited;
            if (at == start) {
                break;
            }
        }
        if (visited != links.size()) {
            return std::nullopt;
        }
        return axis;
    };
    // the edge on a fan's ring seam. Its ring ends differ by a translation along the coordinate around and its
    // apex corners by one base cell less, each apex corner at the middle of its base cell.
    const auto is_fan_seam_edge = [&](const Edge_use& first, const Edge_use& second, const Edge_texcoords& edge, const std::size_t apex_end, const int axis) -> bool {
        const int       other = 1 - axis;
        const glm::vec2 ring  = (apex_end == 0) ? (edge.a1 - edge.b1) : (edge.a0 - edge.b0);
        const glm::vec2 apex  = (apex_end == 0) ? (edge.a0 - edge.b0) : (edge.a1 - edge.b1);
        const float     tol   = c_kit_texcoord_continuity * std::max(1.0f, std::abs(ring[axis]));
        if ((std::abs(ring[other]) > tol) || (std::abs(apex[other]) > tol) || (std::abs(ring[axis]) <= tol)) {
            return false;
        }
        const auto base_width = [&](const GEO::index_t facet, const GEO::index_t apex_corner) -> float {
            return std::abs(texcoords.get(facet, (apex_corner + 1) % 3)[axis] - texcoords.get(facet, (apex_corner + 2) % 3)[axis]);
        };
        const float half_cells = 0.5f * (base_width(first.facet, edge.corners_first[apex_end]) + base_width(second.facet, edge.corners_second[apex_end]));
        const float expected   = (ring[axis] > 0.0f) ? half_cells : -half_cells;
        return std::abs((ring[axis] - apex[axis]) - expected) <= tol;
    };
    for (const auto& [key, uses] : edges) {
        if (uses.size() != 2) {
            continue;
        }
        const Edge_use& first  = uses[0];
        const Edge_use& second = uses[1];
        if (slots[first.facet] != slots[second.facet]) {
            continue;
        }
        if (!facet_has_texcoords[first.facet] || !facet_has_texcoords[second.facet]) {
            continue;
        }
        const Edge_texcoords edge = get_edge_texcoords(mesh, texcoords, first, second);
        bool hard        = false;
        bool all_present = true;
        for (std::size_t end = 0; end < 2; ++end) {
            const std::optional<glm::vec3> n0 = corner_normals.get(mesh, first.facet,  edge.corners_first [end]);
            const std::optional<glm::vec3> n1 = corner_normals.get(mesh, second.facet, edge.corners_second[end]);
            if (!n0.has_value() || !n1.has_value()) {
                all_present = false;
            } else if (glm::dot(*n0, *n1) < c_kit_texcoord_normal_agree) {
                hard = true;
            }
        }
        if (hard) {
            continue;
        }
        if (!all_present && (glm::dot(facet_normals[first.facet], facet_normals[second.facet]) < cos_limit)) {
            continue;
        }
        float          tiles = 0.0f;
        const Edge_map map   = get_edge_map(edge, tiles);
        if (map == Edge_map::continuous) {
            continue;
        }
        // A ring seam joins two non-planar facets: a planar facet's map continues across a smooth bend or not at all.
        // It is whole tiles, or the stated period of both facets along its axis where that is below two tiles.
        const bool  planar = (kinds[first.facet] == Kit_texture_kind::planar) || (kinds[second.facet] == Kit_texture_kind::planar);
        const bool  seam   = ((map == Edge_map::seam_u) || (map == Edge_map::seam_v)) && !planar;
        const int   axis   = (map == Edge_map::seam_v) ? 1 : 0;
        const float period = periods[first.facet][axis];
        if (seam && is_near(tiles, std::round(tiles))) {
            ++report.whole_seams;
            continue;
        }
        if (
            seam && (period > 0.0f) && (period < c_kit_texcoord_seam_period) &&
            is_near(period, periods[second.facet][axis]) && is_near(std::abs(tiles), period)
        ) {
            ++report.fractional_seams;
            continue;
        }
        // A pole edge: one end is an apex and the coordinates at the other (ring side) end agree across the edge, or
        // the edge lies on the fan's ring seam.
        bool pole = false;
        for (std::size_t apex_end = 0; (apex_end < 2) && !pole; ++apex_end) {
            const std::optional<int> apex_axis = get_apex_axis(mesh.facets.vertex(first.facet, edge.corners_first[apex_end]));
            if (!apex_axis.has_value()) {
                continue;
            }
            const bool ring_agrees = (apex_end == 0) ? near_value(edge.a1, edge.b1, c_kit_texcoord_continuity) : near_value(edge.a0, edge.b0, c_kit_texcoord_continuity);
            pole = ring_agrees || is_fan_seam_edge(first, second, edge, apex_end, apex_axis.value());
        }
        if (pole) {
            ++report.pole;
            continue;
        }
        ++report.discontinuous;
        const bool any_seam = (map == Edge_map::seam_u) || (map == Edge_map::seam_v);
        add_texcoord_problem(
            report,
            any_seam
                ? fmt::format(
                    "K5 facets {} and {}: a seam of {} tiles along {} that is neither whole nor the stated period {} below 2{}",
                    first.facet, second.facet, tiles, ((map == Edge_map::seam_u) ? "u" : "v"), period, (planar ? " (beside a planar facet)" : "")
                )
                : fmt::format("K5 facets {} and {} are discontinuous across a smooth edge", first.facet, second.facet)
        );
    }
    return report;
}

void check_kit_tangents(const GEO::Mesh& mesh, const Kit_normal_style normal_style, Kit_texcoord_report& report)
{
    const std::vector<glm::vec3> positions = read_positions(mesh);
    const Facet_texcoords        texcoords{mesh};
    const Corner_normals         corner_normals{mesh};
    GEO::AttributesManager&      attributes = const_cast<GEO::Mesh&>(mesh).facet_corners.attributes();
    std::optional<erhe::geometry::Attribute_present<GEO::vec4f>> tangent;
    if (attributes.is_defined(erhe::geometry::Attribute_descriptors::s_tangent.present_name)) {
        tangent.emplace(attributes, erhe::geometry::Attribute_descriptors::s_tangent);
    }
    for (GEO::index_t f = 0, end = mesh.facets.nb(); f < end; ++f) {
        const GEO::index_t count = mesh.facets.nb_vertices(f);
        const glm::vec3    n     = newell_normal(positions, facet_corners(mesh, f));
        const glm::vec3    facet_normal = (glm::length(n) > 0.0f) ? glm::normalize(n) : glm::vec3{0.0f};
        glm::dvec3 pu{0.0};
        glm::dvec3 pv{0.0};
        bool has_gradient = true;
        for (GEO::index_t c = 0; c < count; ++c) {
            has_gradient = has_gradient && texcoords.has(f, c);
        }
        has_gradient = has_gradient && get_uv_gradient(positions, mesh, texcoords, f, pu, pv);
        for (GEO::index_t c = 0; c < count; ++c) {
            const GEO::index_t corner = mesh.facets.corner(f, c);
            if (!has_gradient || !tangent.has_value() || !tangent->has(corner)) {
                ++report.tangents;
                add_texcoord_problem(report, fmt::format("K6 facet {} corner {} has no tangent from texture coordinate 0", f, c));
                continue;
            }
            // The normal the piece shades with: the facet's when faceted (polygon normals), else the corner's.
            const std::optional<glm::vec3> corner_normal = (normal_style == Kit_normal_style::faceted) ? std::nullopt : corner_normals.get(mesh, f, c);
            const glm::vec3  normal = corner_normal.has_value() ? corner_normal.value() : facet_normal;
            const GEO::vec4f t4     = tangent->get(corner);
            const glm::vec3  t      = glm::vec3{t4.x, t4.y, t4.z};
            const glm::vec3  u_dir  = glm::vec3{pu} - (glm::dot(glm::vec3{pu}, normal) * normal);
            const bool unit       = std::abs(glm::length(t) - 1.0f) <= c_kit_tangent_right_angle;
            const bool square     = std::abs(glm::dot(t, normal)) <= c_kit_tangent_right_angle;
            const bool along_u    = unit && (glm::length(u_dir) > 0.0f) && (glm::dot(t, glm::normalize(u_dir)) >= c_kit_tangent_along_u);
            const bool unmirrored = t4.w > 0.0f;
            if (!unit || !square || !along_u || !unmirrored) {
                ++report.tangents;
                add_texcoord_problem(
                    report,
                    fmt::format(
                        "K6 facet {} corner {} tangent ({}, {}, {}, {}): unit {} square {} along u {} unmirrored {}",
                        f, c, t4.x, t4.y, t4.z, t4.w, unit, square, along_u, unmirrored
                    )
                );
            }
        }
    }
}

namespace {

class Slot_texcoord_bounds
{
public:
    glm::vec2 lo   {std::numeric_limits<float>::max()};
    glm::vec2 hi   {std::numeric_limits<float>::lowest()};
    bool      empty{true}; // no metric or fitted corner with coordinates
};

// Per slot of any facet: the bounds of the corners of its metric and fitted facets that have coordinates.
auto get_slot_texcoord_bounds(const GEO::Mesh& mesh) -> std::map<uint32_t, Slot_texcoord_bounds>
{
    std::map<uint32_t, Slot_texcoord_bounds> bounds;
    const Facet_texcoords         texcoords{mesh};
    std::vector<uint32_t>         slots;
    std::vector<Kit_texture_kind> kinds;
    read_kit_facet_slots        (mesh, slots);
    read_kit_facet_texture_kinds(mesh, kinds);
    for (GEO::index_t f = 0, end = mesh.facets.nb(); f < end; ++f) {
        Slot_texcoord_bounds& slot_bounds = bounds[slots[f]];
        if (kinds[f] == Kit_texture_kind::planar) {
            continue;
        }
        for (GEO::index_t c = 0, count = mesh.facets.nb_vertices(f); c < count; ++c) {
            if (!texcoords.has(f, c)) {
                continue;
            }
            const glm::vec2 t = texcoords.get(f, c);
            slot_bounds.lo    = glm::min(slot_bounds.lo, t);
            slot_bounds.hi    = glm::max(slot_bounds.hi, t);
            slot_bounds.empty = false;
        }
    }
    return bounds;
}

} // anonymous namespace

auto count_kit_texcoord_bound_differences(const GEO::Mesh& lhs, const GEO::Mesh& rhs) -> unsigned int
{
    const std::map<uint32_t, Slot_texcoord_bounds> a = get_slot_texcoord_bounds(lhs);
    const std::map<uint32_t, Slot_texcoord_bounds> b = get_slot_texcoord_bounds(rhs);
    unsigned int differences = 0;
    for (const auto& [slot, bounds] : a) {
        const std::map<uint32_t, Slot_texcoord_bounds>::const_iterator other = b.find(slot);
        if ((other == b.end()) || (bounds.empty != other->second.empty)) {
            ++differences;
            continue;
        }
        if (bounds.empty) {
            continue;
        }
        const glm::vec2 span      = glm::max(bounds.hi - bounds.lo, other->second.hi - other->second.lo);
        const glm::vec2 tolerance = glm::max(c_kit_texcoord_bounds_share * span, glm::vec2{c_kit_texcoord_bounds_floor});
        const glm::vec2 lo_error  = glm::abs(bounds.lo - other->second.lo);
        const glm::vec2 hi_error  = glm::abs(bounds.hi - other->second.hi);
        if (!((lo_error.x <= tolerance.x) && (lo_error.y <= tolerance.y) && (hi_error.x <= tolerance.x) && (hi_error.y <= tolerance.y))) {
            ++differences;
        }
    }
    for (const auto& [slot, bounds] : b) {
        if (a.find(slot) == a.end()) {
            ++differences;
        }
    }
    return differences;
}

auto check_kit_shape_texcoords(const Kit_parameter_values& values) -> Kit_texcoord_report
{
    Kit_texcoord_report report;
    const Kit_shape_definition* shape = values.get_shape();
    if ((shape == nullptr) || !shape->generator) {
        ++report.setup;
        add_texcoord_problem(report, "values have no shape with a generator");
        return report;
    }
    GEO::Mesh mesh{3, true};
    shape->generator(values, mesh);
    const Kit_normal_style style  = get_kit_shading(values);
    const float            crease = get_kit_crease_degrees(values);
    report = check_kit_texcoords(mesh, crease);
    // K6 on the geometries the brush draws: the parts of a shape of several slots, else the whole geometry.
    if (shape->material_slots.size() > 1) {
        std::vector<std::shared_ptr<erhe::geometry::Geometry>> parts;
        const std::string problem = make_kit_part_geometries(values, parts);
        if (!problem.empty() || parts.empty()) {
            ++report.setup;
            add_texcoord_problem(report, problem.empty() ? std::string{"the shape of several slots made no part geometries"} : problem);
        }
        for (const std::shared_ptr<erhe::geometry::Geometry>& part : parts) {
            check_kit_tangents(part->get_mesh(), style, report);
        }
    } else {
        check_kit_tangents(make_kit_geometry(values)->get_mesh(), style, report);
    }
    if (shape->detail_response == Kit_detail_response::fixed) {
        return report;
    }
    Kit_parameter_values low  = values;
    Kit_parameter_values high = values;
    if (!low.set_float(c_kit_detail_parameter, c_kit_detail_min) || !high.set_float(c_kit_detail_parameter, 1.0f)) {
        ++report.setup;
        add_texcoord_problem(report, fmt::format("K7 the shape follows the detail but {} is not settable", c_kit_detail_parameter));
        return report;
    }
    GEO::Mesh low_mesh {3, true};
    GEO::Mesh high_mesh{3, true};
    shape->generator(low,  low_mesh);
    shape->generator(high, high_mesh);
    report.detail_bounds = count_kit_texcoord_bound_differences(low_mesh, high_mesh);
    if (report.detail_bounds != 0) {
        add_texcoord_problem(report, fmt::format("K7 {} slot bounds differ between detail {} and 1", report.detail_bounds, c_kit_detail_min));
    }
    return report;
}

} // namespace editor
