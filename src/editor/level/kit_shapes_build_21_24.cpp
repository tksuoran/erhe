#include "level/kit_shapes.hpp"
#include "level/kit_blocks.hpp"
#include "level/kit_check_text.hpp"
#include "level/kit_geometry.hpp"
#include "level/kit_light.hpp"
#include "level/kit_mesh_builder.hpp"

#include <fmt/format.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The shapes of build-order lines 21 - 24 of doc/plans/level_kit_more_shapes.md (doc/editor/level_tools.md).
// Every mesh's topology follows from its integer values and integer draws alone; floats only move vertices.

namespace editor {

namespace {


// Turned about the upright through base_center: local +X at the angle around +Y (a box's base centre and yaw).
[[nodiscard]] auto make_turned_frame(const glm::vec3& base_center, const float yaw) -> Kit_frame
{
    return make_kit_frame_turned(base_center, get_kit_around_y(yaw));
}

// Facets of a limb's bands that take a slot of their own: the bands from first_band, the strips from first_point.
class Limb_patch
{
public:
    uint32_t first_band {0};
    uint32_t band_count {0};
    uint32_t first_point{0};
    uint32_t point_count{0};
    uint32_t slot       {0};
};

// A closed limb on the loft: rings of point_count points along its axis, fans to the two end points, mapped around at
// around_length (0: widest cells) and along by ring_t (empty: longest cells). slots: the start fan's, each band's, the end's.
void add_limb(
    Kit_mesh_builder&                builder,
    const std::span<const glm::vec3> ring_points,
    const int                        point_count,
    const glm::vec3&                 start_point,
    const glm::vec3&                 end_point,
    const std::span<const uint32_t>  slots,
    const Limb_patch&                patch = Limb_patch{},
    const float                      around_length = 0.0f,
    const std::span<const float>     ring_t = {}
)
{
    const uint32_t n     = static_cast<uint32_t>(point_count);
    const uint32_t bands = (static_cast<uint32_t>(ring_points.size()) / n) - 1;
    const std::array<uint32_t, 2> end_slots{slots[0], slots[bands + 1]};
    std::vector<uint32_t> cell_slots;
    if (patch.band_count > 0) {
        for (uint32_t r = 0; r < bands; ++r) {
            const bool in_bands = (r >= patch.first_band) && (r < (patch.first_band + patch.band_count));
            for (uint32_t i = 0; i < n; ++i) {
                const bool in_patch = in_bands && (i >= patch.first_point) && (i < (patch.first_point + patch.point_count));
                cell_slots.push_back(in_patch ? patch.slot : slots[r + 1]);
            }
        }
    }
    std::vector<float> longest_t;
    if (ring_t.empty()) {
        get_kit_longest_cell_t(ring_points, point_count, longest_t);
    }
    std::vector<float> widest_s;
    const float        around = (around_length > 0.0f) ? around_length : get_kit_widest_cell_s(ring_points, point_count, Kit_loft_wrap::closed, widest_s);
    add_loft(builder, Kit_loft{
        .points        = ring_points,
        .point_count   = point_count,
        .first_end     = Kit_loft_end::fan,
        .last_end      = Kit_loft_end::fan,
        .first_point   = start_point,
        .last_point    = end_point,
        .cell          = Kit_loft_cell::diagonal_a,
        .band_slots    = slots.subspan(1, bands),
        .cell_slots    = cell_slots,
        .end_slots     = end_slots,
        .around_length = around,
        .point_s       = widest_s,
        .ring_t        = ring_t.empty() ? std::span<const float>{longest_t} : ring_t,
        .seam_point    = get_kit_loft_texture_seam_point(ring_points, point_count)
    });
}

//
// Bridge deck: a slab along X under paving stones between kerbs or parapets, on beams, on piers under beams, or on
// arches between piers. Half piers and half posts stand at the ends: two decks joined make whole ones.
//

constexpr uint32_t bridge_stone_slot = 0;
constexpr uint32_t bridge_floor_slot = 1;
constexpr uint32_t bridge_trim_slot  = 2;
constexpr int      bridge_span_max   = 4;
constexpr int      bridge_course_max = 16;

enum class Bridge_supports : unsigned int { none = 0, piers, arched };
enum class Bridge_parapet  : unsigned int { none = 0, solid, open };

[[nodiscard]] auto get_bridge_supports(const std::string_view name) -> Bridge_supports
{
    if (name == "piers") {
        return Bridge_supports::piers;
    }
    if (name == "arched") {
        return Bridge_supports::arched;
    }
    return Bridge_supports::none;
}

[[nodiscard]] auto get_bridge_parapet(const std::string_view name) -> Bridge_parapet
{
    if (name == "solid") {
        return Bridge_parapet::solid;
    }
    if (name == "open") {
        return Bridge_parapet::open;
    }
    return Bridge_parapet::none;
}

// The deck's sizes at the values; every member shrinks with a short, narrow or low deck.
class Bridge_form
{
public:
    explicit Bridge_form(const Kit_parameter_values& values)
        : supports      {get_bridge_supports(values.get_enum("supports"))}
        , parapet       {get_bridge_parapet(values.get_enum("parapet"))}
        , spans         {std::clamp(values.get_int("spans"), 1, bridge_span_max)}
        , courses       {std::clamp(values.get_int("courses"), 1, bridge_course_max)}
        , length        {values.get_float("length")}
        , half_l        {0.5f * length}
        , half_w        {0.5f * values.get_float("width")}
        , parapet_height{values.get_float("parapet_height")}
    {
        const float thickness = values.get_float("thickness");
        bay  = length / static_cast<float>(spans);
        pier = std::min(std::clamp(0.16f * bay, 0.3f, 0.9f), 0.3f * bay);
        lip  = std::clamp(0.06f * half_w, 0.03f, 0.08f);
        wall = std::clamp(0.15f * half_w, 0.1f, 0.3f);
        if (supports == Bridge_supports::none) {
            beam  = std::clamp(0.8f * thickness, 0.1f, 0.5f);
            slab  = thickness;
            under = beam;
        } else {
            const float height = values.get_float("height");
            slab  = std::min(thickness, 0.4f * height);
            under = height - slab;
            beam  = std::min(0.8f * slab, 0.2f * under);
        }
        top    = under + slab;
        paving = std::min(0.05f, 0.25f * slab);
        inner  = half_w - lip - wall;
    }

    // The upright through the middle of support i, 0 to spans.
    [[nodiscard]] auto get_support_x(const int i) const -> float { return -half_l + (bay * static_cast<float>(i)); }

    // What the agent walks between: the kerbs' outer edges, or the posts of a parapet.
    [[nodiscard]] auto get_clear_width() const -> float
    {
        return (parapet == Bridge_parapet::none) ? (2.0f * half_w) : (2.0f * (inner - lip));
    }

    Bridge_supports supports      {Bridge_supports::arched};
    Bridge_parapet  parapet       {Bridge_parapet::solid};
    int             spans         {1};
    int             courses       {1};
    float           length        {0.0f};
    float           half_l        {0.0f};
    float           half_w        {0.0f};
    float           parapet_height{0.0f};
    float           bay           {0.0f}; // from support to support
    float           pier          {0.0f}; // a whole pier's size along X
    float           lip           {0.0f}; // the step between two members that stand out of one another
    float           wall          {0.0f}; // thickness of a kerb and a parapet
    float           beam          {0.0f}; // height of the beams under the slab
    float           slab          {0.0f};
    float           under         {0.0f}; // the slab's underside
    float           top           {0.0f}; // the walking surface
    float           paving        {0.0f}; // thickness of the paving stones above the slab
    float           inner         {0.0f}; // z of a kerb's inner face
};

// The solid between two polylines from the right foot to the left, `lower` inside `upper`, through z = +-half_z: a
// loft of four-point sections mapped along the arch, its seam on the intrados' front edge; segment i takes
// slots[i % 2].
void add_arch_band(
    Kit_mesh_builder&                builder,
    const std::span<const glm::vec2> lower,
    const std::span<const glm::vec2> upper,
    const float                      half_z,
    const std::array<uint32_t, 2>&   slots
)
{
    const std::size_t count = lower.size();
    std::vector<glm::vec3> points;
    std::vector<uint32_t>  band_slots;
    for (std::size_t i = 0; i < count; ++i) {
        points.push_back(glm::vec3{lower[i],  half_z});
        points.push_back(glm::vec3{upper[i],  half_z});
        points.push_back(glm::vec3{upper[i], -half_z});
        points.push_back(glm::vec3{lower[i], -half_z});
        if ((i + 1) < count) {
            band_slots.push_back(slots[i % 2]);
        }
    }
    add_loft(builder, Kit_loft{.points = points, .point_count = 4, .band_slots = band_slots, .map = Kit_loft_map::along, .seam_point = 0});
}

// The wall between a polyline and the level line over it, through z = +-half_z: an extrusion along z of the
// outline in convex cells, so its front and back are flat; the seam lies at the level line's right corner.
void add_spandrel_wall(Kit_mesh_builder& builder, const std::span<const glm::vec2> lower, const float level, const float half_z)
{
    const uint32_t count = static_cast<uint32_t>(lower.size());
    std::vector<glm::vec3>             outline;
    std::vector<std::vector<uint32_t>> pieces;
    for (uint32_t i = 0; i < count; ++i) {
        outline.push_back(glm::vec3{lower[i].x, level, half_z});
    }
    for (uint32_t i = count; i-- > 0;) {
        outline.push_back(glm::vec3{lower[i], half_z});
    }
    for (uint32_t i = 0; (i + 1) < count; ++i) {
        pieces.push_back({(2 * count) - 2 - i, (2 * count) - 1 - i, i, i + 1});
    }
    add_extrusion(builder, Kit_extrusion{
        .outline    = outline,
        .depth      = glm::vec3{0.0f, 0.0f, -2.0f * half_z},
        .cap_pieces = pieces,
        .map        = Kit_extrusion_map::along
    });
}

// The x range of what stands on support i with the given half size, reaching `over` further on the sides that are
// not the deck's ends: half of it at an end.
[[nodiscard]] auto get_bridge_support_range(const Bridge_form& form, const int i, const float half_size, const float over) -> glm::vec2
{
    const float x = form.get_support_x(i);
    return glm::vec2{(i == 0) ? x : (x - half_size - over), (i == form.spans) ? x : (x + half_size + over)};
}

void add_bridge_paving(Kit_mesh_builder& builder, const Bridge_form& form)
{
    builder.set_slot(bridge_floor_slot);
    const float course = form.length / static_cast<float>(form.courses);
    const float gap    = std::min(0.015f, 0.06f * course);
    const float half_p = form.inner - gap;
    const float low    = form.top - (1.5f * form.paving);
    for (int k = 0; k < form.courses; ++k) {
        const float x0 = -form.half_l + (course * static_cast<float>(k)) + (0.5f * gap);
        const float x1 = -form.half_l + (course * static_cast<float>(k + 1)) - (0.5f * gap);
        // Courses of two and of three stones alternate from both ends, so the joints break and the deck mirrors.
        const bool three = (std::min(k, form.courses - 1 - k) % 2) == 1;
        if (three) {
            const float third = half_p / 3.0f;
            builder.add_box(glm::vec3{x0, low, -half_p},               glm::vec3{x1, form.top, -third - (0.5f * gap)});
            builder.add_box(glm::vec3{x0, low, -third + (0.5f * gap)}, glm::vec3{x1, form.top,  third - (0.5f * gap)});
            builder.add_box(glm::vec3{x0, low,  third + (0.5f * gap)}, glm::vec3{x1, form.top,  half_p});
        } else {
            builder.add_box(glm::vec3{x0, low, -half_p},     glm::vec3{x1, form.top, -0.5f * gap});
            builder.add_box(glm::vec3{x0, low,  0.5f * gap}, glm::vec3{x1, form.top,  half_p});
        }
    }
}

// The kerb, wall or curb of the side (+1 or -1) with its posts, copings or rails.
void add_bridge_side(Kit_mesh_builder& builder, const Bridge_form& form, const float side)
{
    const float z_in   = form.inner;
    const float z_out  = form.inner + form.wall;
    const float low    = form.top - (1.5f * form.paving);
    const float height = form.parapet_height;
    const Kit_box_map along_x = make_kit_box_map_along(Kit_axis::x);
    const Kit_box_map along_y = make_kit_box_map_along(Kit_axis::y);
    const auto add_side_box = [&builder, side](const float x0, const float x1, const float y0, const float y1, const float z0, const float z1, const Kit_box_map& map = {}) {
        builder.add_box(Kit_frame{}, glm::vec3{x0, y0, std::min(side * z0, side * z1)}, glm::vec3{x1, y1, std::max(side * z0, side * z1)}, map);
    };
    builder.set_slot(bridge_stone_slot);
    if (form.parapet == Bridge_parapet::none) {
        add_side_box(-form.half_l, form.half_l, low, form.top, z_in, z_out);
        return;
    }
    const float coping   = std::min(0.08f, 0.2f * height);
    const float curb     = std::min(0.12f, 0.15f * height);
    const float post     = 0.45f * form.pier; // half a post's size along X
    const float post_top = form.top + height + (0.5f * coping);
    const float post_cap = std::min(0.06f, 0.12f * height);
    const float wall_top = (form.parapet == Bridge_parapet::solid) ? (form.top + height - coping) : (form.top + curb);
    add_side_box(-form.half_l, form.half_l, low, wall_top, z_in, z_out);
    for (int i = 0; i <= form.spans; ++i) {
        const glm::vec2 shaft = get_bridge_support_range(form, i, post, 0.0f);
        const glm::vec2 cap   = get_bridge_support_range(form, i, post, 0.3f * form.lip);
        builder.set_slot(bridge_stone_slot);
        add_side_box(shaft.x, shaft.y, form.top - (1.2f * form.paving), post_top, z_in - form.lip, z_out + (0.6f * form.lip), along_y);
        builder.set_slot(bridge_trim_slot);
        add_side_box(cap.x, cap.y, post_top, post_top + post_cap, z_in - (1.3f * form.lip), form.half_w);
    }
    const float embed = 0.2f * post;
    for (int i = 0; i < form.spans; ++i) {
        // What runs between two posts reaches into both.
        const float x0 = get_bridge_support_range(form, i,     post, 0.0f).y - embed;
        const float x1 = get_bridge_support_range(form, i + 1, post, 0.0f).x + embed;
        builder.set_slot(bridge_trim_slot);
        if (form.parapet == Bridge_parapet::solid) {
            add_side_box(x0, x1, form.top + height - coping, form.top + height, z_in - (0.5f * form.lip), z_out + (0.5f * form.lip), along_x);
            continue;
        }
        add_side_box(x0, x1, form.top + (0.82f * height), form.top + (0.94f * height), z_in + (0.15f * form.wall), z_out - (0.15f * form.wall), along_x);
        add_side_box(x0, x1, form.top + (0.46f * height), form.top + (0.54f * height), z_in + (0.3f * form.wall),  z_out - (0.3f * form.wall),  along_x);
        const int   balusters = (form.spans <= 2) ? 3 : 2;
        const float half      = std::min(0.22f * form.wall, 0.1f * (x1 - x0));
        const float middle    = 0.5f * (z_in + z_out);
        for (int k = 0; k < balusters; ++k) {
            const float x = x0 + embed + ((x1 - x0 - (2.0f * embed)) * static_cast<float>(k + 1) / static_cast<float>(balusters + 1));
            add_side_box(x - half, x + half, form.top + (0.5f * curb), form.top + (0.86f * height), middle - half, middle + half, along_y);
        }
    }
}

// The beams along the deck under its slab.
void add_bridge_beams(Kit_mesh_builder& builder, const Bridge_form& form)
{
    const float half = std::clamp(0.12f * form.half_w, 0.05f, 0.15f);
    builder.set_slot(bridge_trim_slot);
    for (const float side : {-1.0f, 1.0f}) {
        const float z = side * 0.5f * form.half_w;
        builder.add_box(Kit_frame{}, glm::vec3{-form.half_l, form.under - form.beam, z - half}, glm::vec3{form.half_l, form.under, z + half}, make_kit_box_map_along(Kit_axis::x));
    }
}

// Piers on plinths up to shaft_top, each with a band of trim.
void add_bridge_piers(Kit_mesh_builder& builder, const Bridge_form& form, const float shaft_top, const float band_low, const float band_high)
{
    const float plinth = std::min(0.25f, 0.15f * form.under);
    const float over   = std::min(form.lip, 0.2f * form.pier);
    for (int i = 0; i <= form.spans; ++i) {
        const glm::vec2 shaft = get_bridge_support_range(form, i, 0.5f * form.pier, 0.0f);
        const glm::vec2 wide  = get_bridge_support_range(form, i, 0.5f * form.pier, over);
        builder.set_slot(bridge_stone_slot);
        builder.add_box(Kit_frame{}, glm::vec3{wide.x,  0.0f,          -(form.half_w - (0.5f * form.lip))}, glm::vec3{wide.y,  plinth,    form.half_w - (0.5f * form.lip)}, make_kit_box_map_along(Kit_axis::z));
        builder.add_box(Kit_frame{}, glm::vec3{shaft.x, 0.5f * plinth, -(form.half_w - (1.5f * form.lip))}, glm::vec3{shaft.y, shaft_top, form.half_w - (1.5f * form.lip)}, make_kit_box_map_along(Kit_axis::y));
        builder.set_slot(bridge_trim_slot);
        builder.add_box(glm::vec3{wide.x,  band_low,      -(form.half_w - form.lip)},          glm::vec3{wide.y,  band_high, form.half_w - form.lip});
    }
}

// Segments of an arch: the more spans, the fewer; odd, so the voussoirs' slots mirror about the crown.
[[nodiscard]] auto get_bridge_arch_segments(const int spans) -> int
{
    constexpr std::array<int, bridge_span_max> segments{15, 11, 9, 7};
    return segments[static_cast<std::size_t>(spans - 1)];
}

// One span's arch: the opening's half width, the rise, the springing line and the voussoirs' depth.
class Bridge_arch
{
public:
    explicit Bridge_arch(const Bridge_form& form)
        : half  {0.5f * (form.bay - form.pier)}
        , crown {std::min(std::clamp(0.3f * half, 0.12f, 0.5f), 0.3f * form.under)}
        , rise  {std::min(half, (0.85f * form.under) - crown)}
        , spring{form.under - crown - rise}
        , depth {std::min(0.75f * crown, 0.4f * form.pier)}
    {
    }

