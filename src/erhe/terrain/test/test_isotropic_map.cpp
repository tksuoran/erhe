#include "erhe_terrain/area_transport.hpp"
#include "erhe_terrain/height_grid.hpp"
#include "erhe_terrain/isotropic_map.hpp"
#include "erhe_terrain/terrain_curvature.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_density.hpp"
#include "erhe_terrain/terrain_fill.hpp"
#include "erhe_terrain/terrain_log.hpp"
#include "erhe_terrain/terrain_texture_map.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <ctime>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <numbers>
#include <utility>
#include <vector>

namespace {

using erhe::terrain::Height_grid;
using erhe::terrain::Isotropic_map_parameters;
using erhe::terrain::Isotropic_map_result;
using erhe::terrain::Texture_map_quality;

using Height_function = std::function<double(double x, double z)>;


[[nodiscard]] auto make_grid(const int cells_x, const int cells_z, const double spacing, const Height_function& height) -> Height_grid
{
    Height_grid grid{};
    grid.cells_x = cells_x;
    grid.cells_z = cells_z;
    grid.spacing = spacing;
    for (int b = 0; b <= cells_z; ++b) {
        for (int a = 0; a <= cells_x; ++a) {
            grid.heights.push_back(height(static_cast<double>(a) * spacing, static_cast<double>(b) * spacing));
        }
    }
    grid.drawn.assign(static_cast<std::size_t>(cells_x) * static_cast<std::size_t>(cells_z), 1);
    return grid;
}

[[nodiscard]] auto hash_noise(const int a, const int b) -> double
{
    std::uint32_t h = (static_cast<std::uint32_t>(a) * 0x8da6b343u) ^ (static_cast<std::uint32_t>(b) * 0xd8163841u) ^ 0x9e3779b9u;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    h *= 0x297a2d39u;
    h ^= h >> 15;
    return static_cast<double>(h) / 4294967295.0;
}


// The two stretches of each drawn triangle of a map against its true shape, with the triangle's plan centre.
class Triangle_stretch
{
public:
    double     s1{0.0};
    double     s2{0.0}; // negative when the triangle folds
    glm::dvec2 centre{0.0, 0.0};
};

[[nodiscard]] auto get_stretches(const Height_grid& grid, const std::vector<glm::dvec2>& displacements) -> std::vector<Triangle_stretch>
{
    std::vector<Triangle_stretch> out;
    const int    width = grid.cells_x + 1;
    const double s     = grid.spacing;
    for (int j = 0; j < grid.cells_z; ++j) {
        for (int i = 0; i < grid.cells_x; ++i) {
            if (grid.drawn[(static_cast<std::size_t>(j) * static_cast<std::size_t>(grid.cells_x)) + static_cast<std::size_t>(i)] == 0) {
                continue;
            }
            const int corners[2][3][2] = {{{i, j}, {i + 1, j + 1}, {i, j + 1}}, {{i, j}, {i + 1, j}, {i + 1, j + 1}}};
            for (const int (&triangle)[3][2] : corners) {
                glm::dvec3 p[3];
                glm::dvec2 uv[3];
                for (int k = 0; k < 3; ++k) {
                    const std::size_t n = (static_cast<std::size_t>(triangle[k][1]) * static_cast<std::size_t>(width)) + static_cast<std::size_t>(triangle[k][0]);
                    p[k]  = glm::dvec3{triangle[k][0] * s, grid.heights[n], triangle[k][1] * s};
                    uv[k] = (glm::dvec2{static_cast<double>(triangle[k][0]), static_cast<double>(triangle[k][1])} + displacements[n]) * s;
                }
                // Rest frame: e1 along x', e2 in the plane.
                const glm::dvec3 e1 = p[1] - p[0];
                const glm::dvec3 e2 = p[2] - p[0];
                const double     l1 = glm::length(e1);
                const double     ra = glm::dot(e1, e2) / l1;
                const double     rb = glm::length(glm::cross(e1, e2)) / l1;
                const glm::dvec2 t1 = uv[1] - uv[0];
                const glm::dvec2 t2 = uv[2] - uv[0];
                // J = T R^-1 with R = [[l1, ra], [0, rb]].
                const double j00 = t1.x / l1;
                const double j10 = t1.y / l1;
                const double j01 = (t2.x - (ra * j00)) / rb;
                const double j11 = (t2.y - (ra * j10)) / rb;
                const double q   = 0.5 * std::sqrt(((j00 + j11) * (j00 + j11)) + ((j10 - j01) * (j10 - j01)));
                const double r   = 0.5 * std::sqrt(((j00 - j11) * (j00 - j11)) + ((j10 + j01) * (j10 + j01)));
                const glm::dvec2 centre = glm::dvec2{(p[0].x + p[1].x + p[2].x) / 3.0, (p[0].z + p[1].z + p[2].z) / 3.0};
                out.push_back(Triangle_stretch{.s1 = q + r, .s2 = q - r, .centre = centre});
            }
        }
    }
    return out;
}

void log_result(const char* name, const Isotropic_map_result& result, const double seconds)
{
    std::string per_level;
    for (const erhe::terrain::Isotropic_level_report& level : result.levels) {
        per_level += fmt::format(" {}x{}:{}/{}{}({:.2e}->{:.2e})", level.cells_x, level.cells_z, level.iterations, level.linear_iterations,
            level.converged ? "" : "!", level.start_energy, level.end_energy);
        if (level.repair_scale < 1.0) {
            per_level += fmt::format("[repair {}]", level.repair_scale);
        }
    }
    const Texture_map_quality& p = result.planar_quality;
    const Texture_map_quality& q = result.quality;
    erhe::terrain::log_terrain->info(
        "{}: {:.3f} s; planar area {:.3f}/{:.3f} aniso {:.3f}/{:.3f} flat {:.3f}/{:.3f}; map area {:.3f}/{:.3f} aniso {:.3f}/{:.3f} flat {:.3f}/{:.3f} folds {}; pin {:.2e} rad residual {:.3f}; levels{}",
        name, seconds, p.max_abs_log_area, p.rms_log_area, p.max_log_anisotropy, p.rms_log_anisotropy, p.flat_max_log_anisotropy, p.flat_rms_log_anisotropy,
        q.max_abs_log_area, q.rms_log_area, q.max_log_anisotropy, q.rms_log_anisotropy, q.flat_max_log_anisotropy, q.flat_rms_log_anisotropy,
        q.folded_triangle_count, result.pinning_rotation, result.pinning_residual, per_level
    );
}

auto run(const char* name, const Height_grid& grid) -> Isotropic_map_result
{
    const std::clock_t   start   = std::clock();
    Isotropic_map_result result  = erhe::terrain::solve_isotropic_map(grid, Isotropic_map_parameters{});
    const double         seconds = static_cast<double>(std::clock() - start) / CLOCKS_PER_SEC;
    log_result(name, result, seconds);
    return result;
}

// Largest |log| of either stretch over the triangles where `keep` holds (all with an empty function).
[[nodiscard]] auto get_largest_stretch(const std::vector<Triangle_stretch>& stretches, const std::function<bool(glm::dvec2)>& keep = {}) -> double
{
    double largest = 0.0;
    for (const Triangle_stretch& t : stretches) {
        if (keep && !keep(t.centre)) {
            continue;
        }
        largest = std::max({largest, std::abs(std::log(t.s1)), (t.s2 > 0.0) ? std::abs(std::log(t.s2)) : std::numeric_limits<double>::infinity()});
    }
    return largest;
}

// Largest log(s1 / s2) over the triangles where `keep` holds.
[[nodiscard]] auto get_largest_anisotropy(const std::vector<Triangle_stretch>& stretches, const std::function<bool(glm::dvec2)>& keep) -> double
{
    double largest = 0.0;
    for (const Triangle_stretch& t : stretches) {
        if (keep(t.centre)) {
            largest = std::max(largest, (t.s2 > 0.0) ? std::log(t.s1 / t.s2) : std::numeric_limits<double>::infinity());
        }
    }
    return largest;
}

[[nodiscard]] auto solve(const Height_grid& grid, const Isotropic_map_parameters& parameters = Isotropic_map_parameters{}) -> Isotropic_map_result
{
    return erhe::terrain::solve_isotropic_map(grid, parameters);
}

// No fold, finite figures, each level converged, stalled or at its limit.
void expect_valid(const char* name, const Isotropic_map_result& result, const Isotropic_map_parameters& parameters = Isotropic_map_parameters{})
{
    EXPECT_FALSE(result.cancelled) << name;
    EXPECT_EQ(result.quality.folded_triangle_count, 0) << name;
    EXPECT_TRUE(std::isfinite(result.quality.max_abs_log_area) && std::isfinite(result.quality.max_log_anisotropy)) << name;
    for (const erhe::terrain::Isotropic_level_report& level : result.levels) {
        EXPECT_TRUE(level.converged || level.stalled || (level.iterations == parameters.max_iterations_per_level)) << name;
        EXPECT_TRUE(std::isfinite(level.end_energy) && (level.end_energy <= level.start_energy)) << name;
    }
    for (const glm::dvec2 d : result.displacements) {
        ASSERT_TRUE(std::isfinite(d.x) && std::isfinite(d.y)) << name;
    }
}

[[nodiscard]] auto distance_to_line(const glm::dvec2 p, const glm::dvec2 normal, const double offset) -> double
{
    return std::abs(glm::dot(p, normal) - offset);
}

// A plane through the grid with the given tilt (degrees) and fall line direction (radians).
[[nodiscard]] auto make_plane(const double degrees, const double direction) -> Height_function
{
    const double slope = std::tan(degrees * std::numbers::pi / 180.0);
    return [slope, direction](const double x, const double z) {
        return slope * ((x * std::cos(direction)) + (z * std::sin(direction)));
    };
}

const glm::dvec2 crease_normal{0.8, 0.6}; // not aligned with the grid

TEST(Terrain_curvature, plane_has_none)
{
    for (const double degrees : {0.0, 30.0, 80.0}) {
        const Height_grid grid = make_grid(24, 20, 1.0, make_plane(degrees, 0.4));
        erhe::terrain::Curvature_field field{};
        erhe::terrain::compute_curvature(grid, erhe::terrain::Curvature_parameters{}, field);
        int defined = 0;
        for (std::size_t n = 0; n < field.defined.size(); ++n) {
            defined += field.defined[n];
            EXPECT_NEAR(field.angle_defect[n], 0.0, 1e-12) << degrees;
            EXPECT_NEAR(field.curvature[n], 0.0, 1e-12) << degrees;
            EXPECT_NEAR(field.flatness[n], 1.0, 1e-9) << degrees;
        }
        EXPECT_EQ(defined, 23 * 19);
    }
}

TEST(Terrain_curvature, dome_is_positive_with_the_analytic_integral)
{
    // A sphere of radius 60 m: Gaussian curvature 1 / 60^2 everywhere.
    const double radius = 60.0;
    const Height_grid grid = make_grid(48, 48, 1.0, [radius](const double x, const double z) {
        return std::sqrt((radius * radius) - ((x - 24.0) * (x - 24.0)) - ((z - 24.0) * (z - 24.0)));
    });
    erhe::terrain::Curvature_field field{};
    erhe::terrain::compute_curvature(grid, erhe::terrain::Curvature_parameters{}, field);
    double defect_sum = 0.0;
    double area_sum   = 0.0;
    for (std::size_t n = 0; n < field.defined.size(); ++n) {
        if (field.defined[n] != 0) {
            EXPECT_GT(field.angle_defect[n], 0.0);
            defect_sum += field.angle_defect[n];
            area_sum   += field.area[n];
        }
        EXPECT_GT(field.curvature[n], 0.0);
    }
    EXPECT_NEAR(defect_sum, area_sum / (radius * radius), 0.01 * area_sum / (radius * radius));
    EXPECT_NEAR(field.curvature[(24 * 49) + 24], 1.0 / (radius * radius), 0.02 / (radius * radius));
    EXPECT_NEAR(field.curvature[0], 1.0 / (radius * radius), 0.05 / (radius * radius)); // a corner takes its neighbours'
}

TEST(Terrain_curvature, saddle_is_negative)
{
    const double c = 0.01;
    const Height_grid grid = make_grid(40, 40, 1.0, [c](const double x, const double z) { return c * (((x - 20.0) * (x - 20.0)) - ((z - 20.0) * (z - 20.0))); });
    erhe::terrain::Curvature_field field{};
    erhe::terrain::compute_curvature(grid, erhe::terrain::Curvature_parameters{}, field);
    for (std::size_t n = 0; n < field.defined.size(); ++n) {
        EXPECT_LT(field.curvature[n], 0.0);
    }
    // K = -4 c^2 / (1 + 4 c^2 r^2)^2 at the centre.
    EXPECT_NEAR(field.curvature[(20 * 41) + 20], -4.0 * c * c, 0.05 * 4.0 * c * c);
}

TEST(Terrain_curvature, straight_crease_has_none_after_smoothing)
{
    for (const double sign : {-1.0, 1.0}) {
        const Height_grid grid = make_grid(48, 48, 1.0, [sign](const double x, const double z) { return sign * 0.7 * distance_to_line(glm::dvec2{x, z}, crease_normal, 30.0); });
        // Away from the border, where the smoothing sees the crease on both sides.
        erhe::terrain::Curvature_field field{};
        erhe::terrain::compute_curvature(grid, erhe::terrain::Curvature_parameters{}, field);
        double largest_raw      = 0.0;
        double largest_smoothed = 0.0;
        for (int b = 8; b <= 40; ++b) {
            for (int a = 8; a <= 40; ++a) {
                const std::size_t n = static_cast<std::size_t>((b * 49) + a);
                if ((field.defined[n] != 0) && (distance_to_line(glm::dvec2{a, b}, crease_normal, 30.0) < 1.0)) {
                    largest_raw      = std::max(largest_raw, std::abs(field.angle_defect[n] / field.area[n]));
                    largest_smoothed = std::max(largest_smoothed, std::abs(field.curvature[n]));
                }
            }
        }
        // The grid's zig-zag of the crease bends single samples; their sum over a few samples is zero.
        EXPECT_GT(largest_raw, 1e-2) << sign;
        // Under 1 / turning_radius^2: the flatness on the crease stays over one half.
        EXPECT_LT(largest_smoothed, 1.0 / (16.0 * 16.0)) << sign;
    }
}

TEST(Isotropic_map, flat_gives_zero_displacement)
{
    const Isotropic_map_result result = solve(make_grid(40, 24, 2.0, [](double, double) { return 5.0; }));
    expect_valid("flat", result);
    EXPECT_TRUE(result.converged);
    EXPECT_EQ(result.pinning_rotation, 0.0);
    EXPECT_EQ(result.pinning_residual, 0.0);
    for (const glm::dvec2 d : result.displacements) {
        ASSERT_EQ(d.x, 0.0);
        ASSERT_EQ(d.y, 0.0);
    }
}

TEST(Isotropic_map, planes_unfold_without_stretch)
{
    for (const double degrees : {10.0, 45.0, 80.0}) {
        for (const double direction : {0.0, 0.5, 2.0}) {
            const Height_grid          grid   = make_grid(40, 40, 1.0, make_plane(degrees, direction));
            const Isotropic_map_result result = solve(grid);
            expect_valid("plane", result);
            EXPECT_TRUE(result.converged);
            const std::vector<Triangle_stretch> stretches = get_stretches(grid, result.displacements);
            EXPECT_LT(get_largest_stretch(stretches), 1e-4) << degrees << " " << direction;
            // The domain grows along the fall line: the texture distance of two corners is their distance on the surface.
            const glm::dvec3 corner_far{40.0, grid.heights.back() - grid.heights.front(), 40.0};
            const glm::dvec2 texture_far = glm::dvec2{40.0, 40.0} + result.displacements.back() - result.displacements.front();
            EXPECT_NEAR(glm::length(texture_far), glm::length(corner_far), 1e-4 * glm::length(corner_far)) << degrees << " " << direction;
            EXPECT_NEAR(result.quality.max_abs_log_area, 0.0, 1e-4);
            EXPECT_NEAR(result.planar_quality.max_log_anisotropy, -std::log(std::cos(degrees * std::numbers::pi / 180.0)), 1e-9);
        }
    }
}

TEST(Isotropic_map, straight_creases_unfold_without_stretch)
{
    // Along grid lines: the drawn surface is two or three planes exactly.
    for (const Height_function& height : {
        Height_function{[](double, double z) { return 0.7 * std::abs(z - 20.0); }},
        Height_function{[](double x, double) { return 20.0 * std::clamp((x - 20.0) / 2.0, 0.0, 1.0); }}
    }) {
        const Height_grid          grid   = make_grid(40, 40, 1.0, height);
        const Isotropic_map_result result = solve(grid);
        expect_valid("aligned", result);
        EXPECT_LT(get_largest_stretch(get_stretches(grid, result.displacements)), 1e-4);
    }
    class Crease
    {
    public:
        const char*     name;
        Height_function height;
        double          near_distance; // the triangles within this of a crease line take the stretch of the grid's zig-zag
        double          away_bound;
        double          rms_bound;
    };
    const std::vector<Crease> creases{
        {"ridge",  [](double x, double z) { return -0.7 * distance_to_line(glm::dvec2{x, z}, crease_normal, 30.0); }, 2.0, 0.03, 0.025},
        {"valley", [](double x, double z) { return  0.7 * distance_to_line(glm::dvec2{x, z}, crease_normal, 30.0); }, 2.0, 0.03, 0.025},
        {"cliff",  [](double x, double z) { return 20.0 * std::clamp((glm::dot(glm::dvec2{x, z}, crease_normal) - 30.0) / 2.0, 0.0, 1.0); }, 6.0, 0.1, 0.08}
    };
    for (const Crease& crease : creases) {
        const Height_grid          grid      = make_grid(48, 48, 1.0, crease.height);
        const Isotropic_map_result result    = solve(grid);
        expect_valid(crease.name, result);
        const std::vector<Triangle_stretch> stretches = get_stretches(grid, result.displacements);
        const double near_distance = crease.near_distance;
        const double away = get_largest_stretch(stretches, [near_distance](const glm::dvec2 p) {
            return (distance_to_line(p, crease_normal, 30.0) > near_distance) && (distance_to_line(p, crease_normal, 32.0) > near_distance);
        });
        double squares = 0.0;
        for (const Triangle_stretch& t : stretches) {
            squares += (std::log(t.s1) * std::log(t.s1)) + (std::log(t.s2) * std::log(t.s2));
        }
        const double rms = std::sqrt(squares / (2.0 * static_cast<double>(stretches.size())));
        EXPECT_LT(away, crease.away_bound) << crease.name;
        EXPECT_LT(rms, crease.rms_bound) << crease.name;
        EXPECT_LT(result.quality.rms_log_anisotropy, result.planar_quality.rms_log_anisotropy) << crease.name;
    }
}

[[nodiscard]] auto make_mesa(const double centre, const double radius, const double height, const double wall) -> Height_function
{
    return [=](const double x, const double z) {
        const double r = std::sqrt(((x - centre) * (x - centre)) + ((z - centre) * (z - centre)));
        return height * std::clamp((radius + wall - r) / wall, 0.0, 1.0);
    };
}

TEST(Isotropic_map, dome_and_mesa_keep_their_stretch_at_the_curved_parts)
{
    {
        const double      radius = 30.0;
        const Height_grid grid   = make_grid(40, 40, 1.0, [radius](const double x, const double z) {
            return std::sqrt((radius * radius) - ((x - 20.0) * (x - 20.0)) - ((z - 20.0) * (z - 20.0)));
        });
        const Isotropic_map_result result = solve(grid);
        expect_valid("dome", result);
        EXPECT_LT(result.quality.max_abs_log_area, 0.15);
        EXPECT_LT(result.quality.max_log_anisotropy, 0.2);
        EXPECT_LT(result.quality.rms_log_area, 0.5 * result.planar_quality.rms_log_area);
        EXPECT_LT(result.quality.rms_log_anisotropy, result.planar_quality.rms_log_anisotropy);
    }
    {
        // Flat top of radius 10 m, a wall 12 m high over 3 m (76 degrees), flat ground.
        const double      centre = 40.0;
        const double      top    = 10.0;
        const double      wall   = 3.0;
        const Height_grid grid   = make_grid(80, 80, 1.0, make_mesa(centre, top, 12.0, wall));
        const auto from_foot = [=](const glm::dvec2 p) { return glm::length(p - glm::dvec2{centre, centre}) - (top + wall); };
        const auto in_band = [&](const double low, const double high) {
            return [=](const glm::dvec2 p) { return (from_foot(p) >= low) && (from_foot(p) < high); };
        };
        const Isotropic_map_result result = solve(grid);
        expect_valid("mesa", result);
        const std::vector<Triangle_stretch> stretches = get_stretches(grid, result.displacements);
        // The top is flat and isotropic; the ground's anisotropy falls with the distance from the wall.
        const double top_anisotropy = get_largest_anisotropy(stretches, in_band(-100.0, -6.0));
        const double rim_anisotropy = get_largest_anisotropy(stretches, in_band(-3.0, 2.0));
        const double near_ground    = get_largest_anisotropy(stretches, in_band(4.0, 8.0));
        const double far_ground     = get_largest_anisotropy(stretches, in_band(20.0, 100.0));
        const double farthest       = get_largest_anisotropy(stretches, in_band(30.0, 100.0));
        EXPECT_LT(top_anisotropy, 0.05);
        EXPECT_GT(rim_anisotropy, 0.6);
        EXPECT_LT(near_ground, 0.8 * rim_anisotropy);
        EXPECT_LT(far_ground, 0.2);
        EXPECT_LT(farthest, 0.1);
        EXPECT_LT(result.quality.max_abs_log_area, 0.4);
        EXPECT_LT(result.quality.rms_log_area, 0.5 * result.planar_quality.rms_log_area);
        // Against one isotropy weight everywhere: the flatness moves anisotropy to the rim and lowers the area error.
        Isotropic_map_parameters uniform{};
        uniform.curvature.flatness_floor = 1.0;
        const Isotropic_map_result          same      = solve(grid, uniform);
        const std::vector<Triangle_stretch> same_tris = get_stretches(grid, same.displacements);
        EXPECT_GT(rim_anisotropy, 1.08 * get_largest_anisotropy(same_tris, in_band(-3.0, 2.0)));
        EXPECT_LT(result.quality.rms_log_area, 0.9 * same.quality.rms_log_area);
        EXPECT_NEAR(far_ground, get_largest_anisotropy(same_tris, in_band(20.0, 100.0)), 0.1 * far_ground);
    }
}

// Height fields with the features of the density fixtures that folded the optimal transport map (test_area_transport.cpp).
TEST(Isotropic_map, fields_that_folded_the_transport_map_do_not_fold)
{
    const std::vector<std::pair<const char*, Height_function>> fields{
        {"user plateau", [](double x, double z) { return (std::sqrt(((x - 15.0) * (x - 15.0)) + ((z - 17.0) * (z - 17.0))) < 11.0) ? 44.0 : 0.0; }},
        {"step line 150", [](double x, double) { return (x > 15.5) ? 150.0 : 0.0; }},
        {"step half 50", [](double x, double) { return 50.0 * std::max(x - 15.0, 0.0); }},
        {"spike", [](double x, double z) { return ((std::abs(x - 15.5) < 1.0) && (std::abs(z - 15.5) < 1.0)) ? 350.0 : 0.0; }},
        {"pit", [](double x, double z) { const double ring = std::max(std::abs(x - 16.0), std::abs(z - 16.0)); return -250.0 * std::clamp(3.0 - ring, 0.0, 2.0); }},
        {"terraces", [](double x, double) { return 500.0 * std::floor((x + 4.0) / 8.0); }},
        {"square rim", [](double x, double z) { return (std::max(std::abs(x - 16.0), std::abs(z - 16.0)) < 8.0) ? 500.0 : 0.0; }},
        {"needle", [](double x, double z) { return ((x == 11.0) && (z == 20.0)) ? 5000.0 : 0.0; }}
    };
    Isotropic_map_parameters parameters{};
    parameters.max_iterations_per_level = 40;
    for (const std::pair<const char*, Height_function>& field : fields) {
        const Height_grid          grid   = make_grid(32, 32, 1.0, field.second);
        const Isotropic_map_result result = solve(grid, parameters);
        expect_valid(field.first, result, parameters);
    }
}

TEST(Isotropic_map, sample_scale_noise_is_stable)
{
    const Height_grid grid = make_grid(48, 48, 1.0, [](double x, double z) { return 1.5 * hash_noise(static_cast<int>(x), static_cast<int>(z)); });
    const Isotropic_map_result result = solve(grid);
    expect_valid("noise", result);
    EXPECT_TRUE(result.converged);
    // Every sample is curved, so the map tends to the area term alone.
    double flatness = 0.0;
    for (const double f : result.curvature.flatness) {
        flatness += f;
    }
    flatness /= static_cast<double>(result.curvature.flatness.size());
    EXPECT_LT(flatness, 0.4);
    EXPECT_LT(result.quality.rms_log_area, 0.5 * result.planar_quality.rms_log_area);
    EXPECT_LT(result.quality.rms_log_anisotropy, result.planar_quality.rms_log_anisotropy);
}

TEST(Isotropic_map, l_shaped_regions)
{
    // Regions (0, 0), (1, 0) and (0, 1) of 64 samples on a plane: region (1, 1) inside the bounding rectangle is not allocated.
    erhe::terrain::Terrain_data terrain{1.0f, 64};
    const Height_function plane = make_plane(50.0, 0.3);
    for (const glm::ivec2 coordinate : {glm::ivec2{0, 0}, glm::ivec2{1, 0}, glm::ivec2{0, 1}}) {
        erhe::terrain::Region& region = terrain.add_region(coordinate);
        for (int j = 0; j < 64; ++j) {
            for (int i = 0; i < 64; ++i) {
                region.set_height(i, j, static_cast<float>(plane(static_cast<double>((coordinate.x * 64) + i), static_cast<double>((coordinate.y * 64) + j))));
            }
        }
    }
    Height_grid grid{};
    erhe::terrain::make_height_grid(terrain, grid);
    ASSERT_EQ(grid.cells_x, 127);
    ASSERT_EQ(grid.cells_z, 127);
    EXPECT_EQ(grid.drawn[(10 * 127) + 10], 1);
    EXPECT_EQ(grid.drawn[(100 * 127) + 100], 0);
    EXPECT_EQ(grid.drawn[(63 * 127) + 63], 0); // corner (64, 64) not allocated
    EXPECT_EQ(grid.heights[(100 * 128) + 100], 0.0);

    const Isotropic_map_result result = solve(grid);
    expect_valid("L", result);
    EXPECT_TRUE(result.converged);
    // The undrawn quads hold the sheet together without bending the plane's unfolding.
    EXPECT_LT(get_largest_stretch(get_stretches(grid, result.displacements)), 4e-3);
    const erhe::terrain::Texture_displacements displacements = erhe::terrain::make_texture_displacements(terrain, result.displacements, erhe::terrain::Texture_map_record{});
    EXPECT_EQ(displacements.regions.size(), 3u);
}

TEST(Isotropic_map, odd_sizes_and_a_long_thin_rectangle)
{
    // 47 x 33 cells coarsen to 24 x 17 and 12 x 9; the coarse grids cover the fine one exactly.
    {
        const Height_grid          grid   = make_grid(47, 33, 1.0, make_plane(60.0, 1.0));
        const Isotropic_map_result result = solve(grid);
        expect_valid("odd plane", result);
        ASSERT_EQ(result.levels.size(), 3u);
        EXPECT_EQ(result.levels[0].cells_x, 12);
        EXPECT_EQ(result.levels[0].cells_z, 9);
        EXPECT_LT(get_largest_stretch(get_stretches(grid, result.displacements)), 1e-4);
    }
    {
        const Height_grid          grid   = make_grid(47, 33, 1.0, make_mesa(20.0, 7.0, 10.0, 2.0));
        const Isotropic_map_result result = solve(grid);
        expect_valid("odd mesa", result);
        EXPECT_LT(result.quality.rms_log_area, 0.5 * result.planar_quality.rms_log_area);
    }
    {
        const Height_grid          grid   = make_grid(200, 5, 1.0, [](double x, double z) { return (3.0 * std::sin(x / 7.0)) + (0.5 * z); });
        const Isotropic_map_result result = solve(grid);
        expect_valid("thin", result);
        ASSERT_EQ(result.levels.size(), 1u);
        // A cylinder: developable, so it unfolds.
        EXPECT_LT(get_largest_stretch(get_stretches(grid, result.displacements)), 1e-3);
    }
}

TEST(Isotropic_map, deterministic)
{
    const Height_grid          grid  = make_grid(48, 40, 1.0, make_mesa(22.0, 8.0, 10.0, 2.0));
    const Isotropic_map_result first = solve(grid);
    const Isotropic_map_result again = solve(grid);
    ASSERT_EQ(first.displacements.size(), again.displacements.size());
    EXPECT_EQ(std::memcmp(first.displacements.data(), again.displacements.data(), first.displacements.size() * sizeof(glm::dvec2)), 0);
    EXPECT_EQ(first.pinning_rotation, again.pinning_rotation);
}

TEST(Isotropic_map, cancel_stops_between_iterations)
{
    const Height_grid grid = make_grid(48, 48, 1.0, make_mesa(24.0, 8.0, 10.0, 2.0));
    int calls = 0;
    Isotropic_map_parameters parameters{};
    parameters.cancel_requested = [&calls](const erhe::terrain::Transport_progress& progress) -> bool {
        ++calls;
        return (progress.level_index == 1) && (progress.iteration == 1);
    };
    const Isotropic_map_result result = solve(grid, parameters);
    EXPECT_TRUE(result.cancelled);
    EXPECT_FALSE(result.converged);
    EXPECT_TRUE(result.displacements.empty());
    EXPECT_GE(calls, 3);
}

TEST(Isotropic_map, measures_the_planar_map)
{
    // A plane tilted 60 degrees: every triangle stretched 2 along the fall line, area shares all equal.
    const Height_grid grid = make_grid(16, 12, 1.0, make_plane(60.0, 0.0));
    std::vector<double>     flatness(static_cast<std::size_t>(17 * 13), 0.5);
    std::vector<glm::dvec2> zero(flatness.size(), glm::dvec2{0.0, 0.0});
    const Texture_map_quality quality = erhe::terrain::measure_texture_map(grid, flatness, zero);
    EXPECT_NEAR(quality.max_abs_log_area, 0.0, 1e-12);
    EXPECT_NEAR(quality.max_log_anisotropy, std::log(2.0), 1e-12);
    EXPECT_NEAR(quality.rms_log_anisotropy, std::log(2.0), 1e-12);
    EXPECT_NEAR(quality.flat_max_log_anisotropy, 0.5 * std::log(2.0), 1e-12);
    EXPECT_NEAR(quality.flat_rms_log_anisotropy, std::log(2.0), 1e-12);
    // A folded triangle: one grid point pushed over its neighbour.
    zero[(5 * 17) + 5] = glm::dvec2{1.5, 0.0};
    EXPECT_GT(erhe::terrain::measure_texture_map(grid, flatness, zero).folded_triangle_count, 0);
}

}

