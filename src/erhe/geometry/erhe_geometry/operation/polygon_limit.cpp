#include "erhe_geometry/operation/polygon_limit.hpp"
#include "erhe_geometry/operation/surface_tools.hpp"
#include "erhe_geometry/edit_mesh.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/selection_rule.hpp"

#include <geogram/mesh/mesh.h>

#include <geogram/basic/geometry.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

namespace erhe::geometry::operation {

using surface::get_next_corner;
using surface::get_position;
using surface::is_directed_in_facet;

namespace {

[[nodiscard]] auto to_dvec3(const GEO::vec3f& v) -> glm::dvec3
{
    return glm::dvec3{v.x, v.y, v.z};
}

[[nodiscard]] auto cross_2d(const glm::dvec2& a, const glm::dvec2& b) -> double
{
    return (a.x * b.y) - (a.y * b.x);
}

} // anonymous namespace

// The roots above zero of c0 + c1 a + c2 a^2, rising; a root at zero is the start and no root.
auto get_positive_roots(const double c0, const double c1, const double c2, std::array<double, 2>& out_roots) -> int
{
    int count = 0;
    const auto add = [&out_roots, &count](const double root) {
        if (std::isfinite(root) && (root > 0.0)) {
            out_roots[count++] = root;
        }
    };
    if (c0 == 0.0) {
        if (c2 != 0.0) {
            add(-c1 / c2);
        }
        return count;
    }
    if (c2 == 0.0) {
        if (c1 != 0.0) {
            add(-c0 / c1);
        }
        return count;
    }
    double discriminant = (c1 * c1) - (4.0 * c0 * c2);
    if (discriminant < 0.0) {
        if (discriminant < (-1e-9 * ((c1 * c1) + std::abs(4.0 * c0 * c2)))) {
            return 0;
        }
        discriminant = 0.0; // a touch: the rounding of a double root
    }
    const double q = -0.5 * (c1 + std::copysign(std::sqrt(discriminant), c1));
    add(q / c2);
    if (q != 0.0) {
        add(c0 / q);
    }
    if ((count == 2) && (out_roots[1] < out_roots[0])) {
        std::swap(out_roots[0], out_roots[1]);
    }
    return count;
}

// Lowers `event` to the least amount at which the polygon degenerates: two points meet, or a point reaches an edge.
void get_polygon_limit(const std::span<const Limit_point> points, Limit_event& event)
{
    const std::size_t n = points.size();
    const auto offer = [&event](const double amount, const Limit_event_kind kind, const std::size_t edge) {
        const bool is_less = amount < (event.amount * (1.0 - c_limit_tie));
        const bool is_tie  = !is_less && (amount <= (event.amount * (1.0 + c_limit_tie)));
        if (is_less || (is_tie && (kind == Limit_event_kind::edge) && (event.kind != Limit_event_kind::edge))) {
            event = Limit_event{.amount = is_less ? amount : std::min(amount, event.amount), .kind = kind, .edge = edge, .is_new = true};
        }
    };
    const glm::dvec2 zero{0.0};
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = i + 1; j < n; ++j) {
            const glm::dvec2 gap   = points[j].origin    - points[i].origin;
            const glm::dvec2 speed = points[j].direction - points[i].direction;
            if ((gap == zero) || (speed == zero)) {
                continue;
            }
            const double amount = -glm::dot(gap, speed) / glm::dot(speed, speed);
            if (!(amount > 0.0) || (amount > (event.amount * (1.0 + c_limit_tie)))) {
                continue;
            }
            if (glm::length(gap + (amount * speed)) > (c_limit_meet * (glm::length(gap) + (amount * glm::length(speed))))) {
                continue;
            }
            const bool is_next = (j == (i + 1));
            const bool is_wrap = (i == 0) && (j == (n - 1));
            const std::size_t edge = is_next ? i : j;
            offer(amount, ((is_next || is_wrap) && points[edge].is_edge) ? Limit_event_kind::edge : Limit_event_kind::facet, edge);
        }
    }
    // What float places and directions leave open in a difference of two of them (doc/erhe/geometry.md "Bevel limit").
    double origin_size    = 0.0;
    double direction_size = 0.0;
    for (const Limit_point& point : points) {
        origin_size    = std::max(origin_size,    glm::length(point.origin));
        direction_size = std::max(direction_size, glm::length(point.direction));
    }
    const double origin_rounding    = c_limit_rounding * origin_size;
    const double direction_rounding = c_limit_rounding * direction_size;
    std::array<double, 2> roots{};
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t j       = (i + 1) % n;
        const glm::dvec2  s0      = points[j].origin    - points[i].origin;
        const glm::dvec2  s1      = points[j].direction - points[i].direction;
        const double      s0_size = glm::length(s0);
        const double      s1_size = glm::length(s1);
        for (std::size_t k = 0; k < n; ++k) {
            if ((k == i) || (k == j)) {
                continue;
            }
            const glm::dvec2 k0 = points[k].origin    - points[i].origin;
            const glm::dvec2 k1 = points[k].direction - points[i].direction;
            if ((s1 == zero) && (k1 == zero)) {
                continue;
            }
            const double k0_size = glm::length(k0);
            const double k1_size = glm::length(k1);
            double       c0      = cross_2d(s0, k0);
            double       c1      = cross_2d(s0, k1) + cross_2d(s1, k0);
            double       c2      = cross_2d(s1, k1);
            // A coefficient below its rounding is zero, and so is the first one of three points on a line.
            const double c0_rounding = origin_rounding * (s0_size + k0_size);
            const double c1_rounding = (origin_rounding * (s1_size + k1_size)) + (direction_rounding * (s0_size + k0_size));
            const double c2_rounding = direction_rounding * (s1_size + k1_size);
            const bool   is_c0   = std::abs(c0) > std::max(c0_rounding, c_limit_straight * s0_size * k0_size);
            const bool   is_c1   = std::abs(c1) > c1_rounding;
            const bool   is_c2   = std::abs(c2) > c2_rounding;
            const bool   is_straight_c1 = !(std::abs(c1) > (c_limit_straight * ((s0_size * k1_size) + (s1_size * k0_size))));
            const bool   is_straight_c2 = !(std::abs(c2) > (c_limit_straight * s1_size * k1_size));
            if (!is_c0 && (!is_c1 || is_straight_c1) && (!is_c2 || is_straight_c2)) {
                continue; // on one line for every amount: only a meeting of two points counts
            }
            if (!is_c0) {
                c0 = 0.0; // the point starts on the line
            }
            if (!is_c1) {
                c1 = 0.0;
            }
            if (!is_c2) {
                c2 = 0.0;
            }
            const int count = get_positive_roots(c0, c1, c2, roots);
            for (int r = 0; r < count; ++r) {
                const double amount = roots[r];
                if (amount > (event.amount * (1.0 + c_limit_tie))) {
                    break;
                }
                const glm::dvec2 edge   = s0 + (amount * s1);
                const glm::dvec2 to_k   = k0 + (amount * k1);
                const double     length = glm::length(edge);
                if (length <= (c_limit_meet * (s0_size + (amount * s1_size)))) {
                    continue; // the edge has no length here: a meeting of two points
                }
                const double t = glm::dot(to_k, edge) / (length * length);
                if ((t < -c_limit_meet) || (t > (1.0 + c_limit_meet))) {
                    continue;
                }
                offer(amount, Limit_event_kind::facet, 0);
                break;
            }
        }
    }
}