    float half  {0.0f};
    float crown {0.0f}; // what lies over the opening's crown under the slab
    float rise  {0.0f};
    float spring{0.0f};
    float depth {0.0f};
};

void add_bridge_arches(Kit_mesh_builder& builder, const Bridge_form& form)
{
    const Bridge_arch arch{form};
    const int   segments = get_bridge_arch_segments(form.spans);
    const float band     = std::min(0.12f, 0.25f * arch.spring);
    add_bridge_piers(builder, form, form.under, arch.spring - band, arch.spring);
    for (int b = 0; b < form.spans; ++b) {
        const glm::vec2 foot{form.get_support_x(b) + (0.5f * form.bay), arch.spring};
        std::vector<glm::vec2> inner  = make_kit_arch_head_points(Kit_arch_head::round, arch.half,                       arch.rise,                       segments);
        std::vector<glm::vec2> outer  = make_kit_arch_head_points(Kit_arch_head::round, arch.half + arch.depth,          arch.rise + arch.depth,          segments);
        std::vector<glm::vec2> middle = make_kit_arch_head_points(Kit_arch_head::round, arch.half + (0.5f * arch.depth), arch.rise + (0.5f * arch.depth), segments);
        for (std::size_t i = 0; i < inner.size(); ++i) {
            inner [i] += foot;
            outer [i] += foot;
            middle[i] += foot;
        }
        // The voussoirs stand out of the spandrel wall, which fills from their middle up to the slab.
        add_arch_band(builder, inner,  outer, form.half_w - (2.0f * form.lip), {bridge_trim_slot, bridge_stone_slot});
        builder.set_slot(bridge_stone_slot);
        add_spandrel_wall(builder, middle, form.under, form.half_w - (3.0f * form.lip));
        const float chord  = arch.half * kit_pi / static_cast<float>(segments);
        const float low    = arch.spring + arch.rise - (0.15f * arch.depth);
        const float high   = arch.spring + arch.rise + arch.depth + (0.2f * arch.crown);
        const float narrow = 0.4f * chord;
        const float wide   = narrow + (0.25f * arch.depth);
        const float half_z = form.half_w - (1.7f * form.lip);
        const std::array<glm::vec3, 4> keystone{{
            {foot.x - narrow, low, half_z}, {foot.x + narrow, low, half_z}, {foot.x + wide, high, half_z}, {foot.x - wide, high, half_z}
        }};
        builder.set_slot(bridge_trim_slot);
        add_extrusion(builder, Kit_extrusion{.outline = keystone, .depth = glm::vec3{0.0f, 0.0f, -2.0f * half_z}, .map = Kit_extrusion_map::along});
    }
}

void generate_bridge_deck(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const Bridge_form form{values};
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    builder.set_slot(bridge_trim_slot);
    builder.add_box(glm::vec3{-form.half_l, form.under, -form.half_w}, glm::vec3{form.half_l, form.top - form.paving, form.half_w});
    add_bridge_paving(builder, form);
    add_bridge_side(builder, form,  1.0f);
    add_bridge_side(builder, form, -1.0f);
    if (form.supports == Bridge_supports::none) {
        add_bridge_beams(builder, form);
        // Cross beams under the slab at the supports' places.
        builder.set_slot(bridge_trim_slot);
        for (int i = 0; i <= form.spans; ++i) {
            const glm::vec2 range = get_bridge_support_range(form, i, 0.25f * form.pier, 0.0f);
            builder.add_box(Kit_frame{}, glm::vec3{range.x, 0.35f * form.beam, -(form.half_w - (2.0f * form.lip))}, glm::vec3{range.y, form.under, form.half_w - (2.0f * form.lip)}, make_kit_box_map_along(Kit_axis::z));
        }
    } else if (form.supports == Bridge_supports::piers) {
        const float cap = std::min(0.15f, 0.1f * form.under);
        add_bridge_beams(builder, form);
        add_bridge_piers(builder, form, form.under - form.beam - (0.5f * cap), form.under - form.beam - cap, form.under - form.beam);
    } else {
        add_bridge_arches(builder, form);
    }
    builder.write(mesh);
}

[[nodiscard]] auto check_bridge_walkability(const Kit_parameter_values& values, const Kit_agent& agent) -> std::string
{
    const Bridge_form form{values};
    const float clear     = form.get_clear_width();
    const float min_width = (2.0f * agent.radius) + kit_opening_margin;
    if (clear < min_width) {
        return fmt::format("{}: the deck's clear width {} m is narrower than the agent's {} m", values.get_shape()->id, print_short_length(clear, min_width), print_check_length(min_width));
    }
    return {};
}

//
// Buttress: stages of stone against a wall face at z = -depth / 2, each standing less far out than the one below under
// a sloping offset, on a plinth; the last under a slope back to the wall, a gablet or a pinnacle.
//

constexpr uint32_t buttress_stone_slot = 0;
constexpr uint32_t buttress_trim_slot  = 1;
constexpr int      buttress_step_max   = 4;

enum class Buttress_cap : unsigned int { weathered = 0, gabled, pinnacle };

[[nodiscard]] auto get_buttress_cap(const std::string_view name) -> Buttress_cap
{
    if (name == "gabled") {
        return Buttress_cap::gabled;
    }
    if (name == "pinnacle") {
        return Buttress_cap::pinnacle;
    }
    return Buttress_cap::weathered;
}

void generate_buttress(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const float        height = values.get_float("height");
    const float        depth  = values.get_float("depth");
    const float        width  = values.get_float("width");
    const int          steps  = std::clamp(values.get_int("steps"), 1, buttress_step_max);
    const Buttress_cap cap    = get_buttress_cap(values.get_enum("cap"));
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};

    const float back    = -0.5f * depth;
    const float chamfer = std::min({0.06f, 0.08f * depth, 0.1f * width});
    const float plinth  = std::min(0.12f * height, 0.35f);
    const float half_w  = (0.5f * width) - chamfer;        // the lowest stage's
    const float narrow  = std::min(0.025f, 0.04f * width); // each stage is this much narrower on both sides
    const float reach   = depth - chamfer;                 // the lowest stage's, from the wall face
    const float drip    = 0.5f * chamfer;

    // The front's z and the half width of stage k.
    const auto get_front = [back, reach, steps](const int k) -> float {
        return back + (reach * (1.0f - (0.55f * static_cast<float>(k) / static_cast<float>(steps))));
    };
    const auto get_half = [half_w, narrow](const int k) -> float {
        return half_w - (narrow * static_cast<float>(k));
    };
    const float last_front = get_front(steps - 1);
    const float last_half  = get_half(steps - 1);
    const float last_reach = last_front - back;
    // What stands over the last stage's front edge.
    float cap_height = 0.0f;
    if (cap == Buttress_cap::weathered) {
        cap_height = std::min(1.3f * last_reach, 0.22f * height);
    } else if (cap == Buttress_cap::gabled) {
        cap_height = std::min(1.9f * last_half, 0.2f * height);
    } else {
        cap_height = std::min(5.0f * last_half, 0.3f * height);
    }
    const float foot  = 0.5f * plinth;
    const float eaves = height - cap_height;
    // The stages' front edges: the lower a stage, the higher it is.
    std::array<float, buttress_step_max + 1> edges{};
    const float weights = 0.5f * static_cast<float>(steps * (steps + 3));
    float sum = 0.0f;
    edges[0] = foot;
    for (int k = 0; k < steps; ++k) {
        sum += static_cast<float>(steps + 1 - k);
        edges[static_cast<std::size_t>(k + 1)] = foot + ((eaves - foot) * sum / weights);
    }

    builder.set_slot(buttress_stone_slot);
    {
        const float x = 0.5f * width;
        const float z = 0.5f * depth;
        const std::array<glm::vec3, 5> outline{{
            {x, 0.0f, back}, {x, plinth, back}, {x, plinth, z - chamfer}, {x, plinth - chamfer, z}, {x, 0.0f, z}
        }};
        add_extrusion(builder, Kit_extrusion{.outline = outline, .depth = glm::vec3{-width, 0.0f, 0.0f}, .map = Kit_extrusion_map::along});
    }
    for (int k = 0; k < steps; ++k) {
        const std::size_t index = static_cast<std::size_t>(k);
        const bool  last  = (k + 1) == steps;
        const float x     = get_half(k);
        const float front = get_front(k);
        const float low   = (k == 0) ? foot : (edges[index] - std::min(0.05f, 0.1f * (edges[index] - edges[index - 1])));
        const float high  = edges[index + 1];
        builder.set_slot(buttress_stone_slot);
        if (last) {
            // Under a slope back to the wall, or flat under a gablet or a pinnacle.
            const float top = (cap == Buttress_cap::weathered) ? height : high;
            const std::array<glm::vec3, 4> outline{{{x, low, back}, {x, top, back}, {x, high, front}, {x, low, front}}};
            add_extrusion(builder, Kit_extrusion{.outline = outline, .depth = glm::vec3{-2.0f * x, 0.0f, 0.0f}, .map = Kit_extrusion_map::along});
        } else {
            const float next     = get_front(k + 1);
            const float shoulder = high + std::min(1.3f * (front - next), 0.5f * (edges[index + 2] - high));
            const std::array<glm::vec3, 5> outline{{{x, low, back}, {x, shoulder, back}, {x, shoulder, next}, {x, high, front}, {x, low, front}}};
            add_extrusion(builder, Kit_extrusion{.outline = outline, .depth = glm::vec3{-2.0f * x, 0.0f, 0.0f}, .map = Kit_extrusion_map::along});
        }
        if (!last || (cap == Buttress_cap::weathered)) {
            // A drip course under the offset.
            const float course = std::min(0.06f, 0.2f * (high - low));
            builder.set_slot(buttress_trim_slot);
            builder.add_box(Kit_frame{}, glm::vec3{-(x + drip), high - course, back}, glm::vec3{x + drip, high, front + drip}, make_kit_box_map_along(Kit_axis::x));
        }
    }
    if (cap == Buttress_cap::gabled) {
        // A gablet over the last stage: its ridge runs out from the wall.
        const float x     = last_half + chamfer;
        const float base  = std::min(0.05f, 0.15f * cap_height);
        const float inset = 0.3f * chamfer;
        const float front = last_front + chamfer - inset;
        builder.set_slot(buttress_trim_slot);
        builder.add_box(Kit_frame{}, glm::vec3{-x, eaves, back}, glm::vec3{x, eaves + base, last_front + chamfer}, make_kit_box_map_along(Kit_axis::x));
        const std::array<glm::vec3, 3> gable{{
            {-(x - inset), eaves + (0.5f * base), front}, {x - inset, eaves + (0.5f * base), front}, {0.0f, height, front}
        }};
        builder.set_slot(buttress_stone_slot);
        add_extrusion(builder, Kit_extrusion{.outline = gable, .depth = glm::vec3{0.0f, 0.0f, back - front}, .map = Kit_extrusion_map::along});
    } else if (cap == Buttress_cap::pinnacle) {
        // A square pinnacle at the front of the last stage: a base, a shaft under a band and a spire.
        const float side   = std::min(last_half, 0.5f * last_reach);
        const float center = last_front - side;
        const float base   = std::min(0.06f, 0.1f * cap_height);
        const float shaft  = 0.3f * cap_height;
        const float inside = 0.88f * side;
        const float spire  = 0.8f * side;
        const float low    = eaves + shaft + (0.5f * base);
        builder.set_slot(buttress_trim_slot);
        builder.add_box(glm::vec3{-(side + drip), eaves, center - side - drip}, glm::vec3{side + drip, eaves + base, center + side + drip});
        builder.add_box(glm::vec3{-side, eaves + shaft, center - side}, glm::vec3{side, eaves + shaft + base, center + side});
        builder.set_slot(buttress_stone_slot);
        builder.add_box(glm::vec3{-inside, eaves + (0.5f * base), center - inside}, glm::vec3{inside, eaves + shaft + (0.3f * base), center + inside});
        // The spire: a pyramid over its foot, the foot's first point at the back.
        const std::array<glm::vec3, 4> spire_foot{{
            {-spire, low, center - spire}, {spire, low, center - spire}, {spire, low, center + spire}, {-spire, low, center + spire}
        }};
        add_extrusion(builder, Kit_extrusion{.outline = spire_foot, .apex = glm::vec3{0.0f, height, center}});
    }
    builder.write(mesh);
}

//
// Log: a lying trunk with cut ends, a stump on its roots, or a barkless piece of driftwood, with branch stubs. A lying
// trunk rests on its two lowest lines of points, pressed flat into the ground plane.
//

constexpr uint32_t log_bark_slot      = 0;
constexpr uint32_t log_sapwood_slot   = 1;
constexpr uint32_t log_heartwood_slot = 2;
constexpr int      log_stub_max       = 4;
constexpr int      log_stub_sides     = 5;
constexpr int      log_bands          = 8;    // of a lying trunk; even, so a ring lies over the origin
constexpr float    log_stump_share    = 0.4f; // a stump's height in lengths
constexpr glm::vec2 log_root_reach    {0.35f, 1.0f}; // a root's reach in shares of its station's, least and most
constexpr glm::vec2 log_between_reach {0.05f, 0.2f}; // the same of a point between two roots
constexpr float     log_cut_irregular {0.12f};       // a stump's heartwood ring moves in and out by this share

enum class Log_form : unsigned int { log = 0, stump, driftwood };

[[nodiscard]] auto get_log_form(const std::string_view name) -> Log_form
{
    if (name == "stump") {
        return Log_form::stump;
    }
    if (name == "driftwood") {
        return Log_form::driftwood;
    }
    return Log_form::log;
}

// Point i of n of a ring about an axis along +X, counter-clockwise seen from +X; the ground lies between the last
// point and the first.
[[nodiscard]] auto get_lying_direction(const int i, const int n) -> glm::vec3
{
    const float angle = (-0.5f * kit_pi) + ((static_cast<float>(i) + 0.5f) * kit_two_pi / static_cast<float>(n));
    return glm::vec3{0.0f, std::sin(angle), -std::cos(angle)};
}

// Where a lying trunk's axis rests over the ground: its two lowest lines of points end up in the ground.
[[nodiscard]] auto get_lying_axis_height(const float radius, const int n) -> float
{
    return 0.9f * radius * std::cos(kit_pi / static_cast<float>(n));
}

class Log_values
{
public:
    explicit Log_values(const Kit_parameter_values& values)
        : form  {get_log_form(values.get_enum("form"))}
        , length{values.get_float("length")}
        , radius{0.5f * values.get_float("width")}
        , bend  {values.get_float("bend")}
        , stubs {std::clamp(values.get_int("stubs"), 0, log_stub_max)}
        , sides {std::max(values.get_int("segments"), 6)}
    {
    }

