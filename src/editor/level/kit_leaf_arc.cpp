#include "level/kit_leaf_arc.hpp"
#include "level/kit_blocks.hpp"
#include "level/kit_shape.hpp"
#include "level/kit_shapes.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>

namespace editor {

namespace {

constexpr int         c_most_arc_steps       = 64;
constexpr std::size_t c_most_ribbon_stations = 64;
constexpr std::size_t c_most_leaflet_pairs   = 256;

[[nodiscard]] auto resolve_slot(const int slot, const uint32_t part_slot) -> uint32_t
{
    return (slot == c_kit_part_own_slot) ? part_slot : static_cast<uint32_t>(slot);
}

// The w1 a part in a list can take: along the arc on a branch alone.
[[nodiscard]] auto get_part_w1(const Kit_mesh_builder& builder, const Kit_branch_w1 w1) -> Kit_branch_w1
{
    return builder.is_in_wind_branch() ? w1 : Kit_branch_w1::from_scope;
}

// The stations at the ribbon's detail: more by interpolating between them, each gap taking a share by its length, fewer
// by keeping the first, the last and evenly spaced others.
void get_ribbon_stations(const Kit_ribbon& ribbon, std::vector<Kit_ribbon_station>& out_stations)
{
    const std::span<const Kit_ribbon_station> table = ribbon.stations;
    const int own   = static_cast<int>(table.size());
    const int count = kit_detail_count(ribbon.detail, own, std::min(ribbon.least_stations, own), 2 * own);
    if (count == own) {
        out_stations.assign(table.begin(), table.end());
        return;
    }
    if (count < own) {
        for (int i = 0; i < count; ++i) {
            out_stations.push_back(table[static_cast<std::size_t>(std::lround(static_cast<float>(i * (own - 1)) / static_cast<float>(count - 1)))]);
        }
        return;
    }
    const float length = table.back().at - table.front().at;
    const int   extra  = count - own;
    int         placed = 0;
    for (int g = 0; (g + 1) < own; ++g) {
        const Kit_ribbon_station& a = table[static_cast<std::size_t>(g)];
        const Kit_ribbon_station& b = table[static_cast<std::size_t>(g + 1)];
        // Stations placed up to the end of this gap, by the gaps' lengths.
        const int until = ((g + 2) == own) ? extra : static_cast<int>(std::lround(static_cast<float>(extra) * (b.at - table.front().at) / length));
        out_stations.push_back(a);
        const int inserts = until - placed;
        for (int k = 1; k <= inserts; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(inserts + 1);
            out_stations.push_back(Kit_ribbon_station{
                .at         = a.at + (t * (b.at - a.at)),
                .half_width = a.half_width + (t * (b.half_width - a.half_width)),
                .lift       = a.lift + (t * (b.lift - a.lift)),
                .depth      = a.depth + (t * (b.depth - a.depth)),
                .slot       = a.slot
            });
        }
        placed = until;
    }
    out_stations.push_back(table.back());
}

// Metres along a round ribbon's arc from s = 0 (from the dimensions, not its stations): at each step the longer of
// the midrib's and the keel's, so every cell along is at most the tile (the keel runs outside a curl). out_t
// holds the value at each station, then at the arc's end.
void get_round_along(const Kit_leaf_arc& arc, const float depth, const std::span<const Kit_ribbon_station> stations, std::vector<float>& out_t)
{
    constexpr int steps = 64;
    std::array<float, steps + 1> cumulative{};
    glm::vec3 previous_center{0.0f};
    glm::vec3 previous_keel  {0.0f};
    for (int i = 0; i <= steps; ++i) {
        const Kit_leaf_arc_frame frame = arc.get_frame(static_cast<float>(i) / static_cast<float>(steps));
        const glm::vec3          keel  = frame.center - (depth * frame.up);
        if (i > 0) {
            const float step = std::max(glm::length(frame.center - previous_center), glm::length(keel - previous_keel));
            cumulative[static_cast<std::size_t>(i)] = cumulative[static_cast<std::size_t>(i - 1)] + step;
        }
        previous_center = frame.center;
        previous_keel   = keel;
    }
    const auto get = [&cumulative](const float share) -> float {
        const float       x     = std::clamp(share, 0.0f, 1.0f) * static_cast<float>(steps);
        const std::size_t lower = std::min(static_cast<std::size_t>(x), static_cast<std::size_t>(steps - 1));
        const float       f     = x - static_cast<float>(lower);
        return cumulative[lower] + (f * (cumulative[lower + 1] - cumulative[lower]));
    };
    out_t.clear();
    for (const Kit_ribbon_station& station : stations) {
        out_t.push_back(get(station.at));
    }
    out_t.push_back(get(1.0f));
}

} // anonymous namespace

auto Kit_leaf_arc::get_elevation(const float s) const -> float
{
    return elevation_0 + ((elevation_1 - elevation_0) * std::pow(s, power));
}

auto Kit_leaf_arc::get_velocity(const float s) const -> glm::vec2
{
    const float elevation = get_elevation(s);
    const float rise      = std::sin(elevation);
    return glm::vec2{std::cos(elevation), std::max(rise, 0.0f) + (descent * std::min(rise, 0.0f))};
}

auto Kit_leaf_arc::get_frame(const float s) const -> Kit_leaf_arc_frame
{
    const float ds = s / static_cast<float>(steps);
    glm::vec2 reach{0.0f};
    for (int k = 0; k < steps; ++k) {
        reach += (ds * length) * get_velocity((static_cast<float>(k) + 0.5f) * ds);
    }
    const glm::vec2 heading   = glm::normalize(get_velocity(s));
    const glm::vec3 along     = (heading.x * out) + (heading.y * kit_y_axis);
    const glm::vec3 flat_up   = (-heading.y * out) + (heading.x * kit_y_axis);
    const glm::vec3 flat_side = glm::cross(kit_y_axis, out);
    const float     turn      = roll + (twist * s);
    const float     c         = std::cos(turn);
    const float     t         = std::sin(turn);
    return Kit_leaf_arc_frame{
        .center = base + (reach.x * out) + (reach.y * kit_y_axis),
        .along  = along,
        .up     = (c * flat_up) - (t * flat_side),
        .side   = (c * flat_side) + (t * flat_up)
    };
}

auto Kit_leaf_arc::get_arc_length() const -> Kit_arc_length
{
    return Kit_arc_length{[this](const float s) -> glm::vec3 { return get_frame(s).center; }};
}

void Kit_leaf_arc::fit(const float lowest)
{
    const int fit_steps = 2 * steps;
    float ascent = 0.0f;
    float fall   = 0.0f;
    for (int k = 0; k < fit_steps; ++k) {
        const float rise = std::sin(get_elevation((static_cast<float>(k) + 0.5f) / static_cast<float>(fit_steps)));
        ascent += std::max(rise, 0.0f);
        fall   += std::max(-rise, 0.0f);
    }
    ascent *= length / static_cast<float>(fit_steps);
    fall   *= length / static_cast<float>(fit_steps);
    const float room = std::max((base.y + ascent) - lowest, 0.02f * length);
    descent = std::min(1.0f, room / std::max(fall, 1.0e-6f));
}

auto check_kit_leaf_arc(const Kit_leaf_arc& arc) -> std::string
{
    if (!(arc.length > 0.0f) || !(arc.power > 0.0f)) {
        return fmt::format("The length is {} and the power {}; both are above 0", arc.length, arc.power);
    }
    if (std::string refusal = check_kit_piece_size("length", arc.length, get_kit_reach(std::array{arc.base}) + arc.length); !refusal.empty()) {
        return refusal;
    }
    if ((arc.steps < 1) || (arc.steps > c_most_arc_steps)) {
        return fmt::format("The steps are {}; it takes 1 to {}", arc.steps, c_most_arc_steps);
    }
    const Kit_leaf_arc_frame first = arc.get_frame(0.0f);
    const Kit_leaf_arc_frame last  = arc.get_frame(1.0f);
    for (const glm::vec3& v : {first.center, first.along, first.up, last.center, last.along, last.up}) {
        if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) {
            return "The arc leads to a point that is not finite";
        }
    }
    return {};
}

