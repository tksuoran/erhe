#include "level/kit_blocks.hpp"
#include "level/kit_check_text.hpp"
#include "level/kit_geometry.hpp"
#include "level/kit_shape_checks.hpp"
#include "level/kit_shapes.hpp"
#include "level/kit_light.hpp"
#include "level/kit_mesh_builder.hpp"

#include <fmt/format.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The last four shapes of the build order of doc/plans/level_kit_extra_shapes.md (doc/editor/level_tools.md).
// A mesh's topology follows from its integer values; floats and the seed only move vertices.

namespace editor {

namespace {


// A ratio parameter within its own range.
[[nodiscard]] auto make_share_parameter(const char* name, const char* description, const float default_value, const float min_value, const float max_value) -> Kit_parameter
{
    Kit_parameter parameter = make_ratio_parameter(name, description, default_value);
    parameter.float_min = min_value;
    parameter.float_max = max_value;
    return parameter;
}

[[nodiscard]] auto make_base_connector() -> Kit_connector
{
    return Kit_connector{.name = "base", .position = glm::vec3{0.0f}, .outward = glm::vec3{0.0f, -1.0f, 0.0f}, .up = glm::vec3{0.0f, 0.0f, 1.0f}};
}

// A rope along the centers: a tube of four corners (down, toward -Z, up, toward +Z) between two end faces. Each
// stretch is a sheared box, so its faces are planar wherever the centers lie; it shades round between its ends.
void add_rope(Kit_mesh_builder& builder, const std::span<const glm::vec3> centers, const float half, const uint32_t slot)
{
    std::vector<Kit_sweep_station> stations;
    stations.reserve(centers.size());
    for (const glm::vec3& center : centers) {
        stations.push_back(Kit_sweep_station{.center = center, .side = -half * kit_z_axis, .up = half * kit_y_axis});
    }
    const std::array<glm::vec2, 4> section{{{0.0f, -1.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {-1.0f, 0.0f}}};
    builder.set_slot(slot);
    add_sweep(builder, Kit_sweep{.stations = stations, .section = section, .shading = Kit_loft_shading::smooth});
}

//
// Garland: a wire sagging between its two ends with a bulb, a flag or a paper lantern hanging at every point along
// it, a ribbon at each end, and a light at mid span.
//

constexpr uint32_t garland_metal_slot = 0;
constexpr uint32_t garland_glow_slot  = 1;
constexpr uint32_t garland_cloth_slot = 2;
constexpr int      garland_count_min  = 3;
constexpr int      garland_count_max  = 24;
constexpr int      garland_round      = 6;     // points around a bulb and a paper lantern
constexpr float    garland_lamp       = 0.07f; // size of the lamp under a garland of flags
constexpr float    garland_widest     = 0.9f;  // of the pitch: a bulb or a paper lantern is no wider, so two never touch

enum class Garland_item : unsigned int { bulb = 0, flag, paper_lantern };

[[nodiscard]] auto get_garland_item(const std::string_view name) -> Garland_item
{
    if (name == "flag") {
        return Garland_item::flag;
    }
    if (name == "paper_lantern") {
        return Garland_item::paper_lantern;
    }
    return Garland_item::bulb;
}

class Garland_form
{
public:
    explicit Garland_form(const Kit_parameter_values& values)
        : item {get_garland_item(values.get_enum("item"))}
        , count{std::clamp(values.get_int("count"), garland_count_min, garland_count_max)}
        , span {values.get_float("span")}
        , sag  {values.get_float("sag") * span}
    {
        pitch = span / static_cast<float>(count + 1);
        wire  = std::clamp(0.003f * span, 0.006f, 0.012f);
        if (item == Garland_item::bulb) {
            size  = std::min(std::clamp(0.45f * pitch, 0.04f, 0.1f), garland_widest * pitch); // as wide as its size
            depth = 1.5f * size;
        } else if (item == Garland_item::flag) {
            size  = std::min(0.42f * pitch, 0.3f);
            depth = 1.8f * size;
        } else {
            size  = std::min(std::clamp(0.45f * pitch, 0.05f, 0.16f), garland_widest * pitch / 1.6f); // 1.6 sizes wide
            depth = 1.6f * size;
        }
        // The lowest point: the item nearest the middle, or the lamp under the flags.
        const float nearest = ((count % 2) == 1) ? 0.0f : (0.5f * pitch);
        float low = get_drop(nearest) - depth;
        if (item == Garland_item::flag) {
            low = std::min(low, -get_lamp_depth());
        }
        middle = -low;
    }

    // How far the wire lies over its middle at x.
    [[nodiscard]] auto get_drop(const float x) const -> float
    {
        const float share = 2.0f * x / span;
        return sag * share * share;
    }
    // The wire's height at x.
    [[nodiscard]] auto get_wire(const float x) const -> float
    {
        return middle + get_drop(x);
    }
    [[nodiscard]] auto get_x(const int i) const -> float
    {
        return (-0.5f * span) + (pitch * static_cast<float>(i));
    }
    // How far the lamp of a garland of flags hangs under the wire's middle.
    [[nodiscard]] auto get_lamp_depth() const -> float
    {
        return depth + 0.04f + (1.5f * garland_lamp);
    }
    // The light: at mid span beside what hangs there, toward +Z.
    [[nodiscard]] auto get_light() const -> glm::vec3
    {
        const float under = (item == Garland_item::flag) ? (get_lamp_depth() - (0.6f * garland_lamp)) : (0.6f * depth);
        return glm::vec3{0.0f, get_wire(0.0f) - under, 0.22f};
    }

    Garland_item item  {Garland_item::bulb};
    int          count {8};
    float        span  {0.0f};
    float        sag   {0.0f}; // of the wire's middle under its ends
    float        pitch {0.0f}; // from an item to the next
    float        wire  {0.0f}; // half the wire's thickness
    float        size  {0.0f}; // of an item
    float        depth {0.0f}; // how far an item hangs under the wire
    float        middle{0.0f}; // the wire's height at mid span
};

// A bulb hanging from `top` in a socket: `size` its radius.
void add_garland_bulb(Kit_mesh_builder& builder, const glm::vec3& top, const float size)
{
    builder.set_slot(garland_metal_slot);
    builder.add_box(Kit_frame{}, top - glm::vec3{0.3f * size, 0.5f * size, 0.3f * size}, top + glm::vec3{0.3f * size, 0.0f, 0.3f * size});
    // Turned upside down: the lathe's rings run down to the bulb's point.
    const Kit_frame down{.origin = top, .x = kit_x_axis, .y = -kit_y_axis, .z = -kit_z_axis};
    const std::array<Kit_lathe_ring, 3> rings{{{0.22f * size, 0.4f * size}, {0.5f * size, 0.8f * size}, {0.45f * size, 1.15f * size}}};
    builder.set_slot(garland_glow_slot);
    add_lathe(builder, down, Kit_lathe{.rings = rings, .segments = garland_round, .top = Kit_lathe_cap::point, .top_y = 1.5f * size});
}

void generate_garland(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const Garland_form form{values};
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    std::vector<glm::vec3> centers;
    for (int i = 0; i <= (form.count + 1); ++i) {
        const float x = form.get_x(i);
        centers.push_back(glm::vec3{x, form.get_wire(x), 0.0f});
    }
    add_rope(builder, centers, form.wire, garland_metal_slot);
    const float s = form.size;
    for (int i = 1; i <= form.count; ++i) {
        const glm::vec3 top = centers[static_cast<std::size_t>(i)];
        if (form.item == Garland_item::bulb) {
            add_garland_bulb(builder, top, s);
        } else if (form.item == Garland_item::flag) {
            // A pennant: its upper edge along the wire, its point down.
            const std::array<glm::vec3, 3> outline{{
                top + glm::vec3{-s, 0.3f * form.wire, 0.003f}, top + glm::vec3{0.0f, -form.depth, 0.003f}, top + glm::vec3{s, 0.3f * form.wire, 0.003f}
            }};
            builder.set_slot(garland_cloth_slot);
            add_extrusion(builder, Kit_extrusion{.outline = outline, .depth = glm::vec3{0.0f, 0.0f, -0.006f}});
        } else {
            // A paper lantern on a cord under a cap.
            builder.set_slot(garland_metal_slot);
            builder.add_box(Kit_frame{}, top - glm::vec3{0.04f * s, 0.34f * s, 0.04f * s}, top + glm::vec3{0.04f * s, 0.0f, 0.04f * s}, make_kit_box_map_along(Kit_axis::y));
            builder.add_box(Kit_frame{}, top - glm::vec3{0.32f * s, 0.46f * s, 0.32f * s}, top + glm::vec3{0.32f * s, -0.3f * s, 0.32f * s});
            const Kit_frame down{.origin = top, .x = kit_x_axis, .y = -kit_y_axis, .z = -kit_z_axis};
            const std::array<Kit_lathe_ring, 4> rings{{{0.36f * s, 0.42f * s}, {0.8f * s, 0.76f * s}, {0.8f * s, 1.26f * s}, {0.36f * s, 1.6f * s}}};
            builder.set_slot(garland_glow_slot);
            add_lathe(builder, down, Kit_lathe{.rings = rings, .segments = garland_round});
        }
    }
    if (form.item == Garland_item::flag) {
        // The lamp at mid span, on a cord under the flags.
        const glm::vec3 top{0.0f, form.get_wire(0.0f) - form.depth - 0.04f, 0.0f};
        builder.set_slot(garland_metal_slot);
        builder.add_box(Kit_frame{}, glm::vec3{-0.005f, top.y - (0.2f * garland_lamp), -0.005f}, glm::vec3{0.005f, form.get_wire(0.0f) - form.wire, 0.005f}, make_kit_box_map_along(Kit_axis::y));
        add_garland_bulb(builder, top, garland_lamp);
    }
    // Two ends of a ribbon hang from each end of the wire.
    builder.set_slot(garland_cloth_slot);
    const float ribbon = std::min({0.35f, (0.8f * form.sag) + 0.1f, 0.7f * (form.middle + form.sag)});
    for (const float side : {-1.0f, 1.0f}) {
        const glm::vec3 end = (side < 0.0f) ? centers.front() : centers.back();
        for (const float lean : {0.12f, 0.4f}) {
            const Kit_frame place = make_kit_frame_leaning(end - glm::vec3{side * 0.03f, 0.0f, 0.0f}, glm::vec2{side * lean, 0.3f * (lean - 0.26f)});
            builder.add_box(place, glm::vec3{-0.02f, -ribbon * (1.2f - lean), -0.003f}, glm::vec3{0.02f, 0.5f * form.wire, 0.003f}, make_kit_box_map_along(Kit_axis::y));
        }
    }
    builder.write(mesh);
}

//
// Rope bridge: planks across two ropes that hang in a parabola between its two ends, under two hand ropes on
// hangers, between two posts at each end. A loose plank lies on the next one.
//

constexpr uint32_t bridge_wood_slot  = 0;
constexpr uint32_t bridge_cloth_slot = 1;
constexpr int      bridge_plank_min  = 4;
constexpr int      bridge_plank_max  = 64;
constexpr int      bridge_stretches  = 15;    // of a rope: odd, so two points lie beside the middle
constexpr float    bridge_plank      = 0.2f;  // width of a plank along the bridge
constexpr float    bridge_thick      = 0.04f; // thickness of a plank
constexpr float    bridge_rope       = 0.02f; // half a rope's thickness

class Bridge_form
{
public:
    explicit Bridge_form(const Kit_parameter_values& values)
        : span  {values.get_float("span")}
        , half_w{0.5f * values.get_float("width")}
        , sag   {values.get_float("sag") * span}
        , gap   {values.get_float("plank_gap")}
        , rail  {values.get_float("rail_height")}
        , loose {values.get_float("missing")}
    {
        planks = std::clamp(static_cast<int>(std::lround(span / (bridge_plank + gap))), bridge_plank_min, bridge_plank_max);
        pitch  = span / static_cast<float>(planks);
        // The lowest point: the deck ropes beside the middle, or the posts' feet.
        const float beside = 0.5f * span / static_cast<float>(bridge_stretches);
        const float ropes  = get_drop(beside) - bridge_thick - (2.0f * bridge_rope);
        const float posts  = sag - 0.12f;
        middle = -std::min(ropes, posts);
    }

    // How far the walking surface lies over its middle at x, and its height there.
    [[nodiscard]] auto get_drop(const float x) const -> float
    {
        const float share = 2.0f * x / span;
        return sag * share * share;
    }
    [[nodiscard]] auto get_deck(const float x) const -> float
    {
        return middle + get_drop(x);
    }
    // The walking surface's rise for each meter along the bridge at x.
    [[nodiscard]] auto get_slope(const float x) const -> float
    {
        return 8.0f * sag * x / (span * span);
    }
    [[nodiscard]] auto get_plank_x(const int i) const -> float
    {
        return (-0.5f * span) + (pitch * (static_cast<float>(i) + 0.5f));
    }
    // The widest gap the agent steps over: between two planks, or where a plank is loose.
    [[nodiscard]] auto get_widest_gap() const -> float
    {
        const float between = pitch - get_plank_width();
        return (loose > 0.0f) ? (get_plank_width() + (2.0f * between)) : between;
    }
    [[nodiscard]] auto get_plank_width() const -> float
    {
        return pitch * bridge_plank / (bridge_plank + gap);
    }

    float span  {0.0f};
    float half_w{0.0f};
    float sag   {0.0f}; // of the deck's middle under its ends
    float gap   {0.0f};
    float rail  {0.0f};
    float loose {0.0f}; // share of planks that lie loose
    int   planks{4};
    float pitch {0.0f}; // a plank and its gap
    float middle{0.0f}; // the walking surface's height at mid span
};

void generate_rope_bridge(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const Bridge_form form{values};
    const float half_l = 0.5f * form.span;
    const float wide   = form.get_plank_width();
    Kit_random random{values.get_seed()};
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    builder.set_slot(bridge_wood_slot);
    bool before = false; // the plank before lies loose
    for (int i = 0; i < form.planks; ++i) {
        const float chance = random.next_unit();
        const float shift  = 0.02f * draw_kit_signed(random);
        const float low    = 0.008f * random.next_unit();
        const float turn   = random.next_range(0.25f, 0.6f);
        const float way    = (random.next_unit() < 0.5f) ? -1.0f : 1.0f;
        // A loose plank: not the first two, not the last two, and never two in a row.
        const bool  is_loose = (chance < form.loose) && !before && (i > 1) && (i < (form.planks - 2));
        before = is_loose;
        if (!is_loose) {
            const float x = form.get_plank_x(i);
            const Kit_frame place = make_kit_frame_rising(glm::vec3{x, form.get_deck(x) - low, shift}, form.get_slope(x));
            builder.add_box(place, glm::vec3{-0.5f * wide, -bridge_thick, -form.half_w}, glm::vec3{0.5f * wide, 0.0f, form.half_w}, make_kit_box_map_along(Kit_axis::z));
        } else {
            // It lies turned on the next plank, raised by the deck's curvature at its corners' reach so they stay over it.
            const float x     = form.get_plank_x(i + 1) - (0.2f * wide);
            const float slope = form.get_slope(x);
            const float c     = std::cos(way * turn);
            const float s     = std::sin(way * turn);
            const float reach = (0.5f * wide * std::abs(c)) + (form.half_w * std::abs(s));
            const float bend  = form.get_drop(reach);
            const Kit_frame place{.origin = glm::vec3{x, form.get_deck(x) + bend + bridge_thick + 0.004f, shift}, .x = glm::vec3{c, slope * c, -s}, .y = kit_y_axis, .z = glm::vec3{s, slope * s, c}};
            builder.add_box(place, glm::vec3{-0.5f * wide, -bridge_thick, -form.half_w}, glm::vec3{0.5f * wide, 0.0f, form.half_w}, make_kit_box_map_along(Kit_axis::z));
        }
    }
    // The ropes: two under the planks and two hand ropes, which hang a little deeper than the deck.
    const auto get_hand = [&form, half_l](const float x) -> float {
        const float share = x / half_l;
        return form.get_deck(x) + (form.rail * (0.78f + (0.22f * share * share)));
    };
    for (const float side : {-1.0f, 1.0f}) {
        std::vector<glm::vec3> deck;
        std::vector<glm::vec3> hand;
        for (int k = 0; k <= bridge_stretches; ++k) {
            const float x = -half_l + (form.span * static_cast<float>(k) / static_cast<float>(bridge_stretches));
            deck.push_back(glm::vec3{x, form.get_deck(x) - bridge_thick - bridge_rope, side * 0.84f * form.half_w});
            hand.push_back(glm::vec3{x, get_hand(x), side * form.half_w});
        }
        add_rope(builder, deck, bridge_rope, bridge_cloth_slot);
        add_rope(builder, hand, bridge_rope, bridge_cloth_slot);
    }
    // A hanger from each hand rope to the deck's edge at every fourth plank.
    builder.set_slot(bridge_cloth_slot);
    for (int i = 2; i < form.planks; i += 4) {
        const float x = form.get_plank_x(i);
        for (const float side : {-1.0f, 1.0f}) {
            const float z = side * (form.half_w - 0.012f);
            builder.add_box(Kit_frame{}, glm::vec3{x - 0.008f, form.get_deck(x) - (0.8f * bridge_thick), z - 0.008f}, glm::vec3{x + 0.008f, get_hand(x), z + 0.008f}, make_kit_box_map_along(Kit_axis::y));
        }
    }
    // Two posts at each end carry the hand ropes.
    builder.set_slot(bridge_wood_slot);
    for (const float side_x : {-1.0f, 1.0f}) {
        for (const float side_z : {-1.0f, 1.0f}) {
            const float x = side_x * (half_l - 0.06f);
            const float z = side_z * (form.half_w + 0.05f);
            builder.add_box(Kit_frame{}, glm::vec3{x - 0.06f, form.get_deck(half_l) - 0.12f, z - 0.06f}, glm::vec3{x + 0.06f, form.get_deck(half_l) + form.rail + 0.1f, z + 0.06f}, make_kit_box_map_along(Kit_axis::y));
        }
    }
    builder.write(mesh);
}

[[nodiscard]] auto check_bridge_walkability(const Kit_parameter_values& values, const Kit_agent& agent) -> std::string
{
    const Bridge_form form{values};
    const std::string& id = values.get_shape()->id;
    const float min_width = (2.0f * agent.radius) + kit_opening_margin;
    const float clear     = (2.0f * form.half_w) - (2.0f * bridge_rope);
    if (clear < min_width) {
        return fmt::format("{}: the clear width {} m between the hand ropes is narrower than the agent's {} m", id, print_short_length(clear, min_width), print_check_length(min_width));
    }
    const float steepest = get_kit_slope_degrees(form.get_slope(0.5f * form.span), 1.0f);
    if (steepest > agent.max_slope_degrees) {
        return fmt::format("{}: the deck's ends rise at {} degrees, steeper than the agent's {}", id, print_steep_angle(steepest, agent.max_slope_degrees), print_check_angle(agent.max_slope_degrees));
    }
    if (form.get_widest_gap() > agent.radius) {
        return fmt::format("{}: the widest gap {} m between planks is wider than the agent's radius {} m", id, print_long_length(form.get_widest_gap(), agent.radius), print_check_length(agent.radius));
    }
    return {};
}

//
// Cracked floor: the floor slab cut into rows and each row into fragments by seeded straight cuts; each fragment
// is a prism that lies a little sunk and tilted, or deep where it is missing.
//

constexpr uint32_t cracked_floor_slot  = 0;
constexpr int      cracked_piece_min   = 3;
constexpr int      cracked_piece_max   = 24;
constexpr double   cracked_tilt_rise   = 0.1;   // the most a fragment's tilt lifts a corner over its middle
constexpr double   cracked_sink        = 0.02;  // the most a fragment sinks besides
constexpr double   cracked_missing     = 0.3;   // the most a missing fragment lies under the slab's top
constexpr double   cracked_least       = 6.0e-6; // the least of a corner off a cut, a share of the longest side
static_assert((2.0 * cracked_least) > (1.1 * static_cast<double>(c_kit_near_miss_distance))); // two fragments across a cut

// The step between two fragments is at most this: one at the top, the other sunk and tilted, or missing.
[[nodiscard]] auto get_cracked_step(const Kit_parameter_values& values) -> float
{
    const float thickness = values.get_float("thickness");
    const float tilted    = (values.get_float("tilt") > 0.0f) ? (2.0f * static_cast<float>(cracked_tilt_rise)) : 0.0f;
    const float sunk      = std::min(tilted + static_cast<float>(cracked_sink), 0.7f * thickness);
    const float missing   = (values.get_float("missing") > 0.0f) ? std::min(0.85f * thickness, static_cast<float>(cracked_missing)) : 0.0f;
    return std::max(sunk, missing);
}

[[nodiscard]] auto round_to_float(const double value) -> double
{
    return static_cast<double>(static_cast<float>(value));
}

// Computed in double and rounded where the formulas of its file round, so both have the same corners.
void generate_cracked_floor(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const double width     = static_cast<double>(values.get_float("width"));
    const double depth     = static_cast<double>(values.get_float("depth"));
    const double thickness = static_cast<double>(values.get_float("thickness"));
    const double missing   = static_cast<double>(values.get_float("missing"));
    const double steep     = round_to_float(std::tan(static_cast<double>(values.get_float("tilt")) * std::numbers::pi / 180.0));
    const double least     = round_to_float(cracked_least * std::max({1.0, width, depth, thickness}));
    const int    pieces    = std::clamp(values.get_int("fragments"), cracked_piece_min, cracked_piece_max);
    Kit_random random{values.get_seed()};
    const auto draw = [&random](const double low, const double high) -> double {
        return low + ((high - low) * static_cast<double>(random.next_unit()));
    };
    // Rows across Z: as many as the root of the count; the first rows take the fragments left over.
    int rows = 1;
    while (((rows + 1) * (rows + 1)) <= pieces) {
        ++rows;
    }
    const int each  = pieces / rows;
    const int extra = pieces % rows;
    // The two ends of the cut `index` of `count` over a length: evenly spaced and moved by a draw, but at the slab's sides.
    const auto draw_cut = [&draw](const int index, const int count, const double length) -> glm::dvec2 {
        const bool   inside = (index > 0) && (index < count);
        const double first  = draw(-0.22, 0.22);
        const double second = draw(-0.22, 0.22);
        return glm::dvec2{
            round_to_float(length * (((index + (inside ? first  : 0.0)) / count) - 0.5)),
            round_to_float(length * (((index + (inside ? second : 0.0)) / count) - 0.5))
        };
    };
    std::vector<glm::dvec2> row_cuts; // z at -X and at +X
    for (int r = 0; r <= rows; ++r) {
        row_cuts.push_back(draw_cut(r, rows, depth));
    }
    const auto get_point = [&row_cuts, width](const int row_cut, const double x) -> glm::dvec2 {
        const glm::dvec2 cut = row_cuts[static_cast<std::size_t>(row_cut)];
        return glm::dvec2{x, round_to_float(cut.x + ((cut.y - cut.x) * ((x / width) + 0.5)))};
    };
    const auto cross = [](const glm::dvec2& a, const glm::dvec2& b) -> double {
        return (a.x * b.y) - (a.y * b.x);
    };
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    builder.set_slot(cracked_floor_slot);
    for (int r = 0; r < rows; ++r) {
        const int cells = each + ((r < extra) ? 1 : 0);
        std::vector<glm::dvec2> cuts; // across the row: x on its near cut and on its far cut
        for (int k = 0; k <= cells; ++k) {
            cuts.push_back(draw_cut(k, cells, width));
        }
        for (int k = 0; k < cells; ++k) {
            // The fragment's corners, counter-clockwise seen from above.
            const std::size_t index = static_cast<std::size_t>(k);
            const std::array<glm::dvec2, 4> corners{
                get_point(r, cuts[index].x), get_point(r + 1, cuts[index].y), get_point(r + 1, cuts[index + 1].y), get_point(r, cuts[index + 1].x)
            };
            const glm::dvec2 middle{
                round_to_float((corners[0].x + corners[1].x + corners[2].x + corners[3].x) / 4.0),
                round_to_float((corners[0].y + corners[1].y + corners[2].y + corners[3].y) / 4.0)
            };
            double square = 0.0;
            for (const glm::dvec2& corner : corners) {
                const glm::dvec2 away = corner - middle;
                square = std::max(square, glm::dot(away, away));
            }
            const double reach   = round_to_float(std::sqrt(square));
            const double heading = round_to_float(draw(0.0, 2.0 * std::numbers::pi));
            // Its top: a plane through its middle, tilted toward the heading; the highest corner is at most the top.
            const double rise    = round_to_float(std::min(steep * draw(0.3, 1.0) * reach, cracked_tilt_rise));
            const double lower   = round_to_float(draw(0.0, cracked_sink));
            const double fit     = round_to_float(std::min(1.0, 0.7 * thickness / std::max((2.0 * rise) + lower, 1.0e-6)));
            const bool   is_gone = draw(0.0, 1.0) < missing;
            const double level   = round_to_float(thickness - (is_gone ? std::min(0.85 * thickness, cracked_missing) : (fit * (rise + lower))));
            const double slope   = is_gone ? 0.0 : round_to_float(fit * rise / reach);
            const bool   tilted  = slope > 1.0e-4;
            std::array<glm::vec3, 4> bottom{};
            std::array<glm::vec3, 4> top{};
            std::array<glm::vec2, 4> top_params{};
            for (std::size_t j = 0; j < 4; ++j) {
                // A crack around it: every corner stands back toward the middle, but along the slab's sides.
                const glm::dvec2 at     = corners[j];
                const bool       free_x = (j < 2) ? (k > 0) : (k < (cells - 1));
                const bool       free_z = ((j % 3) == 0) ? (r > 0) : (r < (rows - 1));
                const double     back   = round_to_float(std::min(0.012, 0.06 * reach) / glm::length(at - middle));
                const glm::dvec2 step{free_x ? round_to_float(back * (middle.x - at.x)) : 0.0, free_z ? round_to_float(back * (middle.y - at.y)) : 0.0};
                // In a long narrow fragment that is almost along a cut: the corner goes on until it is `least` off both cuts.
                const glm::dvec2 along {round_to_float(corners[3 - j].x - at.x), round_to_float(corners[3 - j].y - at.y)}; // the row's cut
                const std::size_t other = (j < 2) ? (1 - j) : (5 - j);
                const glm::dvec2 across{round_to_float(corners[other].x - at.x), round_to_float(corners[other].y - at.y)};
                const double     area        = round_to_float(cross(along, across));
                const double     more_along  = free_x ? round_to_float(std::max(0.0, (least * glm::length(across) / std::abs(area)) - (cross(step, across) / area))) : 0.0;
                const double     more_across = free_z ? round_to_float(std::max(0.0, (least * glm::length(along)  / std::abs(area)) - (cross(along, step)  / area))) : 0.0;
                const float      x = static_cast<float>(at.x + step.x + (more_along * along.x) + (more_across * across.x));
                const float      z = static_cast<float>(at.y + step.y + (more_along * along.y) + (more_across * across.y));
                const double     dx = static_cast<double>(x);
                const double     dz = static_cast<double>(z);
                const float      y  = static_cast<float>(level + (slope * ((std::cos(heading) * (dx - middle.x)) + (std::sin(heading) * (dz - middle.y)))));
                bottom[j] = glm::vec3{x, 0.0f, z};
                top[j]    = glm::vec3{x, y, z};
                // As map_planar() has it, by the plane's own heading: the corners of a nearly level top do not tell it.
                top_params[j] = !tilted ? glm::vec2{x, z} : glm::vec2{
                    static_cast<float>((std::cos(heading) * dz) - (std::sin(heading) * dx)),
                    static_cast<float>(-((std::cos(heading) * dx) + (slope * static_cast<double>(y)) + (std::sin(heading) * dz)) / std::sqrt(1.0 + (slope * slope)))
                };
            }
            // The walls and the base are planar, as flat faces from the piece's frame, so neighbouring fragments continue
            // each other; the top has the coordinates of its points.
            const uint32_t first_facet = builder.get_facet_count();
            uint32_t first = 0;
            for (std::size_t j = 0; j < 4; ++j) {
                const uint32_t vertex = builder.add_vertex(bottom[j]);
                first = (j == 0) ? vertex : first;
            }
            for (std::size_t j = 0; j < 4; ++j) {
                static_cast<void>(builder.add_vertex(top[j], top_params[j]));
            }
            for (uint32_t j = 0; j < 4; ++j) {
                const uint32_t next = (j + 1) % 4;
                builder.add_quad(first + j, first + next, first + 4 + next, first + 4 + j);
            }
            builder.add_quad(first + 3, first + 2, first + 1, first);
            builder.map_planar(first_facet, Kit_texture_frame{});
            builder.add_quad(first + 4, first + 5, first + 6, first + 7);
            // The walls meet at hard corners, and at the caps where those are sharper than the crease angle.
            for (uint32_t j = 0; j < 4; ++j) {
                builder.add_hard_edge(first + j, first + 4 + j);
            }
            builder.add_hard_edges_by_angle(first_facet, builder.get_crease_degrees());
        }
    }
    builder.write(mesh);
}

//
// Boat: an open hull of two skins lofted over stations along its keel, with a gunwale and thwarts, on two sleepers
// or on the ground; it stands level or heeled toward +Z.
//

constexpr uint32_t boat_wood_slot   = 0;
constexpr uint32_t boat_trim_slot   = 1;
constexpr int      boat_bands       = 10; // along the keel
constexpr int      boat_strakes     = 8;  // across the hull: even, so a line of points lies on the keel
constexpr int      boat_thwart_max  = 4;

enum class Boat_form : unsigned int { rowboat = 0, skiff, barge };

[[nodiscard]] auto get_boat_form(const std::string_view name) -> Boat_form
{
    if (name == "skiff") {
        return Boat_form::skiff;
    }
    if (name == "barge") {
        return Boat_form::barge;
    }
    return Boat_form::rowboat;
}

// The hull's lines at u, 0 at the stern to 1 at the bow.
class Boat_lines
{
public:
    explicit Boat_lines(const Kit_parameter_values& values)
        : form  {get_boat_form(values.get_enum("form"))}
        , length{values.get_float("length")}
        , beam  {values.get_float("beam")}
        , sheer {values.get_float("sheer")}
        , heel  {glm::radians(values.get_float("heel"))}
    {
        depth = ((form == Boat_form::barge) ? 0.3f : 0.36f) * beam;
        skin  = std::clamp(0.03f * beam, 0.015f, 0.05f);
    }

    // Half the hull's width at the gunwale.
    [[nodiscard]] auto get_half_beam(const float u) const -> float
    {
        float share = 1.0f;
        if (form == Boat_form::rowboat) {
            share = std::pow(std::max(std::sin(kit_pi * (0.22f + (0.78f * u))), 0.0f), 0.75f);
        } else if (form == Boat_form::skiff) {
            share = std::pow(std::max(std::sin(kit_pi * (0.3f + (0.7f * u))), 0.0f), 0.6f);
        } else {
            share = std::min(1.0f, 0.82f + (2.2f * std::min(u, 1.0f - u)));
        }
        return 0.5f * beam * share;
    }
    // The keel's height over the lowest point: it rises toward the bow, and a barge's toward both ends.
    [[nodiscard]] auto get_keel(const float u) const -> float
    {
        const float ahead  = std::max((2.0f * u) - 1.0f, 0.0f);
        const float astern = std::max(1.0f - (2.0f * u), 0.0f);
        if (form == Boat_form::rowboat) {
            return depth * ((0.7f * ahead * ahead * ahead) + (0.2f * astern * astern * astern));
        }
        if (form == Boat_form::skiff) {
            return depth * 0.55f * ahead * ahead;
        }
        const float rake = std::clamp((std::abs((2.0f * u) - 1.0f) - 0.7f) / 0.3f, 0.0f, 1.0f);
        return 0.6f * depth * rake;
    }
    // The gunwale's height: the sheer lifts the ends, the bow more.
    [[nodiscard]] auto get_gunwale(const float u) const -> float
    {
        const float off = (2.0f * u) - 1.0f;
        return depth + (0.25f * sheer * length * off * off * ((off > 0.0f) ? 1.4f : 0.8f));
    }
    // A point of the outer skin at u, across at t from -1 (the gunwale at -Z) over 0 (the keel) to 1.
    [[nodiscard]] auto get_outer(const float u, const float t) const -> glm::vec3
    {
        const float s    = std::abs(t);
        const float side = (t < 0.0f) ? -1.0f : 1.0f;
        float out  = 0.0f;
        float up   = 0.0f;
        if (form == Boat_form::rowboat) {
            out = std::sin(0.5f * kit_pi * s);
            up  = std::pow(s, 2.2f);
        } else {
            // A flat bottom out to the chine, then the side.
            const float chine = (form == Boat_form::barge) ? 0.94f : 0.82f;
            out = (s <= 0.5f) ? (2.0f * chine * s) : (chine + (2.0f * (1.0f - chine) * (s - 0.5f)));
            up  = (s <= 0.5f) ? 0.0f : (2.0f * (s - 0.5f));
        }
        const float keel = get_keel(u);
        return glm::vec3{length * (u - 0.5f), keel + ((get_gunwale(u) - keel) * up), side * get_half_beam(u) * out};
    }
    // The inner skin's point: toward the middle by the skin, over the bottom by the skin, level with the gunwale.
    [[nodiscard]] auto get_inner(const float u, const float t) const -> glm::vec3
    {
        const glm::vec3 outer = get_outer(u, t);
        const float     keel  = get_keel(u);
        const float     up    = (outer.y - keel) / std::max(get_gunwale(u) - keel, 1.0e-4f);
        const float     ends  = (u == 0.0f) ? skin : ((u == 1.0f) ? -skin : 0.0f);
        return glm::vec3{outer.x + ends, outer.y + (skin * (1.0f - up)), outer.z * std::max(1.0f - (skin / std::max(get_half_beam(u), 1.0e-6f)), 0.35f)};
    }
    // Half the inner skin's width at height y over its strake points at u, as the mesh's lines run between them.
    [[nodiscard]] auto get_inner_half_width(const float u, const float y) const -> float
    {
        glm::vec3 below = get_inner(u, 0.0f);
        for (int j = 1; j <= (boat_strakes / 2); ++j) {
            const glm::vec3 above = get_inner(u, static_cast<float>(2 * j) / static_cast<float>(boat_strakes));
            if ((above.y >= y) && (above.y > below.y)) {
                const float share = std::clamp((y - below.y) / (above.y - below.y), 0.0f, 1.0f);
                return below.z + (share * (above.z - below.z));
            }
            below = above;
        }
        return below.z;
    }

    // A rowboat's and a skiff's sides close to a stem at the bow.
    [[nodiscard]] auto has_stem() const -> bool { return form != Boat_form::barge; }

    Boat_form form  {Boat_form::rowboat};
    float     length{0.0f};
    float     beam  {0.0f};
    float     sheer {0.0f};
    float     heel  {0.0f};
    float     depth {0.0f}; // of the hull amidships
    float     skin  {0.0f}; // thickness of the hull
};

void generate_boat(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const Boat_lines lines{values};
    const int        thwarts = std::clamp(values.get_int("thwarts"), 0, boat_thwart_max);
    const bool       on_sleepers = values.get_enum("sleepers") != "none";
    constexpr int    across  = boat_strakes + 1;
    // The two skins' points before the heel.
    std::vector<glm::vec3> outer;
    std::vector<glm::vec3> inner;
    for (int i = 0; i <= boat_bands; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(boat_bands);
        for (int j = 0; j < across; ++j) {
            const float t = (static_cast<float>(2 * j) / static_cast<float>(boat_strakes)) - 1.0f;
            outer.push_back(lines.get_outer(u, t));
            inner.push_back(lines.get_inner(u, t));
        }
    }
    // Heeled about the keel line toward +Z, then lifted so that its lowest point lies on the sleepers or the ground.
    const float c = std::cos(lines.heel);
    const float s = std::sin(lines.heel);
    Kit_frame place{.x = kit_x_axis, .y = glm::vec3{0.0f, c, s}, .z = glm::vec3{0.0f, -s, c}};
    float lowest = 0.0f;
    for (const glm::vec3& point : outer) {
        lowest = std::min(lowest, place.at(point).y);
    }
    const float sleeper = on_sleepers ? std::clamp(0.05f * lines.beam, 0.04f, 0.1f) : 0.0f;
    place.origin.y = sleeper - lowest;

    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    std::vector<uint32_t> out;
    std::vector<uint32_t> in;
    const auto at = [](const int i, const int j) -> std::size_t {
        return (static_cast<std::size_t>(i) * static_cast<std::size_t>(across)) + static_cast<std::size_t>(j);
    };
    for (std::size_t k = 0; k < outer.size(); ++k) {
        const int i = static_cast<int>(k) / across;
        const int j = static_cast<int>(k) % across;
        const glm::vec3 outer_point = place.at(outer[k]);
        const glm::vec3 inner_point = place.at(inner[k]);
        uint32_t outer_vertex = std::numeric_limits<uint32_t>::max();
        uint32_t inner_vertex = std::numeric_limits<uint32_t>::max();
        if (lines.has_stem() && (i == boat_bands)) {
            // The stem: the bow's points of both sides, and a flat bottom's, are one where they meet.
            for (int earlier = 0; earlier < j; ++earlier) {
                const std::size_t e = at(i, earlier);
                if ((outer_vertex == std::numeric_limits<uint32_t>::max()) && (builder.get_positions()[out[e]] == outer_point)) {
                    outer_vertex = out[e];
                }
                if ((inner_vertex == std::numeric_limits<uint32_t>::max()) && (builder.get_positions()[in[e]] == inner_point)) {
                    inner_vertex = in[e];
                }
            }
        }
        out.push_back((outer_vertex != std::numeric_limits<uint32_t>::max()) ? outer_vertex : builder.add_vertex(outer_point));
        in .push_back((inner_vertex != std::numeric_limits<uint32_t>::max()) ? inner_vertex : builder.add_vertex(inner_point));
    }
    // Skin coordinates from the (station, strake) grid: a stem point has one value per side (doc/editor/level_kit_shapes.md "Boat").
    std::vector<glm::vec2> outer_param(outer.size(), glm::vec2{0.0f});
    std::vector<glm::vec2> inner_param(inner.size(), glm::vec2{0.0f});
    const auto make_params = [&](const std::vector<glm::vec3>& points, std::vector<glm::vec2>& params) {
        for (int i = 0; i <= boat_bands; ++i) {
            for (int j = 1; j < across; ++j) {
                params[at(i, j)].y = params[at(i, j - 1)].y + glm::distance(points[at(i, j - 1)], points[at(i, j)]);
            }
        }
        for (int i = 1; i <= boat_bands; ++i) {
            float step = 0.0f;
            for (int j = 0; j < across; ++j) {
                const glm::vec3 across_direction = points[at(i - 1, std::min(j + 1, across - 1))] - points[at(i - 1, std::max(j - 1, 0))];
                const glm::vec3 along_step       = points[at(i, j)] - points[at(i - 1, j)];
                const float     sideways         = params[at(i, j)].y - params[at(i - 1, j)].y;
                const glm::vec3 forward          = along_step - (sideways * glm::normalize(across_direction));
                step = std::max(step, glm::length(forward));
            }
            for (int j = 0; j < across; ++j) {
                params[at(i, j)].x = params[at(i - 1, j)].x + step;
            }
        }
    };
    make_params(outer, outer_param);
    make_params(inner, inner_param);
    // The outer skin's s runs toward the stern, so its map is unmirrored seen from outside; the inner skin faces
    // the other way and keeps s toward the bow.
    for (glm::vec2& param : outer_param) {
        param.x = -param.x;
    }
    // A band's triangle whose corners meet at the stem is left out.
    const auto add_triangle = [&builder](const std::span<const uint32_t> vertices, const std::span<const glm::vec2> params, const std::size_t a, const std::size_t b, const std::size_t c) {
        if ((vertices[a] == vertices[b]) || (vertices[b] == vertices[c]) || (vertices[c] == vertices[a])) {
            return;
        }
        builder.add_triangle(vertices[a], vertices[b], vertices[c]);
        const std::array<glm::vec2, 3> corners{params[a], params[b], params[c]};
        builder.set_facet_params(corners);
    };
    for (int i = 0; i < boat_bands; ++i) {
        for (int j = 0; j < boat_strakes; ++j) {
            const std::size_t a = at(i, j);
            const std::size_t b = at(i + 1, j);
            const std::size_t d = at(i, j + 1);
            const std::size_t e = at(i + 1, j + 1);
            // The top strake of both sides is trim.
            builder.set_slot(((j == 0) || ((j + 1) == boat_strakes)) ? boat_trim_slot : boat_wood_slot);
            add_triangle(out, outer_param, a, b, e);
            add_triangle(out, outer_param, a, e, d);
            builder.set_slot(boat_wood_slot);
            add_triangle(in, inner_param, a, e, b);
            add_triangle(in, inner_param, a, d, e);
        }
    }
    // The rim between the two skins: along both gunwales and across the stern and a bow without a stem.
    builder.set_slot(boat_trim_slot);
    const auto add_rim_corners = [&](const std::size_t p, const std::size_t q, const glm::vec2& outer_p, const glm::vec2& outer_q, const glm::vec2& inner_p, const glm::vec2& inner_q) {
        builder.add_triangle(out[q], out[p], in[p]);
        builder.set_facet_params(std::array<glm::vec2, 3>{outer_q, outer_p, inner_p});
        builder.add_triangle(out[q], in[p], in[q]);
        builder.set_facet_params(std::array<glm::vec2, 3>{outer_q, inner_p, inner_q});
    };
    // One strip around the bow; its two sides differ by a whole tile at the stem, so no tangent averages across the turn.
    const float bow_s = -outer_param[at(boat_bands, 0)].x;
    const auto add_gunwale_rim = [&](const std::size_t p, const std::size_t q, const float turn_s) {
        const auto get_corner = [&](const std::size_t k, const float width) -> glm::vec2 {
            const float s = -outer_param[k].x;
            return glm::vec2{(turn_s > 0.0f) ? (s - (2.0f * bow_s) + c_kit_metres_per_tile) : -s, -width};
        };
        add_rim_corners(p, q, get_corner(p, 0.0f), get_corner(q, 0.0f), get_corner(p, glm::distance(outer[p], inner[p])), get_corner(q, glm::distance(outer[q], inner[q])));
    };
    // The end rims continue the outer skin's coordinates across the rim's thickness: `side` is the way s grows.
    const auto add_end_rim = [&](const std::size_t p, const std::size_t q, const float side) {
        glm::vec2 inner_p = outer_param[p];
        glm::vec2 inner_q = outer_param[q];
        inner_p.x += side * glm::distance(outer[p], inner[p]);
        inner_q.x += side * glm::distance(outer[q], inner[q]);
        add_rim_corners(p, q, outer_param[p], outer_param[q], inner_p, inner_q);
    };
    for (int i = 0; i < boat_bands; ++i) {
        add_gunwale_rim(at(i, 0), at(i + 1, 0), -1.0f);
        add_gunwale_rim(at(i + 1, boat_strakes), at(i, boat_strakes), 1.0f);
    }
    for (int j = 0; j < boat_strakes; ++j) {
        if (!lines.has_stem()) {
            add_end_rim(at(boat_bands, j), at(boat_bands, j + 1), -1.0f);
        }
        add_end_rim(at(0, j + 1), at(0, j), 1.0f);
    }
    // The rim's edges along both skins are designed sharp edges: the rim maps apart from the skins and a high sheer or a
    // short hull can bring them within the crease angle.
    for (int i = 0; i < boat_bands; ++i) {
        for (const int j : {0, boat_strakes}) {
            builder.add_hard_edge(out[at(i, j)], out[at(i + 1, j)]);
            builder.add_hard_edge(in [at(i, j)], in [at(i + 1, j)]);
        }
    }
    for (int j = 0; j < boat_strakes; ++j) {
        for (const int i : {0, boat_bands}) {
            if ((i == 0) || !lines.has_stem()) {
                builder.add_hard_edge(out[at(i, j)], out[at(i, j + 1)]);
                builder.add_hard_edge(in [at(i, j)], in [at(i, j + 1)]);
            }
        }
    }
    builder.add_hard_edges_by_angle(0, get_kit_crease_degrees(values));
    // A board closes each end inside the hull: the transom at the stern, the stem (a barge's second transom) at the bow.
    builder.set_slot(boat_wood_slot);
    for (const float end : {0.0f, 1.0f}) {
        const float u     = (end == 0.0f) ? 0.012f : 0.988f;
        const float thick = ((end == 0.0f) ? 1.0f : -1.0f) * 1.5f * lines.skin;
        // The section's corners from the gunwale at -Z over the keel to the gunwale at +Z: a round hull's nine
        // points, a flat one's four.
        std::vector<glm::vec3> outline;
        if (lines.form == Boat_form::rowboat) {
            for (int j = 0; j < across; ++j) {
                outline.push_back(place.at(lines.get_outer(u, (static_cast<float>(2 * j) / static_cast<float>(boat_strakes)) - 1.0f)));
            }
        } else {
            for (const float t : {-1.0f, -0.5f, 0.5f, 1.0f}) {
                outline.push_back(place.at(lines.get_outer(u, t)));
            }
        }
        if (end == 1.0f) {
            std::reverse(outline.begin(), outline.end());
        }
        add_extrusion(builder, Kit_extrusion{.outline = outline, .depth = glm::vec3{thick, 0.0f, 0.0f}});
    }
    // The thwarts: boards across the hull at 0.6 of its depth.
    builder.set_slot(boat_wood_slot);
    for (int k = 0; k < thwarts; ++k) {
        const float u     = 0.22f + (0.56f * (static_cast<float>(k) + 0.5f) / static_cast<float>(thwarts));
        const float keel  = lines.get_keel(u);
        const float seat  = keel + (0.62f * (lines.get_gunwale(u) - keel));
        // Into the inner skin at the board's lower face, where the hull is narrower.
        const float reach = lines.get_inner_half_width(u, seat - (0.6f * lines.skin)) + (0.4f * lines.skin);
        const float x     = lines.length * (u - 0.5f);
        builder.add_box(place, glm::vec3{x - (0.035f * lines.length), seat - (0.6f * lines.skin), -reach}, glm::vec3{x + (0.035f * lines.length), seat, reach}, make_kit_box_map_along(Kit_axis::z));
    }
    // Two sleepers on the ground, each up to the hull's lowest point over its station.
    for (const float side : {-1.0f, 1.0f}) {
        if (!on_sleepers) {
            break;
        }
        const int   station = (boat_bands / 2) + static_cast<int>(side * static_cast<float>(boat_bands / 5));
        const float x       = lines.length * ((static_cast<float>(station) / static_cast<float>(boat_bands)) - 0.5f);
        float       top     = std::numeric_limits<float>::max();
        for (int j = 0; j < across; ++j) {
            top = std::min(top, builder.get_positions()[out[at(station, j)]].y);
        }
        builder.add_box(Kit_frame{}, glm::vec3{x - (0.02f * lines.length), 0.0f, -0.42f * lines.beam}, glm::vec3{x + (0.02f * lines.length), top, 0.42f * lines.beam}, make_kit_box_map_along(Kit_axis::z));
    }
    builder.write(mesh);
}

} // anonymous namespace

void add_extra_33_36_shapes(std::vector<Kit_shape_definition>& shapes)
{
    {
        Kit_shape_definition shape;
        shape.id              = "light.garland";
        shape.kit             = "light";
        shape.display_name    = "Garland";
        shape.description     =
            "Garland along X between its two ends: a wire sagging in a parabola with a bulb, a flag or a paper lantern "
            "hanging at every point along it, and a ribbon (slot cloth) at each end. A garland of flags (slot cloth) "
            "has a lamp on a cord at mid span. The origin is under mid span at the lowest point; the ends are the "
            "connectors. It carries one point light at mid span.";
        shape.tags            = {"decoration", "light", "garland", "size:4x0.5"};
        shape.parameters      = {
            derive_float(make_length_parameter("span", "From end to end along X", 4.0f, Kit_default_scale::modules, 1.0f, 24.0f), 3.0f, 6.0f, 0.5f),
            from_seed_by_default(derive_float(make_share_parameter("sag", "How far the wire's middle hangs under its ends, in spans", 0.1f, 0.05f, 0.15f), 0.05f, 0.15f, 0.01f)),
            derive_int  (make_count_parameter("count", "Bulbs, flags or paper lanterns", 8, garland_count_min, garland_count_max), 6, 12),
            derive_enum (make_enum_parameter ("item",  "Bulbs, flags or paper lanterns", {"bulb", "flag", "paper_lantern"}, 0)),
            make_seed_parameter()
        };
        shape.material_slots   = {"metal", "glow", "cloth"};
        shape.default_shading  = Kit_shading::smooth;
        shape.triangle_budget  = 500;
        shape.collision        = Kit_collision::triangle_mesh;
        shape.generator        = generate_garland;
        shape.mirror_planes    = std::vector<Kit_mirror_plane>{Kit_mirror_plane::x};
        shape.get_connectors   = [](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            const Garland_form form{values};
            const float half = 0.5f * form.span;
            add_side_connector(out_connectors, "start", glm::vec3{-half, form.get_wire(half), 0.0f}, glm::vec3{-1.0f, 0.0f, 0.0f});
            add_side_connector(out_connectors, "end",   glm::vec3{ half, form.get_wire(half), 0.0f}, glm::vec3{ 1.0f, 0.0f, 0.0f});
        };
        shape.get_light_frames = [](const Kit_parameter_values& values, std::vector<Kit_light_frame>& out_frames) {
            out_frames.push_back(Kit_light_frame{
                .name      = "light",
                .position  = Garland_form{values}.get_light(),
                .direction = glm::vec3{0.0f, -1.0f, 0.0f}
            });
        };
        add_face_handles(shape, "span", Kit_axis::x, {}, Kit_handle_place{0.5f, 0.95f, 0.5f}); // on the posts or the wire's ends
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "traversal.rope_bridge";
        shape.kit             = "traversal";
        shape.display_name    = "Rope bridge";
        shape.description     =
            "Rope bridge along X between its two ends: planks across two ropes that hang in a parabola, under two hand "
            "ropes (slot cloth) on hangers, between two posts at each end. With missing, a seeded share of the planks "
            "lie loose on the next plank and leave a gap. The origin is under mid span at the lowest point; the ends "
            "of the walking surface are the connectors.";
        shape.tags            = {"walkable", "traversal", "bridge", "rope", "size:6x1"};
        shape.parameters      = {
            derive_float(make_length_parameter("span", "From end to end along X", 6.0f, Kit_default_scale::modules, 2.0f, 16.0f), 4.0f, 10.0f, 1.0f),
            // In meters and not derived: the agent fixes the least width and the widest gap at every level length (R2.10).
            make_length_parameter("width", "Size along Z between the hand ropes", 1.0f, Kit_default_scale::meters, 1.0f, 3.0f),
            from_seed_by_default(derive_float(make_share_parameter("sag", "How far the deck's middle hangs under its ends, in spans", 0.06f, 0.03f, 0.1f), 0.03f, 0.1f, 0.01f)),
            make_length_parameter("plank_gap", "The gap between two planks", 0.03f, Kit_default_scale::meters, 0.01f, 0.04f),
            from_seed_by_default(derive_float(make_share_parameter("missing", "Share of planks that lie loose and leave a gap", 0.08f, 0.0f, 0.15f), 0.0f, 0.15f, 0.01f)),
            derive_float(make_length_parameter("rail_height", "Height of the hand ropes over the deck at the ends", 1.0f, Kit_default_scale::meters, 0.6f, 1.5f), 0.9f, 1.2f, 0.1f),
            make_seed_parameter()
        };
        shape.material_slots    = {"wood", "cloth"};
        shape.default_shading   = Kit_shading::smooth;
        shape.triangle_budget   = 1010;
        shape.collision         = Kit_collision::triangle_mesh;
        shape.randomness        = Kit_randomness::seeded;
        shape.generator         = generate_rope_bridge;
        shape.check_walkability = check_bridge_walkability;
        shape.get_connectors    = [](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            const Bridge_form form{values};
            const float half = 0.5f * form.span;
            add_side_connector(out_connectors, "start", glm::vec3{-half, form.get_deck(half), 0.0f}, glm::vec3{-1.0f, 0.0f, 0.0f});
            add_side_connector(out_connectors, "end",   glm::vec3{ half, form.get_deck(half), 0.0f}, glm::vec3{ 1.0f, 0.0f, 0.0f});
        };
        add_face_handles(shape, "span", Kit_axis::x, {}, Kit_handle_place{0.5f, 0.75f, 0.05f}); // on an end post
        add_line_handles(shape, "width", Kit_axis::z, Kit_handle_span::centered, Kit_handle_place{0.02f, 0.9f, 0.5f}); // on the end posts, over the span's grip
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "ruin.cracked_floor";
        shape.kit             = "ruin";
        shape.display_name    = "Cracked floor";
        shape.description     =
            "Ruined floor slab with the parameters of the floor slab: seeded straight cuts split it into rows and each "
            "row into fragments with a crack around each. A fragment lies a little sunk and tilted under the slab's "
            "top; a missing one lies deep. Its sides are the slab's.";
        shape.tags            = {"walkable", "floor", "ruin", "tiles", "size:2x2"};
        shape.parameters      = {
            derive_float(make_length_parameter("width",     "Size along X",  2.0f, Kit_default_scale::modules, 0.1f,  64.0f), 1.0f, 4.0f, 0.5f),
            derive_float(make_length_parameter("depth",     "Size along Z",  2.0f, Kit_default_scale::modules, 0.1f,  64.0f), 1.0f, 4.0f, 0.5f),
            derive_float(make_length_parameter("thickness", "Size along Y",  0.2f, Kit_default_scale::meters,  0.01f, 4.0f), 0.1f, 0.4f, 0.05f),
            derive_int  (make_count_parameter ("fragments", "Fragments", 9, cracked_piece_min, cracked_piece_max), 6, 16),
            from_seed_by_default(derive_float(make_angle_parameter("tilt", "The most a fragment tilts", 2.0f, 0.0f, 4.0f), 0.0f, 4.0f, 0.5f)),
            from_seed_by_default(derive_float(make_share_parameter("missing", "Share of fragments that are missing", 0.1f, 0.0f, 0.2f), 0.0f, 0.2f, 0.05f)),
            make_seed_parameter()
        };
        shape.material_slots    = {"floor"};
        shape.default_shading   = Kit_shading::faceted;
        shape.triangle_budget   = 120;
        shape.collision         = Kit_collision::triangle_mesh;
        shape.randomness        = Kit_randomness::seeded;
        shape.generator         = generate_cracked_floor;
        // Every fragment in place and level, sunk at most half the thickness, is the whole slab (U54).
        shape.get_collision     = [](const Kit_parameter_values& values) {
            const bool whole = (values.get_float("missing") == 0.0f) && (values.get_float("tilt") == 0.0f) &&
                               (values.get_float("thickness") >= (2.0f * static_cast<float>(cracked_sink)));
            return whole ? Kit_collision::box : Kit_collision::triangle_mesh;
        };
        shape.check_walkability = [](const Kit_parameter_values& values, const Kit_agent& agent) -> std::string {
            const float step = get_cracked_step(values);
            if (step > agent.max_climb) {
                return fmt::format("{}: the step {} m between fragments is higher than the agent's climb {} m", values.get_shape()->id, print_long_length(step, agent.max_climb), print_check_length(agent.max_climb));
            }
            return {};
        };
        shape.get_connectors    = [](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            const float thickness = values.get_float("thickness");
            const float half_x    = 0.5f * values.get_float("width");
            const float half_z    = 0.5f * values.get_float("depth");
            add_base_and_top_connectors(out_connectors, thickness);
            add_side_connector(out_connectors, "front", glm::vec3{0.0f, thickness,  half_z}, glm::vec3{ 0.0f, 0.0f,  1.0f});
            add_side_connector(out_connectors, "back",  glm::vec3{0.0f, thickness, -half_z}, glm::vec3{ 0.0f, 0.0f, -1.0f});
            add_side_connector(out_connectors, "left",  glm::vec3{-half_x, thickness, 0.0f}, glm::vec3{-1.0f, 0.0f,  0.0f});
            add_side_connector(out_connectors, "right", glm::vec3{ half_x, thickness, 0.0f}, glm::vec3{ 1.0f, 0.0f,  0.0f});
        };
        add_face_handles(shape, "width", Kit_axis::x);
        add_face_handles(shape, "depth", Kit_axis::z);
        add_from_base_handle(shape, "thickness", Kit_side::y_pos, Kit_handle_place{1.0f, 0.5f, 1.0f});
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "harbour.boat";
        shape.kit             = "harbour";
        shape.display_name    = "Boat";
        shape.description     =
            "Open boat along X, its bow toward +X, on two sleepers or on the ground: a hull of two skins under a gunwale and a top "
            "strake of slot trim, with thwarts across it. Rowboat: a round hull with a transom and a pointed bow. "
            "Skiff: a flat bottom under flared sides. Barge: a flat bottom with raked square ends. The sheer lifts the "
            "ends, and the heel lays the boat over toward +Z.";
        shape.tags            = {"obstacle", "decoration", "harbour", "boat", "size:4x1.4"};
        Kit_parameter sleepers = derive_enum(make_enum_parameter("sleepers", "The two sleepers under the hull, or the hull on the ground", {"none", "pair"}, 1));
        sleepers.text_presence = Kit_text_presence::unless_default; // pieces saved before it keep their sleepers
        shape.parameters      = {
            derive_enum (make_enum_parameter  ("form",   "Rowboat, skiff or barge", {"rowboat", "skiff", "barge"}, 0)),
            from_seed_by_default(derive_float(make_length_parameter("length", "Size along X", 4.0f, Kit_default_scale::meters, 2.0f, 12.0f), 3.0f, 8.0f, 0.5f)),
            derive_float(make_length_parameter("beam",   "Width amidships", 1.4f, Kit_default_scale::meters, 0.8f, 4.0f), 1.2f, 1.8f, 0.1f),
            derive_float(make_share_parameter ("sheer",  "How far the gunwale rises toward the ends", 0.15f, 0.0f, 0.3f), 0.0f, 0.3f, 0.05f),
            derive_int  (make_count_parameter ("thwarts", "Thwarts across the hull", 2, 0, boat_thwart_max), 0, 4),
            from_seed_by_default(derive_float(make_angle_parameter("heel", "How far the boat lies over toward +Z", 0.0f, 0.0f, 25.0f), 0.0f, 25.0f, 5.0f)),
            sleepers,
            make_seed_parameter()
        };
        shape.material_slots  = {"wood", "trim"};
        shape.default_shading = Kit_shading::smooth;
        shape.triangle_budget = 520;
        shape.collision       = Kit_collision::triangle_mesh;
        shape.origin_rule     = Kit_origin_rule::bounds_contain_origin; // a hull on the ground rests on its lowest point
        shape.generator       = generate_boat;
        shape.get_connectors  = [](const Kit_parameter_values&, std::vector<Kit_connector>& out_connectors) {
            out_connectors.push_back(make_base_connector());
        };
        add_face_handles(shape, "length", Kit_axis::x);
        add_proportional_handles(shape, "beam", {Kit_side::z_pos, Kit_side::z_neg}, {}, Kit_handle_place{0.7f, 0.6f, 0.5f});
        shapes.push_back(std::move(shape));
    }
}

} // namespace editor