    // A lying trunk's radius share at s, -0.5 to 0.5 along its length.
    [[nodiscard]] auto get_share(const float s) const -> float
    {
        if (form == Log_form::log) {
            return 1.0f - (0.1f * s);
        }
        // Driftwood: full about the middle, thin toward both ends.
        const float plateau = 1.0f / static_cast<float>(log_bands);
        const float out     = std::max(std::abs(s) - plateau, 0.0f) / (0.5f - plateau);
        return 1.0f - (0.72f * std::pow(out, 1.4f));
    }
    // Its axis there: bowed toward -Z, and driftwood's ends rise.
    [[nodiscard]] auto get_axis(const float s) const -> glm::vec3
    {
        const float plateau = 1.0f / static_cast<float>(log_bands);
        const float out     = std::max(std::abs(s) - plateau, 0.0f);
        const float lift    = (form == Log_form::driftwood) ? ((0.12f + (0.4f * bend)) * length * out * out) : 0.0f;
        return glm::vec3{s * length, get_lying_axis_height(radius, sides) + lift, -0.6f * bend * length * s * s};
    }

    Log_form form  {Log_form::log};
    float    length{0.0f};
    float    radius{0.0f};
    float    bend  {0.0f};
    int      stubs {0};
    int      sides {10};
};

// A branch stub from `root` inside the trunk along `direction`: a collar where it leaves the trunk, then a cut end
// with its bark, or driftwood's broken point.
void add_log_stub(Kit_mesh_builder& builder, const Log_values& log, const glm::vec3& root, const glm::vec3& direction, const float inside, const float radius, const float reach)
{
    const glm::vec3 reference = (std::abs(direction.x) > 0.9f) ? kit_y_axis : kit_x_axis;
    const glm::vec3 u = glm::normalize(glm::cross(direction, reference));
    const glm::vec3 v = glm::cross(direction, u);
    const bool pointed = (log.form == Log_form::driftwood);
    // (distance along the stub, radius share) of the rings; the last is the bark's edge in a cut end.
    const std::array<glm::vec2, 5> stations{{
        {0.0f, 1.4f}, {inside, 1.25f}, {inside + (0.4f * reach), 0.95f}, {inside + reach, pointed ? 0.5f : 0.85f}, {inside + reach, 0.62f}
    }};
    const std::size_t ring_count = pointed ? 4 : 5;
    std::vector<glm::vec3> points;
    for (std::size_t r = 0; r < ring_count; ++r) {
        for (int i = 0; i < log_stub_sides; ++i) {
            const float angle = kit_two_pi * static_cast<float>(i) / static_cast<float>(log_stub_sides);
            points.push_back(root + (stations[r].x * direction) + ((radius * stations[r].y) * ((std::cos(angle) * u) + (std::sin(angle) * v))));
        }
    }
    const glm::vec3 start = root - (std::min(0.1f * inside, 0.25f * root.y) * direction);
    if (pointed) {
        const std::array<uint32_t, 5> slots{log_sapwood_slot, log_sapwood_slot, log_sapwood_slot, log_sapwood_slot, log_heartwood_slot};
        add_limb(builder, points, log_stub_sides, start, root + ((inside + (1.45f * reach)) * direction) + ((0.4f * radius) * u), slots);
    } else {
        const std::array<uint32_t, 6> slots{log_bark_slot, log_bark_slot, log_bark_slot, log_bark_slot, log_bark_slot, log_sapwood_slot};
        add_limb(builder, points, log_stub_sides, start, root + ((inside + reach) * direction), slots);
    }
}

// The length around a lying trunk from its dimensions (its point count follows the detail): its widest ring's.
[[nodiscard]] auto get_trunk_around_length(const Log_values& log) -> float
{
    float widest = 0.0f;
    for (int k = 0; k <= log_bands; ++k) {
        widest = std::max(widest, log.get_share((static_cast<float>(k) / static_cast<float>(log_bands)) - 0.5f));
    }
    return kit_two_pi * log.radius * widest;
}

void add_lying_trunk(Kit_mesh_builder& builder, const Log_values& log, Kit_random& random)
{
    const int         n      = log.sides;
    const std::size_t count  = static_cast<std::size_t>(n);
    const bool        is_log = (log.form == Log_form::log);
    // How the two cuts lean from square: the run of x per z.
    const float                cut_start = 0.3f * draw_kit_signed(random);
    const float                cut_end   = 0.3f * draw_kit_signed(random);
    const std::array<float, 2> cut{cut_start, cut_end};
    std::vector<glm::vec3> outer;  // the rings of the trunk's surface
    std::vector<glm::vec3> centers;
    for (int k = 0; k <= log_bands; ++k) {
        const bool  is_end  = (k == 0) || (k == log_bands);
        const bool  plateau = std::abs((2 * k) - log_bands) <= 2;
        const float s       = (static_cast<float>(k) / static_cast<float>(log_bands)) - 0.5f;
        glm::vec3 center = log.get_axis(s);
        float     share  = log.get_share(s);
        if (!is_end) {
            center.x += 0.2f * (log.length / static_cast<float>(log_bands)) * draw_kit_signed(random);
        }
        if (!is_log && !plateau) {
            share    *= 1.0f + (0.18f * draw_kit_signed(random));
            center.z += 0.25f * log.radius * draw_kit_signed(random);
        }
        centers.push_back(center);
        for (int i = 0; i < n; ++i) {
            const float     radius = log.radius * share * (1.0f + (0.03f * draw_kit_signed(random)));
            const glm::vec3 out    = radius * get_lying_direction(i, n);
            glm::vec3 point = center + out;
            if (is_log && is_end) {
                point.x += cut[(k == 0) ? 0 : 1] * out.z;
            }
            point.y = std::max(point.y, 0.0f);
            outer.push_back(point);
        }
    }
    if (!is_log) {
        // Broken ends: a point beyond each, off the axis.
        std::vector<uint32_t> slots(static_cast<std::size_t>(log_bands) + 2, log_sapwood_slot);
        slots.front() = log_heartwood_slot;
        slots.back()  = log_heartwood_slot;
        const float     reach = 0.06f * log.length;
        const float     start_x = -reach * random.next_range(0.6f, 1.2f);
        const float     start_y = 0.3f * log.radius * random.next_unit();
        const float     start_z = 0.3f * log.radius * draw_kit_signed(random);
        const float     end_x   = reach * random.next_range(0.6f, 1.2f);
        const float     end_y   = 0.3f * log.radius * random.next_unit();
        const float     end_z   = 0.3f * log.radius * draw_kit_signed(random);
        const glm::vec3 start   = centers.front() + glm::vec3{start_x, start_y, start_z};
        const glm::vec3 end     = centers.back()  + glm::vec3{end_x, end_y, end_z};
        // A patch of bark is left on the upper side about the middle.
        const uint32_t quarter = static_cast<uint32_t>(n) / 4;
        const Limb_patch bark{.first_band = (log_bands / 2) - 2, .band_count = 3, .first_point = quarter, .point_count = quarter + 1, .slot = log_bark_slot};
        add_limb(builder, outer, n, start, end, slots, bark, get_trunk_around_length(log));
        return;
    }
    // A cut end: the bark's edge and the heartwood's about the pith, all in the cut's plane through the ring's center.
    std::vector<glm::vec3> points;
    const auto add_cut_ring = [&](const std::size_t ring, const float share, const float irregular) {
        for (std::size_t i = 0; i < count; ++i) {
            const glm::vec3 out = outer[(ring * count) + i] - centers[ring];
            points.push_back(centers[ring] + ((share * (1.0f + (irregular * draw_kit_signed(random)))) * out));
        }
    };
    const auto get_pith = [&](const std::size_t ring, const std::size_t which) -> glm::vec3 {
        const float z = 0.12f * log.radius * draw_kit_signed(random);
        return centers[ring] + glm::vec3{cut[which] * z, 0.1f * log.radius * draw_kit_signed(random), z};
    };
    const std::size_t last = static_cast<std::size_t>(log_bands);
    add_cut_ring(0, 0.5f,  0.12f);
    add_cut_ring(0, 0.86f, 0.0f);
    points.insert(points.end(), outer.begin(), outer.end());
    add_cut_ring(last, 0.86f, 0.0f);
    add_cut_ring(last, 0.5f,  0.12f);
    std::vector<uint32_t> slots(static_cast<std::size_t>(log_bands) + 6, log_bark_slot);
    slots[0] = log_heartwood_slot;
    slots[1] = log_sapwood_slot;
    slots[slots.size() - 2] = log_sapwood_slot;
    slots[slots.size() - 1] = log_heartwood_slot;
    const glm::vec3 start = get_pith(0, 0);
    const glm::vec3 end   = get_pith(last, 1);
    add_limb(builder, points, n, start, end, slots, Limb_patch{}, get_trunk_around_length(log));
}

void add_lying_stubs(Kit_mesh_builder& builder, const Log_values& log, Kit_random& random)
{
    const bool is_log = (log.form == Log_form::log);
    for (int j = 0; j < log.stubs; ++j) {
        // Along the middle of the trunk, on its upper half, to the two sides in turn and toward the trunk's end.
        const float     s      = (0.6f * ((static_cast<float>(j) + 0.5f) / static_cast<float>(log.stubs))) - 0.3f + (0.05f * draw_kit_signed(random));
        const float     side   = ((j % 2) == 0) ? 1.0f : -1.0f;
        const float     angle  = (0.5f * kit_pi) + (side * random.next_range(0.35f, 1.1f));
        const glm::vec3 radial {0.0f, std::sin(angle), -std::cos(angle)};
        const float     along  = ((s < 0.0f) ? -1.0f : 1.0f) * random.next_range(0.3f, 0.8f);
        const glm::vec3 out    = glm::normalize(radial + (along * kit_x_axis));
        const float     trunk  = log.radius * log.get_share(s);
        const float     radius = std::min(trunk * random.next_range(0.26f, 0.36f), 0.1f * log.length);
        const float     reach  = trunk * (is_log ? random.next_range(0.5f, 1.0f) : random.next_range(1.2f, 2.4f));
        add_log_stub(builder, log, log.get_axis(s) + ((0.4f * trunk) * radial), out, 0.75f * trunk, radius, reach);
    }
}

// The height of a stump's cut at its middle.
[[nodiscard]] auto get_stump_height(const Log_values& log) -> float
{
    return log_stump_share * log.length;
}

void add_stump(Kit_mesh_builder& builder, const Log_values& log, Kit_random& random)
{
    const int       n      = log.sides;
    const float     height = get_stump_height(log);
    const glm::vec3 lean   = std::min(0.3f * log.bend * height, 0.6f * log.radius) * get_kit_around_y(random.next_range(0.0f, kit_two_pi));
    const float     phase  = random.next_range(0.0f, kit_two_pi);
    // Every second line of points is a root; a root reaches out by its own share.
    std::vector<float> roots(static_cast<std::size_t>(n), 0.0f);
    for (int i = 0; i < n; ++i) {
        const glm::vec2& reach = ((i % 2) == 0) ? log_root_reach : log_between_reach;
        roots[static_cast<std::size_t>(i)] = random.next_range(reach.x, reach.y);
    }
    // The cut's rise per run; a low wide stump's cut is nearly level.
    const float     cut_tilt  = std::min(random.next_range(0.05f, 0.2f), 0.25f * height / log.radius);
    const glm::vec3 cut_slope = cut_tilt * get_kit_around_y(random.next_range(0.0f, kit_two_pi));
    // (height share, radius share, a root's reach in radii, unevenness of the height)
    const std::array<glm::vec4, 5> stations{{
        {0.0f, 1.15f, 1.0f, 0.0f}, {0.12f, 1.06f, 0.45f, 0.03f}, {0.3f, 0.98f, 0.12f, 0.04f}, {0.65f, 0.94f, 0.0f, 0.03f}, {1.0f, 0.92f, 0.0f, 0.0f}
    }};
    std::vector<glm::vec3> points;
    std::vector<glm::vec3> rim; // the top ring's places from the axis
    const auto get_center = [&lean, height](const float share) -> glm::vec3 {
        return ((share * share) * lean) + ((share * height) * kit_y_axis);
    };
    for (std::size_t r = 0; r < stations.size(); ++r) {
        const glm::vec4& station = stations[r];
        const bool       is_top  = ((r + 1) == stations.size());
        const glm::vec3  center  = get_center(station.x);
        for (int i = 0; i < n; ++i) {
            const float     angle  = phase + (kit_two_pi * static_cast<float>(i) / static_cast<float>(n));
            const float     radius = log.radius * (station.y + (station.z * roots[static_cast<std::size_t>(i)])) * (1.0f + (0.04f * draw_kit_signed(random)));
            const glm::vec3 out    = radius * get_kit_around_y(angle);
            glm::vec3 point = center + out;
            if (is_top) {
                point.y += glm::dot(cut_slope, out);
                rim.push_back(out);
            } else {
                point.y += station.w * height * draw_kit_signed(random);
            }
            points.push_back(point);
        }
    }
    const glm::vec3 top = get_center(1.0f);
    for (const float share : {0.86f, 0.5f}) {
        for (int i = 0; i < n; ++i) {
            const float     irregular = (share < 0.6f) ? (1.0f + (log_cut_irregular * draw_kit_signed(random))) : 1.0f;
            const glm::vec3 out       = (share * irregular) * rim[static_cast<std::size_t>(i)];
            points.push_back(top + out + (glm::dot(cut_slope, out) * kit_y_axis));
        }
    }
    const float     pith_x = draw_kit_signed(random);
    const float     pith_z = draw_kit_signed(random);
    const glm::vec3 pith   = (0.12f * log.radius) * glm::vec3{pith_x, 0.0f, pith_z};
    const std::array<uint32_t, 8> slots{
        log_bark_slot, log_bark_slot, log_bark_slot, log_bark_slot, log_bark_slot, log_bark_slot, log_sapwood_slot, log_heartwood_slot
    };
    // From the dimensions, not the points (their count follows the detail): around at the root ring, the widest, its
    // outline from the mean reaches; along by the rings' profile at the farthest and the nearest reach.
    const float mean_reach = 0.25f * (log_root_reach.x + log_root_reach.y + log_between_reach.x + log_between_reach.y);
    const float root_ring  = kit_two_pi * log.radius * (stations[0].y + (stations[0].z * mean_reach));
    std::vector<glm::vec3> profile;
    for (const glm::vec4& station : stations) {
        for (const float reach : {log_root_reach.y, log_between_reach.x}) {
            profile.push_back(glm::vec3{log.radius * (station.y + (station.z * reach)), station.x * height, 0.0f});
        }
    }
    for (const float share : {0.86f, 0.5f * (1.0f - log_cut_irregular)}) {
        for (int k = 0; k < 2; ++k) {
            profile.push_back(glm::vec3{log.radius * stations.back().y * share, height, 0.0f});
        }
    }
    std::vector<float> ring_t;
    get_kit_longest_cell_t(profile, 2, ring_t);
    add_limb(builder, points, n, glm::vec3{0.0f}, top + pith + (glm::dot(cut_slope, pith) * kit_y_axis), slots, Limb_patch{}, root_ring, ring_t);

    for (int j = 0; j < log.stubs; ++j) {
        const float     share  = 0.4f + (0.4f * ((static_cast<float>(j) + 0.5f) / static_cast<float>(log.stubs))) + (0.04f * draw_kit_signed(random));
        const float     angle  = phase + (kit_golden_angle * static_cast<float>(j)) + (0.4f * draw_kit_signed(random));
        const glm::vec3 radial = get_kit_around_y(angle);
        const glm::vec3 out    = glm::normalize(radial + (random.next_range(0.4f, 0.9f) * kit_y_axis));
        const float     radius = std::min(log.radius * random.next_range(0.22f, 0.32f), 0.2f * height);
        const float     reach  = log.radius * random.next_range(0.5f, 1.0f);
        add_log_stub(builder, log, get_center(share) + ((0.4f * log.radius) * radial), out, 0.7f * log.radius, radius, reach);
    }
}

void generate_log(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const Log_values log{values};
    Kit_random random{values.get_seed(), "log"};
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    if (log.form == Log_form::stump) {
        add_stump(builder, log, random);
    } else {
        add_lying_trunk(builder, log, random);
        add_lying_stubs(builder, log, random);
    }
    builder.write(mesh);
}

//
// Shell: a conch lying on its side, a scallop's ribbed valve, or a starfish.
//

constexpr uint32_t shell_shell_slot = 0;
constexpr uint32_t shell_coral_slot = 1;
constexpr int      shell_rib_min    = 5;
constexpr int      shell_rib_max    = 12;

enum class Shell_form : unsigned int { conch = 0, scallop, starfish };

[[nodiscard]] auto get_shell_form(const std::string_view name) -> Shell_form
{
    if (name == "scallop") {
        return Shell_form::scallop;
    }
    if (name == "starfish") {
        return Shell_form::starfish;
    }
    return Shell_form::conch;
}

// Each point's share of the way around a loft's rings `first` to `first + count - 1`: its run over those rings summed by
// their lengths, so no ring's own bulge (a lip's flare, the knobs) decides where the others' points lie.
void get_ring_shares(
    const std::span<const glm::vec3> points,
    const uint32_t                   point_count,
    const uint32_t                   first,
    const uint32_t                   count,
    std::vector<float>&              out_shares
)
{
    out_shares.assign(point_count, 0.0f);
    float total = 0.0f;
    for (uint32_t r = first; r < (first + count); ++r) {
        float run = 0.0f;
        for (uint32_t i = 0; i < point_count; ++i) {
            out_shares[i] += run;
            run           += glm::length(points[(r * point_count) + ((i + 1) % point_count)] - points[(r * point_count) + i]);
        }
        total += run;
    }
    for (float& share : out_shares) {
        share /= total;
    }
}

// A scallop's upper valve over a flat underside: rays from the umbo at the back to the rim, a furrow and a rib in
// turn, between the two ears along the hinge; an ear ends at a short ray beside the fan, which notches the outline.
void add_scallop(Kit_mesh_builder& builder, const float size, const int ribs, Kit_random& random)
{
    constexpr std::size_t stations = 4;
    const int       rays = (2 * ribs) + 5; // an ear, a notch, then a furrow and a rib in turn, a furrow, a notch, an ear
    const glm::vec3 umbo{0.0f, 0.045f * size, -0.46f * size};
    const float     dome = size * random.next_range(0.13f, 0.18f);
    const float     fan  = random.next_range(1.0f, 1.12f); // the outermost furrows' angle from the middle
    std::array<std::vector<uint32_t>, stations> top;
    std::array<std::vector<uint32_t>, stations> bottom;
    std::vector<float>                          angles; // of each ray from +Z about the umbo
    for (int j = 0; j < rays; ++j) {
        const bool  is_ear   = (j == 0) || ((j + 1) == rays);
        const bool  is_notch = (j == 1) || ((j + 2) == rays);
        const bool  in_fan   = !is_ear && !is_notch;
        const bool  is_rib   = in_fan && ((j % 2) == 1);
        const float side     = ((2 * j) < rays) ? -1.0f : 1.0f;
        // The valve is a circle through the umbo, so a ray's length falls with the cosine of its angle.
        float angle  = fan * ((2.0f * static_cast<float>(j - 2) / static_cast<float>(rays - 5)) - 1.0f);
        float length = size * std::cos(angle) * (is_rib ? 1.0f : 0.94f) * (1.0f + (0.02f * draw_kit_signed(random)));
        float high   = is_rib ? 1.0f : 0.58f;
        if (is_ear) {
            angle  = side * 0.5f * kit_pi;
            length = size * random.next_range(0.25f, 0.3f);
            high   = 0.2f;
        } else if (is_notch) {
            angle  = side * (fan + 0.1f);
            length = size * 0.21f;
            high   = 0.24f;
        }
        const glm::vec3 out{std::sin(angle), 0.0f, std::cos(angle)};
        angles.push_back(angle);
        for (std::size_t k = 0; k < stations; ++k) {
            const float     t      = static_cast<float>(k + 1) / static_cast<float>(stations);
            const float     arch   = std::pow(4.0f * t * (1.0f - t), 0.7f);
            const float     y      = (umbo.y * (1.0f - t)) + (high * ((dome * arch) + (0.03f * size * t)));
            const glm::vec3 ground = umbo + ((length * t) * out);
            top[k].push_back(builder.add_vertex(glm::vec3{ground.x, y, ground.z}));
            bottom[k].push_back(is_ear ? top[k].back() : builder.add_vertex(glm::vec3{ground.x, 0.0f, ground.z}));
        }
    }
    const uint32_t    apex = builder.add_vertex(umbo);
    const std::size_t rim  = stations - 1;
    // The valve maps metric (doc/editor/level_kit_shapes.md "Shell"): each side a fan from the umbo, the rim wall u
    // along the rim and v down from it.
    const auto get_point = [&builder](const uint32_t vertex) -> glm::vec3 { return builder.get_positions()[vertex]; };
    const std::size_t ray_count = static_cast<std::size_t>(rays);
    // A side's u of each ray: a column between two rays as wide as its widest cell; v: the length along the ray.
    class Fan_map
    {
    public:
        std::vector<float>                       u;
        std::array<std::vector<float>, stations> v;
    };
    const auto make_fan_map = [&](const std::array<std::vector<uint32_t>, stations>& rows) -> Fan_map {
        Fan_map map;
        map.u.assign(ray_count, 0.0f);
        for (std::size_t j = 1; j < ray_count; ++j) {
            float widest = 0.0f;
            for (std::size_t k = 0; k < stations; ++k) {
                widest = std::max(widest, glm::length(get_point(rows[k][j]) - get_point(rows[k][j - 1])));
            }
            map.u[j] = map.u[j - 1] + widest;
        }
        for (std::size_t j = 0; j < ray_count; ++j) {
            float run = glm::length(get_point(rows[0][j]) - umbo);
            map.v[0].push_back(run);
            for (std::size_t k = 1; k < stations; ++k) {
                run += glm::length(get_point(rows[k][j]) - get_point(rows[k - 1][j]));
                map.v[k].push_back(run);
            }
        }
        return map;
    };
    const Fan_map upper = make_fan_map(top);
    Fan_map       under = make_fan_map(bottom);
    // The underside's u runs the other way, so it reads unmirrored from below.
    const float under_width = under.u.back();
    for (float& u : under.u) {
        u = under_width - u;
    }
    const auto get_fan = [](const Fan_map& map, const std::size_t k, const std::size_t j) -> glm::vec2 {
        return glm::vec2{map.u[j], map.v[k][j]};
    };
    // the umbo takes the middle u of its base edge.
    const auto get_umbo = [](const Fan_map& map, const std::size_t a, const std::size_t b) -> glm::vec2 {
        return glm::vec2{0.5f * (map.u[a] + map.u[b]), 0.0f};
    };
    const auto add_corners = [&builder](const std::array<uint32_t, 3>& v, const std::array<glm::vec2, 3>& params) {
        builder.add_triangle(v[0], v[1], v[2]);
        builder.set_facet_params(params);
    };
    builder.set_texture_kind(Kit_texture_kind::metric);
    for (int j = 0; (j + 1) < rays; ++j) {
        const std::size_t a = static_cast<std::size_t>(j);
        const std::size_t b = a + 1;
        // A rib with half the furrow on each side is one band of colour; every third band is coral.
        const int band = j / 2;
        builder.set_slot(((band % 3) == 1) ? shell_coral_slot : shell_shell_slot);
        add_corners({apex, top[0][a], top[0][b]}, {get_umbo(upper, a, b), get_fan(upper, 0, a), get_fan(upper, 0, b)});
        for (std::size_t k = 0; k < rim; ++k) {
            add_corners({top[k][a], top[k + 1][a], top[k + 1][b]}, {get_fan(upper, k, a), get_fan(upper, k + 1, a), get_fan(upper, k + 1, b)});
            add_corners({top[k][a], top[k + 1][b], top[k][b]},     {get_fan(upper, k, a), get_fan(upper, k + 1, b), get_fan(upper, k, b)});
        }
    }
    builder.set_slot(shell_shell_slot);
    for (int j = 0; (j + 1) < rays; ++j) {
        const std::size_t a = static_cast<std::size_t>(j);
        const std::size_t b = a + 1;
        add_corners({apex, bottom[0][b], bottom[0][a]}, {get_umbo(under, a, b), get_fan(under, 0, b), get_fan(under, 0, a)});
        for (std::size_t k = 0; k < rim; ++k) {
            add_corners({bottom[k][a], bottom[k + 1][b], bottom[k + 1][a]}, {get_fan(under, k, a), get_fan(under, k + 1, b), get_fan(under, k + 1, a)});
            add_corners({bottom[k][a], bottom[k][b],     bottom[k + 1][b]}, {get_fan(under, k, a), get_fan(under, k, b),     get_fan(under, k + 1, b)});
        }
    }
    // The rim wall: u the length along the rim from the first ear, v the drop from the rim's upper edge.
    std::vector<float> rim_s(static_cast<std::size_t>(rays), 0.0f);
    for (std::size_t j = 1; j < rim_s.size(); ++j) {
        const glm::vec3 step = get_point(top[rim][j]) - get_point(top[rim][j - 1]);
        rim_s[j] = rim_s[j - 1] + glm::length(glm::vec2{step.x, step.z});
    }
    const auto get_wall = [&](const std::size_t j, const uint32_t vertex) -> glm::vec2 {
        return glm::vec2{rim_s[j], get_point(top[rim][j]).y - get_point(vertex).y};
    };
    for (int j = 0; (j + 1) < rays; ++j) {
        const std::size_t a = static_cast<std::size_t>(j);
        const std::size_t b = a + 1;
        // An ear's ray has one point for the upper side and the underside.
        if (j == 0) {
            add_corners({top[rim][a], bottom[rim][b], top[rim][b]}, {get_wall(a, top[rim][a]), get_wall(b, bottom[rim][b]), get_wall(b, top[rim][b])});
        } else if ((j + 2) == rays) {
            add_corners({top[rim][a], bottom[rim][a], top[rim][b]}, {get_wall(a, top[rim][a]), get_wall(a, bottom[rim][a]), get_wall(b, top[rim][b])});
        } else {
            add_corners({top[rim][a], bottom[rim][a], bottom[rim][b]}, {get_wall(a, top[rim][a]), get_wall(a, bottom[rim][a]), get_wall(b, bottom[rim][b])});
            add_corners({top[rim][a], bottom[rim][b], top[rim][b]},    {get_wall(a, top[rim][a]), get_wall(b, bottom[rim][b]), get_wall(b, top[rim][b])});
        }
        // The rim is a designed edge: the wall, though a few millimetres high at an ear or a notch, never shades into the
        // sides it joins.
        builder.add_hard_edge(top[rim][a], top[rim][b]);
        builder.add_hard_edge(bottom[rim][a], bottom[rim][b]);
    }
    // A notch's ray is a crease between the ear and the fan on both sides.
    for (const std::size_t notch : {std::size_t{1}, static_cast<std::size_t>(rays) - 2}) {
        builder.add_hard_edge(apex, top[0][notch]);
        builder.add_hard_edge(apex, bottom[0][notch]);
        for (std::size_t k = 0; k < rim; ++k) {
            builder.add_hard_edge(top[k][notch], top[k + 1][notch]);
            builder.add_hard_edge(bottom[k][notch], bottom[k + 1][notch]);
        }
    }
    // An ear's ray is the thin edge where the upper side meets the underside: averaged, its normal lies in the ear's plane.
    for (const std::size_t ear : {std::size_t{0}, static_cast<std::size_t>(rays) - 1}) {
        builder.add_hard_edge(apex, top[0][ear]);
        for (std::size_t k = 0; k < rim; ++k) {
            builder.add_hard_edge(top[k][ear], top[k + 1][ear]);
        }
    }
}

// A starfish: rings of four points to an arm (the notch before it, a shoulder, the tip, a shoulder) from the flat
// underside up to the arms' ridges, and knobs along the ridges.
void add_starfish(Kit_mesh_builder& builder, const float size, const int arms, Kit_random& random)
{
    const int   n      = 4 * arms;
    const float disc   = 0.5f * size * (0.2f + (0.012f * static_cast<float>(arms)));
    const float phase  = random.next_range(0.0f, kit_two_pi);
    const float sector = kit_two_pi / static_cast<float>(arms);
    // (height in sizes, the shoulders' half width share, the tip's place along the arm, the notch's radius share)
    const std::array<glm::vec4, 4> levels{{
        {0.0f, 0.96f, 0.97f, 0.98f}, {0.03f, 1.0f, 1.0f, 1.0f}, {0.075f, 0.6f, 0.93f, 0.8f}, {0.105f, 0.14f, 0.78f, 0.5f}
    }};
    const float ridge = levels[3].x * size;
    std::vector<glm::vec3> points(static_cast<std::size_t>(n) * levels.size());
    std::vector<glm::vec3> knobs;
    for (int a = 0; a < arms; ++a) {
        const float     angle  = phase + (sector * static_cast<float>(a)) + (0.12f * sector * draw_kit_signed(random));
        const float     reach  = 0.5f * size * random.next_range(0.82f, 1.0f);
        const float     curl   = 0.35f * draw_kit_signed(random); // the outer arm turns aside
        const float     lift   = 0.03f * size * random.next_unit();
        const glm::vec3 out    = get_kit_around_y(angle);
        const glm::vec3 across = get_kit_around_y(angle + (0.5f * kit_pi));
        const glm::vec3 turned = get_kit_around_y(angle + curl);
        const float     half   = 0.6f * disc * std::sin(0.5f * sector);
        const glm::vec3 notch  = disc * get_kit_around_y(phase + (sector * (static_cast<float>(a) - 0.5f)));
        const glm::vec3 middle = (0.5f * reach) * out;
        for (std::size_t level = 0; level < levels.size(); ++level) {
            const glm::vec4&  at    = levels[level];
            const float       y     = at.x * size;
            const float       raise = (level == 0) ? 0.0f : lift;
            const std::size_t first = (level * static_cast<std::size_t>(n)) + (static_cast<std::size_t>(a) * 4);
            points[first]     = (at.w * notch) + ((((level == 3) ? 1.25f : 1.0f) * y) * kit_y_axis);
            points[first + 1] = middle - ((at.y * half) * across) + (y * kit_y_axis);
            points[first + 2] = middle + ((at.z * 0.5f * reach) * turned) + (((0.55f * y) + raise) * kit_y_axis);
            points[first + 3] = middle + ((at.y * half) * across) + (y * kit_y_axis);
        }
        knobs.push_back(((0.24f * reach) * out) + ((1.12f * ridge) * kit_y_axis));
        knobs.push_back(middle + (ridge * kit_y_axis));
        knobs.push_back(middle + ((0.2f * reach) * turned) + (((0.8f * ridge) + (0.5f * lift)) * kit_y_axis));
    }
    const glm::vec3 crown{0.0f, 0.14f * size, 0.0f};
    const uint32_t count = static_cast<uint32_t>(n);
    // The arms' flanks are a loft of the four rings around the outline: u around from the back, v up from the
    // top ring; the underside is flat and the upper side one patch seen from above.
    std::vector<float> level_t;
    get_kit_longest_cell_t(points, n, level_t);
    builder.set_slot(shell_coral_slot);
    const uint32_t first = add_loft(builder, Kit_loft{
        .points      = points,
        .point_count = n,
        .first_end   = Kit_loft_end::open,
        .last_end    = Kit_loft_end::open,
        .cell        = Kit_loft_cell::diagonal_a,
        .ring_t      = level_t,
        .seam_point  = get_kit_loft_texture_seam_point(points, n)
    });
    const uint32_t under = builder.add_vertex(glm::vec3{0.0f});
    const uint32_t over  = builder.add_vertex(crown);
    const uint32_t top   = first + ((static_cast<uint32_t>(levels.size()) - 1) * count);
    // The upper side and the underside: the disc between the notches and each arm from its notches to its tip, so
    // that no facet crosses an arm that turns aside.
    const uint32_t first_upper = builder.get_facet_count();
    for (uint32_t a = 0; a < static_cast<uint32_t>(arms); ++a) {
        const uint32_t notch = 4 * a;
        const uint32_t left  = notch + 1;
        const uint32_t tip   = notch + 2;
        const uint32_t right = notch + 3;
        const uint32_t next  = (notch + 4) % count;
        builder.add_triangle(over,        top + notch, top + next);
        builder.add_triangle(top + notch, top + left,  top + right);
        builder.add_triangle(top + notch, top + right, top + next);
        builder.add_triangle(top + left,  top + tip,   top + right);
    }
    builder.map_projected(first_upper, Kit_texture_frame{.origin = glm::vec3{0.0f}, .x_axis = kit_x_axis, .up_axis = glm::vec3{0.0f, 0.0f, -1.0f}});
    const uint32_t first_under = builder.get_facet_count();
    for (uint32_t a = 0; a < static_cast<uint32_t>(arms); ++a) {
        const uint32_t notch = 4 * a;
        const uint32_t left  = notch + 1;
        const uint32_t tip   = notch + 2;
        const uint32_t right = notch + 3;
        const uint32_t next  = (notch + 4) % count;
        builder.add_triangle(under,         first + next,  first + notch);
        builder.add_triangle(first + notch, first + right, first + left);
        builder.add_triangle(first + notch, first + next,  first + right);
        builder.add_triangle(first + left,  first + right, first + tip);
    }
    builder.map_planar(first_under, Kit_texture_frame{});

    // A knob: a small pyramid standing in the ridge.
    builder.set_slot(shell_shell_slot);
    const float knob = 0.016f * size;
    const auto add_knob = [&builder, knob](const glm::vec3& at, const float turn) {
        // A pyramid: the foot clockwise seen from above, its first point the one at the back.
        std::array<glm::vec3, 4> foot{};
        std::array<glm::vec2, 4> plan{};
        for (std::size_t i = 0; i < 4; ++i) {
            const glm::vec3 offset = knob * get_kit_around_y(turn + (0.5f * kit_pi * static_cast<float>(3 - i)));
            foot[i] = at + offset - ((1.2f * knob) * kit_y_axis);
            plan[i] = glm::vec2{offset.x, offset.z};
        }
        std::rotate(foot.begin(), foot.begin() + get_kit_texture_seam_point(Kit_frame{}, plan), foot.end());
        add_extrusion(builder, Kit_extrusion{.outline = foot, .apex = at + ((1.5f * knob) * kit_y_axis)});
    };
    for (const glm::vec3& at : knobs) {
        add_knob(at, random.next_range(0.0f, kit_two_pi));
    }
    add_knob(crown, random.next_range(0.0f, kit_two_pi));
}

// A conch along X, its spire toward -X: rings about the axis from the spire's point over three stepped whorls with
// knobs on their shoulders to the body whorl and the canal's point. The outer lip flares toward +Z over the coral
// aperture; the body rests on the ground on its two lowest lines of points.
void add_conch(Kit_mesh_builder& builder, const float size, const int ribs, Kit_random& random)
{
    const int   n     = 2 * ribs;
    const float along = 0.92f * size;
    // (place along the shell, radius, knobs' height share, the lip's flare share); the origin lies between the two
    // widest rings.
    const std::array<glm::vec4, 10> stations{{
        {-0.36f, 0.035f, 0.0f, 0.0f},  {-0.31f, 0.075f, 0.3f,  0.0f},
        {-0.27f, 0.07f,  0.0f, 0.0f},  {-0.2f,  0.135f, 0.35f, 0.0f},
        {-0.16f, 0.125f, 0.0f, 0.1f},  {-0.05f, 0.21f,  0.32f, 0.6f},
        { 0.1f,  0.215f, 0.0f, 1.0f},  { 0.26f, 0.165f, 0.0f,  0.8f},
        { 0.42f, 0.085f, 0.0f, 0.35f}, { 0.54f, 0.04f,  0.0f,  0.0f}
    }};
    const float axis_y = size * get_lying_axis_height(0.21f, n);
    const float flare  = random.next_range(0.5f, 0.75f);
    const float lip_at = kit_pi * random.next_range(0.66f, 0.74f); // the lip's angle: up and toward +Z
    const float lean   = random.next_range(0.2f, 0.35f);     // the whorls lean: the run of x per rise
    const int   first_aperture = (2 * n) / 3;                // the first line of the aperture's points
    std::vector<glm::vec3> points;
    for (const glm::vec4& station : stations) {
        for (int i = 0; i < n; ++i) {
            const float     angle  = (-0.5f * kit_pi) + ((static_cast<float>(i) + 0.5f) * kit_two_pi / static_cast<float>(n));
            const float     upper  = std::max(std::sin(angle), 0.0f); // knobs stand on the upper half
            const float     to_lip = std::max(1.0f - (std::abs(angle - lip_at) / 0.8f), 0.0f);
            const float     knob   = (((i % 2) == 1) ? 1.0f : -0.12f) * station.z * upper * (1.0f - to_lip) * (1.0f + (0.3f * draw_kit_signed(random)));
            const bool      inside = (i > first_aperture) && ((i + 1) < n); // the aperture's hollow
            const float     hollow = inside ? (1.0f - (0.35f * station.w)) : 1.0f;
            const float     radius = size * station.y * (1.0f + knob + (flare * station.w * to_lip * to_lip)) * hollow;
            const glm::vec3 out    = radius * get_lying_direction(i, n);
            glm::vec3 point = glm::vec3{along * station.x, axis_y, 0.0f} + out;
            point.x += lean * out.y;
            point.y  = std::max(point.y, 0.0f);
            points.push_back(point);
        }
    }
    // A loft around the axis from the spire's point to the canal's: the aperture's strips of the body whorl and the
    // fan cells under it are coral.
    const uint32_t count = static_cast<uint32_t>(n);
    const uint32_t rings = static_cast<uint32_t>(stations.size());
    std::vector<uint32_t> cell_slots;
    std::vector<uint32_t> end_cell_slots(2 * count, shell_shell_slot);
    for (uint32_t r = 0; (r + 1) < rings; ++r) {
        for (uint32_t i = 0; i < count; ++i) {
            const bool aperture = (i >= static_cast<uint32_t>(first_aperture)) && ((i + 2) <= count);
            cell_slots.push_back((aperture && (r >= 4) && (r <= 7)) ? shell_coral_slot : shell_shell_slot);
            end_cell_slots[count + i] = aperture ? shell_coral_slot : shell_shell_slot;
        }
    }
    std::vector<float> point_s;
    get_ring_shares(points, count, 0, rings, point_s);
    std::vector<float> ring_t;
    get_kit_longest_cell_t(points, n, ring_t);
    add_loft(builder, Kit_loft{
        .points         = points,
        .point_count    = n,
        .first_end      = Kit_loft_end::fan,
        .last_end       = Kit_loft_end::fan,
        .first_point    = glm::vec3{along * -0.47f, axis_y + (0.01f * size), 0.0f},
        .last_point     = glm::vec3{along *  0.62f, axis_y - (0.02f * size), 0.02f * size},
        .cell           = Kit_loft_cell::diagonal_a,
        .cell_slots     = cell_slots,
        .end_cell_slots = end_cell_slots,
        .point_s        = point_s,
        .ring_t         = ring_t,
        .seam_point     = get_kit_loft_texture_seam_point(points, n)
    });
}

void generate_shell(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const Shell_form form = get_shell_form(values.get_enum("form"));
    const float      size = values.get_float("size");
    const int        ribs = std::clamp(values.get_int("ribs"), shell_rib_min, shell_rib_max);
    Kit_random random{values.get_seed(), "shell"};
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    if (form == Shell_form::scallop) {
        add_scallop(builder, size, ribs, random);
    } else if (form == Shell_form::starfish) {
        add_starfish(builder, size, ribs, random);
    } else {
        add_conch(builder, size, ribs, random);
    }
    builder.write(mesh);
}

//
// Blocky tree: a square trunk on a root block under canopy blocks, each a little turned, with a lighter block on its
// top and small blocks standing out of its sides.
//

constexpr uint32_t blocky_bark_slot    = 0;
constexpr uint32_t blocky_foliage_slot = 1;
constexpr uint32_t blocky_shoot_slot   = 2;
constexpr int      blocky_block_max    = 4;
constexpr int      blocky_bud_count    = 2; // small blocks on a canopy block

enum class Blocky_form : unsigned int { cube = 0, tiers, cluster };

[[nodiscard]] auto get_blocky_form(const std::string_view name) -> Blocky_form
{
    if (name == "tiers") {
        return Blocky_form::tiers;
    }
    if (name == "cluster") {
        return Blocky_form::cluster;
    }
    return Blocky_form::cube;
}

// A canopy block on base_center (size: half its width, its height, half its depth): its lighter top block toward one
// side, and its buds.
void add_canopy_block(Kit_mesh_builder& builder, const glm::vec3& base_center, const glm::vec3& size, const float yaw, Kit_random& random)
{
    const uint32_t first = static_cast<uint32_t>(builder.get_positions().size());
    builder.set_slot(blocky_foliage_slot);
    builder.add_box(make_turned_frame(base_center, yaw), glm::vec3{-size.x, 0.0f, -size.z}, size);
    const glm::vec3 ax = get_kit_around_y(yaw);
    const glm::vec3 az{std::sin(yaw), 0.0f, std::cos(yaw)};
    const float     least = std::min({size.x, 0.5f * size.y, size.z});
    {
        const float     share  = random.next_range(0.42f, 0.6f);
        const float     toward = 0.5f * kit_pi * static_cast<float>(random.next_u32() % 4u);
        const glm::vec3 offset = ((0.3f * size.x * std::cos(toward)) * ax) + ((0.3f * size.z * std::sin(toward)) * az);
        const float     height = least * random.next_range(0.3f, 0.5f);
        builder.set_slot(blocky_shoot_slot);
        const glm::vec3 top_size{share * size.x, 1.3f * height, share * size.z};
        builder.add_box(make_turned_frame(base_center + offset + ((size.y - (0.3f * height)) * kit_y_axis), yaw), glm::vec3{-top_size.x, 0.0f, -top_size.z}, top_size);
    }
    builder.set_slot(blocky_foliage_slot);
    const uint32_t first_face = random.next_u32() % 4u;
    for (int k = 0; k < blocky_bud_count; ++k) {
        // On two faces next to one another, half in the block.
        const uint32_t  face   = (first_face + static_cast<uint32_t>(k)) % 4u;
        const float     sign   = (face < 2u) ? 1.0f : -1.0f;
        const bool      on_x   = (face % 2u) == 0u;
        const float     bud    = least * random.next_range(0.3f, 0.45f);
        const float     slide  = 0.55f * draw_kit_signed(random);
        const float     up     = random.next_range(0.1f, 0.85f) * (size.y - (2.0f * bud));
        const glm::vec3 normal = on_x ? ((sign * size.x) * ax) : ((sign * size.z) * az);
        const glm::vec3 aside  = on_x ? ((slide * size.z) * az) : ((slide * size.x) * ax);
        builder.add_box(make_turned_frame(base_center + normal + aside + (up * kit_y_axis), yaw), glm::vec3{-bud, 0.0f, -bud}, glm::vec3{bud, 2.0f * bud, bud});
    }
    // The leaf coordinate: 0 on the block's foot, where its trunk or beam holds it, rising with the height to its top.
    const uint32_t end = static_cast<uint32_t>(builder.get_positions().size());
    float          top = base_center.y;
    for (uint32_t v = first; v < end; ++v) {
        top = std::max(top, builder.get_positions()[v].y);
    }
    for (uint32_t v = first; v < end; ++v) {
        const float rise = builder.get_positions()[v].y - base_center.y;
        builder.set_vertex_leaf_x(v, (top > base_center.y) ? std::clamp(rise / (top - base_center.y), 0.0f, 1.0f) : 0.0f);
    }
}

void generate_blocky_tree(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const Blocky_form form         = get_blocky_form(values.get_enum("form"));
    const float       trunk_height = values.get_float("trunk_height");
    const float       canopy       = values.get_float("canopy_size");
    const int         blocks       = std::clamp(values.get_int("blocks"), 1, blocky_block_max);
    Kit_random random{values.get_seed(), "blocky tree"};
    Kit_random wind_random{values.get_seed(), "wind"};
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};

