#include "level/kit_blocks.hpp"
#include "level/kit_check_text.hpp"
#include "level/kit_geometry.hpp"
#include "level/kit_grid_solid.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_rock_face.hpp"
#include "level/kit_shapes.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <span>
#include <string_view>
#include <vector>

namespace editor {

namespace {

constexpr uint32_t cliff_rock_slot   = 0;
constexpr uint32_t cliff_grass_slot  = 1;     // the walkable top
constexpr float    cliff_cell_x      = 0.35f;
constexpr float    cliff_cell_y      = 0.4f;
constexpr int      cliff_max_columns = 28;    // with cliff_max_rows the cliff stays within the kit's ceiling at every value
constexpr int      cliff_max_rows    = 28;    // step rows included
constexpr int      cliff_max_bands   = 8;
constexpr float    cliff_step_rise   = 0.06f; // height of a band's or a ledge's shelf edge
constexpr float    cliff_ledge_depth = 0.4f;  // each ledge sets the face above it back by this
constexpr float    cliff_min_top     = 1.5f;  // the setbacks leave at least this much of the top
constexpr float    cliff_noise       = 0.1f;  // per-vertex face jitter at roughness 1, meters
constexpr float    cliff_rim_jitter  = 0.4f;  // the most the top's front rim wanders from its nominal line

constexpr float shore_cell    = 0.5f;
constexpr int   shore_max_cells = 30; // keeps the shore within the kit's ceiling at every value
constexpr float shore_lip     = 0.1f; // the tile's height at its front edge
constexpr float shore_wave    = 3.0f; // shortest wavelength of the undulation, meters

[[nodiscard]] auto cell_count(const float length, const float cell, const int max_count) -> int
{
    return std::clamp(static_cast<int>(std::lround(length / cell)), 2, max_count);
}

// One row of the cliff face: its height and what the rows at and below it have passed. Rows depend on the values alone.
class Cliff_row
{
public:
    float y       {0.0f};
    int   band    {0};     // the strata band the row lies in
    int   setbacks{0};     // ledges below the row
    bool  fixed   {false}; // the base, the top and the rows of a shelf take no height jitter
};

// The face's rows and its nominal line: batter (overhang), the talus foot and the ledge setbacks; the setbacks are
// scaled down together so the top keeps cliff_min_top of depth (R2.10). Seed independent, so equal values give equal
// end profiles and segments join in a run.
class Cliff_profile
{
public:
    explicit Cliff_profile(const Kit_parameter_values& values)
        : m_height{values.get_float("height")}
    {
        const float            depth  = values.get_float("depth");
        const std::string_view strata = values.get_enum("strata");
        // Shelves: each ledge, and for layered or blocky strata the band boundaries, about every 1 or 1.6 m.
        const float band_height = (strata == "layered") ? 1.0f : ((strata == "blocky") ? 1.6f : 0.0f);
        const int   bands       = (band_height > 0.0f) ? std::clamp(static_cast<int>(m_height / band_height) - 1, 0, cliff_max_bands) : 0;
        const int   base_rows   = std::clamp(static_cast<int>(std::lround(m_height / cliff_cell_y)), 2, cliff_max_rows / 2);
        int         ledges      = std::min(values.get_int("ledges"), (base_rows - 2) / 2);
        class Shelf
        {
        public:
            float y;
            bool  ledge;
        };
        std::vector<Shelf> shelves;
        for (int l = 0; l < ledges; ++l) {
            shelves.push_back(Shelf{.y = m_height * static_cast<float>(l + 1) / static_cast<float>(ledges + 1), .ledge = true});
        }
        for (int k = 0; k < bands; ++k) {
            shelves.push_back(Shelf{.y = m_height * static_cast<float>(k + 1) / static_cast<float>(bands + 1), .ledge = false});
        }
        std::sort(shelves.begin(), shelves.end(), [](const Shelf& lhs, const Shelf& rhs) { return lhs.y < rhs.y; });

        // A shelf takes the nearest free interior base row and adds a row just above it.
        const float cell = m_height / static_cast<float>(base_rows);
        std::vector<int> shelf_row(static_cast<std::size_t>(base_rows + 1), -1);
        int added = 0;
        for (std::size_t k = 0; k < shelves.size(); ++k) {
            const int row = std::clamp(static_cast<int>(std::lround(shelves[k].y / cell)), 1, base_rows - 1);
            if ((shelf_row[static_cast<std::size_t>(row)] >= 0) || ((base_rows + 1 + added) >= (cliff_max_rows + 1))) {
                continue;
            }
            shelf_row[static_cast<std::size_t>(row)] = static_cast<int>(k);
            ++added;
        }
        int band     = 0;
        int setbacks = 0;
        for (int j = 0; j <= base_rows; ++j) {
            const int shelf = shelf_row[static_cast<std::size_t>(j)];
            const float y   = (j == base_rows) ? m_height : (static_cast<float>(j) * cell);
            m_rows.push_back(Cliff_row{.y = y, .band = band, .setbacks = setbacks, .fixed = (j == 0) || (j == base_rows) || (shelf >= 0)});
            if (shelf >= 0) {
                ++band;
                if (shelves[static_cast<std::size_t>(shelf)].ledge) {
                    ++setbacks;
                }
                m_rows.push_back(Cliff_row{.y = y + std::min(cliff_step_rise, 0.25f * cell), .band = band, .setbacks = setbacks, .fixed = true});
            }
        }
        m_band_count = band + 1;

        m_overhang = values.get_float("overhang") * m_height;
        m_ledge    = cliff_ledge_depth;
        const float setback = std::max(0.0f, -m_overhang) + (static_cast<float>(setbacks) * m_ledge);
        const float allowed = std::max(0.0f, depth - cliff_min_top);
        if (setback > allowed) {
            const float scale = allowed / setback;
            m_overhang = (std::min(m_overhang, 0.0f) * scale) + std::max(m_overhang, 0.0f);
            m_ledge   *= scale;
        }
        m_talus = std::clamp(0.08f * m_height, 0.2f, 1.0f);
    }

