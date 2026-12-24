#include "level/kit_blocks.hpp"
#include "level/kit_check_text.hpp"
#include "level/kit_geometry.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_shapes.hpp"

#include <fmt/format.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <string_view>
#include <vector>

namespace editor {

namespace {

// The rock spire's topology follows from its integer values and integer draws alone; random floats only move vertices.

constexpr uint32_t spire_rock_slot   = 0;
constexpr uint32_t spire_turf_slot   = 1; // ledge tops and a flat top
constexpr int      spire_strata_max  = 16;
constexpr int      spire_ledge_max   = 3;
constexpr int      spire_block_sides = 5;

enum class Spire_kind : unsigned int {
    pinnacle = 0,
    stack,
    hoodoo,
    mesa
};

[[nodiscard]] auto get_spire_kind(const std::string_view form) -> Spire_kind
{
    if (form == "stack") {
        return Spire_kind::stack;
    }
    if (form == "hoodoo") {
        return Spire_kind::hoodoo;
    }
    if (form == "mesa") {
        return Spire_kind::mesa;
    }
    return Spire_kind::pinnacle;
}

// A row of the foot or of a cap rock: its height (share of the height), its radius and the share a notch cuts on its side.
class Spire_fixed_row
{
public:
    float t;
    float scale;
    float cut;
};

// Foot rows are shares of the base radius, the last one the shaft's; cap rows are shares of the shaft's top radius.
constexpr std::array<Spire_fixed_row, 2> spire_pinnacle_foot{{{0.00f, 1.00f, 0.0f}, {0.08f, 0.80f, 0.0f}}};
constexpr std::array<Spire_fixed_row, 4> spire_stack_foot   {{{0.00f, 1.00f, 0.0f}, {0.04f, 0.92f, 0.0f}, {0.11f, 0.84f, 0.24f}, {0.22f, 0.90f, 0.0f}}};
constexpr std::array<Spire_fixed_row, 2> spire_hoodoo_foot  {{{0.00f, 1.00f, 0.0f}, {0.08f, 0.76f, 0.0f}}};
constexpr std::array<Spire_fixed_row, 3> spire_mesa_foot    {{{0.00f, 1.00f, 0.0f}, {0.10f, 0.86f, 0.0f}, {0.22f, 0.74f, 0.0f}}};
constexpr std::array<Spire_fixed_row, 3> spire_hoodoo_cap   {{{0.835f, 1.55f, 0.0f}, {0.915f, 1.80f, 0.0f}, {0.975f, 1.30f, 0.0f}}};

enum class Spire_top : unsigned int {
    point = 0,
    flat
};

class Spire_form
{
public:
    std::span<const Spire_fixed_row> foot;
    std::span<const Spire_fixed_row> cap;
    float     strata_end;  // share of the height where the strata end
    int       ledges;
    float     ledge_depth; // share of the radius a ledge sets the face back
    Spire_top top;
    float     top_shift;   // share of the columns' vertical shift the top row takes
    uint32_t  top_slot;
    uint32_t  block_min;   // fallen blocks at the foot: block_min + [0, block_range)
    uint32_t  block_range;
};

[[nodiscard]] auto get_spire_form(const Spire_kind kind) -> Spire_form
{
    switch (kind) {
        case Spire_kind::stack:  return Spire_form{spire_stack_foot,    {},               1.00f, 2, 0.16f, Spire_top::flat,  0.5f, spire_turf_slot, 1, 2};
        case Spire_kind::hoodoo: return Spire_form{spire_hoodoo_foot,   spire_hoodoo_cap, 0.80f, 2, 0.12f, Spire_top::flat,  1.0f, spire_rock_slot, 2, 2};
        case Spire_kind::mesa:   return Spire_form{spire_mesa_foot,     {},               1.00f, 2, 0.14f, Spire_top::flat,  0.0f, spire_turf_slot, 3, 3};
        case Spire_kind::pinnacle:
        default:                 return Spire_form{spire_pinnacle_foot, {},               1.00f, 3, 0.22f, Spire_top::point, 1.0f, spire_rock_slot, 2, 3};
    }
}

// The shaft's radius along the strata, x from 0 at the foot's top to 1, as a share of the shaft's radius at x = 0.
[[nodiscard]] auto spire_profile(const Spire_kind kind, const float x, const float taper) -> float
{
    switch (kind) {
        case Spire_kind::stack: {
            return 1.0f - (0.35f * taper * x) + (0.05f * std::sin(std::numbers::pi_v<float> * x));
        }
        case Spire_kind::hoodoo: {
            // A column narrowing to a neck under its cap rock.
            const float column = 1.0f - ((0.36f + (0.2f * taper)) * x);
            const float neck   = std::max(0.0f, (x - 0.7f) / 0.3f);
            return column * (1.0f - (0.28f * neck * neck));
        }
        case Spire_kind::mesa: {
            return 1.0f - (0.12f * taper * x);
        }
        case Spire_kind::pinnacle:
        default: {
            const float top = 0.24f + (0.3f * (1.0f - taper));
            return 1.0f + ((top - 1.0f) * std::pow(x, 0.9f));
        }
    }
}

class Spire_row
{
public:
    float t;        // nominal height, share of the height
    float scale;    // radius before the column factors, share of the base radius
    float cut;
    int   lip_of;   // the ledge whose shelf starts at this row, or -1
    int   shelf_of; // the ledge whose shelf ends at this row, or -1
    int   stratum;  // 0 for a foot row, 1 .. strata up the shaft, -1 for a cap rock's row
    float band;     // the bed's own reach: hard beds stand out, soft ones are worn back
};

constexpr double spire_back_share = 0.25;   // the piece's back (-Z) in turns from +X
constexpr double spire_near_share = 1.0e-9; // turns: a column at a ledge's end

// The share of the turn from `from` on to `to`, in [0, 1).
[[nodiscard]] auto get_turns_on(const double from, const double to) -> double
{
    const double turns = to - from;
    return turns - std::floor(turns);
}

// A ledge: a window of the perimeter in turns (its place follows no column count). The columns inside are set back,
// the two at its exact ends half as deep.
class Spire_ledge
{
public:
    double start{0.0};
    double span {0.0};