void follow_weld(const Edit_mesh& edit_mesh, const std::span<const Limit_piece> pieces, std::vector<GEO::index_t>& facets)
{
    std::vector<bool> is_listed(edit_mesh.get_facet_slot_count(), false);
    for (const GEO::index_t facet : facets) {
        is_listed[facet] = true;
    }
    for (const Limit_piece& piece : pieces) {
        if (is_listed[piece.cut_from] && !is_listed[piece.facet]) {
            is_listed[piece.facet] = true;
            facets.push_back(piece.facet);
        }
    }
    std::erase_if(facets, [&edit_mesh](const GEO::index_t facet) -> bool { return !edit_mesh.is_facet_alive(facet); });
}

auto weld_at_limit(Edit_mesh& edit_mesh, const std::span<const Limit_vertex> new_vertices, const double amount, std::vector<Limit_piece>& out_pieces) -> bool
{
    std::vector<std::pair<GEO::index_t, GEO::index_t>> cuts;
    std::vector<bool> is_new(edit_mesh.get_vertex_slot_count(), false);
    for (const Limit_vertex& entry : new_vertices) {
        is_new[entry.vertex] = true;
    }
    glm::dvec3 low {std::numeric_limits<double>::max()};
    glm::dvec3 high{std::numeric_limits<double>::lowest()};
    for (GEO::index_t vertex = 0; vertex < edit_mesh.get_vertex_slot_count(); ++vertex) {
        if (edit_mesh.is_vertex_alive(vertex)) {
            low  = glm::min(low,  to_dvec3(edit_mesh.get_position(vertex)));
            high = glm::max(high, to_dvec3(edit_mesh.get_position(vertex)));
        }
    }
    const double least_tolerance = c_weld_distance * glm::length(high - low);
    // The measure of the limit: two vertices have met within c_limit_meet of the way they came.
    std::vector<glm::dvec3> directions(edit_mesh.get_vertex_slot_count(), glm::dvec3{0.0});
    for (const Limit_vertex& entry : new_vertices) {
        directions[entry.vertex] = entry.direction;
    }
    const auto get_tolerance = [&directions, amount, least_tolerance](const GEO::index_t a, const glm::dvec3& at_a, const GEO::index_t b, const glm::dvec3& at_b) -> double {
        const glm::dvec3 speed = directions[b] - directions[a];
        const glm::dvec3 gap   = (at_b - at_a) - (amount * speed); // at amount 0
        return std::max(least_tolerance, c_limit_meet * (glm::length(gap) + (amount * glm::length(speed))));
    };

    std::map<GEO::index_t, GEO::index_t>               targets; // vertex -> survivor: an old vertex, or the lower index
    std::map<GEO::index_t, std::pair<float, GEO::index_t>> splits; // edge -> where, and the vertex that lies there
    std::vector<std::pair<GEO::index_t, GEO::index_t>> merges;
    std::vector<glm::dvec3>                            positions;
    std::vector<GEO::index_t>                          vertices;
    const auto read_facet = [&](const GEO::index_t facet) -> bool {
        if (!edit_mesh.is_facet_alive(facet)) {
            return false;
        }
        bool has_new = false;
        positions.clear();
        vertices.clear();
        for (const Edit_corner& corner : edit_mesh.get_facet_corners(facet)) {
            has_new = has_new || is_new[corner.vertex];
            vertices.push_back(corner.vertex);
            positions.push_back(to_dvec3(edit_mesh.get_position(corner.vertex)));
        }
        return has_new;
    };
    bool is_done = false;
    for (int pass = 0; (pass < c_max_weld_passes) && !is_done; ++pass) {
        targets.clear();
        for (GEO::index_t facet = 0; facet < edit_mesh.get_facet_slot_count(); ++facet) {
            if (!read_facet(facet)) {
                continue;
            }
            for (std::size_t i = 0; i < vertices.size(); ++i) {
                for (std::size_t j = i + 1; j < vertices.size(); ++j) {
                    const GEO::index_t a = vertices[i];
                    const GEO::index_t b = vertices[j];
                    if ((!is_new[a] && !is_new[b]) || (glm::distance(positions[i], positions[j]) > get_tolerance(a, positions[i], b, positions[j]))) {
                        continue;
                    }
                    const bool a_stays = (is_new[a] == is_new[b]) ? (a < b) : !is_new[a];
                    targets.emplace(a_stays ? b : a, a_stays ? a : b);
                }
            }
        }
        if (targets.empty()) {
            // A vertex inside an edge of its facet: the edge gets a vertex there, and the two are welded.
            splits.clear();
            for (GEO::index_t facet = 0; facet < edit_mesh.get_facet_slot_count(); ++facet) {
                if (!read_facet(facet)) {
                    continue;
                }
                const std::size_t n = vertices.size();
                for (std::size_t i = 0; i < n; ++i) {
                    const std::size_t  j    = (i + 1) % n;
                    const GEO::index_t edge = edit_mesh.find_edge(vertices[i], vertices[j]);
                    if ((edge == GEO::NO_INDEX) || splits.contains(edge)) {
                        continue;
                    }
                    const bool        is_forward = (edit_mesh.get_edge(edge).vertices[0] == vertices[i]);
                    const glm::dvec3& from       = positions[is_forward ? i : j];
                    const glm::dvec3  along      = positions[is_forward ? j : i] - from;
                    for (std::size_t k = 0; k < n; ++k) {
                        if ((k == i) || (k == j) || (!is_new[vertices[k]] && !is_new[vertices[i]] && !is_new[vertices[j]])) {
                            continue;
                        }
                        const double t         = glm::dot(positions[k] - from, along) / glm::dot(along, along);
                        const double tolerance = std::max(get_tolerance(vertices[k], positions[k], vertices[i], positions[i]), get_tolerance(vertices[k], positions[k], vertices[j], positions[j]));
                        if ((t > 0.0) && (t < 1.0) && (glm::distance(positions[k], from + (t * along)) <= tolerance)) {
                            splits.emplace(edge, std::pair<float, GEO::index_t>{static_cast<float>(t), vertices[k]});
                            break;
                        }
                    }
                }
            }
            for (const std::pair<const GEO::index_t, std::pair<float, GEO::index_t>>& split : splits) {
                const GEO::index_t vertex = edit_mesh.split_edge(split.first, split.second.first);
                is_new.resize(edit_mesh.get_vertex_slot_count(), true);
                directions.resize(edit_mesh.get_vertex_slot_count(), glm::dvec3{0.0});
                targets.emplace(vertex, split.second.second);
            }
        }
        is_done = targets.empty();
        merges.assign(targets.begin(), targets.end());
        cuts.clear();
        edit_mesh.weld_vertices(merges, &cuts);
        for (const std::pair<GEO::index_t, GEO::index_t>& cut : cuts) {
            out_pieces.push_back(Limit_piece{.facet = cut.first, .cut_from = cut.second});
        }
    }
    return is_done;
}