    [[nodiscard]] auto rows      () const -> const std::vector<Cliff_row>& { return m_rows; }
    [[nodiscard]] auto band_count() const -> int { return m_band_count; }

    // Offset of the face from the plane z = depth / 2 at the row: the batter, the talus foot and the setbacks.
    [[nodiscard]] auto offset(const Cliff_row& row) const -> float
    {
        const float foot = std::max(0.0f, 1.0f - (row.y / (0.25f * m_height)));
        return (m_overhang * row.y / m_height) + (m_talus * foot * foot) - (static_cast<float>(row.setbacks) * m_ledge);
    }

    [[nodiscard]] auto top_offset() const -> float
    {
        return offset(m_rows.back());
    }

private:
    float                  m_height    {0.0f};
    float                  m_overhang  {0.0f};
    float                  m_ledge     {0.0f};
    float                  m_talus     {0.0f};
    int                    m_band_count{1};
    std::vector<Cliff_row> m_rows;
};

// The z of the walkable top's center: halfway between the back and the rim's nominal line.
[[nodiscard]] auto cliff_top_center_z(const Kit_parameter_values& values) -> float
{
    const Cliff_profile profile{values};
    const float depth = values.get_float("depth");
    return 0.5f * ((-0.5f * depth) + ((0.5f * depth) + profile.top_offset()));
}

void generate_cliff(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const float length    = values.get_float("length");
    const float height    = values.get_float("height");
    const float depth     = values.get_float("depth");
    const float roughness = values.get_float("roughness");
    const std::string_view strata = values.get_enum("strata");
    const Cliff_profile profile{values};
    const std::vector<Cliff_row>& rows = profile.rows();
    const int   columns   = cell_count(length, cliff_cell_x, cliff_max_columns);
    const float cell_x    = length / static_cast<float>(columns);
    const float back_z    = -0.5f * depth;
    // Relief: tens of centimeters to about a meter at human scale, more for a deeper cliff.
    const float relief    = roughness * std::clamp(0.45f * depth, 0.4f, 1.2f);

    Kit_random random{values.get_seed(), "cliff face"};
    // Bands step in and out (layered), blocks of three columns per band do (blocky), bulges swell (massive).
    std::vector<float> band_offset(static_cast<std::size_t>(profile.band_count()));
    for (float& offset : band_offset) {
        offset = 0.6f * random.next_range(-1.0f, 1.0f);
    }
    const int block_columns = (columns / 3) + 1;
    std::vector<float> block_offset(static_cast<std::size_t>(profile.band_count() * block_columns));
    for (float& offset : block_offset) {
        offset = 0.6f * random.next_range(-1.0f, 1.0f);
    }
    std::vector<Kit_rock_bulge> bulges(static_cast<std::size_t>(4 + (columns / 2) + static_cast<int>(height / 3.0f)));
    for (Kit_rock_bulge& bulge : bulges) {
        bulge = Kit_rock_bulge{
            .x      = random.next_range(-0.5f * length, 0.5f * length),
            .y      = random.next_range(0.0f, height),
            .radius = random.next_range(0.7f, 2.2f),
            .amount = random.next_range(-1.0f, 1.0f)
        };
    }
    // Vertical features per column: a crack is one column cut in, a buttress two columns standing out.
    std::vector<float> column_feature(static_cast<std::size_t>(columns + 1), 0.0f);
    for (int i = 2; i + 2 <= columns; ++i) {
        const float pick = random.next_unit();
        if (pick < 0.12f) {
            column_feature[static_cast<std::size_t>(i)] = 0.8f * -1.0f;
        } else if ((pick < 0.22f) && (i + 3 <= columns)) {
            column_feature[static_cast<std::size_t>(i)]     = 0.8f * 0.7f;
            column_feature[static_cast<std::size_t>(i + 1)] = 0.8f * 0.7f;
            ++i;
        }
    }
    std::vector<Kit_rock_face_row> face_rows;
    for (const Cliff_row& row : rows) {
        face_rows.push_back(Kit_rock_face_row{
            .y = row.y, .z = (0.5f * depth) + profile.offset(row), .jitter = row.fixed ? 0.0f : (0.2f * cliff_cell_y * roughness), .patch_row = row.band
        });
    }
    std::span<const float> patches;
    if (strata != "massive") {
        patches = (strata == "layered") ? band_offset : block_offset;
    }
    std::vector<glm::vec3> face;
    make_kit_rock_face(random, Kit_rock_face{
        .rows         = face_rows,
        .columns      = columns,
        .length       = length,
        .relief       = relief,
        .side_jitter  = 0.25f * cell_x * roughness,
        .noise        = roughness * cliff_noise,
        .bulges       = bulges,
        .bulge_weight = (strata == "massive") ? 1.5f : 0.5f,
        .patches      = patches,
        .patch_width  = (strata == "blocky") ? 3 : (columns + 1),
        .features     = column_feature,
        .rim          = cliff_rim_jitter,              // the rim of the walkable top wanders within it (R2.10)
        .least_z      = back_z + (0.5f * cliff_min_top)
    }, face);
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    builder.set_slot(cliff_rock_slot);
    add_kit_grid_solid(builder, Kit_frame{}, Kit_grid_solid{.points = face, .row_points = columns + 1, .side = Kit_grid_side::wall, .end = back_z, .top_slot = cliff_grass_slot});
    builder.write(mesh);
}

// Nominal height of the shore's sand at s, 0 at the back edge and 1 at the front edge: the berm, then an S curve that
// is steepest halfway down and flattens toward the front lip.
[[nodiscard]] auto shore_profile(const float s, const float berm, const float rise) -> float
{
    if (s <= berm) {
        return shore_lip + rise;
    }
    if (s >= 1.0f) {
        return shore_lip;
    }
    const float q = (s - berm) / (1.0f - berm);
    return shore_lip + (rise * (1.0f - (q * q * (3.0f - (2.0f * q)))));
}

// The steepest slope of the sand, in degrees: the S curve's middle and the undulation's steepest wave.
[[nodiscard]] auto shore_steepest_degrees(const Kit_parameter_values& values) -> float
{
    const float slope_run = (1.0f - values.get_float("berm")) * values.get_float("run");
    const float gradient  =
        (1.5f * values.get_float("rise") / slope_run) +
        (kit_two_pi * values.get_float("undulation") / shore_wave);
    return get_kit_slope_degrees(gradient, 1.0f);
}

void generate_shore(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const float length     = values.get_float("length");
    const float run        = values.get_float("run");
    const float rise       = values.get_float("rise");
    const float undulation = values.get_float("undulation");
    const float berm       = values.get_float("berm");
    const int   columns    = cell_count(length, shore_cell, shore_max_cells);
    const int   rows       = cell_count(run, shore_cell, shore_max_cells);

    // Two crossing waves of seeded heading and phase, faded to zero at the four edges, so tiles meet with equal ends.
    Kit_random random{values.get_seed(), "shore undulation"};
    std::array<glm::vec3, 2> waves{}; // direction x, direction z, phase
    std::array<float, 2>     wave_numbers{};
    for (std::size_t w = 0; w < waves.size(); ++w) {
        const float heading = random.next_range(0.0f, kit_pi);
        waves[w]        = glm::vec3{std::cos(heading), std::sin(heading), random.next_range(0.0f, 2.0f * kit_pi)};
        wave_numbers[w] = 2.0f * kit_pi / (shore_wave * (1.0f + random.next_range(0.0f, 1.0f)));
    }

    // Ring i is the column at x, point k its row along z: vertex first + index(i, k).
    std::vector<glm::vec3> grid(static_cast<std::size_t>((columns + 1) * (rows + 1)));
    const auto index = [rows](const int i, const int k) -> std::size_t {
        return static_cast<std::size_t>((i * (rows + 1)) + k);
    };
    for (int k = 0; k <= rows; ++k) {
        const float s = static_cast<float>(k) / static_cast<float>(rows);
        const float z = (-0.5f * run) + (run * s);
        for (int i = 0; i <= columns; ++i) {
            const float u      = static_cast<float>(i) / static_cast<float>(columns);
            const float x      = (-0.5f * length) + (length * u);
            const bool  edge   = (i == 0) || (i == columns) || (k == 0) || (k == rows);
            float       height = shore_profile(s, berm, rise);
            if (!edge) {
                const float window = std::sin(kit_pi * u) * std::sin(kit_pi * s);
                float wave = 0.0f;
                for (std::size_t w = 0; w < waves.size(); ++w) {
                    wave += 0.5f * std::sin((wave_numbers[w] * ((waves[w].x * x) + (waves[w].y * z))) + waves[w].z);
                }
                height = std::max(0.5f * shore_lip, height + (undulation * window * wave));
            }
            grid[index(i, k)] = glm::vec3{x, height, z};
        }
    }
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    add_kit_grid_solid(builder, Kit_frame{}, Kit_grid_solid{.points = grid, .row_points = rows + 1, .side = Kit_grid_side::ground, .end = 0.0f, .top_slot = builder.get_slot()});
    builder.write(mesh);
}

void generate_water(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const float width        = values.get_float("width");
    const float depth        = values.get_float("depth");
    const int   subdivisions = values.get_int("subdivisions");
    // Ring i is the column at x, point k its row along z.
    std::vector<glm::vec3> grid(static_cast<std::size_t>((subdivisions + 1) * (subdivisions + 1)));
    const auto index = [subdivisions](const int i, const int k) -> std::size_t {
        return static_cast<std::size_t>((i * (subdivisions + 1)) + k);
    };
    for (int k = 0; k <= subdivisions; ++k) {
        const float z = depth * ((static_cast<float>(k) / static_cast<float>(subdivisions)) - 0.5f);
        for (int i = 0; i <= subdivisions; ++i) {
            const float x = width * ((static_cast<float>(i) / static_cast<float>(subdivisions)) - 0.5f);
            grid[index(i, k)] = glm::vec3{x, 0.0f, z};
        }
    }
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    // A level face: as flat faces, as every other one.
    add_loft(builder, Kit_loft{
        .points      = grid,
        .point_count = subdivisions + 1,
        .wrap        = Kit_loft_wrap::open,
        .first_end   = Kit_loft_end::open,
        .last_end    = Kit_loft_end::open,
        .cell        = Kit_loft_cell::quad
    });
    builder.map_planar(0, Kit_texture_frame{});
    builder.write(mesh);
}

// The dune's profile at t along its rings, 0 at the rim and 1 at the crest: eased in at the foot and over the crest,
// straight between; its steepest rate is dune_profile_rate.
constexpr float dune_profile_rate = 1.25f;
constexpr float dune_crest_t      = 0.92f; // the last ring's t: a narrow flat crest
constexpr int   dune_rings        = 9;
constexpr float dune_outline      = 0.06f; // the most the seeded outline scales a ring's radius at an angle
constexpr float dune_horn         = 0.1f;  // the most the crest shifts along X, a share of the half width
constexpr float dune_least_length = 1.04f; // times the width: the stadium keeps straight sides
constexpr float dune_facets       = 0.974f; // the rings' triangles against their chords; the chords' own share follows the points

[[nodiscard]] auto dune_profile(const float t) -> float
{
    float q = 0.0f;
    if (t < 0.2f) {
        q = (t * t) / 0.4f;
    } else if (t < 0.8f) {
        q = t - 0.1f;
    } else {
        q = 0.7f + (t - 0.8f) - (((t - 0.8f) * (t - 0.8f)) / 0.4f);
    }
    return q / 0.8f;
}

// The steepest slope of the dune in degrees. Each ring is a stadium whose radius shrinks by the half width over t, the
// next one inside it at that distance less the outline and the crest's drift toward the lee and along X.
[[nodiscard]] auto dune_steepest_degrees(const Kit_parameter_values& values) -> float
{
    const float asymmetry = values.get_float("asymmetry");
    const float distance  = 0.5f * values.get_float("width") * ((1.0f - dune_outline) - std::sqrt((asymmetry * asymmetry) + (dune_horn * dune_horn)));
    // A ring's chord between points pi / (half - 1) apart reaches in to the cosine of half that angle.
    const int   half      = values.get_int("segments") / 2;
    const float chords    = std::cos(std::numbers::pi_v<float> / static_cast<float>(2 * std::max(half - 1, 1)));
    const float rate      = dune_profile_rate * values.get_float("height") / (dune_facets * chords * distance);
    return get_kit_slope_degrees(rate, 1.0f);
}

void generate_dune(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const float length    = values.get_float("length");
    const float width     = values.get_float("width");
    const float height    = values.get_float("height");
    const float asymmetry = values.get_float("asymmetry");
    const int   half      = values.get_int("segments") / 2; // points on each end's half circle
    const float straight  = 0.5f * (length - width);        // half the stadium's straight sides, at least 0.02 widths (check_combination)

    // The outline's lobes and the crest's drift along X are seeded.
    Kit_random random{values.get_seed(), "dune"};
    const float a2   = random.next_range(-1.0f, 1.0f);
    const float a3   = random.next_range(-1.0f, 1.0f);
    const float p2   = random.next_range(0.0f, 2.0f * kit_pi);
    const float p3   = random.next_range(0.0f, 2.0f * kit_pi);
    const float horn = dune_horn * 0.5f * width * random.next_range(-1.0f, 1.0f);
    const float norm = std::max(1.0e-3f, std::abs(a2) + std::abs(a3));
    std::vector<glm::vec3> points;
    points.reserve(static_cast<std::size_t>(dune_rings * 2 * half));
    for (int k = 0; k < dune_rings; ++k) {
        const float t      = dune_crest_t * static_cast<float>(k) / static_cast<float>(dune_rings - 1);
        const float y      = height * dune_profile(t);
        const float radius = 0.5f * width * (1.0f - t);
        const glm::vec2 center{horn * t, 0.5f * width * asymmetry * t};
        // The +X end's half circle from the front (+Z) to the back, then the -X end's from the back to the front.
        for (int side = 0; side < 2; ++side) {
            for (int j = 0; j < half; ++j) {
                const float angle  = (kit_pi * (static_cast<float>(side) - 0.5f)) + (kit_pi * static_cast<float>(j) / static_cast<float>(half - 1));
                // The outline fades out at the rim and the crest, so the cap strips pair points of equal z.
                const float fade   = std::sin(std::numbers::pi_v<float> * static_cast<float>(k) / static_cast<float>(dune_rings - 1));
                const float factor = 1.0f + (fade * dune_outline * ((a2 * std::sin((2.0f * angle) + p2)) + (a3 * std::sin((3.0f * angle) + p3))) / norm);
                const float end_x  = (side == 0) ? straight : -straight;
                points.emplace_back(center.x + end_x + (factor * radius * std::cos(angle)), y, center.y - (factor * radius * std::sin(angle)));
            }
        }
    }
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    // Each band as long as its longest cell: the windward side's, which a crest toward the lee lengthens.
    std::vector<float> ring_t;
    get_kit_longest_cell_t(points, 2 * half, ring_t);
    add_loft(builder, Kit_loft{
        .points        = points,
        .point_count   = 2 * half,
        .first_end     = Kit_loft_end::paired,
        .last_end      = Kit_loft_end::paired,
        .cell          = Kit_loft_cell::diagonal_a,
        .around_length = (2.0f * (length - width)) + (kit_pi * width), // the stadium's perimeter
        .ring_t        = ring_t,
        .seam_point    = get_kit_loft_texture_seam_point(points, 2 * half)
    });
    builder.write(mesh);
}

constexpr float ground_patch_bevel = 0.97f; // the top ring's share of the outline: a bevelled edge
constexpr float ground_patch_inner = 0.55f; // the dome ring's share

// The patch's outline at an angle: 1 plus harmonics 2, 3 and 5 of seeded amplitudes, scaled to the irregularity.
class Ground_patch_outline
{
public:
    Ground_patch_outline(Kit_random& random, const float irregularity)
        : m_irregularity{irregularity}
    {
        float sum = 0.0f;
        for (std::size_t k = 0; k < m_amplitudes.size(); ++k) {
            m_amplitudes[k] = random.next_range(0.3f, 1.0f) / static_cast<float>(k + 1);
            m_phases[k]     = random.next_range(0.0f, kit_two_pi);
            sum += m_amplitudes[k];
        }
        for (float& amplitude : m_amplitudes) {
            amplitude /= sum;
        }
    }