auto add_kit_ribbon(Kit_mesh_builder& builder, const Kit_ribbon& ribbon) -> uint32_t
{
    std::vector<Kit_ribbon_station> stations;
    get_ribbon_stations(ribbon, stations);
    const bool        ridged     = (ribbon.section == Kit_ribbon_section::ridged);
    const bool        round      = (ribbon.skin == Kit_ribbon_skin::round);
    const uint32_t    n          = ridged ? 4u : 3u;
    const std::size_t ring_count = stations.size();
    const float       scale      = ribbon.scale;
    std::optional<Kit_arc_length> length;
    if (ribbon.w1 == Kit_branch_w1::by_arc_length) {
        length.emplace(ribbon.arc.get_arc_length());
    }
    std::vector<glm::vec3> points;
    std::vector<float>     ring_w1;
    std::vector<float>     ring_t;
    std::vector<uint32_t>  slots;
    points.reserve(ring_count * n);
    for (std::size_t r = 0; r < ring_count; ++r) {
        const Kit_ribbon_station& station = stations[r];
        const Kit_leaf_arc_frame  frame   = ribbon.arc.get_frame(station.at);
        const glm::vec3           edge    = (scale * station.half_width) * frame.side;
        const glm::vec3           lift    = (scale * station.lift) * frame.up;
        points.push_back(frame.center + edge + lift);
        if (ridged) {
            points.push_back(frame.center);
        }
        points.push_back(frame.center - edge + lift);
        points.push_back(frame.center - ((scale * station.depth) * frame.up));
        ring_t.push_back(1.0f - station.at); // v 0 at the tip, 1 at the attachment
        slots.push_back(resolve_slot(station.slot, builder.get_slot()));
        if (length.has_value()) {
            ring_w1.push_back((r == 0) ? 0.0f : length->get_share(station.at)); // the whole first ring at the root
        }
    }
    const Kit_ribbon_station& first_station = stations.front();
    const Kit_leaf_arc_frame  start         = ribbon.arc.get_frame(first_station.at);
    const float               half_width    = scale * first_station.half_width;
    const float               depth         = scale * first_station.depth;
    const float               blunt_back    = 0.5f * (half_width + depth);
    glm::vec3 foot_point{ribbon.arc.base.x, 0.0f, ribbon.arc.base.z};
    if (ribbon.foot == Kit_ribbon_foot::blunt) {
        foot_point = start.center - (blunt_back * start.along);
    } else if (ribbon.foot == Kit_ribbon_foot::tapered) {
        foot_point = start.center - ((0.4f * scale * first_station.half_width) * start.along) - ((0.3f * scale * first_station.depth) * start.up);
    }
    const std::span<const uint32_t> all_slots{slots};
    const std::array<uint32_t, 2>   end_slots{slots.front(), slots.back()};
    Kit_loft loft{
        .points      = points,
        .point_count = static_cast<int>(n),
        .first_end   = Kit_loft_end::fan,
        .last_end    = Kit_loft_end::fan,
        .first_point = foot_point,
        .last_point  = ribbon.arc.get_frame(1.0f).center,
        .cell        = Kit_loft_cell::diagonal_a,
        .band_slots  = all_slots.first(ring_count - 1),
        .end_slots   = end_slots,
        .ring_w1     = ring_w1
    };
    std::array<float, 2>     end_t{};
    std::array<float, 4>     round_s{};
    constexpr std::array<float, 4> ridged_s{0.0f, 0.5f, 1.0f, 0.5f}; // the edges, the midrib, the keel: folded across
    constexpr std::array<float, 3> keeled_s{0.0f, 1.0f, 0.5f};
    if (round) {
        get_round_along(ribbon.arc, depth, stations, ring_t);
        const float back = (ribbon.foot == Kit_ribbon_foot::blunt) ? blunt_back : glm::length(foot_point - start.center);
        end_t = {ring_t.front() - back, ring_t.back()};
        ring_t.pop_back();
        // Around the section at its first station: edge, midrib, edge, keel.
        const float side_length = std::sqrt((half_width * half_width) + (depth * depth));
        const float around      = (2.0f * half_width) + (2.0f * side_length);
        round_s = {0.0f, half_width / around, (2.0f * half_width) / around, ((2.0f * half_width) + side_length) / around};
        if (!ridged) {
            round_s = {round_s[0], round_s[2], round_s[3], 0.0f};
        }
        loft.point_s       = std::span<const float>{round_s}.first(n);
        loft.around_length = around;
        loft.seam_point    = get_kit_loft_texture_seam_point(points, static_cast<int>(n));
    } else {
        // The foot's point past the first station by its distance over the length (neither follows the stations, which follow the detail).
        const float back = (ribbon.foot == Kit_ribbon_foot::blunt)
            ? (blunt_back / ribbon.arc.length)
            : (glm::length(foot_point - start.center) / std::max(ribbon.arc.get_arc_length().get_length(), 1.0e-6f));
        end_t        = {(1.0f - first_station.at) + back, 0.0f};
        loft.map     = Kit_loft_map::fitted;
        loft.point_s = ridged ? std::span<const float>{ridged_s} : std::span<const float>{keeled_s};
    }
    loft.ring_t = ring_t;
    loft.end_t  = end_t;
    // add_loft() adds the rings' points, then the foot and the tip.
    const uint32_t first = add_loft(builder, loft);
    const uint32_t foot  = first + (static_cast<uint32_t>(ring_count) * n);
    const uint32_t tip   = foot + 1;
    if (length.has_value()) {
        builder.set_vertex_w1(tip, 1.0f);
    }
    for (uint32_t j = 0; !round && (j < n); ++j) {
        if ((ribbon.skin == Kit_ribbon_skin::leaf) && (j != 0) && (j != (n - 2))) {
            continue; // its faces shade round between the two edges
        }
        builder.add_hard_edge(foot, first + j);
        for (uint32_t r = 0; (r + 1) < static_cast<uint32_t>(ring_count); ++r) {
            builder.add_hard_edge(first + (r * n) + j, first + ((r + 1) * n) + j);
        }
        builder.add_hard_edge(first + (static_cast<uint32_t>(ring_count - 1) * n) + j, tip);
    }
    return first;
}