    const float trunk = std::min(std::max(0.13f * canopy, 0.1f), 0.25f * trunk_height); // half the trunk's width
    const float root  = std::min(0.14f * trunk_height, 1.2f * trunk);
    const float turn  = 0.2f * draw_kit_signed(random);
    builder.set_slot(blocky_bark_slot);
    builder.add_box(make_turned_frame(glm::vec3{0.0f}, turn), glm::vec3{-1.5f * trunk, 0.0f, -1.5f * trunk}, glm::vec3{1.5f * trunk, root, 1.5f * trunk});
    builder.add_box(
        make_turned_frame(glm::vec3{0.0f, 0.5f * root, 0.0f}, turn),
        glm::vec3{-trunk, 0.0f, -trunk},
        glm::vec3{trunk, trunk_height + (0.25f * canopy) - (0.5f * root), trunk},
        make_kit_box_map_along(Kit_axis::y)
    );
    {
        // A root block against one side of the foot.
        const float toward = turn + (0.5f * kit_pi * static_cast<float>(random.next_u32() % 4u));
        const float size   = trunk * random.next_range(0.5f, 0.7f);
        builder.add_box(make_turned_frame((1.5f * trunk) * get_kit_around_y(toward), turn + 0.3f), glm::vec3{-size, 0.0f, -size}, glm::vec3{size, 0.7f * root, size});
    }