    [[nodiscard]] auto at(const float angle) const -> float
    {
        constexpr std::array<float, 3> harmonics{2.0f, 3.0f, 4.0f};
        float wave = 0.0f;
        for (std::size_t k = 0; k < harmonics.size(); ++k) {
            wave += m_amplitudes[k] * std::sin((harmonics[k] * angle) + m_phases[k]);
        }
        return 1.0f + (m_irregularity * wave);
    }

private:
    float                m_irregularity{0.0f};
    std::array<float, 3> m_amplitudes{};
    std::array<float, 3> m_phases{};
};

// The rings of the patch: the outline on the ground, the edge's and the dome's.
[[nodiscard]] auto make_ground_patch_rings(const Kit_parameter_values& values) -> std::vector<glm::vec3>
{
    const float radius    = 0.5f * values.get_float("size");
    const float thickness = values.get_float("thickness");
    const float dome      = values.get_float("dome") * values.get_float("size");
    const int   segments  = values.get_int("segments");
    Kit_random random{values.get_seed(), "ground patch"};
    const Ground_patch_outline outline{random, values.get_float("irregularity")};
    const std::array<glm::vec2, 3> rings{glm::vec2{0.0f, 1.0f}, glm::vec2{thickness, ground_patch_bevel}, glm::vec2{thickness + (0.7f * dome), ground_patch_inner}};
    std::vector<glm::vec3> points;
    points.reserve(rings.size() * static_cast<std::size_t>(segments));
    for (const glm::vec2& ring : rings) {
        for (int i = 0; i < segments; ++i) {
            const float angle = kit_two_pi * static_cast<float>(i) / static_cast<float>(segments);
            const float r     = radius * ring.y * outline.at(angle);
            points.emplace_back(r * std::cos(angle), ring.x, -r * std::sin(angle));
        }
    }
    return points;
}

[[nodiscard]] auto get_ground_patch_top(const Kit_parameter_values& values) -> glm::vec3
{
    return glm::vec3{0.0f, values.get_float("thickness") + (values.get_float("dome") * values.get_float("size")), 0.0f};
}

void generate_ground_patch(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const std::vector<glm::vec3> points   = make_ground_patch_rings(values);
    const int                    segments = values.get_int("segments");
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    add_loft(builder, Kit_loft{
        .points        = points,
        .point_count   = segments,
        .first_end     = Kit_loft_end::fan,
        .last_end      = Kit_loft_end::fan,
        .first_point   = glm::vec3{0.0f},
        .last_point    = get_ground_patch_top(values),
        .cell          = Kit_loft_cell::diagonal_a,
        .around_length = kit_two_pi * (0.5f * values.get_float("size")),
        .seam_point    = get_kit_loft_texture_seam_point(points, segments)
    });
    builder.write(mesh);
}

// The steepest top triangle of the patch in degrees; the bevelled edge, no higher than the thickness, is a step.
[[nodiscard]] auto ground_patch_steepest_degrees(const Kit_parameter_values& values) -> float
{
    const int                    segments = values.get_int("segments");
    const std::vector<glm::vec3> points   = make_ground_patch_rings(values);
    return get_kit_loft_steepest_degrees(std::span<const glm::vec3>{points}.subspan(static_cast<std::size_t>(segments)), segments, get_ground_patch_top(values));
}

} // anonymous namespace

void add_nature_terrain_shapes(std::vector<Kit_shape_definition>& shapes)
{
    {
        Kit_parameter overhang = derive_float(make_ratio_parameter("overhang", "How far the face leans out at the top, a share of the height; negative leans back (a batter)", -0.1f), -0.2f, 0.05f, 0.05f);
        overhang.float_min = -0.25f;
        overhang.float_max = 0.25f;

        Kit_shape_definition shape;
        shape.id              = "nature.cliff";
        shape.kit             = "nature";
        shape.display_name    = "Cliff";
        shape.description     =
            "Cliff segment along X: a rock face toward +Z, battered and with a talus foot, of massive, layered or blocky "
            "strata stepping in and out, with cracks, buttresses and up to three ledges; flat ends, back and base, and a "
            "flat walkable grass top whose rim wanders; segments of equal values join end to end in a run.";
        shape.tags            = {"walkable", "obstacle", "ground", "tiles", "size:4x2x3"};
        shape.parameters      = {
            derive_float(make_length_parameter("length", "Size along X", 4.0f, Kit_default_scale::modules, 1.0f, 64.0f), 2.0f, 16.0f, 0.5f),
            from_seed_by_default(derive_float(make_length_parameter("height", "Height of the flat top", 1.0f, Kit_default_scale::wall_heights, 0.5f, 48.0f), 1.0f, 4.0f, 0.1f)),
            derive_float(make_length_parameter("depth", "Size along Z from the back to the face's plane", 2.0f, Kit_default_scale::modules, 1.5f, 32.0f), 1.5f, 3.0f, 0.25f),
            derive_enum(make_enum_parameter("strata", "Face structure", {"massive", "layered", "blocky"}, 0)),
            from_seed_by_default(overhang),
            derive_float(make_ratio_parameter("roughness", "Amount of random jitter of the face", 0.5f), 0.3f, 0.8f, 0.05f),
            derive_int(make_count_parameter("ledges", "Shelves where the face above steps back", 1, 0, 3), 0, 3),
            make_seed_parameter()
        };
        shape.material_slots  = {"cliff", "grass"};
        shape.normal_style    = Kit_normal_style::smooth; // when the shading parameter is smooth
        shape.default_shading = Kit_shading::faceted;
        shape.triangle_budget = 500;
        shape.collision       = Kit_collision::triangle_mesh;
        shape.randomness      = Kit_randomness::seeded;
        shape.generator       = generate_cliff;
        shape.get_seam_sides  = [](const Kit_parameter_values&) { return std::vector<Kit_side>{Kit_side::z_neg}; };
        shape.check_walkability = [](const Kit_parameter_values& values, const Kit_agent& agent) -> std::string {
            const Cliff_profile profile{values};
            const float top  = values.get_float("depth") + profile.top_offset() - cliff_rim_jitter;
            const float need = (2.0f * agent.radius) + kit_opening_margin;
            if (top < need) {
                return fmt::format("{}: top {} m deep is narrower than the agent's {} m", values.get_shape()->id, print_short_length(top, need), print_check_length(need));
            }
            return {};
        };
        shape.get_connectors  = [](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            const float half_length = 0.5f * values.get_float("length");
            add_side_connector(out_connectors, "start", glm::vec3{-half_length, 0.0f, 0.0f}, glm::vec3{-1.0f, 0.0f, 0.0f});
            add_side_connector(out_connectors, "end",   glm::vec3{ half_length, 0.0f, 0.0f}, glm::vec3{ 1.0f, 0.0f, 0.0f});
            // "top" at the center of the walkable top, which a backward lean moves toward the back.
            out_connectors.push_back(Kit_connector{.name = "base", .position = glm::vec3{0.0f}, .outward = glm::vec3{0.0f, -1.0f, 0.0f}, .up = glm::vec3{0.0f, 0.0f, 1.0f}});
            out_connectors.push_back(Kit_connector{.name = "top", .position = glm::vec3{0.0f, values.get_float("height"), cliff_top_center_z(values)}, .outward = glm::vec3{0.0f, 1.0f, 0.0f}, .up = glm::vec3{0.0f, 0.0f, 1.0f}});
        };
        add_face_handles(shape, "length", Kit_axis::x);
        add_top_face_handle(shape, "height");
        add_proportional_handles(shape, "depth", {Kit_side::z_neg});
        shapes.push_back(std::move(shape));
    }
    {
        Kit_parameter undulation = derive_float(make_length_parameter("undulation", "Height of the seeded waves of the sand", 0.08f, Kit_default_scale::meters, 0.0f, 1.0f), 0.0f, 0.15f, 0.01f);
        Kit_parameter berm       = derive_float(make_ratio_parameter("berm", "Flat part at the back, a share of the run", 0.25f), 0.0f, 0.4f, 0.05f);
        berm.float_max = 0.8f;

        Kit_shape_definition shape;
        shape.id              = "nature.shore";
        shape.kit             = "nature";
        shape.display_name    = "Shore";
        shape.description     =
            "Beach tile along X: sand from a flat berm at its back edge sloping down toward +Z to a low front lip, with a "
            "seeded undulation that fades out at the edges, so tiles join end to end; a water piece placed below the berm "
            "meets the sand along the shoreline.";
        shape.tags            = {"walkable", "ground", "beach", "tiles", "size:4x6x1"};
        shape.parameters      = {
            derive_float(make_length_parameter("length", "Size along X", 4.0f, Kit_default_scale::modules, 1.0f, 64.0f), 2.0f, 8.0f, 1.0f),
            derive_float(make_length_parameter("run",    "Size along Z from the berm's back edge to the front lip", 6.0f, Kit_default_scale::modules, 2.0f, 64.0f), 5.0f, 10.0f, 1.0f),
            make_length_parameter("rise", "Height of the berm above the front lip", 1.0f, Kit_default_scale::meters, 0.1f, 4.0f),
            from_seed_by_default(undulation),
            berm,
            make_seed_parameter()
        };
        shape.material_slots  = {"sand"};
        shape.normal_style    = Kit_normal_style::smooth;
        shape.default_shading = Kit_shading::smooth;
        shape.triangle_budget = 260;
        shape.collision       = Kit_collision::triangle_mesh;
        shape.randomness      = Kit_randomness::seeded;
        shape.generator       = generate_shore;
        shape.get_seam_sides  = [](const Kit_parameter_values&) { return std::vector<Kit_side>{Kit_side::y_neg}; };
        shape.check_walkability = [](const Kit_parameter_values& values, const Kit_agent& agent) -> std::string {
            const float steepest = shore_steepest_degrees(values);
            if (steepest > agent.max_slope_degrees) {
                return fmt::format("{}: slope {} degrees is steeper than the agent's {} degrees", values.get_shape()->id, print_steep_angle(steepest, agent.max_slope_degrees), print_check_angle(agent.max_slope_degrees));
            }
            return {};
        };
        shape.get_connectors  = [](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            const float half_length = 0.5f * values.get_float("length");
            const float half_run    = 0.5f * values.get_float("run");
            add_side_connector(out_connectors, "start", glm::vec3{-half_length, 0.0f, 0.0f}, glm::vec3{-1.0f, 0.0f, 0.0f});
            add_side_connector(out_connectors, "end",   glm::vec3{ half_length, 0.0f, 0.0f}, glm::vec3{ 1.0f, 0.0f, 0.0f});
            add_side_connector(out_connectors, "top",   glm::vec3{0.0f, shore_lip + values.get_float("rise"), -half_run}, glm::vec3{0.0f, 0.0f, -1.0f});
            out_connectors.push_back(Kit_connector{.name = "base", .position = glm::vec3{0.0f}, .outward = glm::vec3{0.0f, -1.0f, 0.0f}, .up = glm::vec3{0.0f, 0.0f, 1.0f}});
        };
        add_face_handles(shape, "length", Kit_axis::x);
        add_face_handles(shape, "run", Kit_axis::z, {}, Kit_handle_place{0.5f, 0.05f, 0.5f}); // on the low end's edge
        add_proportional_handles(shape, "rise", {Kit_side::y_pos}, {}, Kit_handle_place{0.5f, 0.5f, 0.06f});
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "nature.water";
        shape.kit             = "nature";
        shape.display_name    = "Water";
        shape.description     =
            "Flat rectangular water surface at y = 0, facing up: a stated surface (open mesh) with no physics body, left "
            "out of the navigation input; other pieces pass through it, and patches tile by their edge connectors.";
        shape.tags            = {"water", "surface", "beach", "tiles", "size:8x8"};
        shape.parameters      = {
            derive_float(make_length_parameter("width", "Size along X", 8.0f, Kit_default_scale::modules, 1.0f, 64.0f), 4.0f, 16.0f, 1.0f),
            derive_float(make_length_parameter("depth", "Size along Z", 8.0f, Kit_default_scale::modules, 1.0f, 64.0f), 4.0f, 16.0f, 1.0f),
            make_count_parameter("subdivisions", "Quads along each side", 1, 1, 31),
            make_seed_parameter()
        };
        shape.material_slots  = {"water"};
        shape.default_shading = Kit_shading::faceted;
        shape.triangle_budget = 2;
        shape.collision       = Kit_collision::none;
        shape.mesh_kind       = Kit_mesh_kind::surface;
        shape.generator       = generate_water;
        shape.mirror_planes   = std::vector<Kit_mirror_plane>{Kit_mirror_plane::x, Kit_mirror_plane::z};
        shape.get_connectors  = [](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            const float half_width = 0.5f * values.get_float("width");
            const float half_depth = 0.5f * values.get_float("depth");
            add_side_connector(out_connectors, "left",  glm::vec3{-half_width, 0.0f, 0.0f}, glm::vec3{-1.0f, 0.0f, 0.0f});
            add_side_connector(out_connectors, "right", glm::vec3{ half_width, 0.0f, 0.0f}, glm::vec3{ 1.0f, 0.0f, 0.0f});
            add_side_connector(out_connectors, "front", glm::vec3{0.0f, 0.0f,  half_depth}, glm::vec3{0.0f, 0.0f,  1.0f});
            add_side_connector(out_connectors, "back",  glm::vec3{0.0f, 0.0f, -half_depth}, glm::vec3{0.0f, 0.0f, -1.0f});
        };
        add_face_handles(shape, "width", Kit_axis::x);
        add_face_handles(shape, "depth", Kit_axis::z);
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "nature.dune";
        shape.kit             = "nature";
        shape.display_name    = "Dune";
        shape.description     =
            "Elongated sand mound along X, at least 1.04 times as long as wide: a long gentle windward slope toward -Z, a "
            "narrow crest shifted toward +Z by the asymmetry and a steeper lee below it, eased into the ground at its foot; "
            "its outline and the crest's drift along X are seeded. Its sides are walkable.";
        shape.tags            = {"walkable", "ground", "beach", "size:8x5x1"};
        // In meters: the lee's slope bounds the height by the width, so derived dunes stay walkable at any level lengths.
        shape.parameters      = {
            from_seed_by_default(derive_float(make_length_parameter("length", "Size along X", 10.0f, Kit_default_scale::meters, 2.0f, 64.0f), 9.0f, 15.0f, 0.5f)),
            from_seed_by_default(derive_float(make_length_parameter("width",  "Size along Z", 5.5f, Kit_default_scale::meters, 2.0f, 32.0f), 4.5f, 7.0f, 0.25f)),
            from_seed_by_default(derive_float(make_length_parameter("height", "Height of the crest", 0.9f, Kit_default_scale::meters, 0.05f, 8.0f), 0.5f, 0.85f, 0.05f)),
            derive_float(make_ratio_parameter("asymmetry", "How far the crest lies toward the lee (+Z) side, a share of the half width", 0.3f), 0.0f, 0.4f, 0.05f),
            make_seed_parameter(),
            make_count_parameter("segments", "Points around the mound; an odd count uses one less", 16, 8, 48)
        };
        shape.parameters[3].float_max = 0.8f;
        shape.material_slots  = {"sand"};
        shape.normal_style    = Kit_normal_style::smooth_with_hard_edges;
        shape.hard_edge_angle_degrees = 30.0f; // the brink of the lee stays sharp
        shape.default_shading = Kit_shading::smooth;
        shape.triangle_budget = 290;
        shape.randomness      = Kit_randomness::seeded;
        shape.detail_counts   = {{"segments"}};
        shape.generator       = generate_dune;
        shape.check_combination = [](const Kit_parameter_values& values) -> std::string {
            if (values.get_float("length") < dune_least_length * values.get_float("width")) {
                return fmt::format("{}: length {} m is less than {} times the width {} m", values.get_shape()->id, print_short_length(values.get_float("length"), dune_least_length * values.get_float("width")), dune_least_length, print_check_length(values.get_float("width")));
            }
            return {};
        };
        shape.check_walkability = [](const Kit_parameter_values& values, const Kit_agent& agent) -> std::string {
            const float steepest = dune_steepest_degrees(values);
            if (steepest > agent.max_slope_degrees) {
                return fmt::format("{}: slope {} degrees is steeper than the agent's {} degrees", values.get_shape()->id, print_steep_angle(steepest, agent.max_slope_degrees), print_check_angle(agent.max_slope_degrees));
            }
            return {};
        };
        add_line_handles(shape, "length", Kit_axis::x, Kit_handle_span::centered, Kit_handle_place{0.5f, 0.05f, 0.5f});
        add_line_handles(shape, "width", Kit_axis::z, Kit_handle_span::centered, Kit_handle_place{0.5f, 0.05f, 0.5f});
        add_from_base_handle(shape, "height", Kit_side::y_pos, Kit_handle_place{0.5f, 0.5f, 0.5f});
        shapes.push_back(std::move(shape));
    }
    {
        Kit_parameter dome = derive_float(make_ratio_parameter("dome", "How far the middle rises, a share of the size", 0.03f), 0.0f, 0.1f, 0.01f);
        dome.float_max = 0.1f;
        Kit_parameter irregularity = from_seed_by_default(derive_float(make_ratio_parameter("irregularity", "How far the outline wanders from a circle", 0.3f), 0.1f, 0.5f, 0.01f));
        irregularity.float_max = 0.6f;

        Kit_shape_definition shape;
        shape.id              = "nature.ground_patch";
        shape.kit             = "nature";
        shape.display_name    = "Ground patch";
        shape.description     =
            "Thin irregular patch of earth, sand or grass lying on other ground: a seeded lobed outline, a bevelled edge "
            "no higher than the agent's climb and a low dome; walkable, a convex hull body.";
        shape.tags            = {"walkable", "ground", "decoration", "size:3x3"};
        shape.parameters      = {
            from_seed_by_default(derive_float(make_length_parameter("size", "Diameter", 3.0f, Kit_default_scale::modules, 0.2f, 32.0f), 1.0f, 6.0f, 0.25f)),
            make_length_parameter("thickness", "Height of the edge", 0.05f, Kit_default_scale::meters, 0.01f, 0.4f),
            irregularity,
            dome,
            make_seed_parameter(),
            make_count_parameter("segments", "Points of the outline", 24, 8, 48)
        };
        shape.material_slots  = {"earth"};
        shape.normal_style    = Kit_normal_style::smooth;
        shape.default_shading = Kit_shading::smooth;
        shape.triangle_budget = 150;
        shape.randomness      = Kit_randomness::seeded;
        shape.detail_counts   = {{"segments"}};
        shape.generator       = generate_ground_patch;
        shape.check_walkability = [](const Kit_parameter_values& values, const Kit_agent& agent) -> std::string {
            // The outline varies between neighbouring points, so the slope is measured on the patch's own triangles.
            const float slope = ground_patch_steepest_degrees(values);
            if (values.get_float("thickness") > agent.max_climb) {
                return fmt::format("{}: edge {} m is higher than the agent's climb {} m", values.get_shape()->id, print_long_length(values.get_float("thickness"), agent.max_climb), print_check_length(agent.max_climb));
            }
            if (slope > agent.max_slope_degrees) {
                return fmt::format("{}: slope {} degrees is steeper than the agent's {} degrees", values.get_shape()->id, print_steep_angle(slope, agent.max_slope_degrees), print_check_angle(agent.max_slope_degrees));
            }
            return {};
        };
        add_line_handles(shape, "size", Kit_axis::x, Kit_handle_span::centered, Kit_handle_place{0.5f, 0.0f, from_origin("size", -0.1f)});
        shapes.push_back(std::move(shape));
    }
}

} // namespace editor
