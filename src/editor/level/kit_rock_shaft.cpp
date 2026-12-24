#include "level/kit_rock_shaft.hpp"
#include "level/kit_blocks.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_shapes.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

// The topology follows from the integer values and integer draws alone; random floats only move vertices.

namespace editor {

namespace {

constexpr int c_least_columns = 3;
constexpr int c_most_columns  = 200; // with those of the ledges' ends within what a ring takes
constexpr int c_most_ledges   = 8;

constexpr double shaft_back_share = 0.25;   // the piece's back (-Z) in turns from +X
constexpr double shaft_near_share = 1.0e-9; // turns: a column at a ledge's end

// The share of the turn from `from` on to `to`, in [0, 1).
[[nodiscard]] auto get_turns_on(const double from, const double to) -> double
{
    const double turns = to - from;
    return turns - std::floor(turns);
}

// A ledge: a window of the perimeter in turns (its place follows no column count). The columns inside are set back,
// the two at its exact ends half as deep.
class Shaft_ledge
{
public:
    double start{0.0};
    double span {0.0};

    [[nodiscard]] auto weight(const double share) const -> float
    {
        const double on = get_turns_on(start, share);
        if ((on < shaft_near_share) || (on > (1.0 - shaft_near_share)) || (std::abs(on - span) < shaft_near_share)) {
            return 0.5f;
        }
        return (on < span) ? 1.0f : 0.0f;
    }
};

[[nodiscard]] auto draw_ledge(const Kit_rock_shaft& shaft, Kit_random& random) -> Shaft_ledge
{
    constexpr double draw_range = 4294967296.0;
    const double     least      = static_cast<double>(shaft.ledge_least_degrees) / 360.0;
    const double     most       = static_cast<double>(shaft.ledge_most_degrees)  / 360.0;
    const uint32_t   start_draw = random.next_u32();
    const uint32_t   span_draw  = random.next_u32();
    return Shaft_ledge{
        .start = static_cast<double>(start_draw) / draw_range,
        .span  = least + ((most - least) * (static_cast<double>(span_draw) / draw_range))
    };
}

// A column's place in turns; a column at a ledge's end or at the back stands at its angle exactly.
class Shaft_column
{
public:
    double share{0.0};
    bool   exact{false};
};

constexpr double shaft_exact_gap = 1.0 / 24.0; // turns: exact places nearer than half a column of the default 12 share one

// The exact places from the ledges' draws alone: each ledge's two ends and the back, a place nearer than
// shaft_exact_gap to an earlier one moved onto it (a ledge's end with it). Returns the back's place.
[[nodiscard]] auto make_places(const std::span<Shaft_ledge> ledges, std::vector<double>& out_places) -> double
{
    out_places.clear();
    const auto place = [&out_places](const double wanted) -> double {
        const double share = get_turns_on(0.0, wanted);
        for (const double existing : out_places) {
            const double distance = get_turns_on(share, existing);
            if (std::min(distance, 1.0 - distance) < shaft_exact_gap) {
                return existing;
            }
        }
        out_places.push_back(share);
        return share;
    };
    for (Shaft_ledge& ledge : ledges) {
        const double end = ledge.start + ledge.span;
        ledge.start = place(ledge.start);
        ledge.span  = get_turns_on(ledge.start, place(end));
    }
    return place(shaft_back_share);
}

// The columns: one at each exact place and the arc to the next one divided evenly into about its share of n cells, at
// least one, from integers alone (the draws' bits and n), so the topology follows from them and grows with n.
void make_columns(const uint32_t n, std::vector<double>& places, std::vector<Shaft_column>& out_columns)
{
    std::sort(places.begin(), places.end());
    out_columns.clear();
    for (std::size_t j = 0; j < places.size(); ++j) {
        const double from  = places[j];
        const double arc   = (places.size() == 1) ? 1.0 : get_turns_on(from, places[(j + 1) % places.size()]);
        const long   cells = std::max(1L, std::lround(arc * static_cast<double>(n)));
        out_columns.push_back(Shaft_column{.share = from, .exact = true});
        for (long k = 1; k < cells; ++k) {
            out_columns.push_back(Shaft_column{.share = get_turns_on(0.0, from + (arc * static_cast<double>(k) / static_cast<double>(cells))), .exact = false});
        }
    }
}

// The ledges of the lip rows, the columns and the place of the back.
[[nodiscard]] auto draw_plan(const Kit_rock_shaft& shaft, Kit_random& random, std::vector<Shaft_ledge>& out_ledges, std::vector<Shaft_column>& out_columns) -> double
{
    out_ledges.clear();
    for (const Kit_rock_shaft_row& row : shaft.rows) {
        if (row.kind == Kit_shaft_row_kind::lip) {
            out_ledges.push_back(draw_ledge(shaft, random));
        }
    }
    std::vector<double> places;
    const double back = make_places(out_ledges, places);
    make_columns(static_cast<uint32_t>(shaft.columns), places, out_columns);
    return back;
}

} // anonymous namespace

auto check_kit_rock_shaft(const Kit_rock_shaft& shaft) -> std::string
{
    if ((shaft.columns < c_least_columns) || (shaft.columns > c_most_columns)) {
        return fmt::format("The columns are {}; a rock shaft takes {} to {}", shaft.columns, c_least_columns, c_most_columns);
    }
    if (!(shaft.radius > 0.0f) || !(shaft.height > 0.0f) || (shaft.apex_rise < 0.0f)) {
        return "The rock shaft has no size";
    }
    if ((shaft.roughness < 0.0f) || (shaft.roughness > 1.0f)) {
        return fmt::format("The roughness is {}; it takes 0 to 1", shaft.roughness);
    }
    if ((shaft.ledge_depth < 0.0f) || (shaft.ledge_depth > 0.5f) || (shaft.top_shift < 0.0f) || (shaft.top_shift > 1.0f)) {
        return fmt::format("The ledge depth is {}, which takes 0 to 0.5, and the top shift {}, which takes 0 to 1", shaft.ledge_depth, shaft.top_shift);
    }
    if ((shaft.ledge_least_degrees < 1.0f) || (shaft.ledge_most_degrees < shaft.ledge_least_degrees) || (shaft.ledge_most_degrees > 180.0f)) {
        return fmt::format("The ledges are from {} to {} degrees around; they take 1 to 180", shaft.ledge_least_degrees, shaft.ledge_most_degrees);
    }
    int  strata    = 0;
    int  ledges    = 0;
    bool is_shaft  = false; // past the foot
    bool is_capped = false;
    for (std::size_t r = 0; r < shaft.rows.size(); ++r) {
        const Kit_rock_shaft_row& row   = shaft.rows[r];
        const float               below = (r == 0) ? 0.0f : shaft.rows[r - 1].t;
        if ((r == 0) ? ((row.t != 0.0f) || (row.stratum != 0)) : (!((row.t - below) >= 1.0e-4f) || (row.t > 1.0f))) {
            return fmt::format("The row {} is at {} of the height, after {}; the rows rise from a foot row at 0 to at most 1", r + 1, row.t, below);
        }
        if (!(row.scale > 0.0f) || !(row.band > 0.0f) || (row.cut < 0.0f) || (row.cut > 0.9f)) {
            return fmt::format("The row {} has the reach {}, the band {} and the cut {}", r + 1, row.scale, row.band, row.cut);
        }
        const bool is_next = (row.stratum == strata) || (row.stratum == (strata + 1));
        if ((row.stratum == 0) ? is_shaft : ((row.stratum < 0) ? !is_shaft : (is_capped || !is_next))) {
            return fmt::format("The row {} is of the stratum {}: 0 is the foot, then they count from 1, and -1 is a cap over them", r + 1, row.stratum);
        }
        is_shaft  = is_shaft || (row.stratum > 0);
        is_capped = row.stratum < 0;
        strata    = std::max(strata, row.stratum);
        const bool is_shelf = row.kind == Kit_shaft_row_kind::shelf;
        const bool is_lip   = row.kind == Kit_shaft_row_kind::lip;
        const bool has_lip  = (r > 0) && (shaft.rows[r - 1].kind == Kit_shaft_row_kind::lip);
        if ((is_shelf != has_lip) || (is_lip && ((r + 1) == shaft.rows.size())) || (is_lip && (row.stratum < 1))) {
            return fmt::format("The row {}: a lip row of a stratum has a shelf row over it, and each shelf is one", r + 1);
        }
        ledges += is_lip ? 1 : 0;
    }
    if ((strata < 2) || (ledges > c_most_ledges)) {
        return fmt::format("The rock shaft has {} strata and {} ledges; it takes 2 strata or more and up to {} ledges", strata, ledges, c_most_ledges);
    }
    float least = 1.0f;
    float most  = 1.0f;
    for (const Kit_rock_shaft_row& row : shaft.rows) {
        least = std::min(least, row.scale * row.band * (1.0f - row.cut));
        most  = std::max(most,  row.scale * row.band);
    }
    const float reach = (shaft.radius * most) + (shaft.height * (1.0f + std::abs(shaft.lean))) + shaft.apex_rise + std::abs(shaft.apex_drift);
    for (const auto& [name, size] : {std::pair{"radius", shaft.radius * least}, std::pair{"height", shaft.height}}) {
        if (std::string refusal = check_kit_piece_size(name, size, reach); !refusal.empty()) {
            return refusal;
        }
    }
    return {};
}

auto get_kit_rock_shaft_draw_counts(const Kit_rock_shaft& shaft, Kit_random ledge_draws) -> Kit_rock_shaft_draw_counts
{
    std::vector<Shaft_ledge>  ledges;
    std::vector<Shaft_column> columns;
    static_cast<void>(draw_plan(shaft, ledge_draws, ledges, columns));
    const int n    = static_cast<int>(columns.size());
    const int rows = static_cast<int>(shaft.rows.size());
    // The points: directions and phases, six for each column, one for each point, two for the apex. The cells: three for
    // each column, one for each cell.
    return Kit_rock_shaft_draw_counts{.points = 9 + (6 * n) + (rows * n), .cells = (3 * n) + ((rows - 1) * n)};
}

void add_kit_rock_shaft(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_rock_shaft_draws& draws, const Kit_rock_shaft& shaft)
{
    const std::span<const Kit_rock_shaft_row> rows      = shaft.rows;
    const std::size_t                         row_count = rows.size();
    const float                               radius    = shaft.radius;
    const float                               height    = shaft.height;
    const float                               roughness = shaft.roughness;
    Kit_random&                               random    = draws.points;
    Kit_random&                               cells     = draws.cells;
    float foot_t     = 0.0f; // of the last row of the foot
    float foot_scale = 1.0f;
    int   strata     = 0;
    for (const Kit_rock_shaft_row& row : rows) {
        if (row.stratum == 0) {
            foot_t     = row.t;
            foot_scale = row.scale;
        }
        strata = std::max(strata, row.stratum);
    }
    float widest_scale = 0.0f;
    for (const Kit_rock_shaft_row& row : rows) {
        widest_scale = std::max(widest_scale, row.scale);
    }

    // What a row's vertices may move up or down: a share of the gap to the nearer neighbour row, so rows never cross.
    std::vector<float> freedom(row_count, 0.0f);
    for (std::size_t r = 1; r < row_count; ++r) {
        const float below = (rows[r].t - rows[r - 1].t) * height;
        const float above = ((r + 1) < row_count) ? ((rows[r + 1].t - rows[r].t) * height) : below;
        freedom[r] = 0.35f * std::min(below, above) * (((r + 1) == row_count) ? shaft.top_shift : 1.0f);
    }

    // The columns: unequal angles, a lobed plan, grooves, and a vertical shift of dipping beds broken by faults.
    const float heading       = random.next_range(0.0f, kit_two_pi);
    const float phase_2       = random.next_range(0.0f, kit_two_pi);
    const float phase_3       = random.next_range(0.0f, kit_two_pi);
    const float dip_heading   = random.next_range(0.0f, kit_two_pi);
    const float notch_heading = random.next_range(0.0f, kit_two_pi);
    const float kink_heading  = random.next_range(0.0f, kit_two_pi);
    const float kink_draw     = random.next_range(0.4f, 1.0f);
    std::vector<Shaft_ledge>  ledges;
    std::vector<Shaft_column> columns;
    const double   back        = draw_plan(shaft, draws.ledges, ledges, columns);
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
        const Shaft_column& column = columns[i];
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
    const glm::vec2 kink = (0.35f * roughness * kink_draw * radius * foot_scale) * glm::vec2{std::cos(kink_heading), -std::sin(kink_heading)};
    const auto center_at = [&lean_direction, &kink, lean = shaft.lean, height](const float y) -> glm::vec2 {
        const float t    = y / height;
        const float bend = std::clamp((t - 0.5f) / 0.5f, 0.0f, 1.0f);
        return ((lean * y * std::pow(t, 0.3f)) * lean_direction) + ((bend * bend) * kink);
    };

    // The ledge whose shelf starts at a row, and the one whose shelf ends there.
    std::vector<int> lip_of  (row_count, -1);
    std::vector<int> shelf_of(row_count, -1);
    for (std::size_t r = 0, ledge = 0; r < row_count; ++r) {
        if (rows[r].kind == Kit_shaft_row_kind::lip) {
            lip_of[r] = static_cast<int>(ledge);
        } else if (rows[r].kind == Kit_shaft_row_kind::shelf) {
            shelf_of[r] = static_cast<int>(ledge++);
        }
    }

    std::vector<float>     setback(n, 1.0f);
    std::vector<float>     lip_y  (n, 0.0f);
    std::vector<glm::vec3> ring   (n);
    std::vector<glm::vec3> points;
    points.reserve(row_count * n);
    for (std::size_t r = 0; r < row_count; ++r) {
        const Kit_rock_shaft_row& row     = rows[r];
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
            if (shelf_of[r] >= 0) {
                // In the ledge's window the shelf rises a little from the lip row; the face above stays set back.
                const float weight = ledges[static_cast<std::size_t>(shelf_of[r])].weight(columns[i].share);
                const float rise   = 0.25f * (nominal - (rows[r - 1].t * height));
                setback[i] *= 1.0f - (shaft.ledge_depth * weight);
                y = y + (weight * ((lip_y[i] + rise) - y));
            }
            if (row.stratum >= 0) {
                reach *= setback[i]; // a cap rock overhangs its neck all around
            }
            if (lip_of[r] >= 0) {
                reach *= 1.0f + (0.05f * ledges[static_cast<std::size_t>(lip_of[r])].weight(columns[i].share));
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
        const int lip = lip_of[r];
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t j        = (i + 1) % n;
            const uint32_t diagonal = cells.next_u32() % 2u;
            const bool     turf     = (lip >= 0) &&
                (ledges[static_cast<std::size_t>(lip)].weight(columns[i].share) > 0.0f) && (ledges[static_cast<std::size_t>(lip)].weight(columns[j].share) > 0.0f);
            loft_cells.push_back((diagonal == 0u) ? Kit_loft_cell::diagonal_a : Kit_loft_cell::diagonal_b);
            cell_slots.push_back(turf ? shaft.shelf_slot : builder.get_slot());
        }
    }
    const std::size_t last_row   = row_count - 1;
    const float       top_radius = radius * rows[last_row].scale;
    const float       top_y      = (rows[last_row].t * height) + freedom[last_row];
    const float       apex_x     = draw_kit_signed(random);
    const float       apex_z     = draw_kit_signed(random);
    const float       apex_y     = top_y + shaft.apex_rise;
    const glm::vec2   apex_at    = center_at(apex_y) + (shaft.apex_drift * glm::vec2{apex_x, apex_z});
    // Along from the dimensions (the columns follow the segment count): each band at its longest, a column whose plan,
    // flute, lean, shoulder and noise reach out and whose rows shift apart, through the ledges or past them, so every
    // band's longest cell is at most the tile and the others denser.
    const float column_reach = (1.0f + (0.28f * roughness)) * (1.0f + (0.12f * roughness)) * (1.0f + (0.096f * roughness));
    std::vector<float> ring_t(row_count, 0.0f);
    float ledge_setback = 1.0f;
    std::array<glm::vec2, 2> previous{}; // the profile past the ledges and through them
    float                    previous_noise{0.0f};
    for (std::size_t r = 0; r < row_count; ++r) {
        const Kit_rock_shaft_row& row     = rows[r];
        const float      plain_y = row.t * height;
        float            ledge_y = plain_y;
        if (shelf_of[r] >= 0) {
            ledge_setback *= 1.0f - shaft.ledge_depth;
            ledge_y = previous[1].y + (0.25f * (plain_y - (rows[r - 1].t * height)));
        }
        const float plain_reach = radius * row.scale * row.band * ((lip_of[r] >= 0) ? 1.05f : 1.0f);
        const float ledge_reach = plain_reach * ((row.stratum >= 0) ? ledge_setback : 1.0f);
        const float noise       = roughness * ((r == 0) ? 0.2f : 0.1f);
        const std::array<glm::vec2, 2> point{glm::vec2{plain_reach, (r == 0) ? 0.0f : plain_y}, glm::vec2{ledge_reach, (r == 0) ? 0.0f : ledge_y}};
        if (r > 0) {
            float longest = 0.0f;
            for (std::size_t k = 0; k < point.size(); ++k) {
                const float shoulder = 0.26f * roughness * std::max(point[k].x, previous[k].x);
                const float dr       = column_reach * (std::abs(point[k].x - previous[k].x) + (noise * point[k].x) + (previous_noise * previous[k].x) + shoulder);
                const float dy       = std::abs(point[k].y - previous[k].y) + (roughness * (freedom[r] + freedom[r - 1]));
                longest = std::max(longest, std::sqrt((dr * dr) + (dy * dy)));
            }
            ring_t[r] = ring_t[r - 1] + longest;
        }
        previous       = point;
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
    const std::array<uint32_t, 2> end_slots{builder.get_slot(), shaft.top_slot};
    for (glm::vec3& point : points) {
        point = frame.at(point);
    }
    add_loft(builder, Kit_loft{
        .points        = points,
        .point_count   = static_cast<int>(n),
        .first_end     = Kit_loft_end::fan,
        .last_end      = Kit_loft_end::fan,
        .first_point   = frame.at(glm::vec3{0.0f}),
        .last_point    = frame.at(glm::vec3{apex_at.x, apex_y, apex_at.y}),
        .cells         = loft_cells,
        .cell_slots    = cell_slots,
        .end_slots     = end_slots,
        .around_length = kit_two_pi * radius * widest_scale,
        .point_s       = point_s,
        .ring_t        = ring_t,
        .end_t         = end_t,
        .seam_point    = back_column, // the back stands at a column of its own at every detail
        .flat_frame    = get_kit_flat_frame(frame)
    });
}

Kit_rock_shaft_part::Kit_rock_shaft_part(std::vector<Kit_rock_shaft_row>&& rows, const Kit_rock_shaft& shaft, const Kit_random& points, const Kit_random& cells, const Kit_random& ledges)
    : m_rows  {std::move(rows)}
    , m_shaft {shaft}
    , m_points{points}
    , m_cells {cells}
    , m_ledges{ledges}
{
    m_shaft.rows = {};
}

void Kit_rock_shaft_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    Kit_rock_shaft shaft = m_shaft;
    shaft.rows = m_rows;
    Kit_random points = m_points;
    Kit_random cells  = m_cells;
    Kit_random ledges = m_ledges;
    add_kit_rock_shaft(builder, frame, Kit_rock_shaft_draws{.points = points, .cells = cells, .ledges = ledges}, shaft);
}

auto Kit_rock_shaft_part::get_slot_count() const -> std::size_t
{
    return static_cast<std::size_t>(std::max(m_shaft.shelf_slot, m_shaft.top_slot)) + 1;
}

} // namespace editor