    const float yaw_range = 0.22f;
    if (form == Blocky_form::cube) {
        // A cube on the trunk and smaller ones around it, each higher than the one before.
        const float     main = canopy * ((blocks == 1) ? 0.5f : 0.3f); // half the main cube
        const float     yaw  = turn + (yaw_range * draw_kit_signed(random));
        const glm::vec3 center{0.0f, trunk_height, 0.0f};
        add_canopy_block(builder, center, glm::vec3{main, 2.0f * main, main}, yaw, random);
        const float first = random.next_range(0.0f, kit_two_pi);
        for (int k = 1; k < blocks; ++k) {
            const float     half   = main * (0.78f - (0.08f * static_cast<float>(k))) * random.next_range(0.9f, 1.05f);
            const float     angle  = first + (kit_two_pi * static_cast<float>(k) / 3.0f) + (0.3f * draw_kit_signed(random));
            const float     rise   = (2.0f * main) * ((0.3f * static_cast<float>(k - 1)) - 0.12f + (0.06f * draw_kit_signed(random)));
            const glm::vec3 offset = (1.15f * main) * get_kit_around_y(angle);
            // The lowest hangs under the main cube's foot, but stays off the ground.
            add_canopy_block(builder, center + offset + (std::max(rise, -0.5f * trunk_height) * kit_y_axis), glm::vec3{half, 2.0f * half, half}, yaw + (0.5f * draw_kit_signed(random)), random);
        }
    } else if (form == Blocky_form::tiers) {
        // Slabs on one another, each smaller than the one below and turned against it.
        const float total = canopy * (0.45f + (0.2f * static_cast<float>(blocks)));
        const float tier  = total / static_cast<float>(blocks);
        for (int k = 0; k < blocks; ++k) {
            const float     half   = 0.5f * canopy * (1.0f - (0.21f * static_cast<float>(k))) * ((blocks == 1) ? 0.8f : 1.0f);
            const float     yaw    = turn + ((((k % 2) == 0) ? 1.0f : -1.0f) * random.next_range(0.08f, yaw_range));
            const float     offset_length = 0.06f * canopy * random.next_unit();
            const glm::vec3 offset        = offset_length * get_kit_around_y(random.next_range(0.0f, kit_two_pi));
            const float     low    = trunk_height + (tier * static_cast<float>(k)) - ((k == 0) ? 0.0f : (0.12f * tier));
            const float     high   = trunk_height + (tier * static_cast<float>(k + 1));
            add_canopy_block(builder, glm::vec3{offset.x, low, offset.z}, glm::vec3{half, high - low, half}, yaw, random);
        }
    } else {
        // A cube on the trunk and one on a branch for each further block.
        const float     top = 0.3f * canopy; // half the top cube
        const glm::vec3 center{0.0f, trunk_height, 0.0f};
        add_canopy_block(builder, center, glm::vec3{top, 2.0f * top, top}, turn + (yaw_range * draw_kit_signed(random)), random);
        const float first = random.next_range(0.0f, kit_two_pi);
        for (int k = 1; k < blocks; ++k) {
            const float     half  = canopy * random.next_range(0.17f, 0.23f);
            const float     angle = first + (kit_two_pi * static_cast<float>(k) / static_cast<float>(blocks - 1)) + (0.35f * draw_kit_signed(random));
            const float     reach = (0.5f * canopy) - half + (0.1f * canopy * random.next_unit());
            const float     low   = trunk_height * random.next_range(0.5f, 0.85f);
            const glm::vec3 out   = get_kit_around_y(angle);
            const glm::vec3 base  = (reach * out) + (low * kit_y_axis);
            const uint32_t  block_first = static_cast<uint32_t>(builder.get_positions().size());
            add_canopy_block(builder, base, glm::vec3{half, 2.0f * half, half}, angle + (yaw_range * draw_kit_signed(random)), random);
            const uint32_t  block_end   = static_cast<uint32_t>(builder.get_positions().size());
            builder.set_slot(blocky_bark_slot);
            const float from = low * random.next_range(0.55f, 0.75f);
            // The beam is a level 1 branch from the trunk, its root face at w1 = 0 and its tip face at 1; its block follows its tip.
            const Kit_wind_branch beam{
                .root = (from * kit_y_axis) + ((0.5f * trunk) * out), .tip = base + ((0.6f * half) * kit_y_axis), .phase = wind_random.next_unit(), .flexibility = 1.0f
            };
            for (uint32_t v = block_first; v < block_end; ++v) {
                builder.set_vertex_wind_branch(v, beam, 1.0f);
            }
            const Kit_wind_branch_scope branch{builder, beam};
            const uint32_t beam_first = static_cast<uint32_t>(builder.get_positions().size());
            builder.add_beam(beam.root, beam.tip, 1.1f * trunk, 1.1f * trunk);
            const glm::vec3 axis = beam.tip - beam.root;
            for (uint32_t v = beam_first, end = static_cast<uint32_t>(builder.get_positions().size()); v < end; ++v) {
                const bool at_tip = glm::dot(builder.get_positions()[v] - beam.root, axis) > (0.5f * glm::dot(axis, axis));
                builder.set_vertex_w1(v, at_tip ? 1.0f : 0.0f);
            }
        }
    }
    builder.write(mesh);
}