namespace {

[[nodiscard]] auto get_normal_or_zero(const GEO::Mesh& mesh, const GEO::index_t facet) -> glm::dvec3
{
    double squared_edge_lengths = 0.0;
    for (const GEO::index_t corner : mesh.facets.corners(facet)) {
        const glm::dvec3 along = get_position(mesh, mesh.facet_corners.vertex(get_next_corner(mesh, facet, corner))) - get_position(mesh, mesh.facet_corners.vertex(corner));
        squared_edge_lengths += glm::dot(along, along);
    }
    return get_facet_normal_or_zero(surface::get_vector_area(mesh, facet), squared_edge_lengths);
}

} // anonymous namespace

auto is_sound_weld(const Geometry& source, const Geometry& welded, const std::vector<bool>& is_changed, GEO::index_t* const out_facet, const Weld_fins fins) -> bool
{
    const GEO::Mesh& source_mesh = source.get_mesh();
    const GEO::Mesh& mesh        = welded.get_mesh();
    if (mesh.facets.nb() == 0) {
        return false;
    }
    const auto fail_at = [out_facet](const GEO::index_t facet) -> bool {
        if (out_facet != nullptr) {
            *out_facet = facet;
        }
        return false;
    };
    bool is_open  = false;
    bool has_fins = (fins == Weld_fins::allowed);
    for (GEO::index_t edge = 0, end = source_mesh.edges.nb(); edge < end; ++edge) {
        const std::size_t count = source.get_edge_facets(edge).size();
        is_open  = is_open  || (count < 2);
        has_fins = has_fins || (count > 2);
    }
    std::vector<GEO::index_t>                    listed_in(mesh.vertices.nb(), GEO::NO_INDEX); // by vertex: the first changed facet with it
    std::vector<std::pair<double, GEO::index_t>> places; // along a line that no edge of a regular solid is square to
    double                                       place_size = 0.0;
    const glm::dvec3                             line{0.3717, 0.6015, 0.7074};
    for (const GEO::index_t facet : mesh.facets) {
        if (!is_changed[facet]) {
            continue;
        }
        const glm::dvec3 normal = get_normal_or_zero(mesh, facet);
        if (normal == glm::dvec3{0.0}) {
            return fail_at(facet);
        }
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::index_t a    = mesh.facet_corners.vertex(corner);
            if (listed_in[a] == GEO::NO_INDEX) {
                const glm::dvec3 place = get_position(mesh, a);
                listed_in[a] = facet;
                place_size   = std::max(place_size, glm::length(place));
                places.emplace_back(glm::dot(place, line), a);
            }
            const GEO::index_t b    = mesh.facet_corners.vertex(get_next_corner(mesh, facet, corner));
            const GEO::index_t edge = welded.get_edge(a, b);
            if (edge == GEO::NO_EDGE) {
                return fail_at(facet);
            }
            const std::span<const GEO::index_t> edge_facets = welded.get_edge_facets(edge);
            if (((edge_facets.size() < 2) && !is_open) || ((edge_facets.size() > 2) && !has_fins)) {
                return fail_at(facet);
            }
            if ((edge_facets.size() != 2) || (edge_facets[0] == edge_facets[1])) {
                continue;
            }
            const GEO::index_t other        = (edge_facets[0] == facet) ? edge_facets[1] : edge_facets[0];
            const glm::dvec3   other_normal = get_normal_or_zero(mesh, other);
            if (is_directed_in_facet(mesh, other, b, a) && (other_normal != glm::dvec3{0.0}) && (get_angle_degrees(normal, other_normal) > (180.0 - selection_angle_slack_degrees))) {
                return fail_at(facet); // back to back
            }
        }
    }
    std::ranges::sort(places);
    const double met = c_weld_distance * place_size;
    for (std::size_t i = 0; i < places.size(); ++i) {
        for (std::size_t j = i + 1; (j < places.size()) && !((places[j].first - places[i].first) > met); ++j) {
            if (!(glm::length(get_position(mesh, places[j].second) - get_position(mesh, places[i].second)) > met)) {
                return fail_at(listed_in[places[i].second]);
            }
        }
    }
    return true;
}

} // namespace erhe::geometry::operation
