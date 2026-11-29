#include "erhe_terrain/terrain_curvature.hpp"

#include "erhe_verify/verify.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace erhe::terrain {

auto is_valid_curvature_parameters(const Curvature_parameters& parameters) -> bool
{
    return
        std::isfinite(parameters.smoothing_radius) && (parameters.smoothing_radius >= 0.0) &&
        std::isfinite(parameters.turning_radius) && (parameters.turning_radius > 0.0) &&
        (parameters.flatness_floor >= 0.0) && (parameters.flatness_floor <= 1.0);
}

auto get_flatness(const double curvature, const Curvature_parameters& parameters) -> double
{
    const double scaled = std::abs(curvature) * parameters.turning_radius * parameters.turning_radius;
    return parameters.flatness_floor + ((1.0 - parameters.flatness_floor) / (1.0 + scaled));
}

namespace {

[[nodiscard]] auto get_angle(const glm::dvec3 a, const glm::dvec3 b) -> double
{
    return std::atan2(glm::length(glm::cross(a, b)), glm::dot(a, b));
}

}

void compute_curvature(const Height_grid& grid, const Curvature_parameters& parameters, Curvature_field& out)
{
    ERHE_VERIFY(is_valid_height_grid(grid));
    ERHE_VERIFY(is_valid_curvature_parameters(parameters));
    const int         width = grid.cells_x + 1;
    const std::size_t nodes = static_cast<std::size_t>(width) * static_cast<std::size_t>(grid.cells_z + 1);
    const double      s     = grid.spacing;
    const auto node = [width](const int a, const int b) -> std::size_t {
        return (static_cast<std::size_t>(b) * static_cast<std::size_t>(width)) + static_cast<std::size_t>(a);
    };
    const auto cell_drawn = [&grid](const int i, const int j) -> bool {
        if ((i < 0) || (j < 0) || (i >= grid.cells_x) || (j >= grid.cells_z)) {
            return false;
        }
        return grid.drawn[(static_cast<std::size_t>(j) * static_cast<std::size_t>(grid.cells_x)) + static_cast<std::size_t>(i)] != 0;
    };
    const auto position = [&](const int a, const int b) -> glm::dvec3 {
        return glm::dvec3{static_cast<double>(a) * s, grid.heights[node(a, b)], static_cast<double>(b) * s};
    };

    std::vector<double> angle_sum(nodes, 0.0);
    out.area.assign(nodes, 0.0);
    for (int j = 0; j < grid.cells_z; ++j) {
        for (int i = 0; i < grid.cells_x; ++i) {
            if (!cell_drawn(i, j)) {
                continue;
            }
            // The triangles (00, 11, 01) and (00, 10, 11) of "Coordinates".
            const int corners[2][3][2] = {{{i, j}, {i + 1, j + 1}, {i, j + 1}}, {{i, j}, {i + 1, j}, {i + 1, j + 1}}};
            for (const int (&triangle)[3][2] : corners) {
                const glm::dvec3 p[3] = {
                    position(triangle[0][0], triangle[0][1]), position(triangle[1][0], triangle[1][1]), position(triangle[2][0], triangle[2][1])
                };
                const double third = glm::length(glm::cross(p[1] - p[0], p[2] - p[0])) / 6.0;
                for (int k = 0; k < 3; ++k) {
                    const std::size_t n = node(triangle[k][0], triangle[k][1]);
                    angle_sum[n] += get_angle(p[(k + 1) % 3] - p[k], p[(k + 2) % 3] - p[k]);
                    out.area[n]  += third;
                }
            }
        }
    }

    out.defined.assign(nodes, 0);
    out.angle_defect.assign(nodes, 0.0);
    std::vector<double> numerator  (nodes, 0.0);
    std::vector<double> denominator(nodes, 0.0);
    for (int b = 1; b < grid.cells_z; ++b) {
        for (int a = 1; a < grid.cells_x; ++a) {
            if (cell_drawn(a - 1, b - 1) && cell_drawn(a, b - 1) && cell_drawn(a - 1, b) && cell_drawn(a, b)) {
                const std::size_t n = node(a, b);
                out.defined[n]      = 1;
                out.angle_defect[n] = (2.0 * std::numbers::pi) - angle_sum[n];
                numerator[n]        = out.angle_defect[n];
                denominator[n]      = out.area[n];
            }
        }
    }

    // Normalized diffusion along the grid lines, couplings by the edge length on the surface (doc/erhe/terrain.md).
    const double radius = parameters.smoothing_radius;
    const int    sweeps = static_cast<int>(std::ceil(4.0 * radius * radius / (s * s)));
    if (sweeps > 0) {
        std::vector<double> coupling_x(nodes, 0.0); // edge (a, b) - (a + 1, b)
        std::vector<double> coupling_z(nodes, 0.0); // edge (a, b) - (a, b + 1)
        for (int b = 0; b <= grid.cells_z; ++b) {
            for (int a = 0; a <= grid.cells_x; ++a) {
                if (a < grid.cells_x) {
                    const double d      = grid.heights[node(a + 1, b)] - grid.heights[node(a, b)];
                    const bool   drawn  = cell_drawn(a, b - 1) || cell_drawn(a, b);
                    const double length = drawn ? std::sqrt((s * s) + (d * d)) : s;
                    coupling_x[node(a, b)] = 0.25 * (s / length) * (s / length);
                }
                if (b < grid.cells_z) {
                    const double d      = grid.heights[node(a, b + 1)] - grid.heights[node(a, b)];
                    const bool   drawn  = cell_drawn(a - 1, b) || cell_drawn(a, b);
                    const double length = drawn ? std::sqrt((s * s) + (d * d)) : s;
                    coupling_z[node(a, b)] = 0.25 * (s / length) * (s / length);
                }
            }
        }
        std::vector<double> next_numerator  (nodes, 0.0);
        std::vector<double> next_denominator(nodes, 0.0);
        for (int sweep = 0; sweep < sweeps; ++sweep) {
            for (int b = 0; b <= grid.cells_z; ++b) {
                for (int a = 0; a <= grid.cells_x; ++a) {
                    const std::size_t n     = node(a, b);
                    double            total = 1.0;
                    double            num   = numerator[n];
                    double            den   = denominator[n];
                    const auto add = [&](const std::size_t other, const double c) {
                        total += c;
                        num   += c * numerator[other];
                        den   += c * denominator[other];
                    };
                    if (a > 0) {
                        add(n - 1, coupling_x[n - 1]);
                    }
                    if (a < grid.cells_x) {
                        add(n + 1, coupling_x[n]);
                    }
                    if (b > 0) {
                        add(n - static_cast<std::size_t>(width), coupling_z[n - static_cast<std::size_t>(width)]);
                    }
                    if (b < grid.cells_z) {
                        add(n + static_cast<std::size_t>(width), coupling_z[n]);
                    }
                    next_numerator[n]   = num / total;
                    next_denominator[n] = den / total;
                }
            }
            std::swap(numerator, next_numerator);
            std::swap(denominator, next_denominator);
        }
    }

    out.curvature.assign(nodes, 0.0);
    out.flatness.assign(nodes, 1.0);
    for (std::size_t n = 0; n < nodes; ++n) {
        out.curvature[n] = (denominator[n] > 0.0) ? (numerator[n] / denominator[n]) : 0.0;
        out.flatness[n]  = get_flatness(out.curvature[n], parameters);
    }
}

}