    [[nodiscard]] auto weight(const double share) const -> float
    {
        const double on = get_turns_on(start, share);
        if ((on < spire_near_share) || (on > (1.0 - spire_near_share)) || (std::abs(on - span) < spire_near_share)) {
            return 0.5f;
        }
        return (on < span) ? 1.0f : 0.0f;
    }
};

// A ledge's angular span in turns, at its draw's least and most: 2 - 5 columns of the default 12.
constexpr double spire_ledge_span_min = 2.0 / 12.0;
constexpr double spire_ledge_span_max = 5.0 / 12.0;

[[nodiscard]] auto make_spire_ledge(const uint32_t start_draw, const uint32_t span_draw) -> Spire_ledge
{
    constexpr double draw_range = 4294967296.0;
    return Spire_ledge{
        .start = static_cast<double>(start_draw) / draw_range,
        .span  = spire_ledge_span_min + ((spire_ledge_span_max - spire_ledge_span_min) * (static_cast<double>(span_draw) / draw_range))
    };
}

// A column's place in turns; a column at a ledge's end or at the back stands at its angle exactly.
class Spire_column
{
public:
    double share{0.0};
    bool   exact{false};
};

constexpr double spire_exact_gap = 1.0 / 24.0; // turns: exact places nearer than half a column of the default 12 share one

// The exact places from the ledges' draws alone: each ledge's two ends and the back, a place nearer than
// spire_exact_gap to an earlier one moved onto it (a ledge's end with it). Returns the back's place.
[[nodiscard]] auto make_spire_places(const std::span<Spire_ledge> ledges, std::vector<double>& out_places) -> double
{
    out_places.clear();
    const auto place = [&out_places](const double wanted) -> double {
        const double share = get_turns_on(0.0, wanted);
        for (const double existing : out_places) {
            const double distance = get_turns_on(share, existing);
            if (std::min(distance, 1.0 - distance) < spire_exact_gap) {
                return existing;
            }
        }
        out_places.push_back(share);
        return share;
    };
    for (Spire_ledge& ledge : ledges) {
        const double end = ledge.start + ledge.span;
        ledge.start = place(ledge.start);
        ledge.span  = get_turns_on(ledge.start, place(end));
    }
    return place(spire_back_share);
}

// The columns: one at each exact place and the arc to the next one divided evenly into about its share of n cells, at
// least one, from integers alone (the draws' bits and n), so the topology follows from them and grows with n.
void make_spire_columns(const uint32_t n, std::vector<double>& places, std::vector<Spire_column>& out_columns)
{
    std::sort(places.begin(), places.end());
    out_columns.clear();
    for (std::size_t j = 0; j < places.size(); ++j) {
        const double from  = places[j];
        const double arc   = (places.size() == 1) ? 1.0 : get_turns_on(from, places[(j + 1) % places.size()]);
        const long   cells = std::max(1L, std::lround(arc * static_cast<double>(n)));
        out_columns.push_back(Spire_column{.share = from, .exact = true});
        for (long k = 1; k < cells; ++k) {
            out_columns.push_back(Spire_column{.share = get_turns_on(0.0, from + (arc * static_cast<double>(k) / static_cast<double>(cells))), .exact = false});
        }
    }
}

// A fallen block on the ground about the center: a five-sided stump with an uneven top.
void add_spire_block(Kit_mesh_builder& builder, Kit_random& random, const glm::vec3& center, const float size)
{
    const float     phase   = random.next_range(0.0f, kit_two_pi);
    const float     shift_x = draw_kit_signed(random);
    const float     shift_z = draw_kit_signed(random);
    const glm::vec3 shift   = (0.15f * size) * glm::vec3{shift_x, 0.0f, shift_z};
    std::array<glm::vec3, 2 * spire_block_sides> points{};
    for (int r = 0; r < 2; ++r) {
        for (int i = 0; i < spire_block_sides; ++i) {
            const float angle_draw  = draw_kit_signed(random);
            const float radius_draw = draw_kit_signed(random);
            const float height_draw = random.next_range(0.45f, 0.85f);
            const float angle       = phase + (kit_two_pi * (static_cast<float>(i) + (0.25f * angle_draw)) / static_cast<float>(spire_block_sides));
            const float radius      = size * ((r == 0) ? 0.6f : 0.42f) * (1.0f + (0.2f * radius_draw));
            const glm::vec3 point   = center + glm::vec3{radius * std::cos(angle), 0.0f, -radius * std::sin(angle)};
            points[static_cast<std::size_t>((r * spire_block_sides) + i)] = (r == 0) ? point : (point + shift + glm::vec3{0.0f, size * height_draw, 0.0f});
        }
    }
    // Each column at its widest cell and the band at its longest.
    std::vector<float> point_s;
    std::vector<float> ring_t;
    const float around_length = get_kit_widest_cell_s(points, spire_block_sides, Kit_loft_wrap::closed, point_s);
    get_kit_longest_cell_t(points, spire_block_sides, ring_t);
    add_loft(builder, Kit_loft{
        .points        = points,
        .point_count   = spire_block_sides,
        .first_end     = Kit_loft_end::fan,
        .last_end      = Kit_loft_end::fan,
        .first_point   = center,
        .last_point    = center + shift + glm::vec3{0.0f, 0.92f * size, 0.0f},
        .cell          = Kit_loft_cell::diagonal_a,
        .around_length = around_length,
        .point_s       = point_s,
        .ring_t        = ring_t,
        .seam_point    = get_kit_loft_texture_seam_point(points, spire_block_sides)
    });
}

void generate_rock_spire(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const Spire_kind    kind      = get_spire_kind(values.get_enum("form"));
    const Spire_form form      = get_spire_form(kind);
    const float         height    = values.get_float("height");
    const float         radius    = values.get_float("radius");
    const float         taper     = values.get_float("taper");
    const float         lean      = std::tan(glm::radians(values.get_float("lean")));
    const float         roughness = values.get_float("roughness");
    const int           strata    = std::clamp(values.get_int("strata"), 2, spire_strata_max);
    const uint32_t      segments  = static_cast<uint32_t>(values.get_int("segments"));

    Kit_random random{values.get_seed(), "rock spire v2"};       // moves vertices
    Kit_random cells {values.get_seed(), "rock spire v2 cells"}; // decides the topology: integer draws only
    Kit_random ledge_draws{values.get_seed(), "rock spire ledges"};  // the ledges' windows, drawn alike at every column count

    // The rows: the foot, the strata of uneven thickness with a ledge's shelf row after some, the cap rock.
    std::vector<Spire_row> rows;
    for (const Spire_fixed_row& row : form.foot) {
        rows.push_back(Spire_row{.t = row.t, .scale = row.scale, .cut = row.cut, .lip_of = -1, .shelf_of = -1, .stratum = 0, .band = 1.0f});
    }
    const float foot_t = form.foot.back().t;
    const float shaft  = form.foot.back().scale;
    std::array<float, spire_strata_max + 1> along{};
    float weight_sum = 0.0f;
    for (int k = 1; k <= strata; ++k) {
        const float draw = draw_kit_signed(random);
        weight_sum += 1.0f + (0.45f * roughness * draw);
        along[static_cast<std::size_t>(k)] = weight_sum;
    }
    for (int k = 1; k <= strata; ++k) {
        along[static_cast<std::size_t>(k)] /= weight_sum;
    }
    int next_ledge = 0;
    for (int k = 1; k <= strata; ++k) {
        const float x         = along[static_cast<std::size_t>(k)];
        const float band_draw = random.next_range(0.3f, 1.0f);
        const float band      = 1.0f + (0.09f * roughness * band_draw * (((k % 2) == 0) ? 1.0f : -1.0f));
        const bool  is_lip = (next_ledge < form.ledges) && (k < strata) && (k == (((next_ledge + 1) * strata) / (form.ledges + 1)));
        rows.push_back(Spire_row{
            .t = foot_t + ((form.strata_end - foot_t) * x), .scale = shaft * spire_profile(kind, x, taper), .cut = 0.0f,
            .lip_of = is_lip ? next_ledge : -1, .shelf_of = -1, .stratum = k, .band = band
        });
        if (is_lip) {
            const float middle = 0.5f * (x + along[static_cast<std::size_t>(k + 1)]);
            rows.push_back(Spire_row{
                .t = foot_t + ((form.strata_end - foot_t) * middle), .scale = shaft * spire_profile(kind, middle, taper), .cut = 0.0f,
                .lip_of = -1, .shelf_of = next_ledge, .stratum = k, .band = 1.0f
            });
            ++next_ledge;
        }
    }
    const float shaft_top = rows.back().scale;
    for (const Spire_fixed_row& row : form.cap) {
        rows.push_back(Spire_row{.t = row.t, .scale = shaft_top * row.scale, .cut = row.cut, .lip_of = -1, .shelf_of = -1, .stratum = -1, .band = 1.0f});
    }
    const std::size_t row_count = rows.size();
    float widest_scale = 0.0f;
    for (const Spire_row& row : rows) {
        widest_scale = std::max(widest_scale, row.scale);
    }

    // What a row's vertices may move up or down: a share of the gap to the nearer neighbour row, so rows never cross.
    std::vector<float> freedom(row_count, 0.0f);
    for (std::size_t r = 1; r < row_count; ++r) {
        const float below = (rows[r].t - rows[r - 1].t) * height;
        const float above = ((r + 1) < row_count) ? ((rows[r + 1].t - rows[r].t) * height) : below;
        freedom[r] = 0.35f * std::min(below, above) * (((r + 1) == row_count) ? form.top_shift : 1.0f);
    }

    // The columns: unequal angles, a lobed plan, grooves, and a vertical shift of dipping beds broken by faults.
    const float heading       = random.next_range(0.0f, kit_two_pi);
    const float phase_2       = random.next_range(0.0f, kit_two_pi);
    const float phase_3       = random.next_range(0.0f, kit_two_pi);
    const float dip_heading   = random.next_range(0.0f, kit_two_pi);
    const float notch_heading = random.next_range(0.0f, kit_two_pi);
    const float kink_heading  = random.next_range(0.0f, kit_two_pi);
    const float kink_draw     = random.next_range(0.4f, 1.0f);
    std::array<Spire_ledge, spire_ledge_max> ledges{};
    for (int l = 0; l < form.ledges; ++l) {
        const uint32_t start_draw = ledge_draws.next_u32();
        const uint32_t span_draw  = ledge_draws.next_u32();
        ledges[static_cast<std::size_t>(l)] = make_spire_ledge(start_draw, span_draw);
    }
    std::vector<double>       places;
    std::vector<Spire_column> columns;
    const double back = make_spire_places(std::span<Spire_ledge>{ledges.data(), static_cast<std::size_t>(form.ledges)}, places);
    make_spire_columns(segments, places, columns);
    const uint32_t n           = static_cast<uint32_t>(columns.size());
    uint32_t       back_column = 0;
    for (uint32_t i = 0; i < n; ++i) {
        if (columns[i].exact && (columns[i].share == back)) {
            back_column = i;
        }
    }
    std::vector<float> angles (n);
    std::vector<float> point_s(n); // each column's angle, a share of the turn
    std::vector<float> plan   (n); // radius factor of the column at every row
    std::vector<float> bias  (n); // the column leans in or out with the height
    std::vector<float> shift (n); // in [-1, 1]
    std::vector<float> skirt (n); // the base ring's reach
    std::vector<int>   shoulder_at   (n); // above this stratum the column is a buttress's top, set back
    std::vector<float> shoulder_depth(n);
    float fault = 0.0f;
    for (uint32_t i = 0; i < n; ++i) {
        const float    angle_draw  = draw_kit_signed(random);
        const float    flute_draw  = draw_kit_signed(random);
        const float    bias_draw   = draw_kit_signed(random);
        const float    fault_draw  = draw_kit_signed(random);
        const float    skirt_draw  = draw_kit_signed(random);
        const float    depth_draw  = random.next_range(0.3f, 1.0f);
        const uint32_t shoulder    = cells.next_u32() % static_cast<uint32_t>(strata - 1);
        const uint32_t groove_draw = cells.next_u32() % 3u;
        const uint32_t fault_new   = cells.next_u32() % 3u;
        // A column off an exact place moves by a share of the gap toward the neighbour it moves to.
        const Spire_column& column = columns[i];
        const double        toward = (angle_draw > 0.0f)
            ? get_turns_on(column.share, columns[(i + 1) % n].share)
            : get_turns_on(columns[(i + n - 1) % n].share, column.share);
        const double        share  = column.exact ? column.share : (column.share + (static_cast<double>(0.3f * roughness * angle_draw) * toward));
        const float         angle  = kit_two_pi * static_cast<float>(share);
        const float    lobes       = 1.0f + (roughness * ((0.18f * std::sin((2.0f * angle) + phase_2)) + (0.10f * std::sin((3.0f * angle) + phase_3))));
        const float    flute       = ((groove_draw == 0u) && !columns[i].exact) ? (1.0f - (0.34f * roughness)) : (1.0f + (0.12f * roughness * flute_draw));
        if ((i == 0) || (fault_new == 0u)) {
            fault = fault_draw;
        }
        angles[i] = angle;
        plan[i]   = lobes * flute;
        bias[i]   = 0.16f * roughness * bias_draw;
        shift[i]  = roughness * ((0.45f * std::sin(angle - dip_heading)) + (0.55f * fault));
        skirt[i]  = 1.0f + (0.2f * roughness * skirt_draw);
        shoulder_at[i]    = 1 + static_cast<int>(shoulder);
        shoulder_depth[i] = 0.26f * roughness * depth_draw;
    }
    const glm::vec2 lean_direction{std::cos(heading), -std::sin(heading)};
    const glm::vec2 kink = (0.35f * roughness * kink_draw * radius * shaft) * glm::vec2{std::cos(kink_heading), -std::sin(kink_heading)};
    const auto center_at = [&lean_direction, &kink, lean, height](const float y) -> glm::vec2 {
        const float t    = y / height;
        const float bend = std::clamp((t - 0.5f) / 0.5f, 0.0f, 1.0f);
        return ((lean * y * std::pow(t, 0.3f)) * lean_direction) + ((bend * bend) * kink);
    };

    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    std::vector<float>     setback(n, 1.0f);
    std::vector<float>     lip_y  (n, 0.0f);
    std::vector<glm::vec3> ring   (n);
    std::vector<glm::vec3> points;
    points.reserve(row_count * n);
    for (std::size_t r = 0; r < row_count; ++r) {
        const Spire_row& row     = rows[r];
        const float      nominal = row.t * height;
        const float      x       = std::clamp((row.t - foot_t) / (1.0f - foot_t), 0.0f, 1.0f);
        for (uint32_t i = 0; i < n; ++i) {
            const float noise_draw = draw_kit_signed(random);
            float y     = (r == 0) ? 0.0f : (nominal + (freedom[r] * shift[i]));
            float reach = radius * row.scale * row.band * plan[i] * (1.0f + (bias[i] * (x - 0.4f)));
            if (r == 0) {
                reach *= skirt[i];
            } else {
                reach *= 1.0f + (0.10f * roughness * noise_draw);
            }
            if (row.stratum > shoulder_at[i]) {
                reach *= 1.0f - shoulder_depth[i];
            }
            if (row.shelf_of >= 0) {
                // In the ledge's window the shelf rises a little from the lip row; the face above stays set back.
                const float weight = ledges[static_cast<std::size_t>(row.shelf_of)].weight(columns[i].share);
                const float rise   = 0.25f * (nominal - (rows[r - 1].t * height));
                setback[i] *= 1.0f - (form.ledge_depth * weight);
                y = y + (weight * ((lip_y[i] + rise) - y));
            }
            if (row.stratum >= 0) {
                reach *= setback[i]; // a cap rock overhangs its neck all around
            }
            if (row.lip_of >= 0) {
                reach *= 1.0f + (0.05f * ledges[static_cast<std::size_t>(row.lip_of)].weight(columns[i].share));
                lip_y[i] = y;
            }
            reach *= 1.0f - (row.cut * (0.15f + (0.85f * std::max(0.0f, std::cos(angles[i] - notch_heading)))));
            const glm::vec2 center = center_at(y);
            ring[i] = glm::vec3{center.x + (reach * std::cos(angles[i])), y, center.y - (reach * std::sin(angles[i]))};
        }
        points.insert(points.end(), ring.begin(), ring.end());
    }

    // The cells: two triangles each, the diagonal by an integer draw; a ledge's shelf cells are turf.
    std::vector<Kit_loft_cell> loft_cells;
    std::vector<uint32_t>      cell_slots;
    loft_cells.reserve((row_count - 1) * n);
    cell_slots.reserve((row_count - 1) * n);
    for (std::size_t r = 0; (r + 1) < row_count; ++r) {
        const int lip_of = rows[r].lip_of;
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t j        = (i + 1) % n;
            const uint32_t diagonal = cells.next_u32() % 2u;
            const bool     turf     = (lip_of >= 0) &&
                (ledges[static_cast<std::size_t>(lip_of)].weight(columns[i].share) > 0.0f) && (ledges[static_cast<std::size_t>(lip_of)].weight(columns[j].share) > 0.0f);
            loft_cells.push_back((diagonal == 0u) ? Kit_loft_cell::diagonal_a : Kit_loft_cell::diagonal_b);
            cell_slots.push_back(turf ? spire_turf_slot : spire_rock_slot);
        }
    }
    // The top: a point off the last ring's center, or a slightly domed flat.
    const std::size_t last_row   = row_count - 1;
    const float       top_radius = radius * rows[last_row].scale;
    const float       top_y      = (rows[last_row].t * height) + freedom[last_row];
    const float       apex_x     = draw_kit_signed(random);
    const float       apex_z     = draw_kit_signed(random);
    const bool        point      = (form.top == Spire_top::point);
    const float       apex_y     = top_y + (point ? std::min((1.1f * top_radius) + (0.04f * radius), 0.25f * height) : std::min(0.05f * top_radius, 0.02f * height));
    const glm::vec2   apex_shift = (point ? (0.45f * top_radius * roughness) : 0.0f) * glm::vec2{apex_x, apex_z};
    const glm::vec2   apex_at    = center_at(apex_y) + apex_shift;
    // Along from the dimensions (the columns follow the segment count): each band at its longest, a column whose plan,
    // flute, lean, shoulder and noise reach out and whose rows shift apart, through the ledges or past them, so every
    // band's longest cell is at most the tile and the others denser.
    const float column_reach = (1.0f + (0.28f * roughness)) * (1.0f + (0.12f * roughness)) * (1.0f + (0.096f * roughness));
    std::vector<float> ring_t(row_count, 0.0f);
    float ledge_setback = 1.0f;
    std::array<glm::vec2, 2> previous{}; // the profile past the ledges and through them
    float                    previous_noise{0.0f};
    for (std::size_t r = 0; r < row_count; ++r) {
        const Spire_row& row     = rows[r];
        const float      plain_y = row.t * height;
        float            ledge_y = plain_y;
        if (row.shelf_of >= 0) {
            ledge_setback *= 1.0f - form.ledge_depth;
            ledge_y = previous[1].y + (0.25f * (plain_y - (rows[r - 1].t * height)));
        }
        const float plain_reach = radius * row.scale * row.band * ((row.lip_of >= 0) ? 1.05f : 1.0f);
        const float ledge_reach = plain_reach * ((row.stratum >= 0) ? ledge_setback : 1.0f);
        const float noise       = roughness * ((r == 0) ? 0.2f : 0.1f);
        const std::array<glm::vec2, 2> profile_point{glm::vec2{plain_reach, (r == 0) ? 0.0f : plain_y}, glm::vec2{ledge_reach, (r == 0) ? 0.0f : ledge_y}};
        if (r > 0) {
            float longest = 0.0f;
            for (std::size_t k = 0; k < profile_point.size(); ++k) {
                const float shoulder = 0.26f * roughness * std::max(profile_point[k].x, previous[k].x);
                const float dr       = column_reach * (std::abs(profile_point[k].x - previous[k].x) + (noise * profile_point[k].x) + (previous_noise * previous[k].x) + shoulder);
                const float dy       = std::abs(profile_point[k].y - previous[k].y) + (roughness * (freedom[r] + freedom[r - 1]));
                longest = std::max(longest, std::sqrt((dr * dr) + (dy * dy)));
            }
            ring_t[r] = ring_t[r - 1] + longest;
        }
        previous       = profile_point;
        previous_noise = noise;
    }
    // Around: each exact column at its angle, the columns between two of them sharing the turn between by their
    // widest cells over all rows, so the flutes take their width.
    std::vector<float> widest_cell(n, 0.0f);
    for (std::size_t r = 0; r < row_count; ++r) {
        for (uint32_t i = 0; i < n; ++i) {
            widest_cell[i] = std::max(widest_cell[i], glm::length(points[(r * n) + ((i + 1) % n)] - points[(r * n) + i]));
        }
    }
    std::vector<uint32_t> exact_columns;
    for (uint32_t i = 0; i < n; ++i) {
        if (columns[i].exact) {
            exact_columns.push_back(i);
        }
    }
    for (std::size_t k = 0; k < exact_columns.size(); ++k) {
        const uint32_t from  = exact_columns[k];
        const uint32_t to    = exact_columns[(k + 1) % exact_columns.size()];
        const double   turns = (from == to) ? 1.0 : get_turns_on(columns[from].share, columns[to].share);
        float total = 0.0f;
        for (uint32_t i = from; ; i = (i + 1) % n) {
            total += widest_cell[i];
            if (((i + 1) % n) == to) {
                break;
            }
        }
        float sum = 0.0f;
        for (uint32_t i = from; ; i = (i + 1) % n) {
            point_s[i] = static_cast<float>(columns[from].share + (turns * static_cast<double>(sum / total)));
            sum += widest_cell[i];
            if (((i + 1) % n) == to) {
                break;
            }
        }
    }
    const std::array<float, 2> end_t{-radius * rows.front().scale, ring_t.back() + std::sqrt((top_radius * top_radius) + ((apex_y - top_y) * (apex_y - top_y)))};
    // The base is a fan about a point on the origin; the top fan has the slot of the top.
    const std::array<uint32_t, 2> end_slots{spire_rock_slot, form.top_slot};
    add_loft(builder, Kit_loft{
        .points        = points,
        .point_count   = static_cast<int>(n),
        .first_end     = Kit_loft_end::fan,
        .last_end      = Kit_loft_end::fan,
        .first_point   = glm::vec3{0.0f},
        .last_point    = glm::vec3{apex_at.x, apex_y, apex_at.y},
        .cells         = loft_cells,
        .cell_slots    = cell_slots,
        .end_slots     = end_slots,
        .around_length = kit_two_pi * radius * widest_scale,
        .point_s       = point_s,
        .ring_t        = ring_t,
        .end_t         = end_t,
        .seam_point    = back_column // the back stands at a column of its own at every detail
    });

