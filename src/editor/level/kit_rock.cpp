#include "level/kit_rock.hpp"
#include "level/kit_blocks.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_shapes.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>

// Pieces of stacked convex rings whose edges keep their directions from ring to ring, so every side face is a
// planar trapezoid between two strata lines; a side whose offsets run straight up the rings is one fracture plane.

namespace editor {

namespace {

constexpr uint32_t c_least_sides = 4;  // the draws turn a side by at most 0.3 of a step, so no corner reaches half a turn
constexpr uint32_t c_most_sides  = 64;

// Edge normals of a convex polygon at rising angles around +Y; corner j lies between edges j and j + 1.
class Rock_outline
{
public:
    explicit Rock_outline(const std::span<const float> angles)
        : m_cos    (angles.size())
        , m_sin    (angles.size())
        , m_cos_gap(angles.size())
        , m_sin_gap(angles.size())
    {
        const std::size_t n = angles.size();
        for (std::size_t j = 0; j < n; ++j) {
            const std::size_t k   = (j + 1) % n;
            const float       gap = (angles[k] - angles[j]) + ((k == 0) ? kit_two_pi : 0.0f);
            m_cos[j]     = std::cos(angles[j]);
            m_sin[j]     = std::sin(angles[j]);
            m_cos_gap[j] = std::cos(gap);
            m_sin_gap[j] = std::sin(gap);
        }
    }

    [[nodiscard]] auto edge_length(const std::span<const float> offsets, const std::size_t j) const -> float
    {
        const std::size_t n = m_cos.size();
        const std::size_t k = (j + 1) % n;
        const std::size_t i = (j + n - 1) % n;
        return ((offsets[k] - (offsets[j] * m_cos_gap[j])) / m_sin_gap[j]) + ((offsets[i] - (offsets[j] * m_cos_gap[i])) / m_sin_gap[i]);
    }

    // (x, -z) of corner j.
    [[nodiscard]] auto corner(const std::span<const float> offsets, const std::size_t j) const -> glm::vec2
    {
        const std::size_t k = (j + 1) % m_cos.size();
        return glm::vec2{
            ((offsets[j] * m_sin[k]) - (offsets[k] * m_sin[j])) / m_sin_gap[j],
            ((offsets[k] * m_cos[j]) - (offsets[j] * m_cos[k])) / m_sin_gap[j]
        };
    }

    // The direction edge j runs in, counter-clockwise.
    [[nodiscard]] auto direction(const std::size_t j) const -> glm::vec2
    {
        return glm::vec2{-m_sin[j], m_cos[j]};
    }