auto check_kit_ribbon(const Kit_ribbon& ribbon) -> std::string
{
    if ((ribbon.stations.size() < 2) || (ribbon.stations.size() > c_most_ribbon_stations)) {
        return fmt::format("The ribbon has {} stations; it takes 2 to {}", ribbon.stations.size(), c_most_ribbon_stations);
    }
    if (!(ribbon.scale > 0.0f)) {
        return fmt::format("The scale is {}; it is above 0", ribbon.scale);
    }
    if (ribbon.least_stations < 2) {
        return fmt::format("The least stations are {}; they are 2 or more", ribbon.least_stations);
    }
    if (std::string refusal = check_kit_detail_factor(ribbon.detail); !refusal.empty()) {
        return refusal;
    }
    float reach = get_kit_reach(std::array{ribbon.arc.base}) + ribbon.arc.length;
    for (const Kit_ribbon_station& station : ribbon.stations) {
        reach = std::max(reach, get_kit_reach(std::array{ribbon.arc.base}) + ribbon.arc.length + (ribbon.scale * (std::abs(station.half_width) + std::abs(station.lift) + std::abs(station.depth))));
    }
    float previous = -1.0f;
    for (std::size_t r = 0; r < ribbon.stations.size(); ++r) {
        const Kit_ribbon_station& station = ribbon.stations[r];
        if (!(station.at >= 0.0f) || !(station.at < 1.0f) || !(station.at > previous)) {
            return fmt::format("The station {} is at {}; they rise from 0 to below 1", r, station.at);
        }
        const bool is_edge_over_keel = (ribbon.section == Kit_ribbon_section::ridged) || (station.lift > -station.depth);
        if (!(station.half_width > 0.0f) || !(station.depth > 0.0f) || !is_edge_over_keel || !std::isfinite(station.half_width + station.depth + station.lift)) {
            return fmt::format("The station {} has the half width {}, the lift {} and the depth {}; both are above 0, and without a midrib the edges are over the keel", r, station.half_width, station.lift, station.depth);
        }
        for (const auto& [name, size] : {std::pair{"half width", station.half_width}, std::pair{"depth", station.depth}}) {
            if (std::string refusal = check_kit_piece_size(name, ribbon.scale * size, reach); !refusal.empty()) {
                return refusal;
            }
        }
        if ((station.slot < c_kit_part_own_slot) || (station.slot > c_last_kit_part_slot)) {
            return fmt::format("The slot of the station {} is {}", r, station.slot);
        }
        previous = station.at;
    }
    return {};
}