    // Fallen blocks half sunk in the foot.
    builder.set_slot(spire_rock_slot);
    const uint32_t block_count = form.block_min + (cells.next_u32() % form.block_range);
    for (uint32_t b = 0; b < block_count; ++b) {
        const float angle = random.next_range(0.0f, kit_two_pi);
        const float reach = random.next_range(0.92f, 1.22f);
        const float size  = random.next_range(0.20f, 0.38f);
        add_spire_block(builder, random, (radius * reach) * glm::vec3{std::cos(angle), 0.0f, -std::sin(angle)}, radius * size);
    }
    builder.write(mesh);
}

class Basalt_cell
{
public:
    int       q;
    int       r;
    glm::vec2 center;
};

constexpr int basalt_max_columns = 72; // 20 triangles each: within the kit's ceiling at every value

void basalt_cells(const float radius, const float spacing, std::vector<Basalt_cell>& out_cells)
{
    out_cells.clear();
    const float row   = spacing * (std::sqrt(3.0f) / 2.0f);
    const float limit = std::max(0.0f, radius - (0.5f * spacing));
    const int   reach = static_cast<int>(std::ceil(radius / row)) + 1;
    for (int r = -reach; r <= reach; ++r) {
        for (int q = -2 * reach; q <= 2 * reach; ++q) {
            const glm::vec2 center{spacing * (static_cast<float>(q) + (0.5f * static_cast<float>(r))), row * static_cast<float>(r)};
            if ((glm::length(center) <= limit) || ((q == 0) && (r == 0))) {
                out_cells.push_back(Basalt_cell{.q = q, .r = r, .center = center});
            }
        }
    }
}

// The lattice spacing: the column width, widened until the columns are at most basalt_max_columns.
[[nodiscard]] auto basalt_spacing(const float radius, const float column_width, std::vector<Basalt_cell>& out_cells) -> float
{
    float spacing = column_width;
    basalt_cells(radius, spacing, out_cells);
    while (out_cells.size() > static_cast<std::size_t>(basalt_max_columns)) {
        spacing *= 1.05f;
        basalt_cells(radius, spacing, out_cells);
    }
    return spacing;
}

void generate_basalt_columns(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const float radius = values.get_float("radius");
    const float height = values.get_float("height");
    const float spread = values.get_float("height_spread");
    const float step   = values.get_float("step");
    std::vector<Basalt_cell> cells;
    const float spacing = basalt_spacing(radius, values.get_float("column_width"), cells);

    // Heights: whole steps down from the height, a smooth field rising toward a seeded side and toward the middle with a
    // little noise, then at most one step between neighbours: terraces.
    Kit_random random{values.get_seed(), "basalt columns"};
    const float     heading = random.next_range(0.0f, kit_two_pi);
    const glm::vec2 rise_direction{std::cos(heading), -std::sin(heading)};
    const float     wave_phase = random.next_range(0.0f, kit_two_pi);
    const int       max_steps  = static_cast<int>(std::floor(((height * spread) / step) + 1.0e-4f));
    const float     extent     = std::max(radius, 1.0e-3f);
    std::vector<int> steps(cells.size());
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const glm::vec2 p      = cells[i].center / extent;
        const float     side   = 0.5f + (0.5f * glm::dot(p, rise_direction));
        const float     middle = 1.0f - glm::dot(p, p);
        const float     wave   = 0.5f + (0.5f * std::sin((3.0f * glm::dot(p, glm::vec2{-rise_direction.y, rise_direction.x})) + wave_phase));
        const float     level  = (0.45f * side) + (0.35f * middle) + (0.2f * wave) + random.next_range(-0.08f, 0.08f);
        steps[i] = static_cast<int>(std::lround(static_cast<float>(max_steps) * std::clamp(1.0f - level, 0.0f, 1.0f)));
    }
    bool changed = true;
    while (changed) {
        changed = false;
        for (std::size_t i = 0; i < cells.size(); ++i) {
            for (std::size_t j = 0; j < cells.size(); ++j) {
                const int dq = cells[j].q - cells[i].q;
                const int dr = cells[j].r - cells[i].r;
                const bool neighbour = ((dr == 0) && (std::abs(dq) == 1)) || ((dr == 1) && ((dq == 0) || (dq == -1))) || ((dr == -1) && ((dq == 0) || (dq == 1)));
                if (neighbour && (steps[i] > steps[j] + 1)) {
                    steps[i] = steps[j] + 1;
                    changed  = true;
                }
            }
        }
    }

    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    for (std::size_t i = 0; i < cells.size(); ++i) {
        // Joints: each column stands 2 - 4 cm in from its cell, so neighbours share no vertex.
        const float joint     = 0.02f + (0.03f * random.next_unit());
        const float corner    = ((0.5f * spacing) - joint) * (2.0f / std::sqrt(3.0f));
        const float top       = height - (static_cast<float>(steps[i]) * step);
        const glm::vec2 c     = cells[i].center;
        add_prism(builder, Kit_frame{.origin = glm::vec3{c.x, 0.0f, c.y}}, 6, corner, 0.0f, top, Kit_lathe_phase::side);
    }
    builder.write(mesh);
}

} // anonymous namespace