    // Moves wanted toward base by the least share that keeps every edge at least `keep` of the base's: a min of
    // continuous terms, so the polygon stays valid and no decision depends on a float comparison.
    void limit(const std::span<const float> base, const std::span<float> wanted, const float keep) const
    {
        float share = 1.0f;
        for (std::size_t j = 0; j < base.size(); ++j) {
            const float base_length   = edge_length(base, j);
            const float wanted_length = edge_length(wanted, j);
            if (wanted_length < base_length) {
                share = std::min(share, ((1.0f - keep) * base_length) / (base_length - wanted_length));
            }
        }
        for (std::size_t j = 0; j < base.size(); ++j) {
            wanted[j] = base[j] + (share * (wanted[j] - base[j]));
        }
    }

private:
    std::vector<float> m_cos;
    std::vector<float> m_sin;
    std::vector<float> m_cos_gap; // of the angle from normal j to normal j + 1
    std::vector<float> m_sin_gap;
};

// Empty when the rings between the base and the top at 1 keep their order whatever the draws.
[[nodiscard]] auto check_rock_stations(const std::span<const Kit_rock_station> stations) -> std::string
{
    if (stations.size() < 2) {
        return fmt::format("A rock has {} stations; it takes 2 or more", stations.size());
    }
    for (std::size_t s = 0; s < stations.size(); ++s) {
        const Kit_rock_station& station = stations[s];
        if (!(station.scale > 0.0f)) {
            return fmt::format("The station {} has the scale {}", s + 1, station.scale);
        }
        // The draws move a station by up to 0.015 of the height either way.
        const float below = (s == 0) ? 0.0f : stations[s - 1].t;
        if (!((station.t - below) >= 0.04f)) {
            return fmt::format("The station {} at {} is less than 0.04 over {}", s + 1, station.t, below);
        }
    }
    return (stations.back().t != 1.0f) ? fmt::format("The last station is at {}, and the top of a rock at 1", stations.back().t) : std::string{};
}

[[nodiscard]] auto check_rock_sides(const uint32_t side_min, const uint32_t side_range, const uint32_t fracture_one_in) -> std::string
{
    if ((side_min < c_least_sides) || (side_range < 1) || (side_min > c_most_sides) || (side_range > c_most_sides) || ((side_min + side_range - 1) > c_most_sides)) {
        return fmt::format("A rock takes {} to {} sides", c_least_sides, c_most_sides);
    }
    return (fracture_one_in < 1) ? std::string{"One side in 0 is no share"} : std::string{};
}

// Past this the rounding of an angle is no longer small against the step between two sides.
[[nodiscard]] auto check_turn(const float turn) -> std::string
{
    constexpr float c_most_turn = 1.0e4f;
    return (std::abs(turn) <= c_most_turn) ? std::string{} : fmt::format("The turn is {} radians; it takes up to {} either way", turn, c_most_turn);
}

// The factors are what the form adds to the width and to the height at most.
[[nodiscard]] auto check_rock_size(
    const std::span<const Kit_rock_station> stations,
    const glm::vec3&                        origin,
    const float                             width,
    const float                             depth,
    const float                             height,
    const float                             width_factor,
    const float                             height_factor
) -> std::string
{
    float least = 1.0f;
    float most  = 1.0f;
    for (const Kit_rock_station& station : stations) {
        least = std::min(least, station.scale);
        most  = std::max(most,  station.scale);
    }
    const float across = width * std::max(depth, 1.0f) * most * width_factor;
    const float reach  = get_kit_reach(std::array{origin}) + ((across + height) * height_factor);
    for (const auto& [name, size] : {std::pair{"width", width * least}, std::pair{"depth", width * depth * least}, std::pair{"height", height}}) {
        if (std::string refusal = check_kit_piece_size(name, size, reach); !refusal.empty()) {
            return refusal;
        }
    }
    return {};
}

} // anonymous namespace

auto check_kit_rock_piece(const Kit_rock_form& form, const Kit_rock_piece& piece) -> std::string
{
    if (std::string refusal = check_rock_stations(form.stations); !refusal.empty()) {
        return refusal;
    }
    if (std::string refusal = check_rock_sides(form.side_min, form.side_range, form.fracture_one_in); !refusal.empty()) {
        return refusal;
    }
    if (!(piece.size > 0.0f) || !(form.height > 0.0f) || !(form.depth > 0.0f)) {
        return "The rock has no size";
    }
    if (std::string refusal = check_turn(piece.turn); !refusal.empty()) {
        return refusal;
    }
    if ((piece.roughness < 0.0f) || (piece.roughness > 1.0f)) {
        return fmt::format("The roughness is {}; it takes 0 to 1", piece.roughness);
    }
    if ((form.flare < 0.0f) || (form.dip < 0.0f) || (form.lean < 0.0f) || (form.top_tilt < 0.0f) || (form.crown < 0.0f)) {
        return "Flare, dip, lean, top tilt and crown are 0 or more";
    }
    const float tall = form.height * piece.size;
    return check_rock_size(form.stations, piece.origin, piece.size, form.depth, tall, 1.0f + form.flare, 1.0f + form.dip + form.lean + form.top_tilt + form.crown);
}

void add_kit_rock_piece(Kit_mesh_builder& builder, const Kit_frame& frame, Kit_random& random, const Kit_rock_form& form, const Kit_rock_piece& piece)
{
    const std::size_t side_count    = static_cast<std::size_t>(form.side_min + (random.next_u32() % form.side_range));
    const std::size_t station_count = form.stations.size();
    std::vector<float> angles(side_count);
    for (std::size_t j = 0; j < side_count; ++j) {
        const float offset = random.next_range(-0.3f, 0.3f);
        angles[j] = piece.turn + (kit_two_pi * (static_cast<float>(j) + offset) / static_cast<float>(side_count));
    }
    const Rock_outline outline{angles};

    // The footprint: tangents of an ellipse, each moved in or out.
    const float depth_draw = draw_kit_signed(random);
    const float half_x     = 0.5f * piece.size;
    const float half_z     = half_x * form.depth * (1.0f + (0.15f * depth_draw));
    std::vector<float> tangents (side_count);
    std::vector<float> footprint(side_count);
    for (std::size_t j = 0; j < side_count; ++j) {
        const float local = angles[j] - piece.turn;
        const float a     = half_x * std::cos(local);
        const float b     = half_z * std::sin(local);
        const float draw  = draw_kit_signed(random);
        tangents[j]  = std::sqrt((a * a) + (b * b));
        footprint[j] = tangents[j] * (1.0f + (0.3f * piece.roughness * draw));
    }
    outline.limit(tangents, footprint, 0.5f);

    const float height_draw = draw_kit_signed(random);
    const float height      = form.height * piece.size * (1.0f + (0.15f * height_draw));
    std::vector<float> station_y(station_count);
    for (std::size_t s = 0; s < station_count; ++s) {
        const float draw = draw_kit_signed(random);
        const float t    = form.stations[s].t + (((s + 1) < station_count) ? (0.015f * piece.roughness * draw) : 0.0f);
        station_y[s] = t * height;
    }

    std::vector<uint32_t> fracture     (side_count);
    std::vector<float>    fracture_foot(side_count);
    std::vector<float>    fracture_top (side_count);
    std::vector<float>    trend        (side_count); // the other sides stand steeper or slope in earlier
    for (std::size_t j = 0; j < side_count; ++j) {
        fracture[j]      = ((random.next_u32() % form.fracture_one_in) == 0u) ? 1u : 0u;
        fracture_foot[j] = random.next_range(0.92f, 1.02f);
        fracture_top[j]  = random.next_range(0.75f, 1.30f);
        trend[j]         = draw_kit_signed(random);
    }

    const Kit_rock_station& first_station = form.stations.front();
    const Kit_rock_station& last_station  = form.stations.back();
    std::vector<float>     ring_base(side_count);
    std::vector<float>     ring     (side_count);
    std::vector<glm::vec2> corners  (station_count * side_count);
    for (std::size_t s = 0; s < station_count; ++s) {
        const Kit_rock_station& station = form.stations[s];
        const float         along   = (station.t - first_station.t) / (1.0f - first_station.t);
        for (std::size_t j = 0; j < side_count; ++j) {
            const float noise    = draw_kit_signed(random);
            const float straight = (first_station.scale * fracture_foot[j]) + (along * ((last_station.scale * fracture_top[j]) - (first_station.scale * fracture_foot[j])));
            ring_base[j] = footprint[j] * station.scale;
            const float worn = station.scale + (piece.roughness * ((0.35f * trend[j] * along) + (0.08f * noise)));
            ring[j]      = footprint[j] * ((fracture[j] != 0u) ? straight : worn);
        }
        outline.limit(ring_base, ring, 0.45f);
        for (std::size_t j = 0; j < side_count; ++j) {
            corners[(s * side_count) + j] = outline.corner(ring, j);
        }
    }

    // The strata dip and the piece leans: one affine map of the rings, so the faces stay planar.
    const float     reach      = 1.8f * half_x;
    const float     dip_angle  = random.next_range(0.0f, kit_two_pi);
    const float     dip_amount = std::min(form.dip * piece.roughness, 0.6f * station_y.front() / reach);
    const glm::vec2 dip        = dip_amount * glm::vec2{std::cos(dip_angle), std::sin(dip_angle)};
    const float     lean_angle = random.next_range(0.0f, kit_two_pi);
    const float     lean_draw  = random.next_unit();
    const glm::vec2 lean       = (form.lean * piece.roughness * lean_draw) * glm::vec2{std::cos(lean_angle), std::sin(lean_angle)};
    const auto place = [&piece, &dip, &lean](const glm::vec2 corner, const float y) -> glm::vec3 {
        return piece.origin + glm::vec3{corner.x + (lean.x * y), y + glm::dot(dip, corner), -(corner.y + (lean.y * y))};
    };

    // The base ring: the lowest level's side planes, flaring downward, cut by the ground.
    const float flare_rate = form.flare * first_station.scale / station_y.front();
    std::vector<glm::vec3> points;
    points.reserve((station_count + 1) * side_count);
    for (std::size_t j = 0; j < side_count; ++j) {
        const glm::vec2 above = corners[j];
        const glm::vec2 grow  = outline.corner(footprint, j);
        const float     drop  = (station_y.front() + glm::dot(dip, above)) / (1.0f - (flare_rate * glm::dot(dip, grow)));
        glm::vec3 point = place(above + ((drop * flare_rate) * grow), station_y.front() - drop);
        point.y = piece.origin.y;
        points.push_back(point);
    }
    // The top face tilts by itself, within the room the last band gives it.
    const std::size_t top        = station_count - 1;
    const float       top_room   = station_y[top] - station_y[top - 1];
    const float       tilt_angle = random.next_range(0.0f, kit_two_pi);
    const float       tilt_draw  = random.next_range(0.5f, 1.0f);
    const float       tilt_slope = std::min(form.top_tilt * piece.roughness * tilt_draw, 0.6f * top_room / (reach * last_station.scale));
    const glm::vec2   tilt       = tilt_slope * glm::vec2{std::cos(tilt_angle), std::sin(tilt_angle)};
    for (std::size_t s = 0; s < station_count; ++s) {
        for (std::size_t j = 0; j < side_count; ++j) {
            const glm::vec2 corner = corners[(s * side_count) + j];
            points.push_back(place(corner, station_y[s] + ((s == top) ? glm::dot(tilt, corner) : 0.0f)));
        }
    }

    for (glm::vec3& point : points) {
        point = frame.at(point);
    }

    // The bands between the rings are planar quads; under the tilted top the sides are no planes, so triangles. The base
    // and a flat top keep their outlines sharp.
    std::vector<Kit_loft_cell> cells(station_count * side_count, Kit_loft_cell::quad);
    std::fill(cells.end() - static_cast<std::ptrdiff_t>(side_count), cells.end(), Kit_loft_cell::diagonal_a);
    glm::vec3 apex{0.0f};
    if (form.crown > 0.0f) {
        // An apex inside the top ring: its corners' mean drawn toward two of them.
        const float toward_a = random.next_range(0.0f, 0.35f);
        const float toward_b = random.next_range(0.0f, 0.35f);
        glm::vec3 mean{0.0f};
        for (std::size_t j = 0; j < side_count; ++j) {
            mean += points[(station_count * side_count) + j];
        }
        mean /= static_cast<float>(side_count);
        const glm::vec3 a = points[station_count * side_count];
        const glm::vec3 b = points[(station_count * side_count) + (side_count / 2)];
        apex = mean + (toward_a * (a - mean)) + (toward_b * (b - mean)) + ((form.crown * height) * frame.y);
    }
    const bool crowned = (form.crown > 0.0f);
    // Each column at its widest cell and each band at its longest: the sides and the strata differ.
    std::vector<float> point_s;
    std::vector<float> ring_t;
    const float around_length = get_kit_widest_cell_s(points, static_cast<int>(side_count), Kit_loft_wrap::closed, point_s);
    get_kit_longest_cell_t(points, static_cast<int>(side_count), ring_t);
    add_loft(builder, Kit_loft{
        .points        = points,
        .point_count   = static_cast<int>(side_count),
        .first_end     = Kit_loft_end::polygon,
        .last_end      = crowned ? Kit_loft_end::fan : Kit_loft_end::polygon,
        .last_point    = apex,
        .cells         = cells,
        .around_length = around_length,
        .point_s       = point_s,
        .ring_t        = ring_t,
        .seam_point    = get_kit_loft_texture_seam_point(points, static_cast<int>(side_count)),
        .flat_frame    = get_kit_flat_frame(frame)
    });
}

auto get_kit_rock_draw_count(Kit_random random, const Kit_rock_form& form) -> int
{
    const int sides    = static_cast<int>(form.side_min + (random.next_u32() % form.side_range));
    const int stations = static_cast<int>(form.stations.size());
    // By piece: sides, depth, height, dip, lean (2) and top tilt (2); by station: its height; by side: its angle,
    // footprint and fracture (4); by side of a station: its noise; and the two of an apex.
    return 8 + stations + (sides * (6 + stations)) + ((form.crown > 0.0f) ? 2 : 0);
}

Kit_rock_part::Kit_rock_part(std::vector<Kit_rock_station>&& stations, const Kit_rock_form& form, const Kit_rock_piece& piece, const Kit_random& random)
    : m_stations{std::move(stations)}
    , m_form    {form}
    , m_piece   {piece}
    , m_random  {random}
{
    m_form.stations = {};
}

void Kit_rock_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    Kit_rock_form form = m_form;
    form.stations = m_stations;
    Kit_random random = m_random;
    add_kit_rock_piece(builder, frame, random, form, m_piece);
}