void add_kit_frond(Kit_mesh_builder& builder, const Kit_frond& frond)
{
    constexpr std::array<float, 5> at{0.0f, 0.25f, 0.5f, 0.75f, 0.97f};
    const auto get_width = [&frond](const float s) -> float { return frond.rachis_width * (1.0f - (0.7f * s)); };
    std::optional<Kit_arc_length> length;
    if (frond.w1 == Kit_branch_w1::by_arc_length) {
        length.emplace(frond.arc.get_arc_length());
    }
    std::array<glm::vec3, 3 * at.size()> rachis{};
    std::array<float, at.size()>         ring_t{};
    std::vector<float>                   ring_w1;
    for (std::size_t k = 0; k < at.size(); ++k) {
        const Kit_leaf_arc_frame frame = frond.arc.get_frame(at[k]);
        const float              width = get_width(at[k]);
        rachis[(3 * k) + 0] = frame.center + (width * frame.side);
        rachis[(3 * k) + 1] = frame.center - (width * frame.side);
        rachis[(3 * k) + 2] = frame.center - ((1.2f * width) * frame.up);
        ring_t[k] = 1.0f - at[k]; // v 0 at the tip, 1 at the attachment
        if (length.has_value()) {
            ring_w1.push_back(length->get_share(at[k]));
        }
    }
    const Kit_leaf_arc_frame       start = frond.arc.get_frame(0.0f);
    const std::array<float, 2>     end_t{1.0f + (frond.rachis_width / frond.arc.length), 0.0f}; // the base point and the tip, by the arc's length
    constexpr std::array<float, 3> across_s{0.0f, 1.0f, 0.5f}; // the two sides, the keel: folded across
    const uint32_t first = add_loft(builder, Kit_loft{
        .points      = rachis,
        .point_count = 3,
        .first_end   = Kit_loft_end::fan,
        .last_end    = Kit_loft_end::fan,
        .first_point = start.center - (frond.rachis_width * start.along),
        .last_point  = frond.arc.get_frame(1.0f).center,
        .cell        = Kit_loft_cell::diagonal_a,
        .ring_w1     = ring_w1,
        .map         = Kit_loft_map::fitted,
        .point_s     = across_s,
        .ring_t      = ring_t,
        .end_t       = end_t
    });
    if (length.has_value()) {
        builder.set_vertex_w1(first + static_cast<uint32_t>(rachis.size()) + 1, 1.0f); // the tip
    }
    const float root = frond.leaflet_width;
    for (const Kit_leaflet_pair& pair : frond.leaflets) {
        const Kit_leaf_arc_frame frame = frond.arc.get_frame(pair.at);
        const float              inset = 0.3f * frond.rachis_width * (1.0f - (0.7f * pair.at));
        for (int side_index = 0; side_index < 2; ++side_index) {
            const float     sign      = (side_index == 0) ? 1.0f : -1.0f;
            const glm::vec3 lateral   = sign * frame.side;
            const glm::vec3 direction = (std::cos(frond.rise) * ((std::cos(pair.sweep) * lateral) + (std::sin(pair.sweep) * frame.along))) + (std::sin(frond.rise) * frame.up);
            const glm::vec3 middle    = frame.center + (inset * lateral);
            const glm::vec3 drop      = (frond.sag * pair.length) * kit_y_axis;
            const glm::vec3 face      = glm::normalize(sign * glm::cross(frame.along, direction));
            // The root's ends in the order that winds the upper faces counter-clockwise on either side of the rachis.
            const std::array<glm::vec3, 4> corners{
                middle - ((sign * root) * frame.along),
                middle + ((sign * root) * frame.along),
                middle + (pair.length * direction) - drop,
                middle + ((0.42f * pair.length) * direction) - (0.42f * drop) + ((0.6f * root) * face)
            };
            const uint32_t first_facet = builder.get_facet_count();
            const uint32_t a     = builder.add_vertex(corners[0]);
            const uint32_t b     = builder.add_vertex(corners[1]);
            const uint32_t tip   = builder.add_vertex(corners[2]);
            const uint32_t ridge = builder.add_vertex(corners[3]);
            if (length.has_value()) {
                for (const uint32_t vertex : {a, b, tip, ridge}) {
                    builder.set_vertex_w1(vertex, length->get_share(pair.at));
                }
            }
            if (frond.tip_x > 0.0f) {
                builder.set_vertex_leaf_x(tip, frond.tip_x);
                builder.set_vertex_leaf_x(ridge, 0.42f * frond.tip_x); // a and b stay 0 on the rachis
            }
            builder.add_triangle(a, b, ridge);
            builder.add_triangle(b, tip, ridge);
            builder.add_triangle(tip, a, ridge);
            builder.add_triangle(a, tip, b);
            // A leaflet is flat faced: every edge is hard.
            for (const std::array<uint32_t, 2>& edge : {std::array<uint32_t, 2>{a, b}, {b, tip}, {tip, a}, {a, ridge}, {b, ridge}, {tip, ridge}}) {
                builder.add_hard_edge(edge[0], edge[1]);
            }
            // one image per leaflet, the ridge's side its upper face.
            builder.map_fitted(first_facet, make_kit_leaf_frame(corners, middle, direction, face));
        }
    }
}