//
// Stone lantern: a stepped pedestal, a shaft with a belt, a flaring platform, a light box of window panels between
// corner posts around a glowing flame, a broad cap with a curved slope and upturned corners, and a jewel.
//

constexpr uint32_t lantern_stone_slot = 0;
constexpr uint32_t lantern_glow_slot  = 1;
constexpr int      lantern_round      = 12; // points around the shaft of a hexagonal lantern
constexpr int      lantern_jewel      = 8;  // points around the jewel and its collar
constexpr float    lantern_flame_low  = 0.604f; // the flame's foot, just inside the sill, in shares of the height
constexpr float    lantern_flame_high = 0.646f; // its tip, under the light frame

enum class Lantern_cap : unsigned int { square = 0, hexagonal };

[[nodiscard]] auto get_lantern_cap(const std::string_view name) -> Lantern_cap
{
    return (name == "square") ? Lantern_cap::square : Lantern_cap::hexagonal;
}

// Corner j of the plan in half widths, counter-clockwise seen from above; mirror images are equal to the bit.
[[nodiscard]] auto get_lantern_corner(const Lantern_cap cap, const int j) -> glm::vec2
{
    if (cap == Lantern_cap::hexagonal) {
        return get_kit_circle_point(j % 6, 6);
    }
    constexpr std::array<glm::vec2, 4> corners{{{1.0f, -1.0f}, {-1.0f, -1.0f}, {-1.0f, 1.0f}, {1.0f, 1.0f}}};
    return corners[static_cast<std::size_t>(j % 4)];
}

// The lantern's sizes at the values: heights in shares of the height, plan sizes in shares of the half width.
class Lantern_form
{
public:
    explicit Lantern_form(const Kit_parameter_values& values)
        : cap    {get_lantern_cap(values.get_enum("cap"))}
        , height {values.get_float("height")}
        , half   {0.5f * values.get_float("width")}
        , curve  {values.get_float("cap_curve")}
        , corners{(cap == Lantern_cap::hexagonal) ? 6 : 4}
        , run    {(cap == Lantern_cap::hexagonal) ? 6 : 8}
        , apothem{(cap == Lantern_cap::hexagonal) ? (0.5f * std::sqrt(3.0f)) : 1.0f}
        , box_low  {0.600f * height}
        , box_high {0.745f * height}
        , panel_out{0.50f * apothem * half}
        , panel    {0.05f * half}
    {
    }

    [[nodiscard]] auto get_light_height() const -> float
    {
        return 0.5f * (box_low + box_high);
    }

    Lantern_cap cap;
    float       height;
    float       half;      // half the width: the plan's unit
    float       curve;
    int         corners;
    int         run;       // points to a side of the cap
    float       apothem;   // of the plan, in half widths
    float       box_low;   // the windows' sill
    float       box_high;  // the windows' head
    float       panel_out; // the window panels' outer faces from the axis
    float       panel;     // their thickness
};

// A ring of the plan at the scale (in half widths) and height: `run` points to a side. Toward the corners the ring
// rises by up to `lift`, and its sides bow inward by `bow` of the scale at their middles.
void add_lantern_ring(std::vector<glm::vec3>& points, const Lantern_form& form, const int run, const float scale, const float y, const float lift = 0.0f, const float bow = 0.0f)
{
    for (int j = 0; j < form.corners; ++j) {
        const glm::vec2 a = get_lantern_corner(form.cap, j);
        const glm::vec2 b = get_lantern_corner(form.cap, j + 1);
        for (int k = 0; k < run; ++k) {
            // Weights and the distance from the side's middle from integers: a side's two halves mirror to the bit.
            const float     wa     = static_cast<float>(run - k) / static_cast<float>(run);
            const float     wb     = static_cast<float>(k) / static_cast<float>(run);
            const float     corner = static_cast<float>(std::abs(run - (2 * k))) / static_cast<float>(run);
            const glm::vec2 p      = ((wa * a) + (wb * b)) * (form.half * scale * (1.0f - (bow * (1.0f - (corner * corner)))));
            points.push_back(glm::vec3{p.x, y + (lift * corner * corner), p.y});
        }
    }
}

// Scale and height of one ring of a profile.
class Lantern_step
{
public:
    float scale;
    float y;
};

// A lathe of the plan's rings with a point to a corner, from the profile's steps (heights in shares of the
// height), closed by flat fans.
void add_lantern_profile(Kit_mesh_builder& builder, const Lantern_form& form, const std::span<const Lantern_step> steps)
{
    std::array<glm::vec2, 6> plan{};
    for (int j = 0; j < form.corners; ++j) {
        plan[static_cast<std::size_t>(j)] = get_lantern_corner(form.cap, j);
    }
    std::vector<Kit_lathe_ring> rings;
    for (const Lantern_step& step : steps) {
        rings.push_back(Kit_lathe_ring{.radius = form.half * step.scale, .y = step.y * form.height});
    }
    add_lathe(builder, Kit_frame{}, Kit_lathe{
        .rings    = rings,
        .plan     = std::span<const glm::vec2>{plan}.first(static_cast<std::size_t>(form.corners)),
        .bottom   = Kit_lathe_cap::point,
        .top      = Kit_lathe_cap::point,
        .bottom_y = rings.front().y,
        .top_y    = rings.back().y
    });
}

// A lathe of round rings from the profile's steps (radii in half widths, heights in shares of the height), from
// a flat fan to a point at top_y; a top at the last ring's height is flat too.
void add_lantern_lathe(
    Kit_mesh_builder&                   builder,
    const Lantern_form&                 form,
    const int                           count,
    const std::span<const Lantern_step> steps,
    const float                         top_y
)
{
    std::vector<Kit_lathe_ring> rings;
    for (const Lantern_step& step : steps) {
        rings.push_back(Kit_lathe_ring{.radius = step.scale * form.half, .y = step.y * form.height});
    }
    add_lathe(builder, Kit_frame{}, Kit_lathe{
        .rings    = rings,
        .segments = count,
        .bottom   = Kit_lathe_cap::point,
        .top      = Kit_lathe_cap::point,
        .bottom_y = rings.front().y,
        .top_y    = top_y * form.height
    });
}

// Points of a window panel's outline and of its opening, in units of the half sizes: unit square points and unit
// circle points at the same angles, counter-clockwise from the first; mirror images are equal to the bit.
constexpr float lantern_tan_15 = 0.26794919f;
constexpr float lantern_cos_15 = 0.96592583f;
constexpr float lantern_sin_15 = 0.25881905f;
constexpr float lantern_cos_45 = 0.70710678f;
constexpr std::array<glm::vec2, 8> lantern_square_8{{
    {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}, {-1.0f, 1.0f}, {-1.0f, 0.0f}, {-1.0f, -1.0f}, {0.0f, -1.0f}, {1.0f, -1.0f}
}};
constexpr std::array<glm::vec2, 12> lantern_square_12{{
    {1.0f, lantern_tan_15},   {1.0f, 1.0f},   {lantern_tan_15, 1.0f},   {-lantern_tan_15, 1.0f},  {-1.0f, 1.0f},  {-1.0f, lantern_tan_15},
    {-1.0f, -lantern_tan_15}, {-1.0f, -1.0f}, {-lantern_tan_15, -1.0f}, {lantern_tan_15, -1.0f},  {1.0f, -1.0f},  {1.0f, -lantern_tan_15}
}};
constexpr std::array<glm::vec2, 12> lantern_circle_12{{
    {lantern_cos_15, lantern_sin_15},   {lantern_cos_45, lantern_cos_45},   {lantern_sin_15, lantern_cos_15},
    {-lantern_sin_15, lantern_cos_15},  {-lantern_cos_45, lantern_cos_45},  {-lantern_cos_15, lantern_sin_15},
    {-lantern_cos_15, -lantern_sin_15}, {-lantern_cos_45, -lantern_cos_45}, {-lantern_sin_15, -lantern_cos_15},
    {lantern_sin_15, -lantern_cos_15},  {lantern_cos_45, -lantern_cos_45},  {lantern_cos_15, -lantern_sin_15}
}};