namespace {

[[nodiscard]] auto rough_noise_height(const double x, const double z) -> double
{
    const erhe::terrain::Noise_parameters noise{.amplitude = 12.0f, .feature_size = 40.0f, .octave_count = 5, .seed = 7};
    return static_cast<double>(erhe::terrain::sample_noise(noise, glm::vec2{static_cast<float>(x), static_cast<float>(z)}));
}

[[nodiscard]] auto smooth_noise_height(const double x, const double z) -> double
{
    const erhe::terrain::Noise_parameters noise{.amplitude = 10.0f, .feature_size = 64.0f, .octave_count = 3, .seed = 7};
    return static_cast<double>(erhe::terrain::sample_noise(noise, glm::vec2{static_cast<float>(x), static_cast<float>(z)}));
}

// Processor time, iterations and the three maps by one metric; run with --gtest_also_run_disabled_tests --gtest_filter=Isotropic_map.DISABLED_benchmark.
TEST(Isotropic_map, DISABLED_benchmark)
{
    erhe::terrain::log_terrain->set_level(spdlog::level::info);
    for (const int size : {64, 128, 256}) {
        const double extent = static_cast<double>(size);
        const std::vector<std::pair<const char*, Height_function>> fields{
            {"plane 60", [](double x, double z) { return std::tan(std::numbers::pi / 3.0) * ((0.8 * x) + (0.6 * z)); }},
            {"mesa", [extent](double x, double z) {
                const double r = std::sqrt(((x - (0.5 * extent)) * (x - (0.5 * extent))) + ((z - (0.5 * extent)) * (z - (0.5 * extent))));
                return 15.0 * std::clamp(((0.3 * extent) - r) / 3.0, 0.0, 1.0);
            }},
            {"smooth noise", smooth_noise_height},
            {"rough noise", rough_noise_height},
            {"cliff", [extent](double x, double z) {
                const double offset = x - (0.5 * extent) - (0.1 * extent * std::sin(z * 6.0 / extent));
                return (25.0 * std::tanh(offset / 4.0)) + (0.5 * rough_noise_height(x, z));
            }}
        };
        for (const std::pair<const char*, Height_function>& field : fields) {
            const Height_grid grid = make_grid(size - 1, size - 1, 1.0, field.second);
            std::vector<double> densities;
            for (int j = 0; j < grid.cells_z; ++j) {
                for (int i = 0; i < grid.cells_x; ++i) {
                    const auto h = [&](const int a, const int b) { return grid.heights[(static_cast<std::size_t>(b) * static_cast<std::size_t>(size)) + static_cast<std::size_t>(a)]; };
                    const glm::dvec3 e01{0.0, h(i, j + 1) - h(i, j), 1.0};
                    const glm::dvec3 e11{1.0, h(i + 1, j + 1) - h(i, j), 1.0};
                    const glm::dvec3 e10{1.0, h(i + 1, j) - h(i, j), 0.0};
                    densities.push_back(0.5 * (glm::length(glm::cross(e01, e11)) + glm::length(glm::cross(e11, e10))));
                }
            }
            const std::clock_t                    start             = std::clock();
            const erhe::terrain::Transport_result transport         = erhe::terrain::solve_area_transport(densities, grid.cells_x, grid.cells_z, erhe::terrain::Transport_parameters{});
            const double                          transport_seconds = static_cast<double>(std::clock() - start) / CLOCKS_PER_SEC;
            const Isotropic_map_result result = run(fmt::format("{} {}", size, field.first).c_str(), grid);
            const Texture_map_quality  ot     = erhe::terrain::measure_texture_map(grid, result.curvature.flatness, transport.displacements);
            erhe::terrain::log_terrain->info("{} {} optimal transport: {:.3f} s, area {:.3f}/{:.3f} aniso {:.3f}/{:.3f} flat {:.3f}/{:.3f} folds {}",
                size, field.first, transport_seconds, ot.max_abs_log_area, ot.rms_log_area, ot.max_log_anisotropy, ot.rms_log_anisotropy,
                ot.flat_max_log_anisotropy, ot.flat_rms_log_anisotropy, ot.folded_triangle_count);
        }
    }
}

}