auto check_kit_frond(const Kit_frond& frond) -> std::string
{
    if (frond.leaflets.size() > c_most_leaflet_pairs) {
        return fmt::format("The frond has {} pairs of leaflets; it takes {}", frond.leaflets.size(), c_most_leaflet_pairs);
    }
    float longest = 0.0f;
    for (const Kit_leaflet_pair& pair : frond.leaflets) {
        longest = std::max(longest, pair.length);
    }
    const float reach = get_kit_reach(std::array{frond.arc.base}) + frond.arc.length + ((1.0f + std::abs(frond.sag)) * longest) + frond.rachis_width + frond.leaflet_width;
    if (std::string refusal = check_kit_piece_size("rachis width", frond.rachis_width, reach); !refusal.empty()) {
        return refusal;
    }
    if (std::string refusal = check_kit_piece_size("leaflet width", frond.leaflet_width, reach); !refusal.empty()) {
        return refusal;
    }
    if (!(frond.tip_x >= 0.0f) || !(frond.tip_x <= 1.0f)) {
        return fmt::format("The leaf coordinate {} is not in 0 to 1", frond.tip_x);
    }
    for (std::size_t k = 0; k < frond.leaflets.size(); ++k) {
        const Kit_leaflet_pair& pair = frond.leaflets[k];
        if (!(pair.at >= 0.0f) || !(pair.at <= 1.0f)) {
            return fmt::format("The pair {} is at {}; it takes 0 to 1", k, pair.at);
        }
        if (!check_kit_piece_size("length", pair.length, reach).empty()) {
            return fmt::format("The pair {} has the length {}", k, pair.length);
        }
        // Along the rachis a leaflet has no width.
        if (!std::isfinite(pair.sweep) || !(((std::cos(frond.rise) * std::cos(pair.sweep)) > 0.01f) || (std::abs(std::sin(frond.rise)) > 0.01f))) {
            return fmt::format("The leaflets of the pair {} point along the rachis: their sweep is {}", k, pair.sweep);
        }
    }
    return {};
}