enum class Lantern_window : unsigned int { open = 0, moon };

// A window panel behind `center` on its outer face around an opening (a framed rectangle or a moon): four rings, the
// outline's front, the opening's front and back, the outline's back.
void add_lantern_panel(Kit_mesh_builder& builder, const glm::vec3& center, const glm::vec3& normal, const glm::vec2 half_size, const float thickness, const Lantern_window window)
{
    const glm::vec3 right{normal.z, 0.0f, -normal.x}; // seen from outside
    const float     least  = std::min(half_size.x, half_size.y);
    const bool      moon   = window == Lantern_window::moon;
    const uint32_t  count  = moon ? 12u : 8u;
    const glm::vec2 inside = moon ? glm::vec2{0.64f * least} : (half_size - glm::vec2{0.26f * least});
    const glm::vec3 back   = -thickness * normal;
    std::array<glm::vec3, 4 * 12> points{};
    for (uint32_t i = 0; i < count; ++i) {
        const glm::vec2 outer = half_size * (moon ? lantern_square_12[i] : lantern_square_8[i]);
        const glm::vec2 inner = inside * (moon ? lantern_circle_12[i] : lantern_square_8[i]);
        const glm::vec3 outer_point = center + (outer.x * right) + (outer.y * kit_y_axis);
        const glm::vec3 inner_point = center + (inner.x * right) + (inner.y * kit_y_axis);
        points[i]                = outer_point;
        points[count + i]        = inner_point;
        points[(2u * count) + i] = inner_point + back;
        points[(3u * count) + i] = outer_point + back;
    }
    // Two lofts, each its own surface with its own length around: the opening's wall (rings 1 and 2) and the outer
    // edge (the outline's back ring to its front ring), joined by the front and the back plate, flat faces.
    const std::span<const glm::vec3> all_rings = std::span<const glm::vec3>{points}.first(4u * count);
    std::array<glm::vec3, 2 * 12>    edge_points{};
    for (uint32_t i = 0; i < count; ++i) {
        edge_points[i]         = points[(3u * count) + i];
        edge_points[count + i] = points[i];
    }
    const std::span<const glm::vec3> wall_rings = all_rings.subspan(count, 2u * count);
    const std::span<const glm::vec3> edge_rings = std::span<const glm::vec3>{edge_points}.first(2u * count);
    const int                        point_count = static_cast<int>(count);
    const uint32_t wall = add_loft(builder, Kit_loft{
        .points = wall_rings, .point_count = point_count, .first_end = Kit_loft_end::open, .last_end = Kit_loft_end::open,
        .seam_point = get_kit_loft_texture_seam_point(wall_rings, point_count)
    });
    const uint32_t edge = add_loft(builder, Kit_loft{
        .points = edge_rings, .point_count = point_count, .first_end = Kit_loft_end::open, .last_end = Kit_loft_end::open,
        .seam_point = get_kit_loft_texture_seam_point(edge_rings, point_count)
    });
    // wall: ring 1 at wall, ring 2 at wall + count; edge: ring 3 at edge, ring 0 at edge + count.
    std::array<uint32_t, 12> outline_front{};
    std::array<uint32_t, 12> opening_front{};
    std::array<uint32_t, 12> opening_back{};
    std::array<uint32_t, 12> outline_back{};
    for (uint32_t i = 0; i < count; ++i) {
        outline_front[i] = edge + count + i;
        opening_front[i] = wall + i;
        opening_back [i] = wall + count + i;
        outline_back [i] = edge + i;
    }
    const uint32_t first_plate = builder.get_facet_count();
    builder.add_strip(std::span<const uint32_t>{outline_front}.first(count), std::span<const uint32_t>{opening_front}.first(count), Kit_strip_path::closed);
    builder.add_strip(std::span<const uint32_t>{opening_back}.first(count),  std::span<const uint32_t>{outline_back}.first(count),  Kit_strip_path::closed);
    builder.map_planar(first_plate, Kit_texture_frame{.origin = center, .x_axis = right, .up_axis = kit_y_axis});
}

void generate_stone_lantern(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const Lantern_form form{values};
    const bool         hexagonal = form.cap == Lantern_cap::hexagonal;
    const float        h         = form.height;
    const float        r         = form.half;
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    builder.set_slot(lantern_stone_slot);

    // The pedestal: a ground slab, a step and a shoulder falling away from the shaft's foot.
    {
        constexpr std::array<Lantern_step, 8> steps{{
            {0.86f, 0.000f}, {0.86f, 0.034f}, {0.78f, 0.041f}, {0.78f, 0.060f}, {0.70f, 0.070f}, {0.58f, 0.104f}, {0.42f, 0.128f}, {0.36f, 0.136f}
        }};
        add_lantern_profile(builder, form, steps);
    }
    // The shaft: round under a hexagonal cap, square under a square one, with rings at its foot, middle and head.
    {
        const float wide = hexagonal ? 0.285f : 0.25f;
        const float thin = hexagonal ? 0.225f : 0.195f;
        const std::array<Lantern_step, 10> steps{{
            {wide, 0.128f}, {wide, 0.150f}, {thin, 0.157f}, {thin, 0.298f}, {wide, 0.304f}, {wide, 0.330f},
            {thin, 0.336f}, {thin, 0.478f}, {wide, 0.485f}, {wide, 0.500f}
        }};
        if (hexagonal) {
            add_lantern_lathe(builder, form, lantern_round, steps, steps.back().y);
        } else {
            add_lantern_profile(builder, form, steps);
        }
    }
    // The platform: it flares from the shaft's head to a slab under the light box.
    {
        constexpr std::array<Lantern_step, 6> steps{{
            {0.30f, 0.495f}, {0.38f, 0.512f}, {0.62f, 0.548f}, {0.72f, 0.560f}, {0.72f, 0.584f}, {0.66f, 0.592f}
        }};
        add_lantern_profile(builder, form, steps);
    }
    // The light box: a sill and a head, posts on the corners and a window panel to a side around the glowing flame.
    // The open windows face +Z and -Z, the moon windows the other sides.
    {
        constexpr std::array<Lantern_step, 2> sill{{{0.57f, 0.584f}, {0.57f, 0.606f}}};
        constexpr std::array<Lantern_step, 2> head{{{0.57f, 0.739f}, {0.57f, 0.762f}}};
        add_lantern_profile(builder, form, sill);
        add_lantern_profile(builder, form, head);
        const float     low       = form.box_low  - (0.004f * h);
        const float     high      = form.box_high + (0.004f * h);
        const float     post      = 0.05f * r;
        // A little short of the corner, behind the post: two panels share no point.
        const float     half_side = 0.97f * form.panel_out * (hexagonal ? (1.0f / std::sqrt(3.0f)) : 1.0f);
        for (int j = 0; j < form.corners; ++j) {
            const glm::vec2 a      = get_lantern_corner(form.cap, j);
            const glm::vec2 b      = get_lantern_corner(form.cap, j + 1);
            const glm::vec2 out    = glm::normalize(a + b);
            const glm::vec3 normal{out.x, 0.0f, out.y};
            const bool      open   = std::abs(out.y) > 0.9f;
            const glm::vec3 center = (form.panel_out * normal) + ((0.5f * (low + high)) * kit_y_axis);
            add_lantern_panel(builder, center, normal, glm::vec2{half_side, 0.5f * (high - low)}, form.panel, open ? Lantern_window::open : Lantern_window::moon);
            // The post on corner j: a box turned along the corner's radius.
            const glm::vec2 radial = glm::normalize(a);
            const glm::vec2 corner = a * (form.panel_out / form.apothem);
            builder.add_box(
                make_kit_frame_turned(glm::vec3{corner.x, low, corner.y}, glm::vec3{radial.x, 0.0f, radial.y}),
                glm::vec3{-post, 0.0f, -post},
                glm::vec3{post, high - low, post},
                make_kit_box_map_along(Kit_axis::y)
            );
        }
        // The glowing core is a low flame on the sill, under the light's frame, so the light is enclosed by no geometry and
        // reaches out through the windows with shadow casting on.
        const float core = (form.panel_out - form.panel - (0.03f * r)) / (form.apothem * r);
        const std::array<Lantern_step, 3> steps{{{0.30f * core, lantern_flame_low}, {0.36f * core, 0.624f}, {0.12f * core, lantern_flame_high}}};
        builder.set_slot(lantern_glow_slot);
        add_lantern_profile(builder, form, steps);
        builder.set_slot(lantern_stone_slot);
    }
    // The cap: from its underside out to the eaves, up their edge and up the slope, steep at the top and level at the
    // eaves. The corners turn up and the sides bow in with the curve.
    {
        const float rise    = 0.108f * h;
        const float eaves   = 0.780f * h; // the eaves' lower edge at a side's middle
        const float edge    = 0.022f * h;
        const float lift    = form.curve * std::min(0.36f * r, 0.08f * h);
        const float bow     = 0.07f * form.curve;
        std::vector<glm::vec3> points;
        add_lantern_ring(points, form, form.run, 0.60f, 0.757f * h);
        add_lantern_ring(points, form, form.run, 1.0f, eaves, lift, bow);
        add_lantern_ring(points, form, form.run, 1.0f, eaves + edge, lift, bow);
        constexpr std::array<float, 4> shares{0.76f, 0.54f, 0.35f, 0.20f};
        for (const float share : shares) {
            const float steep = (1.0f - share) / (1.0f - shares.back());
            add_lantern_ring(points, form, form.run, share, eaves + edge + (rise * steep * std::sqrt(steep)), lift * share * share * share, bow * share);
        }
        // A loft between two fans, the underside's flat; a side's halves mirror. The top's low fan meets the slope at a
        // hard ring.
        const int count = form.corners * form.run;
        constexpr std::array<uint32_t, 1> top_ring{static_cast<uint32_t>(shares.size() + 2)};
        std::vector<float> cap_t;
        get_kit_longest_cell_t(points, count, cap_t);
        const uint32_t cap_first = add_loft(builder, Kit_loft{
            .points      = points,
            .point_count = count,
            .first_end   = Kit_loft_end::fan,
            .last_end    = Kit_loft_end::fan,
            .first_point = glm::vec3{0.0f, 0.757f * h, 0.0f},
            .last_point  = glm::vec3{0.0f, eaves + edge + rise, 0.0f},
            .cell        = Kit_loft_cell::mirrored,
            .mirror_run  = form.run,
            .hard_rings  = top_ring,
            .ring_t      = cap_t,
            .seam_point  = get_kit_loft_texture_seam_point(points, count)
        });
        // The hips: the corners' edges from the eaves up are creases, whatever the slope's lean.
        for (int j = 0; j < form.corners; ++j) {
            for (uint32_t ring = 0; (ring + 1) < static_cast<uint32_t>(points.size() / static_cast<std::size_t>(count)); ++ring) {
                const uint32_t corner = static_cast<uint32_t>(j * form.run);
                builder.add_hard_edge(cap_first + (ring * static_cast<uint32_t>(count)) + corner, cap_first + ((ring + 1) * static_cast<uint32_t>(count)) + corner);
            }
        }
        // A ridge down the slope to every corner: a three-sided beam over the corner's points from the eaves up, a loft
        // mapped along it, its seam on its underside. A band: a quad under it, the two upper sides in triangles.
        const float           ridge_w = 0.045f * r;
        const float           ridge_h = 0.014f * h;
        constexpr std::size_t rings   = shares.size() + 1;
        std::array<Kit_loft_cell, 3 * (rings - 1)> ridge_cells{};
        for (std::size_t k = 0; k < ridge_cells.size(); k += 3) {
            ridge_cells[k]     = Kit_loft_cell::quad;
            ridge_cells[k + 1] = Kit_loft_cell::diagonal_a;
            ridge_cells[k + 2] = Kit_loft_cell::diagonal_b;
        }
        for (int j = 0; j < form.corners; ++j) {
            const glm::vec2 radial = glm::normalize(get_lantern_corner(form.cap, j));
            const glm::vec3 aside{-ridge_w * radial.y, 0.0f, ridge_w * radial.x};
            // The foot lies under the slope and inside the corner: the cap's corners stay the bounds.
            const glm::vec3 inward{1.25f * ridge_w * radial.x, std::min(1.5f * ridge_w, 0.9f * edge), 1.25f * ridge_w * radial.y};
            std::array<glm::vec3, 3 * rings> ridge{};
            for (std::size_t ring = 0; ring < rings; ++ring) {
                const glm::vec3 p = points[((ring + 2) * static_cast<std::size_t>(count)) + static_cast<std::size_t>(j * form.run)];
                ridge[(3 * ring)]     = p - inward - aside;
                ridge[(3 * ring) + 1] = p - inward + aside;
                ridge[(3 * ring) + 2] = p + (ridge_h * kit_y_axis);
            }
            add_loft(builder, Kit_loft{.points = ridge, .point_count = 3, .cells = ridge_cells, .map = Kit_loft_map::along, .seam_point = 0});
        }
    }
    // The jewel on its collar.
    {
        constexpr std::array<Lantern_step, 4> collar{{{0.17f, 0.895f}, {0.25f, 0.918f}, {0.25f, 0.927f}, {0.14f, 0.927f}}};
        constexpr std::array<Lantern_step, 4> jewel {{{0.10f, 0.928f}, {0.185f, 0.948f}, {0.195f, 0.962f}, {0.13f, 0.982f}}};
        add_lantern_lathe(builder, form, lantern_jewel, collar, collar.back().y);
        add_lantern_lathe(builder, form, lantern_jewel, jewel, 1.0f);
    }
    builder.write(mesh);
}

} // anonymous namespace

