#include "erhe_geometry/region_builder.hpp"

#include <clipper2/clipper.engine.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

namespace erhe::geometry {

namespace {

constexpr uint32_t c_no_index = std::numeric_limits<uint32_t>::max();

// An input edge that passes an input point within this distance, in units, goes through the point.
constexpr double snap_distance = 1.0;

// Largest distance of a result edge's ends from the input edge it is a part of, in units: Clipper2 rounds crossings.
constexpr double name_tolerance = 2.0;

[[nodiscard]] auto fits_half(const int64_t value) -> bool
{
    constexpr int64_t limit = int64_t{1} << 31;
    return (value > -limit) && (value < limit);
}

// Sign of the cross product of (ax, ay) and (bx, by)
[[nodiscard]] auto cross_sign(const int64_t ax, const int64_t ay, const int64_t bx, const int64_t by) -> int
{
    if (fits_half(ax) && fits_half(ay) && fits_half(bx) && fits_half(by)) {
        const int64_t left  = ax * by;
        const int64_t right = ay * bx;
        return (left > right) ? 1 : ((left < right) ? -1 : 0);
    }
    return (Int128::product(ax, by) - Int128::product(ay, bx)).sign();
}

// Position along the direction from a to b, 0 at a, times the length of the edge.
[[nodiscard]] auto get_position_along(const Region_point& point, const Region_point& a, const Region_point& b) -> Int128
{
    return Int128::product(point.x - a.x, b.x - a.x) + Int128::product(point.y - a.y, b.y - a.y);
}

// Is the point beside the inside of the edge, and no farther from it than distance, in units? Exact for 0.
[[nodiscard]] auto is_on_edge(const Region_point& point, const Region_point& a, const Region_point& b, const double distance) -> bool
{
    if ((point == a) || (point == b) || ((distance == 0.0) && (region_orientation(a, b, point) != 0))) {
        return false;
    }
    const Int128 position       = get_position_along(point, a, b);
    const Int128 squared_length = get_position_along(b, a, b);
    if ((position.sign() <= 0) || !(position < squared_length)) {
        return false;
    }
    if (distance == 0.0) {
        return true;
    }
    const double cross = (Int128::product(b.x - a.x, point.y - a.y) - Int128::product(b.y - a.y, point.x - a.x)).to_double();
    return (cross * cross) <= ((distance * distance) * squared_length.to_double());
}

[[nodiscard]] auto to_clip_type(const Region_operation operation) -> Clipper2Lib::ClipType
{
    switch (operation) {
        case Region_operation::union_:       return Clipper2Lib::ClipType::Union;
        case Region_operation::difference:   return Clipper2Lib::ClipType::Difference;
        case Region_operation::intersection: return Clipper2Lib::ClipType::Intersection;
        case Region_operation::xor_:         return Clipper2Lib::ClipType::Xor;
    }
    return Clipper2Lib::ClipType::NoClip;
}

[[nodiscard]] auto to_fill_rule(const Region_builder::Winding winding) -> Clipper2Lib::FillRule
{
    switch (winding) {
        case Region_builder::Winding::positive: return Clipper2Lib::FillRule::Positive;
        case Region_builder::Winding::nonzero:  return Clipper2Lib::FillRule::NonZero;
        case Region_builder::Winding::even_odd: return Clipper2Lib::FillRule::EvenOdd;
    }
    return Clipper2Lib::FillRule::Positive;
}

// Squared distance of a point from a segment, in square units.
[[nodiscard]] auto squared_distance(const Region_point& point, const Region_point& a, const Region_point& b) -> double
{
    const double dx       = static_cast<double>(b.x - a.x);
    const double dy       = static_cast<double>(b.y - a.y);
    const double px       = static_cast<double>(point.x - a.x);
    const double py       = static_cast<double>(point.y - a.y);
    const double squared  = (dx * dx) + (dy * dy);
    const double along    = (px * dx) + (py * dy);
    if (along <= 0.0) {
        return (px * px) + (py * py);
    }
    if (along >= squared) {
        const double qx = static_cast<double>(point.x - b.x);
        const double qy = static_cast<double>(point.y - b.y);
        return (qx * qx) + (qy * qy);
    }
    const double cross = (Int128::product(b.x - a.x, point.y - a.y) - Int128::product(b.y - a.y, point.x - a.x)).to_double();
    return (cross / squared) * cross;
}

// Is candidate met before best when turning clockwise from reference? No candidate has the direction of reference.
[[nodiscard]] auto is_before_clockwise(const Region_point& reference, const Region_point& candidate, const Region_point& best) -> bool
{
    const auto get_half = [&reference](const Region_point& v) -> int {
        return 1 + cross_sign(reference.x, reference.y, v.x, v.y); // 0: less than half a turn, 1: half, 2: more
    };
    const int candidate_half = get_half(candidate);
    const int best_half      = get_half(best);
    if (candidate_half != best_half) {
        return candidate_half < best_half;
    }
    return cross_sign(best.x, best.y, candidate.x, candidate.y) > 0;
}

class Traced_loop
{
public:
    std::vector<Region_point> points; // from the least one
    std::vector<int32_t>      edge_names;
    std::vector<int32_t>      edge_sources;
    Int128                    twice_area;
    Region_point              min;
    Region_point              max;
    uint32_t                  parent{c_no_index};
};

// Even-odd test of the middle of an edge, in half units; no edge of the loop passes through it.
[[nodiscard]] auto contains_middle(const Traced_loop& loop, const Region_point& p, const Region_point& q) -> bool
{
    const int64_t x = p.x + q.x;
    const int64_t y = p.y + q.y;
    if ((x < (2 * loop.min.x)) || (x > (2 * loop.max.x)) || (y < (2 * loop.min.y)) || (y > (2 * loop.max.y))) {
        return false;
    }
    bool inside = false;
    for (std::size_t i = 0, end = loop.points.size(); i < end; ++i) {
        const Region_point& a = loop.points[i];
        const Region_point& b = loop.points[((i + 1) == end) ? 0 : (i + 1)];
        const bool a_above = (2 * a.y) > y;
        const bool b_above = (2 * b.y) > y;
        if (a_above == b_above) {
            continue;
        }
        const int side = cross_sign(b.x - a.x, b.y - a.y, x - (2 * a.x), y - (2 * a.y));
        if (b_above ? (side > 0) : (side < 0)) {
            inside = !inside;
        }
    }
    return inside;
}

} // anonymous namespace

auto region_orientation(const Region_point& a, const Region_point& b, const Region_point& c) -> int
{
    return cross_sign(b.x - a.x, b.y - a.y, c.x - a.x, c.y - a.y);
}

auto region_twice_area(const std::span<const Region_point> points) -> Int128
{
    Int128 sum;
    for (std::size_t i = 0, end = points.size(); i < end; ++i) {
        const Region_point& a = points[i];
        const Region_point& b = points[((i + 1) == end) ? 0 : (i + 1)];
        sum += Int128::product(a.x, b.y) - Int128::product(b.x, a.y);
    }
    return sum;
}

void Region_curve::add(const Region_point& point, const int32_t name_of_next_edge, const int32_t source_of_next_edge)
{
    if (!points.empty() && (points.back() == point)) {
        edge_names  .back() = name_of_next_edge; // the edge between them has no length
        edge_sources.back() = source_of_next_edge;
        return;
    }
    points.push_back(point);
    edge_names.push_back(name_of_next_edge);
    edge_sources.push_back(source_of_next_edge);
}

void Region_curve::close()
{
    while ((points.size() > 1) && (points.back() == points.front())) {
        points.pop_back();
        edge_names.pop_back();
        edge_sources.pop_back();
    }
}

auto Region_builder::build(
    const Region_operation              operation,
    const Winding                       winding,
    const std::span<const Region_curve> a,
    const std::span<const Region_curve> b,
    const std::vector<std::string>&     names,
    Region_2d&                          out_region,
    std::vector<int32_t>*               out_edge_sources
) -> Region_status
{
    std::vector<Edge> sources;
    bool              has_labels = false; // names or sources
    for (const std::span<const Region_curve>& curves : {a, b}) {
        for (const Region_curve& curve : curves) {
            for (std::size_t i = 0, end = curve.points.size(); i < end; ++i) {
                const Region_point& p = curve.points[i];
                if ((std::abs(p.x) > region_coordinate_limit) || (std::abs(p.y) > region_coordinate_limit)) {
                    return Region_status::out_of_range;
                }
                sources.push_back(Edge{
                    .p      = p,
                    .q      = curve.points[((i + 1) == end) ? 0 : (i + 1)],
                    .name   = curve.edge_names[i],
                    .source = curve.edge_sources[i]
                });
                has_labels = has_labels || (curve.edge_names[i] != region_no_name) || (curve.edge_sources[i] != region_no_source);
            }
        }
    }

    // doc/erhe/region_2d.md "Snapping"
    std::vector<Contact> contacts;
    Region_status        status = find_contacts(sources, Contact_rule::snap, contacts);
    if (status != Region_status::ok) {
        return status;
    }
    std::vector<Edge>    cut_sources;
    Clipper2Lib::Paths64 a_paths;
    Clipper2Lib::Paths64 b_paths;
    std::size_t          edge_index    = 0;
    std::size_t          contact_index = 0;
    const auto           add_paths     = [&](const std::span<const Region_curve> curves, Clipper2Lib::Paths64& out_paths) {
        for (const Region_curve& curve : curves) {
            Clipper2Lib::Path64& path = out_paths.emplace_back();
            for (std::size_t i = 0, end = curve.points.size(); i < end; ++i, ++edge_index) {
                Edge edge = sources[edge_index];
                path.emplace_back(edge.p.x, edge.p.y);
                for (; (contact_index < contacts.size()) && (contacts[contact_index].edge == edge_index); ++contact_index) {
                    const Region_point& point = contacts[contact_index].point;
                    Edge                part  = edge;
                    part.q = point;
                    edge.p = point;
                    cut_sources.push_back(part);
                    path.emplace_back(point.x, point.y);
                }
                cut_sources.push_back(edge);
            }
        }
    };
    add_paths(a, a_paths);
    add_paths(b, b_paths);

    // Clipper2 rounds a crossing from one of its two edges, so a symmetric operation gets its operands in one order.
    const bool is_swapped = (operation != Region_operation::difference) && std::lexicographical_compare(
        b.begin(), b.end(), a.begin(), a.end(), [](const Region_curve& lhs, const Region_curve& rhs) { return lhs.points < rhs.points; }
    );
    if (is_swapped) {
        std::swap(a_paths, b_paths);
    }

    Clipper2Lib::Paths64   paths;
    Clipper2Lib::Clipper64 clipper;
    clipper.PreserveCollinear(true); // names end at such vertices; join_collinear() removes the others
    clipper.AddSubject(a_paths);
    clipper.AddClip(b_paths);
    if (!clipper.Execute(to_clip_type(operation), to_fill_rule(winding), paths) || (clipper.ErrorCode() != 0)) {
        return Region_status::clip_failed;
    }

    std::vector<Edge> edges;
    for (const Clipper2Lib::Path64& path : paths) {
        for (std::size_t i = 0, end = path.size(); i < end; ++i) {
            const Clipper2Lib::Point64& p = path[i];
            const Clipper2Lib::Point64& q = path[((i + 1) == end) ? 0 : (i + 1)];
            if (p != q) {
                edges.push_back(Edge{.p = {p.x, p.y}, .q = {q.x, q.y}});
            }
        }
    }

    status = split_at_contacts(edges);
    if (status != Region_status::ok) {
        return status;
    }
    status = cancel_opposites(edges);
    if (status != Region_status::ok) {
        return status;
    }
    if (has_labels) {
        assign_names(edges, cut_sources);
    }
    join_collinear(edges);
    std::sort(edges.begin(), edges.end());
    return make_loops(edges, names, out_region, out_edge_sources);
}

// The ends of edges that are on other edges, each once, by edge and along it.
auto Region_builder::find_contacts(const std::vector<Edge>& edges, const Contact_rule rule, std::vector<Contact>& out_contacts) -> Region_status
{
    const double  distance = (rule == Contact_rule::snap) ? snap_distance : 0.0;
    const int64_t margin   = static_cast<int64_t>(std::ceil(distance));
    out_contacts.clear();
    std::vector<std::size_t> order(edges.size());
    for (std::size_t i = 0, end = edges.size(); i < end; ++i) {
        order[i] = i;
    }
    std::stable_sort(order.begin(), order.end(), [&edges](const std::size_t lhs, const std::size_t rhs) {
        return std::min(edges[lhs].p.x, edges[lhs].q.x) < std::min(edges[rhs].p.x, edges[rhs].q.x);
    });

    std::vector<std::size_t> active; // edges whose x range reaches the current one
    for (const std::size_t i : order) {
        const Edge    e     = edges[i];
        const int64_t min_x = std::min(e.p.x, e.q.x);
        const int64_t min_y = std::min(e.p.y, e.q.y);
        const int64_t max_y = std::max(e.p.y, e.q.y);
        std::size_t   kept  = 0;
        for (const std::size_t j : active) {
            const Edge& f = edges[j];
            if ((std::max(f.p.x, f.q.x) + margin) < min_x) {
                continue;
            }
            active[kept++] = j;
            if (((std::max(f.p.y, f.q.y) + margin) < min_y) || (std::min(f.p.y, f.q.y) > (max_y + margin))) {
                continue;
            }
            if (rule == Contact_rule::exact_no_cross) {
                const int f_p_side = region_orientation(e.p, e.q, f.p);
                const int f_q_side = region_orientation(e.p, e.q, f.q);
                const int e_p_side = region_orientation(f.p, f.q, e.p);
                const int e_q_side = region_orientation(f.p, f.q, e.q);
                if (((f_p_side * f_q_side) < 0) && ((e_p_side * e_q_side) < 0)) {
                    return Region_status::self_intersection;
                }
            }
            for (const Region_point& point : {f.p, f.q}) {
                if (is_on_edge(point, e.p, e.q, distance)) {
                    out_contacts.push_back(Contact{.edge = i, .point = point});
                }
            }
            for (const Region_point& point : {e.p, e.q}) {
                if (is_on_edge(point, f.p, f.q, distance)) {
                    out_contacts.push_back(Contact{.edge = j, .point = point});
                }
            }
        }
        active.resize(kept);
        active.push_back(i);
    }
    // An edge and its opposite get the same points, in reverse.
    std::sort(out_contacts.begin(), out_contacts.end(), [&edges](const Contact& lhs, const Contact& rhs) {
        if (lhs.edge != rhs.edge) {
            return lhs.edge < rhs.edge;
        }
        const Edge& edge = edges[lhs.edge];
        const Int128 lhs_position = get_position_along(lhs.point, edge.p, edge.q);
        const Int128 rhs_position = get_position_along(rhs.point, edge.p, edge.q);
        if (lhs_position != rhs_position) {
            return lhs_position < rhs_position;
        }
        return (edge.p < edge.q) ? (lhs.point < rhs.point) : (rhs.point < lhs.point);
    });
    const std::vector<Contact>::iterator last = std::unique(out_contacts.begin(), out_contacts.end(), [](const Contact& lhs, const Contact& rhs) {
        return (lhs.edge == rhs.edge) && (lhs.point == rhs.point);
    });
    out_contacts.erase(last, out_contacts.end());
    return Region_status::ok;
}

// After this, edges meet at their ends only, or are equal.
auto Region_builder::split_at_contacts(std::vector<Edge>& edges) -> Region_status
{
    std::vector<Contact> contacts;
    const Region_status  status = find_contacts(edges, Contact_rule::exact_no_cross, contacts);
    if (status != Region_status::ok) {
        return status;
    }
    for (const Contact& contact : contacts) {
        Edge& edge = edges[contact.edge];
        Edge  part = edge;
        part.q = contact.point;
        edge.p = contact.point;
        edges.push_back(part);
    }
    return Region_status::ok;
}

// An edge used once in each direction has the inside on both sides, or on none.
auto Region_builder::cancel_opposites(std::vector<Edge>& edges) -> Region_status
{
    const auto get_key = [](const Edge& edge) -> Edge {
        return (edge.p < edge.q) ? Edge{.p = edge.p, .q = edge.q} : Edge{.p = edge.q, .q = edge.p};
    };
    std::sort(edges.begin(), edges.end(), [&get_key](const Edge& lhs, const Edge& rhs) {
        const Edge lhs_key = get_key(lhs);
        const Edge rhs_key = get_key(rhs);
        return (lhs_key != rhs_key) ? (lhs_key < rhs_key) : (lhs.p < rhs.p);
    });
    std::size_t kept = 0;
    for (std::size_t i = 0, end = edges.size(); i < end;) {
        const Edge  key = get_key(edges[i]);
        int         sum = 0;
        std::size_t j   = i;
        for (; (j < end) && (get_key(edges[j]) == key); ++j) {
            sum += (edges[j].p == key.p) ? 1 : -1;
        }
        if ((sum > 1) || (sum < -1)) {
            return Region_status::self_intersection;
        }
        if (sum != 0) {
            edges[kept++] = (sum > 0) ? key : Edge{.p = key.q, .q = key.p};
        }
        i = j;
    }
    edges.resize(kept);
    return Region_status::ok;
}

// doc/erhe/region_2d.md "Edge names"
void Region_builder::assign_names(std::vector<Edge>& edges, const std::vector<Edge>& sources)
{
    class Cover
    {
    public:
        Region_point first; // first < last
        Region_point last;
        int32_t      name;
        int32_t      source;
    };
    const auto get_rank = [](const int32_t name, const int32_t source) -> int {
        return ((name != region_no_name) ? 2 : 0) + ((source != region_no_source) ? 1 : 0);
    };

    std::vector<std::size_t> source_order;
    source_order.reserve(sources.size());
    for (std::size_t i = 0, end = sources.size(); i < end; ++i) {
        if (sources[i].p != sources[i].q) {
            source_order.push_back(i);
        }
    }
    std::stable_sort(source_order.begin(), source_order.end(), [&sources](const std::size_t lhs, const std::size_t rhs) {
        return std::min(sources[lhs].p.x, sources[lhs].q.x) < std::min(sources[rhs].p.x, sources[rhs].q.x);
    });
    std::sort(edges.begin(), edges.end(), [](const Edge& lhs, const Edge& rhs) {
        const int64_t lhs_x = std::min(lhs.p.x, lhs.q.x);
        const int64_t rhs_x = std::min(rhs.p.x, rhs.q.x);
        return (lhs_x != rhs_x) ? (lhs_x < rhs_x) : (lhs < rhs);
    });

    constexpr int64_t margin = static_cast<int64_t>(name_tolerance);

    std::vector<Edge>         result;
    std::vector<std::size_t>  active;
    std::vector<std::size_t>  candidates; // ascending: a before b
    std::vector<Cover>        covers;
    std::vector<Region_point> breaks;
    std::size_t               next_source = 0;
    result.reserve(edges.size());
    for (const Edge& edge : edges) {
        const Region_point first    = std::min(edge.p, edge.q);
        const Region_point last     = std::max(edge.p, edge.q);
        const int64_t      edge_min = std::min(edge.p.y, edge.q.y) - margin;
        const int64_t      edge_max = std::max(edge.p.y, edge.q.y) + margin;
        while (
            (next_source < source_order.size()) &&
            (std::min(sources[source_order[next_source]].p.x, sources[source_order[next_source]].q.x) <= (last.x + margin))
        ) {
            active.push_back(source_order[next_source++]);
        }

        candidates.clear();
        std::size_t kept = 0;
        for (const std::size_t i : active) {
            const Edge& source = sources[i];
            if (std::max(source.p.x, source.q.x) < (first.x - margin)) {
                continue;
            }
            active[kept++] = i;
            if (
                (std::min(source.p.x, source.q.x) <= (last.x + margin)) &&
                (std::max(source.p.y, source.q.y) >= edge_min) &&
                (std::min(source.p.y, source.q.y) <= edge_max)
            ) {
                candidates.push_back(i);
            }
        }
        active.resize(kept);
        std::sort(candidates.begin(), candidates.end());

        // The parts of the edge that lie on input edges exactly
        covers.clear();
        breaks.clear();
        breaks.push_back(first);
        breaks.push_back(last);
        for (const std::size_t i : candidates) {
            const Edge& source = sources[i];
            if ((region_orientation(edge.p, edge.q, source.p) != 0) || (region_orientation(edge.p, edge.q, source.q) != 0)) {
                continue;
            }
            const Region_point cover_first = std::max(first, std::min(source.p, source.q));
            const Region_point cover_last  = std::min(last,  std::max(source.p, source.q));
            if (cover_first < cover_last) {
                covers.push_back(Cover{.first = cover_first, .last = cover_last, .name = source.name, .source = source.source});
                breaks.push_back(cover_first);
                breaks.push_back(cover_last);
            }
        }
        std::sort(breaks.begin(), breaks.end());
        breaks.erase(std::unique(breaks.begin(), breaks.end()), breaks.end());

        for (std::size_t i = 0; (i + 1) < breaks.size(); ++i) {
            const Region_point& part_first = breaks[i];
            const Region_point& part_last  = breaks[i + 1];
            Edge                part       = (edge.p < edge.q) ? Edge{.p = part_first, .q = part_last} : Edge{.p = part_last, .q = part_first};
            bool                is_covered = false;
            for (const Cover& cover : covers) {
                if ((cover.first <= part_first) && (cover.last >= part_last)) {
                    is_covered = true;
                    if (get_rank(cover.name, cover.source) > get_rank(part.name, part.source)) {
                        part.name   = cover.name;
                        part.source = cover.source;
                    }
                }
            }
            if (!is_covered) { // an end was rounded: the closest input edge
                double least = name_tolerance * name_tolerance;
                bool   found = false;
                for (const std::size_t j : candidates) {
                    const Edge&  source   = sources[j];
                    const double distance = std::max(
                        squared_distance(part_first, source.p, source.q),
                        squared_distance(part_last,  source.p, source.q)
                    );
                    const bool is_closer = (distance < least) || (!found && (distance <= least));
                    if (is_closer || ((distance == least) && (get_rank(source.name, source.source) > get_rank(part.name, part.source)))) {
                        least       = distance;
                        part.name   = source.name;
                        part.source = source.source;
                        found       = true;
                    }
                }
            }
            result.push_back(part);
        }
    }
    edges = std::move(result);
}

// Removes the vertices on a straight line where nothing else meets and the name does not change.
void Region_builder::join_collinear(std::vector<Edge>& edges)
{
    std::sort(edges.begin(), edges.end());
    const auto find_first_out = [&edges](const Region_point& point) -> std::size_t {
        return static_cast<std::size_t>(
            std::lower_bound(edges.begin(), edges.end(), point, [](const Edge& edge, const Region_point& value) { return edge.p < value; }) - edges.begin()
        );
    };

    // By first outgoing edge, which stands for its start vertex
    std::vector<std::size_t> next(edges.size()); // the vertex at the end of an edge
    std::vector<std::size_t> in_edge(edges.size(), 0);
    std::vector<int>         in_count(edges.size(), 0);
    for (std::size_t i = 0, end = edges.size(); i < end; ++i) {
        next[i] = find_first_out(edges[i].q);
        if (next[i] < end) {
            in_edge[next[i]] = i;
            ++in_count[next[i]];
        }
    }

    std::vector<bool> removed(edges.size(), false);
    for (std::size_t out = 0, end = edges.size(); out < end; ++out) {
        const bool is_first = (out == 0)         || (edges[out - 1].p != edges[out].p);
        const bool is_last  = ((out + 1) == end) || (edges[out + 1].p != edges[out].p);
        if (!is_first || !is_last || (in_count[out] != 1)) {
            continue;
        }
        const std::size_t in = in_edge[out];
        if ((in == out) || (edges[in].name != edges[out].name) || (region_orientation(edges[in].p, edges[in].q, edges[out].q) != 0)) {
            continue;
        }
        edges[in].q  = edges[out].q;
        if (edges[in].source == region_no_source) {
            edges[in].source = edges[out].source;
        }
        next[in]     = next[out];
        removed[out] = true;
        if ((next[in] < end) && (in_edge[next[in]] == out)) {
            in_edge[next[in]] = in;
        }
    }
    std::size_t kept = 0;
    for (std::size_t i = 0, end = edges.size(); i < end; ++i) {
        if (!removed[i]) {
            edges[kept++] = edges[i];
        }
    }
    edges.resize(kept);
}

// doc/erhe/region_2d.md "Canonical form". Depends on the set of edges only, which is sorted.
auto Region_builder::make_loops(
    const std::vector<Edge>&        edges,
    const std::vector<std::string>& names,
    Region_2d&                      out_region,
    std::vector<int32_t>*           out_edge_sources
) -> Region_status
{
    const std::size_t        edge_count = edges.size();
    std::vector<std::size_t> first_out(edge_count); // of the vertex at the end of an edge
    std::vector<int>         balance(edge_count, 0);
    for (std::size_t i = 0; i < edge_count; ++i) {
        const std::vector<Edge>::const_iterator position = std::lower_bound(
            edges.begin(), edges.end(), edges[i].q, [](const Edge& edge, const Region_point& value) { return edge.p < value; }
        );
        if ((position == edges.end()) || (position->p != edges[i].q)) {
            return Region_status::clip_failed;
        }
        first_out[i] = static_cast<std::size_t>(position - edges.begin());
        --balance[first_out[i]];
    }
    for (std::size_t i = 0, vertex = 0; i < edge_count; ++i) {
        if (edges[i].p != edges[vertex].p) {
            vertex = i;
        }
        ++balance[vertex];
    }
    if (std::any_of(balance.begin(), balance.end(), [](const int value) { return value != 0; })) {
        return Region_status::clip_failed;
    }

    // At a vertex with several outgoing edges, the first one clockwise keeps the inside on the left.
    std::vector<std::size_t> next(edge_count);
    for (std::size_t i = 0; i < edge_count; ++i) {
        const Edge&        edge    = edges[i];
        const Region_point reverse{edge.p.x - edge.q.x, edge.p.y - edge.q.y};
        std::size_t        best    = first_out[i];
        for (std::size_t j = best + 1; (j < edge_count) && (edges[j].p == edge.q); ++j) {
            const Region_point candidate_direction{edges[j].q.x    - edge.q.x, edges[j].q.y    - edge.q.y};
            const Region_point best_direction     {edges[best].q.x - edge.q.x, edges[best].q.y - edge.q.y};
            if (is_before_clockwise(reverse, candidate_direction, best_direction)) {
                best = j;
            }
        }
        next[i] = best;
    }

    // Walks that come back to a vertex are cut there, so each loop has a vertex once.
    std::vector<Traced_loop> loops;
    std::vector<bool>        used(edge_count, false);
    std::vector<std::size_t> walk;
    std::vector<std::size_t> walk_position(edge_count, edge_count); // by the first outgoing edge of a vertex
    const auto vertex_of = [&edges](std::size_t edge) -> std::size_t {
        while ((edge > 0) && (edges[edge - 1].p == edges[edge].p)) {
            --edge;
        }
        return edge;
    };
    for (std::size_t start = 0; start < edge_count; ++start) {
        for (std::size_t edge = start; !used[edge]; edge = next[edge]) {
            used[edge] = true;
            walk_position[vertex_of(edge)] = walk.size();
            walk.push_back(edge);
            const std::size_t loop_start = walk_position[first_out[edge]];
            if (loop_start == edge_count) {
                continue;
            }
            Traced_loop& loop = loops.emplace_back();
            std::size_t  least = loop_start;
            for (std::size_t i = loop_start; i < walk.size(); ++i) {
                walk_position[vertex_of(walk[i])] = edge_count;
                if (edges[walk[i]].p < edges[walk[least]].p) {
                    least = i;
                }
            }
            loop.min = edges[walk[least]].p;
            loop.max = loop.min;
            for (std::size_t i = 0, end = walk.size() - loop_start; i < end; ++i) {
                const std::size_t position = least + i;
                const Edge&       part     = edges[walk[(position < walk.size()) ? position : (position - end)]];
                loop.points.push_back(part.p);
                loop.edge_names.push_back(part.name);
                loop.edge_sources.push_back(part.source);
                loop.min = Region_point{std::min(loop.min.x, part.p.x), std::min(loop.min.y, part.p.y)};
                loop.max = Region_point{std::max(loop.max.x, part.p.x), std::max(loop.max.y, part.p.y)};
            }
            loop.twice_area = region_twice_area(loop.points);
            walk.resize(loop_start);
        }
        if (!walk.empty()) { // two edges went on with the same one: outlines cross at a point they share
            return Region_status::self_intersection;
        }
    }

    // Each outer is inside as many outers as holes, each hole inside one outer more.
    std::sort(loops.begin(), loops.end(), [](const Traced_loop& lhs, const Traced_loop& rhs) { return lhs.points < rhs.points; });
    for (std::size_t i = 0, end = loops.size(); i < end; ++i) {
        Traced_loop& loop     = loops[i];
        const int    sign     = loop.twice_area.sign();
        int          depth    = 0;
        Int128       parent_area;
        for (std::size_t j = 0; j < end; ++j) {
            const Traced_loop& other = loops[j];
            if ((i == j) || !contains_middle(other, loop.points[0], loop.points[1])) {
                continue;
            }
            const int other_sign = other.twice_area.sign();
            depth += other_sign;
            if (other_sign != sign) {
                const Int128 other_area = (other_sign > 0) ? other.twice_area : -other.twice_area;
                if ((loop.parent == c_no_index) || (other_area < parent_area)) {
                    loop.parent = static_cast<uint32_t>(j);
                    parent_area = other_area;
                }
            }
        }
        if ((sign == 0) || (depth != ((sign > 0) ? 0 : 1))) {
            return Region_status::self_intersection;
        }
    }

    // Outers in order, each followed by its holes
    Region_2d            region;
    std::vector<int32_t> edge_sources;
    std::vector<int32_t> new_names(names.size(), region_no_name);
    std::vector<int32_t> new_loops(loops.size(), region_no_loop);
    std::vector<std::size_t> loop_order;
    std::vector<std::vector<std::size_t>> holes(loops.size());
    for (std::size_t i = 0, end = loops.size(); i < end; ++i) {
        if (loops[i].twice_area.sign() < 0) {
            holes[loops[i].parent].push_back(i);
        }
    }
    for (std::size_t i = 0, end = loops.size(); i < end; ++i) {
        if (loops[i].twice_area.sign() > 0) {
            loop_order.push_back(i);
            loop_order.insert(loop_order.end(), holes[i].begin(), holes[i].end());
        }
    }
    for (std::size_t i = 0, end = loop_order.size(); i < end; ++i) {
        new_loops[loop_order[i]] = static_cast<int32_t>(i);
    }
    for (const std::size_t i : loop_order) {
        const Traced_loop& loop = loops[i];
        region.m_loops.push_back(Region_loop{
            .first_point = static_cast<uint32_t>(region.m_points.size()),
            .point_count = static_cast<uint32_t>(loop.points.size()),
            .parent      = (loop.parent == c_no_index) ? region_no_loop : new_loops[loop.parent],
            .kind        = (loop.twice_area.sign() > 0) ? Region_loop_kind::outer : Region_loop_kind::hole
        });
        region.m_points.insert(region.m_points.end(), loop.points.begin(), loop.points.end());
        edge_sources.insert(edge_sources.end(), loop.edge_sources.begin(), loop.edge_sources.end());
        for (const int32_t name : loop.edge_names) {
            if ((name != region_no_name) && (new_names[name] == region_no_name)) {
                new_names[name] = static_cast<int32_t>(region.m_names.size());
                region.m_names.push_back(names[name]);
            }
            region.m_edge_names.push_back((name == region_no_name) ? region_no_name : new_names[name]);
        }
    }
    out_region = std::move(region);
    if (out_edge_sources != nullptr) {
        *out_edge_sources = std::move(edge_sources);
    }
    return Region_status::ok;
}

} // namespace erhe::geometry