auto check_kit_stone(const Kit_stone_form& form, const Kit_stone_piece& piece) -> std::string
{
    if (std::string refusal = check_rock_stations(form.stations); !refusal.empty()) {
        return refusal;
    }
    if (std::string refusal = check_rock_sides(form.side_min, form.side_range, form.fracture_one_in); !refusal.empty()) {
        return refusal;
    }
    if (!(piece.size > 0.0f) || !(piece.height > 0.0f) || !(form.base_scale > 0.0f)) {
        return "The stone has no size";
    }
    if (std::string refusal = check_turn(piece.turn); !refusal.empty()) {
        return refusal;
    }
    if (!(form.depth > 0.0f) || (form.depth > 2.0f)) {
        return fmt::format("The depth is {}; it takes more than 0 to 2", form.depth);
    }
    if ((piece.roughness < 0.0f) || (piece.roughness > 1.0f) || (form.variation < 0.0f) || (form.variation > 1.0f)) {
        return fmt::format("The roughness is {} and the variation {}; each takes 0 to 1", piece.roughness, form.variation);
    }
    if ((form.chamfer_min < 0.01f) || (form.chamfer_max < form.chamfer_min) || (form.chamfer_max > 0.45f)) {
        return fmt::format("The chamfers are from {} to {}; they take 0.01 to 0.45", form.chamfer_min, form.chamfer_max);
    }
    if ((form.dip < 0.0f) || (form.lean < 0.0f) || (form.top_tilt < 0.0f) || (form.crown < 0.0f)) {
        return "Dip, lean, top tilt and crown are 0 or more";
    }
    return check_rock_size(form.stations, piece.origin, piece.size, form.depth, piece.height, 1.0f + form.base_scale + form.variation, 1.0f + form.dip + form.lean + form.top_tilt + form.crown);
}