void add_kit_pointed_leaf(Kit_mesh_builder& builder, const Kit_pointed_leaf& leaf)
{
    const glm::vec3& base        = leaf.base;
    const float      width       = leaf.width;
    const glm::vec3  left        = glm::normalize(glm::cross(kit_y_axis, leaf.out));
    const glm::vec3  middle      = base + ((0.42f * leaf.length) * leaf.out) + ((leaf.lift * leaf.length) * kit_y_axis);
    const glm::vec3  tip         = base + (leaf.length * leaf.out) + (((leaf.lift - leaf.droop) * leaf.length) * kit_y_axis);
    const uint32_t   first_facet = builder.get_facet_count();
    const uint32_t b = builder.add_vertex(base);
    const uint32_t l = builder.add_vertex(middle + ((0.5f * width) * left));
    const uint32_t r = builder.add_vertex(middle - ((0.5f * width) * left));
    const uint32_t k = builder.add_vertex(middle - ((0.22f * width) * kit_y_axis));
    const uint32_t t = builder.add_vertex(tip);
    // The leaf coordinate: 0 at the base, 1 at the tip.
    builder.set_vertex_leaf_x(b, 0.0f);
    builder.set_vertex_leaf_x(l, 0.5f);
    builder.set_vertex_leaf_x(r, 0.5f);
    builder.set_vertex_leaf_x(k, 0.42f);
    builder.set_vertex_leaf_x(t, 1.0f);
    builder.add_triangle(b, r, l);
    builder.add_triangle(t, l, r);
    builder.add_triangle(b, l, k);
    builder.add_triangle(b, k, r);
    builder.add_triangle(t, k, l);
    builder.add_triangle(t, r, k);
    // The outline is sharp; the top bends across l - r and the underside over its keel.
    for (const std::array<uint32_t, 2>& edge : {std::array<uint32_t, 2>{b, l}, {l, t}, {t, r}, {r, b}}) {
        builder.add_hard_edge(edge[0], edge[1]);
    }
    // Across toward the right edge, so the upper face is the top (cross(attachment - tip, across) is up).
    builder.map_fitted(first_facet, Kit_leaf_frame{.attachment = base, .tip = tip, .across = (-0.5f * width) * left});
}