void add_build_21_24_shapes(std::vector<Kit_shape_definition>& shapes)
{
    {
        Kit_shape_definition shape;
        shape.id              = "architecture.bridge_deck";
        shape.kit             = "architecture";
        shape.display_name    = "Bridge deck";
        shape.description     =
            "Walkable deck along X between its two ends: a slab under paving stones in broken courses between two kerbs, "
            "walls under copings or open railings, with posts over the supports. It lies on two beams and cross beams, "
            "stands on piers under beams, or on arches of voussoirs with a keystone between piers on plinths. Half piers "
            "and half posts stand at the ends, so two decks joined make whole ones.";
        shape.tags            = {"walkable", "bridge", "floor", "tiles", "size:4x2"};
        shape.parameters      = {
            derive_float(make_length_parameter("length",         "Size along X",                                     4.0f, Kit_default_scale::modules, 1.0f, 32.0f), 3.0f, 8.0f, 1.0f),
            // In meters and not derived: the agent fixes the least width at every level length (R2.10).
            make_length_parameter("width", "Size along Z; a parapet's walls and posts take about a third of it", 2.0f, Kit_default_scale::meters, 1.2f, 8.0f),
            derive_float(make_length_parameter("thickness",      "Thickness of the slab; at most 0.4 of the height", 0.3f, Kit_default_scale::meters,  0.1f, 1.0f),  0.2f, 0.4f, 0.05f),
            derive_float(make_length_parameter("height",         "Height of the walking surface on piers or arches; a deck without supports lies on its beams", 0.75f, Kit_default_scale::wall_heights, 0.5f, 16.0f), 0.5f, 1.25f, 0.05f),
            derive_enum (make_enum_parameter  ("supports",       "Beams alone, piers under beams, or arches between piers", {"none", "piers", "arched"}, 2)),
            derive_int  (make_count_parameter ("spans",          "Bays between supports",                            1, 1, bridge_span_max), 1, 2),
            derive_enum (make_enum_parameter  ("parapet",        "Kerbs alone, walls under copings, or railings",    {"none", "solid", "open"}, 1)),
            derive_float(make_length_parameter("parapet_height", "Height of the walls or railings over the walking surface", 0.7f, Kit_default_scale::meters, 0.2f, 1.5f), 0.5f, 1.0f, 0.1f),
            derive_int  (make_count_parameter ("courses",        "Courses of paving stones along the deck",          8, 1, bridge_course_max), 6, 10),
            make_seed_parameter()
        };
        shape.material_slots    = {"stone", "floor", "trim"};
        shape.default_shading   = Kit_shading::faceted;
        shape.triangle_budget   = 760;
        shape.collision         = Kit_collision::triangle_mesh;
        shape.generator         = generate_bridge_deck;
        shape.mirror_planes     = std::vector<Kit_mirror_plane>{Kit_mirror_plane::x, Kit_mirror_plane::z};
        shape.check_walkability = check_bridge_walkability;
        shape.get_connectors    = [](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            const Bridge_form form{values};
            add_side_connector(out_connectors, "start", glm::vec3{-form.half_l, form.top, 0.0f}, glm::vec3{-1.0f, 0.0f, 0.0f});
            add_side_connector(out_connectors, "end",   glm::vec3{ form.half_l, form.top, 0.0f}, glm::vec3{ 1.0f, 0.0f, 0.0f});
            out_connectors.push_back(Kit_connector{.name = "base", .position = glm::vec3{0.0f}, .outward = glm::vec3{0.0f, -1.0f, 0.0f}, .up = glm::vec3{0.0f, 0.0f, 1.0f}});
        };
        add_face_handles(shape, "length", Kit_axis::x);
        add_face_handles(shape, "width", Kit_axis::z, {}, Kit_handle_place{0.25f, 0.93f, 0.5f}); // on the deck's edge
        add_from_base_handle(shape, "height", Kit_side::y_pos, Kit_handle_place{0.5f, 0.5f, 1.0f}, "", Kit_handle_condition{"supports", {"piers", "arched"}});
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "architecture.buttress";
        shape.kit             = "architecture";
        shape.display_name    = "Buttress";
        shape.description     =
            "Medieval buttress against a wall face at its back: stages of stone on a chamfered plinth, each standing less "
            "far out and a little narrower than the one below, under a sloping offset over a drip course. The last stage "
            "ends under a slope back to the wall, a gablet, or a pinnacle with a spire.";
        shape.tags            = {"obstacle", "buttress", "medieval", "size:0.5x1"};
        shape.parameters      = {
            derive_float(make_length_parameter("height", "Size along Y",                                          1.0f, Kit_default_scale::wall_heights, 1.0f, 16.0f), 0.8f,  1.2f, 0.05f),
            derive_float(make_length_parameter("depth",  "Size along Z: how far the foot stands out of the wall", 1.0f, Kit_default_scale::modules,      0.3f, 6.0f),  0.75f, 1.5f, 0.25f),
            derive_float(make_length_parameter("width",  "Size along X",                                          0.5f, Kit_default_scale::modules,      0.2f, 3.0f),  0.4f,  0.7f, 0.05f),
            derive_int  (make_count_parameter ("steps",  "Stages",                                                3, 1, buttress_step_max), 1, 4),
            derive_enum (make_enum_parameter  ("cap",    "A slope back to the wall, a gablet or a pinnacle",      {"weathered", "gabled", "pinnacle"}, 1)),
            make_seed_parameter()
        };
        shape.material_slots  = {"stone", "trim"};
        shape.default_shading = Kit_shading::faceted;
        shape.triangle_budget = 110;
        shape.collision       = Kit_collision::convex_hull;
        shape.generator       = generate_buttress;
        shape.mirror_planes   = std::vector<Kit_mirror_plane>{Kit_mirror_plane::x};
        shape.get_connectors  = [](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            add_side_connector(out_connectors, "back", glm::vec3{0.0f, 0.0f, -0.5f * values.get_float("depth")}, glm::vec3{0.0f, 0.0f, -1.0f});
            out_connectors.push_back(Kit_connector{.name = "base", .position = glm::vec3{0.0f}, .outward = glm::vec3{0.0f, -1.0f, 0.0f}, .up = glm::vec3{0.0f, 0.0f, 1.0f}});
        };
        add_face_handles(shape, "width", Kit_axis::x);
        add_face_handles(shape, "depth", Kit_axis::z, {}, Kit_handle_place{0.5f, 0.06f, 0.5f}); // on the plinth
        add_top_face_handle(shape, "height", Kit_handle_condition{"cap", {"weathered"}}, Kit_handle_place{0.5f, 0.5f, 0.1f}); // on the high back
        add_top_face_handle(shape, "height", Kit_handle_condition{"cap", {"gabled"}});
        add_from_base_handle(shape, "height", Kit_side::y_pos, Kit_handle_place{0.5f, 0.5f, 0.6f}, "", Kit_handle_condition{"cap", {"pinnacle"}}); // about where the spire stands
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "nature.log";
        shape.kit             = "nature";
        shape.display_name    = "Log";
        shape.description     =
            "Dead wood at its origin. Log: a trunk lying along X, pressed a little into the ground, its two ends cut on a "
            "slant and showing bark, sapwood and heartwood. Stump: a trunk 0.4 of the length high on spreading roots, cut "
            "on a slant. Driftwood: a barkless trunk thinning to broken points that rise off the ground. Branch stubs "
            "leave the trunk: cut short, or long and pointed on driftwood.";
        shape.tags            = {"obstacle", "decoration", "wood", "size:2x0.4"};
        shape.parameters      = {
            derive_enum(make_enum_parameter("form", "A lying log, a stump or driftwood", {"log", "stump", "driftwood"}, 0)),
            from_seed_by_default(derive_float(make_length_parameter("length", "Size along X; a stump is 0.4 of it high", 2.0f, Kit_default_scale::meters, 0.3f, 8.0f), 0.5f, 4.0f, 0.25f)),
            from_seed_by_default(derive_float(make_length_parameter("width",  "Width of the trunk",                      0.4f, Kit_default_scale::meters, 0.1f, 2.0f), 0.2f, 0.8f, 0.05f)),
            from_seed_by_default(derive_float(make_ratio_parameter("bend", "How far a lying trunk bows toward -Z at its ends, and a stump leans", 0.3f), 0.0f, 0.6f, 0.05f)),
            derive_int(make_count_parameter("stubs", "Branch stubs", 2, 0, log_stub_max), 0, 4),
            make_seed_parameter (),
            make_count_parameter("segments", "Points around the trunk", 10, 6, 14)
        };
        shape.material_slots  = {"bark", "sapwood", "heartwood"};
        shape.default_shading = Kit_shading::smooth;
        shape.triangle_budget = 380;
        shape.collision       = Kit_collision::convex_hull;
        shape.randomness      = Kit_randomness::seeded;
        shape.detail_counts   = {{"segments"}};
        shape.generator       = generate_log;
        shape.get_connectors  = [](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            const Log_values log{values};
            const float top = (log.form == Log_form::stump) ? get_stump_height(log) : (get_lying_axis_height(log.radius, log.sides) + log.radius);
            add_base_and_top_connectors(out_connectors, top);
        };
        add_line_handles(shape, "length", Kit_axis::x, Kit_handle_span::centered, Kit_handle_place{0.5f, 0.3f, 0.4f}, Kit_handle_condition{"form", {"log", "driftwood"}});
        add_from_base_handle(shape, "width", Kit_side::y_pos, Kit_handle_place{0.5f, 0.5f, 0.45f}, "", Kit_handle_condition{"form", {"log", "driftwood"}}); // the thickness of the lying trunk
        add_proportional_handles(shape, "width", {Kit_side::x_pos, Kit_side::x_neg}, Kit_handle_condition{"form", {"stump"}}, Kit_handle_place{0.5f, 0.05f, 0.5f});
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "nature.shell";
        shape.kit             = "nature";
        shape.display_name    = "Shell";
        shape.description     =
            "Sea life left on the sand at its origin. Conch: a spire of stepped whorls with knobs on their shoulders, a "
            "body whorl and a canal along X, the outer lip flaring over the coral aperture. Scallop: a round ribbed valve "
            "with two ears at its hinge, bands of colour along its ribs. Starfish: arms about a disc, each turning aside "
            "toward its tip, with knobs along the ridges.";
        shape.tags            = {"decoration", "beach", "size:0.3x0.3"};
        shape.parameters      = {
            derive_enum(make_enum_parameter("form", "Conch, scallop or starfish", {"conch", "scallop", "starfish"}, 0)),
            from_seed_by_default(derive_float(make_length_parameter("size", "A conch's length, a scallop's width, a starfish's width", 0.3f, Kit_default_scale::meters, 0.05f, 2.0f), 0.1f, 0.6f, 0.05f)),
            derive_int(make_count_parameter("ribs", "A scallop's ribs, a starfish's arms, the knobs around a conch's whorl", 8, shell_rib_min, shell_rib_max), 5, 12),
            make_seed_parameter()
        };
        shape.material_slots  = {"shell", "coral"};
        shape.default_shading = Kit_shading::smooth;
        shape.triangle_budget = 340;
        shape.collision       = Kit_collision::none;
        shape.randomness      = Kit_randomness::seeded;
        shape.generator       = generate_shell;
        add_proportional_handles(shape, "size", {Kit_side::x_pos, Kit_side::x_neg}, {}, Kit_handle_place{0.5f, 0.35f, 0.5f});
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "nature.blocky_tree";
        shape.foliage_radius  = 1.5f;
        shape.wind            = Kit_wind{.flexibility = 0.12f, .c4_share = erhe::scene::c_wind_c4_share_taper_0_2, .level1_flexibility = 0.3f, .level1_c4_share = erhe::scene::c_wind_c4_share_taper_0_2, .leaf_amplitude = 0.15f, .data = Kit_wind_data::branches};
        shape.kit             = "nature";
        shape.display_name    = "Blocky tree";
        shape.description     =
            "Tree of boxes at its origin: a square trunk on a root block under one to four canopy blocks, each a little "
            "turned, with a lighter block on its top (slot shoot) and small blocks standing out of its sides. Cube: a "
            "cube on the trunk and smaller ones around it. Tiers: slabs on one another, each smaller than the one below. "
            "Cluster: a cube on the trunk and one on a branch for each further block.";
        shape.tags            = {"obstacle", "decoration", "tree", "size:2x2x4"};
        shape.parameters      = {
            derive_enum(make_enum_parameter("form", "A cube with smaller ones, tiers, or cubes on branches", {"cube", "tiers", "cluster"}, 0)),
            from_seed_by_default(derive_float(make_length_parameter("trunk_height", "Height of the trunk under the canopy", 0.6f, Kit_default_scale::wall_heights, 0.3f, 8.0f), 0.4f, 0.8f, 0.05f)),
            from_seed_by_default(derive_float(make_length_parameter("canopy_size",  "Width of the canopy",                  2.0f, Kit_default_scale::modules,      0.5f, 8.0f), 1.5f, 3.0f, 0.25f)),
            from_seed_by_default(derive_int(make_count_parameter("blocks", "Canopy blocks", 3, 1, blocky_block_max), 1, 4)),
            make_seed_parameter()
        };
        shape.material_slots  = {"bark", "foliage", "shoot"};
        shape.default_shading = Kit_shading::faceted;
        shape.triangle_budget = 280;
        shape.collision       = Kit_collision::triangle_mesh;
        shape.randomness      = Kit_randomness::seeded;
        shape.generator       = generate_blocky_tree;
        add_from_base_handle(shape, "trunk_height", Kit_side::y_pos, Kit_handle_place{0.5f, 0.5f, 0.5f});
        add_proportional_handles(shape, "canopy_size", {Kit_side::x_pos, Kit_side::x_neg}, {}, Kit_handle_place{0.5f, 0.75f, 0.5f});
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "architecture.stone_lantern";
        shape.kit             = "architecture";
        shape.display_name    = "Stone lantern";
        shape.description     =
            "Japanese stone lantern at its origin: a stepped pedestal, a shaft with a belt, a flaring platform, a light "
            "box and a broad cap under a jewel. The light box has open windows toward +Z and -Z and round moon windows "
            "on its other sides, around a glowing flame (slot glow) under its one point light. The cap's slope is "
            "steep at the top and level at the eaves; its corners turn up with cap_curve. A hexagonal cap stands on a "
            "round shaft, a square one on a square shaft.";
        shape.tags            = {"decoration", "obstacle", "light", "lantern", "japanese", "size:0.6x1.5"};
        shape.parameters      = {
            derive_float(make_length_parameter("height", "Size along Y", 1.5f, Kit_default_scale::meters, 0.6f, 4.0f), 1.2f, 2.1f, 0.1f),
            derive_float(make_length_parameter("width",  "Width of the cap along X; a hexagonal cap has two corners on X", 0.6f, Kit_default_scale::meters, 0.3f, 2.0f), 0.5f, 0.8f, 0.05f),
            derive_enum (make_enum_parameter  ("cap",    "The plan of the cap, the light box, the platform and the pedestal", {"square", "hexagonal"}, 1)),
            from_seed_by_default(derive_float(make_ratio_parameter("cap_curve", "How far the cap's corners turn up and its sides bow in", 0.5f), 0.2f, 0.9f, 0.05f)),
            make_seed_parameter()
        };
        shape.material_slots   = {"stone", "glow"};
        shape.default_shading  = Kit_shading::smooth;
        shape.triangle_budget  = 1880;
        shape.collision        = Kit_collision::convex_hull;
        shape.generator        = generate_stone_lantern;
        shape.mirror_planes    = std::vector<Kit_mirror_plane>{Kit_mirror_plane::x, Kit_mirror_plane::z};
        shape.get_connectors   = [](const Kit_parameter_values&, std::vector<Kit_connector>& out_connectors) {
            out_connectors.push_back(Kit_connector{.name = "base", .position = glm::vec3{0.0f}, .outward = glm::vec3{0.0f, -1.0f, 0.0f}, .up = glm::vec3{0.0f, 0.0f, 1.0f}});
        };
        shape.get_light_frames = [](const Kit_parameter_values& values, std::vector<Kit_light_frame>& out_frames) {
            const Lantern_form form{values};
            // A flame behind stone: dimmer and shorter of reach than a lamp.
            out_frames.push_back(Kit_light_frame{
                .name      = "light",
                .position  = glm::vec3{0.0f, form.get_light_height(), 0.0f},
                .direction = glm::vec3{0.0f, -1.0f, 0.0f},
                .start     = Kit_light_start{.color = glm::vec3{1.0f, 0.72f, 0.42f}, .intensity = 12.0f, .range = 6.0f}
            });
        };
        add_face_handles(shape, "width", Kit_axis::x, {}, Kit_handle_place{0.5f, 0.79f, 0.5f}); // on the cap
        add_top_face_handle(shape, "height");
        shapes.push_back(std::move(shape));
    }
}

} // namespace editor
