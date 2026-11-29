#include "erhe_terrain/area_transport.hpp"
#include "erhe_terrain/cosine_transform.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_density.hpp"
#include "erhe_terrain/terrain_fill.hpp"
#include "erhe_terrain/terrain_log.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <complex>
#include <cstring>
#include <functional>
#include <memory>
#include <numbers>
#include <vector>

namespace {

using erhe::terrain::Area_error;
using erhe::terrain::Terrain_data;
using erhe::terrain::Terrain_density;
using erhe::terrain::Transport_iteration;
using erhe::terrain::Transport_parameters;
using erhe::terrain::Transport_result;

using Height_function = std::function<float(float x, float z)>;

// regions_x x regions_z regions of region_size samples, spacing 1 m, heights from a function of the local position.
[[nodiscard]] auto make_terrain(const int regions_x, const int regions_z, const int region_size, const Height_function& height) -> std::unique_ptr<Terrain_data>
{
    std::unique_ptr<Terrain_data> terrain = std::make_unique<Terrain_data>(1.0f, region_size);
    for (int rz = 0; rz < regions_z; ++rz) {
        for (int rx = 0; rx < regions_x; ++rx) {
            erhe::terrain::Region& region = terrain->add_region(glm::ivec2{rx, rz});
            for (int j = 0; j < region_size; ++j) {
                for (int i = 0; i < region_size; ++i) {
                    region.set_height(i, j, height(static_cast<float>((rx * region_size) + i), static_cast<float>((rz * region_size) + j)));
                }
            }
        }
    }
    return terrain;
}

// Noise with detail at the sample scale: the finest octave has 2.5 m features and slopes up to about 2.
[[nodiscard]] auto noise_height(const float x, const float z) -> float
{
    const erhe::terrain::Noise_parameters noise{.amplitude = 12.0f, .feature_size = 40.0f, .octave_count = 5, .seed = 7};
    return erhe::terrain::sample_noise(noise, glm::vec2{x, z});
}

// Noise whose finest octave spans 16 samples.
[[nodiscard]] auto smooth_noise_height(const float x, const float z) -> float
{
    const erhe::terrain::Noise_parameters noise{.amplitude = 10.0f, .feature_size = 64.0f, .octave_count = 3, .seed = 7};
    return erhe::terrain::sample_noise(noise, glm::vec2{x, z});
}

// A wavy cliff of about 80 degrees across the middle, over noise.
[[nodiscard]] auto cliff_height(const float x, const float z, const float extent) -> float
{
    const float offset = x - (0.5f * extent) - (0.1f * extent * std::sin(z * 6.0f / extent));
    return (25.0f * std::tanh(offset / 4.0f)) + (0.5f * noise_height(x, z));
}

[[nodiscard]] auto solve(const Terrain_density& density, const Transport_parameters& parameters) -> Transport_result
{
    return erhe::terrain::solve_area_transport(density.densities, density.cells_x, density.cells_z, parameters);
}

void expect_sides_kept(const Terrain_density& density, const Transport_result& result)
{
    const int width = density.cells_x + 1;
    ASSERT_EQ(result.displacements.size(), static_cast<std::size_t>(width) * static_cast<std::size_t>(density.cells_z + 1));
    for (int b = 0; b <= density.cells_z; ++b) {
        EXPECT_EQ(result.displacements[static_cast<std::size_t>(b * width)].x, 0.0);
        EXPECT_EQ(result.displacements[static_cast<std::size_t>((b * width) + density.cells_x)].x, 0.0);
    }
    for (int a = 0; a <= density.cells_x; ++a) {
        EXPECT_EQ(result.displacements[static_cast<std::size_t>(a)].y, 0.0);
        EXPECT_EQ(result.displacements[static_cast<std::size_t>((density.cells_z * width) + a)].y, 0.0);
    }
}

TEST(Area_transport, fourier_and_cosine_transforms_match_the_sums)
{
    for (const std::size_t length : {std::size_t{1}, std::size_t{2}, std::size_t{5}, std::size_t{8}, std::size_t{12}, std::size_t{33}}) {
        std::vector<double> x(length);
        for (std::size_t n = 0; n < length; ++n) {
            x[n] = std::sin(1.7 * static_cast<double>(n) + 0.3) + (0.01 * static_cast<double>(n * n));
        }
        erhe::terrain::Fourier_transform     fourier{length};
        std::vector<std::complex<double>>    data(length);
        for (std::size_t n = 0; n < length; ++n) {
            data[n] = std::complex<double>{x[n], 0.5 * x[(n + 1) % length]};
        }
        const std::vector<std::complex<double>> input = data;
        fourier.forward(data);
        for (std::size_t k = 0; k < length; ++k) {
            std::complex<double> sum{0.0, 0.0};
            for (std::size_t n = 0; n < length; ++n) {
                const double angle = -2.0 * std::numbers::pi * static_cast<double>(k * n) / static_cast<double>(length);
                sum += input[n] * std::complex<double>{std::cos(angle), std::sin(angle)};
            }
            EXPECT_NEAR(data[k].real(), sum.real(), 1e-10) << "length " << length << " k " << k;
            EXPECT_NEAR(data[k].imag(), sum.imag(), 1e-10) << "length " << length << " k " << k;
        }

        erhe::terrain::Cosine_transform cosine{length};
        std::vector<double> coefficients(length);
        std::vector<double> back(length);
        cosine.forward(x, coefficients);
        for (std::size_t k = 0; k < length; ++k) {
            double sum = 0.0;
            for (std::size_t n = 0; n < length; ++n) {
                sum += x[n] * std::cos(std::numbers::pi * static_cast<double>(k) * (static_cast<double>(n) + 0.5) / static_cast<double>(length));
            }
            EXPECT_NEAR(coefficients[k], sum, 1e-10) << "length " << length << " k " << k;
        }
        cosine.inverse(coefficients, back);
        for (std::size_t n = 0; n < length; ++n) {
            EXPECT_NEAR(back[n], x[n], 1e-12) << "length " << length << " n " << n;
        }
    }
}

TEST(Area_transport, density_is_the_triangle_area_and_one_where_not_drawn)
{
    // A plane of slopes (0.5, -0.25): every drawn quad has density sqrt(1 + 0.25 + 0.0625).
    std::unique_ptr<Terrain_data> terrain = make_terrain(2, 1, 64, [](const float x, const float z) { return (0.5f * x) - (0.25f * z); });
    static_cast<void>(terrain->add_region(glm::ivec2{0, 1})); // flat: an L, region (1, 1) not allocated
    Terrain_density density{};
    erhe::terrain::make_terrain_density(*terrain, density);
    ASSERT_EQ(density.cells_x, 127);
    ASSERT_EQ(density.cells_z, 127);
    const double slope = std::sqrt(1.0 + 0.25 + 0.0625);
    const auto at = [&](const int i, const int j) -> double {
        return density.densities[(static_cast<std::size_t>(j) * 127) + static_cast<std::size_t>(i)];
    };
    EXPECT_NEAR(at(10, 10), slope, 1e-12);
    EXPECT_NEAR(at(100, 62), slope, 1e-12);
    EXPECT_NE(at(10, 63), slope);   // the seam row to the flat region is not planar
    EXPECT_EQ(at(10, 100), 1.0);    // flat region
    EXPECT_EQ(at(100, 100), 1.0);   // not allocated
    EXPECT_EQ(at(63, 63), 1.0);     // corner (64, 64) not allocated: no quad
}

TEST(Area_transport, flat_and_tilted_give_zero_displacement)
{
    for (const Height_function& height : {
        Height_function{[](const float, const float) { return 3.0f; }},
        Height_function{[](const float x, const float z) { return (0.75f * x) + (0.5f * z) - 10.0f; }}
    }) {
        const std::unique_ptr<Terrain_data> terrain = make_terrain(2, 3, 64, height);
        Terrain_density density{};
        erhe::terrain::make_terrain_density(*terrain, density);
        const Transport_result result = solve(density, Transport_parameters{});
        ASSERT_TRUE(result.tolerance_reached);
        for (const glm::dvec2 displacement : result.displacements) {
            ASSERT_EQ(displacement.x, 0.0);
            ASSERT_EQ(displacement.y, 0.0);
        }
    }
}

TEST(Area_transport, one_axis_gives_the_normalized_arc_length)
{
    const auto height = [](const float x, const float) { return 6.0f * std::sin(x / 9.0f) + (0.02f * x * x); };
    const std::unique_ptr<Terrain_data> terrain = make_terrain(3, 2, 64, height);
    Terrain_density density{};
    erhe::terrain::make_terrain_density(*terrain, density);
    Transport_parameters parameters{};
    parameters.tolerance = 1e-9;
    const Transport_result result = solve(density, parameters);
    ASSERT_EQ(result.error.folded_triangle_count, 0);
    EXPECT_LT(result.error.max_abs_log, 1e-6);

    // The texture x of sample a is the arc length to it over the whole, in cells.
    std::vector<double> arc(static_cast<std::size_t>(density.cells_x + 1), 0.0);
    for (int a = 0; a < density.cells_x; ++a) {
        const double dh = static_cast<double>(terrain->find_sample(glm::ivec2{a + 1, 0})[0]) - static_cast<double>(terrain->find_sample(glm::ivec2{a, 0})[0]);
        arc[static_cast<std::size_t>(a + 1)] = arc[static_cast<std::size_t>(a)] + std::sqrt(1.0 + (dh * dh));
    }
    const double scale = static_cast<double>(density.cells_x) / arc.back();
    const int    width = density.cells_x + 1;
    for (int b = 0; b <= density.cells_z; ++b) {
        for (int a = 0; a <= density.cells_x; ++a) {
            const glm::dvec2 d = result.displacements[static_cast<std::size_t>((b * width) + a)];
            ASSERT_NEAR(static_cast<double>(a) + d.x, arc[static_cast<std::size_t>(a)] * scale, 1e-6) << a << ", " << b;
            ASSERT_NEAR(d.y, 0.0, 1e-6) << a << ", " << b;
        }
    }
}

// The start error of each finer level stays under this multiple of the tolerance (doc/erhe/terrain.md "Area transport").
constexpr double level_start_multiple = 5.0;

TEST(Area_transport, noise_reaches_the_tolerance_without_fold_and_is_deterministic)
{
    // 3 x 5 regions of 64: 191 x 319 cells, odd on both sides.
    const std::unique_ptr<Terrain_data> terrain = make_terrain(3, 5, 64, smooth_noise_height);
    Terrain_density density{};
    erhe::terrain::make_terrain_density(*terrain, density);
    const Transport_parameters parameters{};
    const Transport_result     result = solve(density, parameters);
    EXPECT_GT(result.planar_error.max_abs_log, 5.0 * parameters.tolerance);
    EXPECT_TRUE(result.tolerance_reached);
    EXPECT_LE(result.error.max_abs_log, parameters.tolerance);
    EXPECT_EQ(result.error.folded_triangle_count, 0);
    expect_sides_kept(density, result);
    ASSERT_GE(result.levels.size(), 3u);
    for (std::size_t level = 0; level < result.levels.size(); ++level) {
        if (level > 0) {
            EXPECT_LE(result.levels[level].start_error.max_abs_log, level_start_multiple * parameters.tolerance) << level;
        }
    }
    const Area_error measured = erhe::terrain::measure_area_error(density.densities, density.cells_x, density.cells_z, result.displacements);
    EXPECT_EQ(measured.max_abs_log, result.error.max_abs_log);

    const Transport_result again = solve(density, parameters);
    ASSERT_EQ(again.displacements.size(), result.displacements.size());
    EXPECT_EQ(std::memcmp(again.displacements.data(), result.displacements.data(), result.displacements.size() * sizeof(glm::dvec2)), 0);
}

TEST(Area_transport, cliff_keeps_the_map_unfolded)
{
    const std::unique_ptr<Terrain_data> terrain = make_terrain(2, 2, 64, [](const float x, const float z) { return cliff_height(x, z, 128.0f); });
    Terrain_density density{};
    erhe::terrain::make_terrain_density(*terrain, density);
    const Transport_parameters parameters{};
    const Transport_result     result = solve(density, parameters);
    EXPECT_EQ(result.error.folded_triangle_count, 0);
    EXPECT_LT(result.error.max_abs_log, result.planar_error.max_abs_log);
    EXPECT_EQ(result.tolerance_reached, result.error.max_abs_log <= parameters.tolerance);
    expect_sides_kept(density, result);
}

TEST(Area_transport, cancel_stops_between_iterations)
{
    const std::unique_ptr<Terrain_data> terrain = make_terrain(2, 2, 64, noise_height);
    Terrain_density density{};
    erhe::terrain::make_terrain_density(*terrain, density);
    int                  calls = 0;
    Transport_parameters parameters{};
    parameters.cancel_requested = [&calls](const erhe::terrain::Transport_progress& progress) -> bool {
        ++calls;
        return (progress.level_index == 1) && (progress.iteration == 0);
    };
    const Transport_result result = solve(density, parameters);
    EXPECT_TRUE(result.cancelled);
    EXPECT_FALSE(result.tolerance_reached);
    EXPECT_TRUE(result.displacements.empty());
    EXPECT_GE(calls, 2);
}

// U4.2: time and iterations; run with --gtest_also_run_disabled_tests --gtest_filter=Area_transport.DISABLED_benchmark*.
void run_benchmark(const int region_size, const int regions)
{
    erhe::terrain::log_terrain->set_level(spdlog::level::info);
    const float extent = static_cast<float>(region_size * regions);
    for (const int field : {0, 1, 2}) {
        const std::unique_ptr<Terrain_data> terrain = make_terrain(regions, regions, region_size,
            [field, extent](const float x, const float z) {
                return (field == 0) ? smooth_noise_height(x, z) : (field == 1) ? noise_height(x, z) : cliff_height(x, z, extent);
            }
        );
        Terrain_density density{};
        erhe::terrain::make_terrain_density(*terrain, density);
        for (const Transport_iteration iteration : {Transport_iteration::newton, Transport_iteration::fixed_point}) {
            Transport_parameters parameters{};
            parameters.iteration = iteration;
            const std::chrono::steady_clock::time_point start  = std::chrono::steady_clock::now();
            const Transport_result                      result = solve(density, parameters);
            const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            std::string per_level;
            for (const erhe::terrain::Transport_level_report& level : result.levels) {
                per_level += fmt::format(" {}x{}:{}/{}({:.3f}->{:.3f})", level.cells_x, level.cells_z, level.iterations, level.linear_iterations, level.start_error.max_abs_log, level.end_error.max_abs_log);
            }
            erhe::terrain::log_terrain->info(
                "benchmark {} samples {} {}: {:.3f} s, planar max {:.4f} rms {:.4f}, after max {:.4f} rms {:.5f} quad {:.2e}, folds {}, reached {}, levels{}",
                region_size * regions, (field == 0) ? "smooth noise" : (field == 1) ? "noise" : "cliff", erhe::terrain::c_str(iteration), seconds,
                result.planar_error.max_abs_log, result.planar_error.rms_log, result.error.max_abs_log, result.error.rms_log,
                result.error.max_abs_quad_log, result.error.folded_triangle_count, result.tolerance_reached, per_level
            );
        }
    }
}

TEST(Area_transport, DISABLED_benchmark_small)
{
    run_benchmark(64, 1);
    run_benchmark(64, 2);
    run_benchmark(64, 4);
}

TEST(Area_transport, DISABLED_benchmark_1024)
{
    run_benchmark(256, 4);
}

// Fold fixtures (doc/erhe/terrain.md "Relaxation"): density grids that folded before the prolongation covered odd sides
// exactly, and grids that still need the relaxation.
class Density_grid
{
public:
    int                 cells_x{0};
    int                 cells_z{0};
    std::vector<double> densities;
};

[[nodiscard]] auto make_grid(const int cells_x, const int cells_z, const std::function<double(int i, int j)>& density) -> Density_grid
{
    Density_grid grid{.cells_x = cells_x, .cells_z = cells_z, .densities = {}};
    grid.densities.reserve(static_cast<std::size_t>(cells_x) * static_cast<std::size_t>(cells_z));
    for (int j = 0; j < cells_z; ++j) {
        for (int i = 0; i < cells_x; ++i) {
            grid.densities.push_back(density(i, j));
        }
    }
    return grid;
}

// The floor of area_transport.cpp: twice a triangle's area over 0.1 of the lesser of its cell's target and 1.
[[nodiscard]] auto count_under_floor(const Density_grid& grid, const Transport_result& result) -> int
{
    double sum = 0.0;
    for (const double density : grid.densities) {
        sum += density;
    }
    const double scale = static_cast<double>(grid.densities.size()) / sum;
    const int    width = grid.cells_x + 1;
    const auto   at    = [&](const int a, const int b) -> glm::dvec2 {
        return glm::dvec2{static_cast<double>(a), static_cast<double>(b)} + result.displacements[static_cast<std::size_t>((b * width) + a)];
    };
    int count = 0;
    for (int j = 0; j < grid.cells_z; ++j) {
        for (int i = 0; i < grid.cells_x; ++i) {
            const glm::dvec2 e11   = at(i + 1, j + 1) - at(i, j);
            const glm::dvec2 e01   = at(i, j + 1) - at(i, j);
            const glm::dvec2 e10   = at(i + 1, j) - at(i, j);
            const double     a     = (e11.x * e01.y) - (e11.y * e01.x);
            const double     b     = (e10.x * e11.y) - (e10.y * e11.x);
            const double     floor = 0.1 * std::min(scale * grid.densities[static_cast<std::size_t>((j * grid.cells_x) + i)], 1.0);
            count += ((a > floor) && (b > floor)) ? 0 : 1;
        }
    }
    return count;
}

class Fixture_check
{
public:
    Transport_iteration iteration     {Transport_iteration::newton};
    int                 coarsest_cells{32};
    bool                deterministic {false}; // solve twice and compare bit for bit
};

[[nodiscard]] auto solve_and_check(const char* name, const Density_grid& grid, const Fixture_check& check) -> Transport_result
{
    Transport_parameters parameters{};
    parameters.iteration      = check.iteration;
    parameters.coarsest_cells = check.coarsest_cells;
    const Transport_result result = erhe::terrain::solve_area_transport(grid.densities, grid.cells_x, grid.cells_z, parameters);
    EXPECT_EQ(result.error.folded_triangle_count, 0) << name;
    EXPECT_EQ(count_under_floor(grid, result), 0) << name;
    EXPECT_TRUE(std::isfinite(result.error.max_abs_log) && std::isfinite(result.error.rms_log)) << name;
    EXPECT_LT(result.error.rms_log, result.planar_error.rms_log) << name;
    const Terrain_density sides{.samples = {}, .cells_x = grid.cells_x, .cells_z = grid.cells_z, .densities = {}};
    expect_sides_kept(sides, result);
    if (check.deterministic) {
        const Transport_result again = erhe::terrain::solve_area_transport(grid.densities, grid.cells_x, grid.cells_z, parameters);
        EXPECT_EQ(std::memcmp(again.displacements.data(), result.displacements.data(), result.displacements.size() * sizeof(glm::dvec2)), 0) << name;
        EXPECT_EQ(again.relaxed_cells, result.relaxed_cells) << name;
    }
    return result;
}

// The plateau with a sheer rim of a user's terrain (44 m over one sample, 2026-11-29): its densities above 5, rounded,
// in a 33 x 33 crop; the solver before the fix folded 47 triangles of it.
[[nodiscard]] auto make_user_plateau() -> Density_grid
{
    class Entry
    {
    public:
        int    i;
        int    j;
        double density;
    };
    static constexpr Entry entries[] = {
        {14, 10,  8}, {15, 10, 11}, {16, 10,  9}, {11, 11, 26}, {12, 11, 37}, {13, 11, 43}, {14, 11, 40}, {15, 11, 35},
        {16, 11, 38}, {17, 11, 29}, { 9, 12, 16}, {10, 12, 38}, {11, 12, 38}, {12, 12, 18}, {17, 12, 31}, {18, 12, 32},
        {19, 12,  6}, { 8, 13, 23}, { 9, 13, 33}, {10, 13, 29}, {18, 13, 27}, {19, 13, 33}, {20, 13, 14}, { 7, 14, 15},
        { 8, 14, 33}, { 9, 14, 22}, {19, 14, 19}, {20, 14, 33}, {21, 14, 23}, { 6, 15,  9}, { 7, 15, 36}, { 8, 15, 31},
        {20, 15, 10}, {21, 15, 32}, {22, 15, 27}, { 5, 16, 16}, { 6, 16, 35}, { 7, 16, 36}, {21, 16,  6}, {22, 16, 31},
        {23, 16, 28}, { 4, 17, 10}, { 5, 17, 34}, { 6, 17, 29}, {23, 17, 30}, {24, 17, 32}, {25, 17,  8}, { 4, 18, 37},
        { 5, 18, 33}, {24, 18, 25}, {25, 18, 34}, {26, 18, 19}, { 3, 19, 19}, { 4, 19, 37}, {25, 19, 14}, {26, 19, 32},
        {27, 19, 20}, { 3, 20, 34}, { 4, 20, 24}, {26, 20, 12}, {27, 20, 32}, {28, 20, 16}, { 3, 21, 42}, { 4, 21,  6},
        {27, 21, 17}, {28, 21, 32}, {29, 21, 11}, { 2, 22, 39}, { 3, 22, 41}, {28, 22, 23}, {29, 22, 26}, { 1, 23, 27},
        { 2, 23, 37}, {28, 23,  8}, {29, 23, 34}, { 1, 24, 37}, { 2, 24, 18}, {29, 24, 41}, { 0, 25, 30}, { 1, 25, 36},
        {29, 25, 44}, { 0, 26, 39}, { 1, 26, 13}, {29, 26, 44}, { 0, 27, 39}, {29, 27, 42}, { 0, 28, 29}, {29, 28, 40},
        {30, 28,  5}, { 0, 29, 15}, {29, 29, 40}, {30, 29,  6}, { 0, 30,  7}, {29, 30, 42}, {29, 31, 43}, {28, 32, 11},
        {29, 32, 39}
    };
    Density_grid grid = make_grid(33, 33, [](const int, const int) { return 1.0; });
    for (const Entry& entry : entries) {
        grid.densities[static_cast<std::size_t>((entry.j * 33) + entry.i)] = entry.density;
    }
    return grid;
}

TEST(Area_transport, user_plateau_rim_does_not_fold)
{
    const Transport_result result = solve_and_check("user plateau", make_user_plateau(), Fixture_check{.deterministic = true});
    EXPECT_EQ(result.relaxed_cells, 0);
    EXPECT_FALSE(result.last_resort_used);
}

TEST(Area_transport, vertical_steps_do_not_fold)
{
    for (const double step : {50.0, 150.0, 500.0}) {
        const Density_grid line = make_grid(63, 63, [step](const int i, const int) { return (i == 31) ? step : 1.0; });
        const Density_grid half = make_grid(63, 63, [step](const int i, const int) { return (i >= 31) ? step : 1.0; });
        EXPECT_EQ(solve_and_check("step line", line, Fixture_check{}).relaxed_cells, 0) << step;
        EXPECT_EQ(solve_and_check("step half", half, Fixture_check{}).relaxed_cells, 0) << step;
    }
}

TEST(Area_transport, spike_pit_and_one_extreme_quad_do_not_fold)
{
    const Density_grid spike = make_grid(63, 63, [](const int i, const int j) { return ((std::abs(i - 31) <= 1) && (std::abs(j - 31) <= 1)) ? 500.0 : 1.0; });
    const Density_grid pit   = make_grid(63, 63, [](const int i, const int j) {
        const int ring = std::max(std::abs(i - 31), std::abs(j - 31));
        return ((ring == 1) || (ring == 2)) ? 500.0 : 1.0;
    });
    const Density_grid quad  = make_grid(63, 63, [](const int i, const int j) { return ((i == 20) && (j == 40)) ? 1.0e4 : 1.0; });
    EXPECT_EQ(solve_and_check("spike", spike, Fixture_check{}).relaxed_cells, 0);
    EXPECT_EQ(solve_and_check("pit",   pit,   Fixture_check{}).relaxed_cells, 0);
    EXPECT_EQ(solve_and_check("quad",  quad,  Fixture_check{}).relaxed_cells, 0);
}

TEST(Area_transport, terraces_and_rim_do_not_fold)
{
    const Density_grid terraces = make_grid(63, 63, [](const int i, const int) { return ((i % 8) == 3) ? 500.0 : 1.0; });
    const Density_grid rim      = make_grid(63, 63, [](const int i, const int j) { return (std::max(std::abs(i - 31), std::abs(j - 31)) == 12) ? 500.0 : 1.0; });
    EXPECT_EQ(solve_and_check("terraces", terraces, Fixture_check{}).relaxed_cells, 0);
    EXPECT_EQ(solve_and_check("terraces fixed point", terraces, Fixture_check{.iteration = Transport_iteration::fixed_point}).relaxed_cells, 0);
    EXPECT_EQ(solve_and_check("rim", rim, Fixture_check{}).relaxed_cells, 0);
}

// From a random grid: a prolonged start with triangles under the floor.
TEST(Area_transport, relaxation_is_local)
{
    static constexpr double rows[3][7] = {
        {0x1.40c4aa7e96828p+0, 0x1.104ac1741f646p+1, 0x1.35493ced78665p+0, 0x1.2a909d4abd8cap+5, 0x1.c21beedc9811dp+2, 0x1.6e91c6f4deac3p+2, 0x1.ed01a77024e6ap+2},
        {0x1.3b01882627969p+6, 0x1.249cdb0dd9dedp+0, 0x1.d721751d59b0bp+1, 0x1.9c11a79b12fb7p+6, 0x1.f95d019afb0d9p+6, 0x1.6815cbd4ab455p+4, 0x1.60de59eb17e35p+2},
        {0x1.68b72f50acc6ap+0, 0x1.6570ca9e62e89p+2, 0x1.3def50f7161a7p+4, 0x1.02280f503f82fp+3, 0x1.a51ea06861f95p+7, 0x1.1575daf63e145p+2, 0x1.23b0ab9c4f06ep+7}
    };
    // 2 x 2 blocks of 14 x 5 cells; the fifth row is the third block row alone.
    const Density_grid grid = make_grid(14, 5, [](const int i, const int j) { return rows[j / 2][i / 2]; });
    const Transport_result result = solve_and_check("local", grid, Fixture_check{.coarsest_cells = 4, .deterministic = true});
    ASSERT_EQ(result.levels.size(), 2u);
    EXPECT_GT(result.levels[1].relaxed_cells, 0);
    // Local: the relaxation changes v on a part of the level only, and the last resort is not used.
    EXPECT_LT(result.levels[1].relaxed_cells, (14 * 5) / 2);
    EXPECT_EQ(result.levels[1].relaxation_scale, 1.0);
    EXPECT_FALSE(result.last_resort_used);
}

// From a random grid: the smoothing leaves a fold at a corner and the last resort scales v.
TEST(Area_transport, last_resort_ends_without_fold)
{
    const double block = 0x1.3c1855967d69ap+6;
    const Density_grid grid = make_grid(6, 15, [block](const int i, const int j) { return ((i < 4) && (j < 8)) ? block : 1.0; });
    const Transport_result result = solve_and_check("last resort", grid, Fixture_check{.coarsest_cells = 5, .deterministic = true});
    EXPECT_TRUE(result.last_resort_used);
    ASSERT_EQ(result.levels.size(), 2u);
    EXPECT_GT(result.levels[1].relaxation_scale, 0.0);
    EXPECT_LT(result.levels[1].relaxation_scale, 1.0);
}

}