auto check_kit_pointed_leaf(const Kit_pointed_leaf& leaf) -> std::string
{
    const float reach = get_kit_reach(std::array{leaf.base}) + ((1.0f + std::abs(leaf.lift) + std::abs(leaf.droop)) * leaf.length) + leaf.width;
    if (std::string refusal = check_kit_piece_size("length", leaf.length, reach); !refusal.empty()) {
        return refusal;
    }
    return check_kit_piece_size("width", leaf.width, reach);
}

void flatten_kit_points(const std::span<glm::vec3> points, const float pivot_y, const float floor_y)
{
    float lowest = pivot_y;
    for (const glm::vec3& point : points) {
        lowest = std::min(lowest, point.y);
    }
    const float scale = std::min(1.0f, (pivot_y - floor_y) / std::max(pivot_y - lowest, 1.0e-6f));
    for (glm::vec3& point : points) {
        point.y = pivot_y + (scale * (point.y - pivot_y));
    }
}

Kit_ribbon_part::Kit_ribbon_part(const Kit_ribbon& ribbon, std::vector<Kit_ribbon_station>&& stations)
    : m_stations{std::move(stations)}
    , m_ribbon  {ribbon}
{
}

void Kit_ribbon_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    float           scale  = 1.0f;
    const Kit_frame place  = take_kit_frame_scale(frame, scale);
    Kit_ribbon      ribbon = m_ribbon;
    ribbon.stations    = m_stations;
    ribbon.arc.base   *= scale;
    ribbon.arc.length *= scale;
    ribbon.scale      *= scale;
    ribbon.w1          = get_part_w1(builder, ribbon.w1);
    builder.place_from(add_kit_ribbon(builder, ribbon), place, ribbon.w1);
}

auto Kit_ribbon_part::get_slot_count() const -> std::size_t
{
    int last = c_kit_part_own_slot;
    for (const Kit_ribbon_station& station : m_stations) {
        last = std::max(last, station.slot);
    }
    return static_cast<std::size_t>(last + 1);
}

Kit_frond_part::Kit_frond_part(const Kit_frond& frond, std::vector<Kit_leaflet_pair>&& leaflets)
    : m_leaflets{std::move(leaflets)}
    , m_frond   {frond}
{
}

void Kit_frond_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    const uint32_t first = static_cast<uint32_t>(builder.get_positions().size());
    Kit_frond      frond = m_frond;
    frond.leaflets = m_leaflets;
    frond.w1       = get_part_w1(builder, frond.w1);
    add_kit_frond(builder, frond); // one image for each piece: nothing in it is a length of the piece
    builder.place_from(first, frame, frond.w1);
}

Kit_pointed_leaf_part::Kit_pointed_leaf_part(const Kit_pointed_leaf& leaf)
    : m_leaf{leaf}
{
}

void Kit_pointed_leaf_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    const uint32_t first = static_cast<uint32_t>(builder.get_positions().size());
    add_kit_pointed_leaf(builder, m_leaf);
    builder.place_from(first, frame, Kit_branch_w1::from_scope);
}

} // namespace editor