void add_kit_stone(Kit_mesh_builder& builder, const Kit_frame& frame, Kit_random& random, const Kit_stone_form& form, const Kit_stone_piece& piece)
{
    const std::size_t side_count    = static_cast<std::size_t>(form.side_min + (random.next_u32() % form.side_range));
    const std::size_t station_count = form.stations.size();
    const std::size_t ring_size     = 2 * side_count;
    std::vector<float> angles(side_count);
    for (std::size_t j = 0; j < side_count; ++j) {
        const float offset = random.next_range(-0.28f, 0.28f);
        angles[j] = piece.turn + (kit_two_pi * (static_cast<float>(j) + offset) / static_cast<float>(side_count));
    }
    const Rock_outline outline{angles};

    // The footprint: tangents of an ellipse, each moved in or out.
    const float depth_draw = draw_kit_signed(random);
    const float half_x     = 0.5f * piece.size;
    const float half_z     = half_x * form.depth * (1.0f + (0.12f * depth_draw));
    std::vector<float> tangents (side_count);
    std::vector<float> footprint(side_count);
    for (std::size_t j = 0; j < side_count; ++j) {
        const float local = angles[j] - piece.turn;
        const float a     = half_x * std::cos(local);
        const float b     = half_z * std::sin(local);
        const float draw  = draw_kit_signed(random);
        tangents[j]  = std::sqrt((a * a) + (b * b));
        footprint[j] = tangents[j] * (1.0f + (form.variation * piece.roughness * draw));
    }
    outline.limit(tangents, footprint, 0.5f);

    std::vector<uint32_t> fracture     (side_count);
    std::vector<float>    fracture_foot(side_count);
    std::vector<float>    fracture_top (side_count);
    std::vector<float>    trend        (side_count); // the other sides stand steeper or slope in earlier
    std::vector<float>    chamfer      (side_count);
    for (std::size_t j = 0; j < side_count; ++j) {
        fracture[j]      = ((random.next_u32() % form.fracture_one_in) == 0u) ? 1u : 0u;
        fracture_foot[j] = random.next_range(0.94f, 1.02f);
        fracture_top[j]  = random.next_range(0.75f, 1.25f);
        trend[j]         = draw_kit_signed(random);
        chamfer[j]       = random.next_range(form.chamfer_min, form.chamfer_max);
    }

    // Ring 0 is the base, ring s + 1 station s: per ring the outline's corners, each cut by its chamfer.
    const Kit_rock_station& first_station = form.stations.front();
    const Kit_rock_station& last_station  = form.stations.back();
    std::vector<float>     ring_base(side_count);
    std::vector<float>     ring     (side_count);
    std::vector<glm::vec2> plan     ((station_count + 1) * ring_size);
    std::vector<float>     ring_y   (station_count + 1, 0.0f);
    for (std::size_t r = 0; r <= station_count; ++r) {
        const float t      = (r == 0) ? 0.0f : form.stations[r - 1].t;
        const float scale  = (r == 0) ? form.base_scale : form.stations[r - 1].scale;
        const float along  = std::max(t - first_station.t, 0.0f) / (1.0f - first_station.t);
        const float foot   = form.base_scale + ((first_station.scale - form.base_scale) * std::min(t / first_station.t, 1.0f));
        const float y_draw = draw_kit_signed(random);
        ring_y[r] = piece.height * (t + (((r > 0) && (r < station_count)) ? (0.015f * piece.roughness * y_draw) : 0.0f));
        for (std::size_t j = 0; j < side_count; ++j) {
            const float noise    = draw_kit_signed(random);
            const float straight = (foot * fracture_foot[j]) + (along * ((last_station.scale * fracture_top[j]) - (foot * fracture_foot[j])));
            const float worn     = scale + (piece.roughness * form.variation * ((1.1f * trend[j] * along) + (0.25f * noise)));
            ring_base[j] = footprint[j] * scale;
            ring[j]      = footprint[j] * ((fracture[j] != 0u) ? straight : worn);
        }
        outline.limit(ring_base, ring, 0.45f);
        for (std::size_t j = 0; j < side_count; ++j) {
            const std::size_t k      = (j + 1) % side_count;
            const glm::vec2   corner = outline.corner(ring, j);
            const float       cut    = chamfer[j] * std::min(outline.edge_length(ring, j), outline.edge_length(ring, k));
            plan[(r * ring_size) + (2 * j)]     = corner - (cut * outline.direction(j));
            plan[(r * ring_size) + (2 * j) + 1] = corner + (cut * outline.direction(k));
        }
    }

    // The strata dip and the stone leans: one affine map of the rings, so the faces stay planar. Its top face tilts by
    // itself within the room the last band gives it.
    const float     reach      = piece.size;
    const float     dip_angle  = random.next_range(0.0f, kit_two_pi);
    const float     dip_amount = std::min(form.dip * piece.roughness, (0.45f * ring_y[1]) / reach);
    const glm::vec2 dip        = dip_amount * glm::vec2{std::cos(dip_angle), std::sin(dip_angle)};
    const float     lean_angle = random.next_range(0.0f, kit_two_pi);
    const float     lean_draw  = random.next_unit();
    const glm::vec2 lean       = (form.lean * piece.roughness * lean_draw) * glm::vec2{std::cos(lean_angle), std::sin(lean_angle)};
    const float     top_room   = ring_y[station_count] - ring_y[station_count - 1];
    const float     tilt_angle = random.next_range(0.0f, kit_two_pi);
    const float     tilt_draw  = random.next_range(0.5f, 1.0f);
    const float     tilt_slope = std::min(form.top_tilt * piece.roughness * tilt_draw, (0.45f * top_room) / (reach * last_station.scale));
    const glm::vec2 tilt       = tilt_slope * glm::vec2{std::cos(tilt_angle), std::sin(tilt_angle)};
    const float     toward_a   = random.next_range(0.0f, 0.35f);
    const float     toward_b   = random.next_range(0.0f, 0.35f);
    std::vector<glm::vec3> points;
    points.reserve(plan.size() + 1);
    for (std::size_t r = 0; r <= station_count; ++r) {
        for (std::size_t i = 0; i < ring_size; ++i) {
            const glm::vec2 corner = plan[(r * ring_size) + i];
            const float     y      = ring_y[r] + glm::dot(dip, corner) + ((r == station_count) ? glm::dot(tilt, corner) : 0.0f);
            points.push_back(glm::vec3{corner.x + (lean.x * y), y, -(corner.y + (lean.y * y))});
        }
    }
    // The base ring: the lowest band's side planes cut by the ground.
    for (std::size_t i = 0; i < ring_size; ++i) {
        const glm::vec3 above = points[ring_size + i];
        glm::vec3&      base  = points[i];
        base   = base + ((-base.y / (above.y - base.y)) * (above - base));
        base.y = 0.0f;
    }
    const bool crowned = (form.crown > 0.0f);
    if (crowned) {
        // An apex inside the top ring: its corners' mean drawn toward two of them.
        const std::size_t top = station_count * ring_size;
        glm::vec3 mean{0.0f};
        for (std::size_t i = 0; i < ring_size; ++i) {
            mean += points[top + i];
        }
        mean /= static_cast<float>(ring_size);
        points.push_back(mean + (toward_a * (points[top] - mean)) + (toward_b * (points[top + side_count] - mean)) + glm::vec3{0.0f, form.crown * piece.height, 0.0f});
    }

    if (piece.tilt != 0.0f) {
        // Turned about a level axis, then lifted so its lowest point rests at the origin's height.
        const glm::vec3 axis   = get_kit_around_y(piece.tilt_azimuth);
        const float     cosine = std::cos(piece.tilt);
        const float     sine   = std::sin(piece.tilt);
        float lowest = 1.0e6f;
        for (glm::vec3& point : points) {
            point  = (cosine * point) + (sine * glm::cross(axis, point)) + (((1.0f - cosine) * glm::dot(axis, point)) * axis);
            lowest = std::min(lowest, point.y);
        }
        for (glm::vec3& point : points) {
            point.y -= lowest;
        }
    }

    // The rings, the first the flat base; a crown's apex follows them. Under a tilted top the last band's sides are no
    // planes and stay triangles; the flat base and a flat top keep their outlines sharp.
    const std::size_t ring_count_total = station_count + 1;
    for (glm::vec3& point : points) {
        point = frame.at(piece.origin + point);
    }
    const uint32_t n      = static_cast<uint32_t>(ring_size);
    const uint32_t bands  = static_cast<uint32_t>(station_count);
    const bool     tilted = (form.top_tilt > 0.0f);
    std::vector<Kit_loft_cell> cells(static_cast<std::size_t>(bands) * n, Kit_loft_cell::quad);
    if (tilted) {
        std::fill(cells.end() - static_cast<std::ptrdiff_t>(n), cells.end(), Kit_loft_cell::diagonal_a);
    }
    const std::span<const glm::vec3> ring_points = std::span<const glm::vec3>{points}.first(ring_count_total * ring_size);
    // Each column at its widest cell and each band at its longest: the rings' sides and chamfers differ.
    std::vector<float> point_s;
    std::vector<float> ring_t;
    const float around_length = get_kit_widest_cell_s(ring_points, static_cast<int>(ring_size), Kit_loft_wrap::closed, point_s);
    get_kit_longest_cell_t(ring_points, static_cast<int>(ring_size), ring_t);
    add_loft(builder, Kit_loft{
        .points        = ring_points,
        .point_count   = static_cast<int>(ring_size),
        .first_end     = Kit_loft_end::polygon,
        .last_end      = crowned ? Kit_loft_end::fan : Kit_loft_end::polygon,
        .last_point    = crowned ? points.back() : glm::vec3{0.0f},
        .cells         = cells,
        .around_length = around_length,
        .point_s       = point_s,
        .ring_t        = ring_t,
        .seam_point    = get_kit_loft_texture_seam_point(ring_points, static_cast<int>(ring_size)),
        .flat_frame    = get_kit_flat_frame(frame)
    });
}

auto get_kit_stone_draw_count(Kit_random random, const Kit_stone_form& form) -> int
{
    const int sides = static_cast<int>(form.side_min + (random.next_u32() % form.side_range));
    const int rings = static_cast<int>(form.stations.size()) + 1;
    // By stone: sides, depth, dip, lean (2), top tilt (2) and the two of an apex; by side: its angle, footprint, fracture
    // (4) and chamfer; by ring: its height; by side of a ring: its noise.
    return 9 + (7 * sides) + (rings * (1 + sides));
}

Kit_stone_part::Kit_stone_part(std::vector<Kit_rock_station>&& stations, const Kit_stone_form& form, const Kit_stone_piece& piece, const Kit_random& random)
    : m_stations{std::move(stations)}
    , m_form    {form}
    , m_piece   {piece}
    , m_random  {random}
{
    m_form.stations = {};
}

void Kit_stone_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    Kit_stone_form form = m_form;
    form.stations = m_stations;
    Kit_random random = m_random;
    add_kit_stone(builder, frame, random, form, m_piece);
}

} // namespace editor