void add_nature_rock_shapes(std::vector<Kit_shape_definition>& shapes)
{
    {
        Kit_shape_definition shape;
        shape.id              = "nature.rock_spire";
        shape.kit             = "nature";
        shape.display_name    = "Rock spire";
        shape.description     =
            "Standing rock on a flat base at its origin, a weathered shaft over a flaring foot with fallen blocks about it: a "
            "pinnacle tapering to a leaning point, a sea stack over a wave-cut notch, a hoodoo whose narrowing column carries "
            "a wider cap rock, or a mesa of steep walls over a talus foot with a flat top. Strata of uneven thickness dip and "
            "are broken by faults from column to column, grooves run up the faces, and ledges set a part of the perimeter "
            "back; the ledge tops and a flat top are slot grass.";
        shape.tags            = {"obstacle", "rock", "coast", "size:2x2x6"};
        shape.parameters      = {
            derive_enum(make_enum_parameter("form", "Pinnacle, sea stack, hoodoo or mesa", {"pinnacle", "stack", "hoodoo", "mesa"}, 0)),
            from_seed_by_default(derive_float(make_length_parameter("height", "Height of the top", 2.0f, Kit_default_scale::wall_heights, 0.5f, 60.0f), 1.0f, 6.0f, 0.1f)),
            from_seed_by_default(derive_float(make_length_parameter("radius", "Radius of the base", 1.0f, Kit_default_scale::modules, 0.2f, 32.0f), 0.5f, 4.0f, 0.1f)),
            derive_float(make_ratio_parameter("taper", "How much narrower the top is", 0.5f), 0.2f, 0.8f, 0.05f),
            from_seed_by_default(derive_float(make_angle_parameter("lean", "Lean of the rock from the vertical", 3.0f, 0.0f, 15.0f), 0.0f, 8.0f, 0.5f)),
            derive_float(make_ratio_parameter("roughness", "Amount of lobes, grooves, dip, faults and lean of the top", 0.6f), 0.3f, 0.9f, 0.05f),
            derive_int(make_count_parameter("strata", "Bands of rock between the foot and the top", 9, 4, spire_strata_max), 7, 11),
            make_seed_parameter(),
            make_count_parameter("segments", "Columns around the axis", 12, 6, 20)
        };
        shape.material_slots  = {"rock", "grass"};
        shape.normal_style    = Kit_normal_style::smooth; // when the shading parameter is smooth
        shape.default_shading = Kit_shading::faceted;
        shape.triangle_budget = 480;
        shape.collision       = Kit_collision::triangle_mesh;
        shape.randomness      = Kit_randomness::seeded;
        shape.detail_counts   = {{"segments", 1, 2}};
        shape.generator       = generate_rock_spire;
        shape.get_connectors  = [](const Kit_parameter_values&, std::vector<Kit_connector>& out_connectors) {
            out_connectors.push_back(Kit_connector{.name = "base", .position = glm::vec3{0.0f}, .outward = glm::vec3{0.0f, -1.0f, 0.0f}, .up = glm::vec3{0.0f, 0.0f, 1.0f}});
        };
        add_proportional_handles(shape, "height", {Kit_side::y_pos}, {}, Kit_handle_place{0.5f, 0.5f, 0.4f});
        add_proportional_handles(shape, "radius", {Kit_side::z_pos, Kit_side::z_neg}, {}, Kit_handle_place{0.5f, 0.1f, 0.5f});
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "nature.basalt_columns";
        shape.kit             = "nature";
        shape.display_name    = "Basalt columns";
        shape.description     =
            "Cluster of hexagonal basalt columns in a round footprint at its origin, their flat tops whole steps below the "
            "height, rising toward a seeded side; neighbouring tops differ by at most one step, so at the agent's climb the "
            "tops are stairs.";
        shape.tags            = {"walkable", "obstacle", "rock", "coast", "size:3x3x3"};
        Kit_parameter spread = derive_float(make_ratio_parameter("height_spread", "Share of the height the lowest columns stand below the highest", 0.35f), 0.1f, 0.6f, 0.05f);
        spread.float_max = 0.9f;
        shape.parameters      = {
            from_seed_by_default(derive_float(make_length_parameter("radius", "Radius of the footprint", 1.5f, Kit_default_scale::modules, 0.25f, 16.0f), 1.0f, 3.0f, 0.25f)),
            derive_float(make_length_parameter("column_width", "Width of a column across its flats", 0.5f, Kit_default_scale::modules, 0.15f, 4.0f), 0.4f, 0.8f, 0.05f),
            derive_float(make_length_parameter("height", "Height of the highest column", 1.0f, Kit_default_scale::wall_heights, 0.2f, 32.0f), 0.5f, 1.5f, 0.05f),
            from_seed_by_default(spread),
            make_length_parameter("step", "Height quantum of the tops", 0.3f, Kit_default_scale::meters, 0.05f, 2.0f),
            make_seed_parameter()
        };
        shape.material_slots  = {"rock"};
        shape.normal_style    = Kit_normal_style::smooth; // when the shading parameter is smooth
        shape.default_shading = Kit_shading::faceted;
        shape.triangle_budget = 760;
        shape.collision       = Kit_collision::triangle_mesh;
        shape.randomness      = Kit_randomness::seeded;
        shape.generator       = generate_basalt_columns;
        shape.check_walkability = [](const Kit_parameter_values& values, const Kit_agent& agent) -> std::string {
            if (values.get_float("step") > agent.max_climb) {
                return fmt::format("{}: step {} m is higher than the agent's climb {} m", values.get_shape()->id, print_long_length(values.get_float("step"), agent.max_climb), print_check_length(agent.max_climb));
            }
            return {};
        };
        shape.get_connectors  = [](const Kit_parameter_values&, std::vector<Kit_connector>& out_connectors) {
            out_connectors.push_back(Kit_connector{.name = "base", .position = glm::vec3{0.0f}, .outward = glm::vec3{0.0f, -1.0f, 0.0f}, .up = glm::vec3{0.0f, 0.0f, 1.0f}});
        };
        add_proportional_handles(shape, "height", {Kit_side::y_pos});
        add_from_base_handle(shape, "radius", Kit_side::x_pos, Kit_handle_place{0.5f, 0.2f, 0.5f});
        shapes.push_back(std::move(shape));
    }
}

} // namespace editor
