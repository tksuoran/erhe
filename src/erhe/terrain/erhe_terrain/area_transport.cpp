#include "erhe_terrain/area_transport.hpp"
#include "erhe_terrain/cosine_transform.hpp"
#include "erhe_terrain/terrain_log.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <utility>

namespace erhe::terrain {

auto c_str(const Transport_iteration iteration) -> const char*
{
    switch (iteration) {
        case Transport_iteration::newton:      return "newton";
        case Transport_iteration::fixed_point: return "fixed_point";
        default:                               return "?";
    }
}

auto is_valid_density_grid(const std::span<const double> densities, const int cells_x, const int cells_z) -> bool
{
    if ((cells_x < 1) || (cells_z < 1)) {
        return false;
    }
    if (densities.size() != (static_cast<std::size_t>(cells_x) * static_cast<std::size_t>(cells_z))) {
        return false;
    }
    for (const double density : densities) {
        if (!std::isfinite(density) || !(density > 0.0)) {
            return false;
        }
    }
    return true;
}

namespace {

constexpr double linear_tolerance  = 1.0e-2;
constexpr int    linear_iterations = 100;
constexpr int    line_search_steps = 30;
// The equation is solved once its error is this share of the tolerance: the map's error is then the discretization's.
constexpr double equation_share    = 0.1;
// The largest factor of one defect correction of a cell's target.
constexpr double max_correction    = 2.0;
// The floor: a triangle keeps more than this share of the lesser of its due area and its plan area.
constexpr double min_area_share    = 0.1;
// The relaxation's rounds: the neighbourhood radius in cells doubles from 1 up to this.
constexpr int    max_relax_radius  = 32;
// The last resort's share of the largest scale that keeps every triangle over the floor.
constexpr double last_resort_share = 0.9;

class Grid
{
public:
    int x{0};
    int z{0};

    [[nodiscard]] auto cells() const -> std::size_t
    {
        return static_cast<std::size_t>(x) * static_cast<std::size_t>(z);
    }
    [[nodiscard]] auto nodes() const -> std::size_t
    {
        return static_cast<std::size_t>(x + 1) * static_cast<std::size_t>(z + 1);
    }
    [[nodiscard]] auto cell(const int i, const int j) const -> std::size_t
    {
        return (static_cast<std::size_t>(j) * static_cast<std::size_t>(x)) + static_cast<std::size_t>(i);
    }
    [[nodiscard]] auto node(const int a, const int b) const -> std::size_t
    {
        return (static_cast<std::size_t>(b) * static_cast<std::size_t>(x + 1)) + static_cast<std::size_t>(a);
    }
};

// The Hessian of u = (x^2 + z^2) / 2 + v at a cell: compact second differences, the mixed one over the diagonals.
class Cell_hessian
{
public:
    double xx{1.0};
    double zz{1.0};
    double xz{0.0};

    [[nodiscard]] auto det() const -> double
    {
        return (xx * zz) - (xz * xz);
    }
    [[nodiscard]] auto is_positive_definite() const -> bool
    {
        return (xx > 0.0) && (det() > 0.0);
    }
};

// The second differences of v at a cell, with even reflection at the sides.
[[nodiscard]] auto get_second_differences(const Grid grid, const std::span<const double> v, const int i, const int j) -> Cell_hessian
{
    const int    i0 = std::max(i - 1, 0);
    const int    i1 = std::min(i + 1, grid.x - 1);
    const int    j0 = std::max(j - 1, 0);
    const int    j1 = std::min(j + 1, grid.z - 1);
    const double center = v[grid.cell(i, j)];
    return Cell_hessian{
        .xx = (v[grid.cell(i0, j)] - (2.0 * center)) + v[grid.cell(i1, j)],
        .zz = (v[grid.cell(i, j0)] - (2.0 * center)) + v[grid.cell(i, j1)],
        .xz = 0.25 * ((v[grid.cell(i1, j1)] - v[grid.cell(i1, j0)]) - (v[grid.cell(i0, j1)] - v[grid.cell(i0, j0)]))
    };
}

[[nodiscard]] auto get_cell_hessian(const Grid grid, const std::span<const double> v, const int i, const int j) -> Cell_hessian
{
    Cell_hessian h = get_second_differences(grid, v, i, j);
    h.xx += 1.0;
    h.zz += 1.0;
    return h;
}

// The displacement of each grid point: the gradient of v, averaged over the cells around it, with even reflection.
void make_node_displacements(const Grid grid, const std::span<const double> v, const std::span<glm::dvec2> out)
{
    const auto at = [&](const int i, const int j) -> double {
        return v[grid.cell(std::clamp(i, 0, grid.x - 1), std::clamp(j, 0, grid.z - 1))];
    };
    for (int b = 0; b <= grid.z; ++b) {
        for (int a = 0; a <= grid.x; ++a) {
            const double v00 = at(a - 1, b - 1);
            const double v10 = at(a,     b - 1);
            const double v01 = at(a - 1, b);
            const double v11 = at(a,     b);
            out[grid.node(a, b)] = glm::dvec2{
                0.5 * ((v10 - v00) + (v11 - v01)),
                0.5 * ((v01 - v00) + (v11 - v10))
            };
        }
    }
}

// Twice the signed image areas of the two triangles of a quad, split by its diagonal from (i, j) to (i + 1, j + 1).
void get_triangle_areas(const Grid grid, const std::span<const glm::dvec2> nodes, const int i, const int j, double& out_a, double& out_b)
{
    const glm::dvec2 p00 = glm::dvec2{0.0, 0.0} + nodes[grid.node(i,     j)];
    const glm::dvec2 p10 = glm::dvec2{1.0, 0.0} + nodes[grid.node(i + 1, j)];
    const glm::dvec2 p01 = glm::dvec2{0.0, 1.0} + nodes[grid.node(i,     j + 1)];
    const glm::dvec2 p11 = glm::dvec2{1.0, 1.0} + nodes[grid.node(i + 1, j + 1)];
    const glm::dvec2 e11 = p11 - p00;
    const glm::dvec2 e01 = p01 - p00;
    const glm::dvec2 e10 = p10 - p00;
    out_a = (e11.x * e01.y) - (e11.y * e01.x); // (00, 01, 11)
    out_b = (e10.x * e11.y) - (e10.y * e11.x); // (00, 11, 10)
}

// targets: the cells' texture areas in cell units, summing to the cell count.
[[nodiscard]] auto measure_error(const Grid grid, const std::span<const double> targets, const std::span<const glm::dvec2> nodes) -> Area_error
{
    Area_error  error{};
    double      sum_squares = 0.0;
    for (int j = 0; j < grid.z; ++j) {
        for (int i = 0; i < grid.x; ++i) {
            const double target = targets[grid.cell(i, j)];
            double       a      = 0.0;
            double       b      = 0.0;
            get_triangle_areas(grid, nodes, i, j, a, b);
            // A triangle's target is half its cell's: twice the area against the cell target.
            for (const double twice_area : {a, b}) {
                if (!(twice_area > 0.0)) {
                    ++error.folded_triangle_count;
                    continue;
                }
                const double log_ratio = std::log(twice_area / target);
                error.max_abs_log = std::max(error.max_abs_log, std::abs(log_ratio));
                sum_squares += log_ratio * log_ratio;
            }
            const double quad_area = 0.5 * (a + b);
            const double quad_log  = (quad_area > 0.0) ? std::abs(std::log(quad_area / target)) : std::numeric_limits<double>::infinity();
            error.max_abs_quad_log = std::max(error.max_abs_quad_log, quad_log);
        }
    }
    if (error.folded_triangle_count > 0) {
        error.max_abs_log = std::numeric_limits<double>::infinity();
        error.rms_log     = std::numeric_limits<double>::infinity();
    } else {
        error.rms_log = std::sqrt(sum_squares / static_cast<double>(2 * grid.cells()));
    }
    return error;
}

// Twice the floor of a triangle of a cell of this target: the identity map (twice area 1) is always over it.
[[nodiscard]] auto get_twice_area_floor(const double target) -> double
{
    return min_area_share * std::min(target, 1.0);
}

// Marks each cell with a triangle at or under the floor (1, else 0); returns their count.
[[nodiscard]] auto mark_invalid_cells(
    const Grid                        grid,
    const std::span<const double>     targets,
    const std::span<const glm::dvec2> nodes,
    const std::span<std::uint8_t>     out_marks
) -> int
{
    int count = 0;
    for (int j = 0; j < grid.z; ++j) {
        for (int i = 0; i < grid.x; ++i) {
            double a = 0.0;
            double b = 0.0;
            get_triangle_areas(grid, nodes, i, j, a, b);
            const double floor   = get_twice_area_floor(targets[grid.cell(i, j)]);
            const bool   invalid = !(a > floor) || !(b > floor);
            out_marks[grid.cell(i, j)] = invalid ? 1 : 0;
            count += invalid ? 1 : 0;
        }
    }
    return count;
}

[[nodiscard]] auto is_valid_map(const Grid grid, const std::span<const double> targets, const std::span<const glm::dvec2> nodes) -> bool
{
    for (int j = 0; j < grid.z; ++j) {
        for (int i = 0; i < grid.x; ++i) {
            double a = 0.0;
            double b = 0.0;
            get_triangle_areas(grid, nodes, i, j, a, b);
            const double floor = get_twice_area_floor(targets[grid.cell(i, j)]);
            if (!(a > floor) || !(b > floor)) {
                return false;
            }
        }
    }
    return true;
}

// The largest t in (0, 1] for which 1 + b t + c t^2 stays over the floor on [0, t): g(0) = 1 - floor > 0.
[[nodiscard]] auto get_first_crossing(const double g0, const double b, const double c) -> double
{
    double root = std::numeric_limits<double>::infinity();
    if (c == 0.0) {
        if (b < 0.0) {
            root = g0 / -b;
        }
    } else {
        const double discriminant = (b * b) - (4.0 * c * g0);
        if (discriminant >= 0.0) {
            const double s  = std::sqrt(discriminant);
            // Both roots without cancellation; g0 > 0, so a positive root exists when c < 0 or b < 0.
            const double q  = -0.5 * (b + ((b >= 0.0) ? s : -s));
            const double r0 = q / c;
            const double r1 = (q != 0.0) ? (g0 / q) : std::numeric_limits<double>::infinity();
            for (const double r : {r0, r1}) {
                if (r > 0.0) {
                    root = std::min(root, r);
                }
            }
        }
    }
    return std::min(root, 1.0);
}

// The densities scaled so they sum to the cell count: the texture area of each cell in cell units.
void normalize_targets(const std::span<double> values)
{
    double sum = 0.0;
    for (const double value : values) {
        sum += value;
    }
    const double scale = static_cast<double>(values.size()) / sum;
    for (double& value : values) {
        value = value * scale;
    }
}

[[nodiscard]] auto dot(const std::span<const double> a, const std::span<const double> b) -> double
{
    double sum = 0.0;
    for (std::size_t n = 0; n < a.size(); ++n) {
        sum += a[n] * b[n];
    }
    return sum;
}

// Solves L v = rhs - mean(rhs) for v of mean zero; L, the five point Laplacian with even reflection, is diagonal in the
// cosine basis.
class Poisson_solver
{
public:
    explicit Poisson_solver(const Grid grid)
        : m_grid       {grid}
        , m_transform_x{static_cast<std::size_t>(grid.x)}
        , m_transform_z{static_cast<std::size_t>(grid.z)}
        , m_line_in    (static_cast<std::size_t>(std::max(grid.x, grid.z)))
        , m_line_out   (static_cast<std::size_t>(std::max(grid.x, grid.z)))
        , m_second_x   (static_cast<std::size_t>(grid.x))
        , m_second_z   (static_cast<std::size_t>(grid.z))
    {
        const auto fill = [](const int count, std::vector<double>& second) {
            for (int k = 0; k < count; ++k) {
                second[static_cast<std::size_t>(k)] = (2.0 * std::cos(std::numbers::pi * static_cast<double>(k) / static_cast<double>(count))) - 2.0;
            }
        };
        fill(grid.x, m_second_x);
        fill(grid.z, m_second_z);
    }

    // rhs and out may be the same buffer; spectrum is scratch of the cell count.
    void solve(const std::span<const double> rhs, const std::span<double> spectrum, const std::span<double> out)
    {
        const Grid        grid = m_grid;
        const std::size_t nx   = static_cast<std::size_t>(grid.x);
        const std::size_t nz   = static_cast<std::size_t>(grid.z);
        for (std::size_t j = 0; j < nz; ++j) {
            m_transform_x.forward(rhs.subspan(j * nx, nx), spectrum.subspan(j * nx, nx));
        }
        const std::span<double> line_in  = std::span<double>{m_line_in}.first(nz);
        const std::span<double> line_out = std::span<double>{m_line_out}.first(nz);
        for (std::size_t kx = 0; kx < nx; ++kx) {
            for (std::size_t j = 0; j < nz; ++j) {
                line_in[j] = spectrum[(j * nx) + kx];
            }
            m_transform_z.forward(line_in, line_out);
            for (std::size_t kz = 0; kz < nz; ++kz) {
                const double eigenvalue = m_second_x[kx] + m_second_z[kz];
                line_out[kz] = ((kx == 0) && (kz == 0)) ? 0.0 : (line_out[kz] / eigenvalue);
            }
            m_transform_z.inverse(line_out, line_in);
            for (std::size_t j = 0; j < nz; ++j) {
                spectrum[(j * nx) + kx] = line_in[j];
            }
        }
        for (std::size_t j = 0; j < nz; ++j) {
            m_transform_x.inverse(spectrum.subspan(j * nx, nx), out.subspan(j * nx, nx));
        }
    }

private:
    Grid                m_grid;
    Cosine_transform    m_transform_x;
    Cosine_transform    m_transform_z;
    std::vector<double> m_line_in;
    std::vector<double> m_line_out;
    std::vector<double> m_second_x; // eigenvalues of the second difference
    std::vector<double> m_second_z;
};

class Level
{
public:
    Grid                grid;
    std::vector<double> densities; // restricted, before normalization
    std::vector<double> targets;
};

// The cells of a coarser axis: an odd count n gives (n + 1) / 2 cells of n / ((n + 1) / 2) fine cells each.
[[nodiscard]] auto get_coarse_count(const int fine_count) -> int
{
    return (fine_count + 1) / 2;
}

// The coarse cells cover the fine axis exactly: coarse cell k spans [k r, (k + 1) r] in fine cells, r = fine / coarse.
void restrict_densities(const Level& fine, Level& coarse)
{
    coarse.grid = Grid{.x = get_coarse_count(fine.grid.x), .z = get_coarse_count(fine.grid.z)};
    coarse.densities.resize(coarse.grid.cells());
    const double rx = static_cast<double>(fine.grid.x) / static_cast<double>(coarse.grid.x);
    const double rz = static_cast<double>(fine.grid.z) / static_cast<double>(coarse.grid.z);
    // The overlap of fine cell f with [begin, end]; the range of fine cells a coarse cell overlaps.
    const auto overlap = [](const int f, const double begin, const double end) -> double {
        return std::min(static_cast<double>(f + 1), end) - std::max(static_cast<double>(f), begin);
    };
    const auto span_of = [](const int k, const double r, const int fine_count, int& out_first, int& out_last) {
        out_first = static_cast<int>(std::floor(static_cast<double>(k) * r));
        out_last  = std::min(static_cast<int>(std::ceil(static_cast<double>(k + 1) * r)) - 1, fine_count - 1);
    };
    const double inverse_area = 1.0 / (rx * rz);
    for (int j = 0; j < coarse.grid.z; ++j) {
        int          fj0     = 0;
        int          fj1     = 0;
        const double z_begin = static_cast<double>(j) * rz;
        const double z_end   = static_cast<double>(j + 1) * rz;
        span_of(j, rz, fine.grid.z, fj0, fj1);
        for (int i = 0; i < coarse.grid.x; ++i) {
            int          fi0     = 0;
            int          fi1     = 0;
            const double x_begin = static_cast<double>(i) * rx;
            const double x_end   = static_cast<double>(i + 1) * rx;
            span_of(i, rx, fine.grid.x, fi0, fi1);
            double sum = 0.0;
            for (int fj = fj0; fj <= fj1; ++fj) {
                double row = 0.0;
                for (int fi = fi0; fi <= fi1; ++fi) {
                    row += overlap(fi, x_begin, x_end) * fine.densities[fine.grid.cell(fi, fj)];
                }
                sum += overlap(fj, z_begin, z_end) * row;
            }
            coarse.densities[coarse.grid.cell(i, j)] = inverse_area * sum;
        }
    }
}

// v of the fine grid from v of the coarse one: the quadratic B-spline whose control points are the coarse v at the coarse
// cell centres, at the fine cell centres, scaled by the product of the axis ratios (u scales with the cell size squared).
void prolong(const Grid coarse, const std::span<const double> v_coarse, const Grid fine, const std::span<double> v_fine)
{
    const double rx = static_cast<double>(fine.x) / static_cast<double>(coarse.x);
    const double rz = static_cast<double>(fine.z) / static_cast<double>(coarse.z);
    // The three control points around a fine cell centre and their weights; the sides reflect the control points.
    const auto split = [](const int fine_index, const double r, const int coarse_count, int (&out_index)[3], double (&out_weight)[3]) {
        const double position = ((static_cast<double>(fine_index) + 0.5) / r) - 0.5; // in coarse cells from the first centre
        const double nearest  = std::floor(position + 0.5);
        const double t        = position - nearest;
        const int    middle   = static_cast<int>(nearest);
        out_weight[0] = 0.5 * (t - 0.5) * (t - 0.5);
        out_weight[1] = 0.75 - (t * t);
        out_weight[2] = 0.5 * (t + 0.5) * (t + 0.5);
        for (int k = 0; k < 3; ++k) {
            const int index = middle - 1 + k;
            out_index[k] = (index < 0) ? (-1 - index) : (index >= coarse_count) ? ((2 * coarse_count) - 1 - index) : index;
        }
    };
    const double scale = rx * rz;
    for (int j = 0; j < fine.z; ++j) {
        int    jz[3];
        double wz[3];
        split(j, rz, coarse.z, jz, wz);
        for (int i = 0; i < fine.x; ++i) {
            int    ix[3];
            double wx[3];
            split(i, rx, coarse.x, ix, wx);
            double sum = 0.0;
            for (int b = 0; b < 3; ++b) {
                const double row = ((wx[0] * v_coarse[coarse.cell(ix[0], jz[b])]) + (wx[1] * v_coarse[coarse.cell(ix[1], jz[b])])) + (wx[2] * v_coarse[coarse.cell(ix[2], jz[b])]);
                sum += wz[b] * row;
            }
            v_fine[fine.cell(i, j)] = scale * sum;
        }
    }
}

// Buffers of the finest size, used by every level through prefixes.
class Work
{
public:
    explicit Work(const Grid finest)
    {
        const std::size_t cells = finest.cells();
        const std::size_t nodes = finest.nodes();
        v_a     .resize(cells);
        v_b     .resize(cells);
        v_best  .resize(cells);
        equation.resize(cells);
        spectrum.resize(cells);
        node_a  .resize(nodes);
        node_b  .resize(nodes);
        marks   .resize(cells);
        region  .resize(cells);
        for (std::vector<double>& buffer : linear) {
            buffer.resize(cells);
        }
    }

    std::vector<double>     v_a;
    std::vector<double>     v_b;
    std::vector<double>     v_best;
    std::vector<double>     equation;
    std::vector<double>     spectrum;
    std::vector<glm::dvec2> node_a;
    std::vector<glm::dvec2> node_b;
    std::vector<std::uint8_t> marks;  // relaxation: cells with a triangle under the floor
    std::vector<std::uint8_t> region; // relaxation: the neighbourhood, then whether a cell's v changed
    std::vector<double>     linear[7]; // newton: the residual and the inner solve; fixed point: the right hand side
};

class Level_solver
{
public:
    Level_solver(const Level& level, Work& work)
        : m_grid   {level.grid}
        , m_targets {level.targets}
        , m_equation{std::span<double>{work.equation}.first(level.grid.cells())}
        , m_poisson {level.grid}
        , m_work    {work}
    {
        std::copy(m_targets.begin(), m_targets.end(), m_equation.begin());
    }

    // Defect correction: scales each cell's equation target by its target over the area of its image quad.
    void correct_equation(const std::span<const double> v)
    {
        const std::span<glm::dvec2> node = nodes(m_work.node_a);
        make_node_displacements(m_grid, v, node);
        for (int j = 0; j < m_grid.z; ++j) {
            for (int i = 0; i < m_grid.x; ++i) {
                double a = 0.0;
                double b = 0.0;
                get_triangle_areas(m_grid, node, i, j, a, b);
                const double area  = 0.5 * (a + b);
                const double ratio = (area > 0.0) ? (m_targets[m_grid.cell(i, j)] / area) : max_correction;
                double&      equation = m_equation[m_grid.cell(i, j)];
                equation = equation * std::clamp(ratio, 1.0 / max_correction, max_correction);
            }
        }
        normalize_targets(m_equation);
    }

    // Iterates the equation until solved or the iteration limit; false when cancelled.
    [[nodiscard]] auto converge(
        std::vector<double>*&       v,
        std::vector<double>*&       v_spare,
        const Transport_parameters& parameters,
        Transport_progress          progress,
        Transport_level_report&     report
    ) -> bool
    {
        while ((report.iterations < parameters.max_iterations_per_level) && (equation_error(cells(*v)) > (equation_share * parameters.tolerance))) {
            progress.iteration = report.iterations;
            if (parameters.cancel_requested && parameters.cancel_requested(progress)) {
                return false;
            }
            if (parameters.iteration == Transport_iteration::newton) {
                if (!newton_step(v, v_spare, report.linear_iterations)) {
                    return true;
                }
            } else if (!fixed_point_step(v, v_spare)) {
                return true;
            }
            ++report.iterations;
        }
        return true;
    }

    // Solves the equation, then corrects its targets while the area error of the map falls; returns the error of v.
    [[nodiscard]] auto solve(
        std::vector<double>*&       v,
        std::vector<double>*&       v_spare,
        const Transport_parameters& parameters,
        const Transport_progress    progress,
        Transport_level_report&     report,
        bool&                       out_cancelled
    ) -> Area_error
    {
        const std::span<double> best = cells(m_work.v_best);
        std::copy(cells(*v).begin(), cells(*v).end(), best.begin());
        Area_error best_error = report.start_error;
        while (best_error.max_abs_log > parameters.tolerance) {
            if (!converge(v, v_spare, parameters, progress, report)) {
                out_cancelled = true;
                break;
            }
            const Area_error error = measure(cells(*v));
            if (!(error.max_abs_log < best_error.max_abs_log)) {
                break;
            }
            best_error = error;
            std::copy(cells(*v).begin(), cells(*v).end(), best.begin());
            if (report.iterations >= parameters.max_iterations_per_level) {
                break;
            }
            correct_equation(cells(*v));
            ++report.corrections;
        }
        std::copy(best.begin(), best.end(), cells(*v).begin());
        report.tolerance_reached = (best_error.max_abs_log <= parameters.tolerance);
        return best_error;
    }

    [[nodiscard]] auto cells(std::vector<double>& buffer) const -> std::span<double>
    {
        return std::span<double>{buffer}.first(m_grid.cells());
    }
    [[nodiscard]] auto nodes(std::vector<glm::dvec2>& buffer) const -> std::span<glm::dvec2>
    {
        return std::span<glm::dvec2>{buffer}.first(m_grid.nodes());
    }

    // One fixed point step of Benamou, Froese and Oberman: L v_new = sqrt(|H(u)|^2 + 2 target) - 2. False, v kept,
    // when the new map has a triangle under the floor.
    [[nodiscard]] auto fixed_point_step(std::vector<double>*& v, std::vector<double>*& v_spare) -> bool
    {
        const std::span<const double> current = cells(*v);
        const std::span<double>       rhs     = cells(m_work.linear[0]);
        for (int j = 0; j < m_grid.z; ++j) {
            for (int i = 0; i < m_grid.x; ++i) {
                const Cell_hessian h      = get_cell_hessian(m_grid, current, i, j);
                const double       square = (h.xx * h.xx) + (h.zz * h.zz) + (2.0 * h.xz * h.xz) + (2.0 * m_equation[m_grid.cell(i, j)]);
                rhs[m_grid.cell(i, j)] = std::sqrt(square) - 2.0;
            }
        }
        m_poisson.solve(rhs, cells(m_work.spectrum), cells(*v_spare));
        const std::span<glm::dvec2> node = nodes(m_work.node_a);
        make_node_displacements(m_grid, cells(*v_spare), node);
        if (!is_valid_map(m_grid, m_targets, node)) {
            return false;
        }
        std::swap(v, v_spare);
        return true;
    }

    // Makes the map of v keep every triangle over the floor (doc/erhe/terrain.md "Relaxation").
    void relax(const std::span<double> v, const std::span<double> scratch, Transport_level_report& report)
    {
        constexpr std::uint8_t in_region = 1;
        constexpr std::uint8_t changed   = 2;
        constexpr std::uint8_t near_row  = 4;
        const std::span<glm::dvec2>   node   = nodes(m_work.node_a);
        const std::span<std::uint8_t> marks  = std::span<std::uint8_t>{m_work.marks}.first(m_grid.cells());
        const std::span<std::uint8_t> region = std::span<std::uint8_t>{m_work.region}.first(m_grid.cells());
        make_node_displacements(m_grid, v, node);
        int invalid = mark_invalid_cells(m_grid, m_targets, node, marks);
        report.relaxed_cells    = 0;
        report.relaxation_scale = 1.0;
        if (invalid == 0) {
            return;
        }
        std::fill(region.begin(), region.end(), std::uint8_t{0});
        const auto at = [&](const int i, const int j) -> double {
            return v[m_grid.cell(std::clamp(i, 0, m_grid.x - 1), std::clamp(j, 0, m_grid.z - 1))];
        };
        for (int radius = 1; (radius <= max_relax_radius) && (invalid > 0); radius = 2 * radius) {
            // The neighbourhood: cells within radius (in both axes) of a marked cell: a sliding window along rows, then
            // along columns.
            for (int j = 0; j < m_grid.z; ++j) {
                int count = 0;
                for (int k = 0; k < std::min(radius, m_grid.x); ++k) {
                    count += (marks[m_grid.cell(k, j)] != 0) ? 1 : 0;
                }
                for (int i = 0; i < m_grid.x; ++i) {
                    if ((i + radius) < m_grid.x) {
                        count += (marks[m_grid.cell(i + radius, j)] != 0) ? 1 : 0;
                    }
                    if ((i - radius - 1) >= 0) {
                        count -= (marks[m_grid.cell(i - radius - 1, j)] != 0) ? 1 : 0;
                    }
                    std::uint8_t& flags = region[m_grid.cell(i, j)];
                    flags = static_cast<std::uint8_t>((flags & changed) | ((count > 0) ? near_row : 0));
                }
            }
            for (int i = 0; i < m_grid.x; ++i) {
                int count = 0;
                for (int k = 0; k < std::min(radius, m_grid.z); ++k) {
                    count += ((region[m_grid.cell(i, k)] & near_row) != 0) ? 1 : 0;
                }
                for (int j = 0; j < m_grid.z; ++j) {
                    if ((j + radius) < m_grid.z) {
                        count += ((region[m_grid.cell(i, j + radius)] & near_row) != 0) ? 1 : 0;
                    }
                    if ((j - radius - 1) >= 0) {
                        count -= ((region[m_grid.cell(i, j - radius - 1)] & near_row) != 0) ? 1 : 0;
                    }
                    if (count > 0) {
                        region[m_grid.cell(i, j)] |= in_region;
                    }
                }
            }
            // Jacobi sweeps of the mean of the four neighbours, with the sides' even reflection, over the neighbourhood.
            for (int sweep = 0; sweep < (2 * radius); ++sweep) {
                for (int j = 0; j < m_grid.z; ++j) {
                    for (int i = 0; i < m_grid.x; ++i) {
                        if ((region[m_grid.cell(i, j)] & in_region) != 0) {
                            scratch[m_grid.cell(i, j)] = 0.25 * ((at(i - 1, j) + at(i + 1, j)) + (at(i, j - 1) + at(i, j + 1)));
                        }
                    }
                }
                for (std::size_t n = 0; n < region.size(); ++n) {
                    if ((region[n] & in_region) != 0) {
                        v[n] = scratch[n];
                        region[n] = static_cast<std::uint8_t>(changed | (region[n] & near_row));
                    }
                }
            }
            for (std::uint8_t& flags : region) {
                flags = static_cast<std::uint8_t>(flags & changed);
            }
            make_node_displacements(m_grid, v, node);
            invalid = mark_invalid_cells(m_grid, m_targets, node, marks);
        }
        for (const std::uint8_t flags : region) {
            report.relaxed_cells += ((flags & changed) != 0) ? 1 : 0;
        }
        if (invalid == 0) {
            return;
        }

        // The last resort: v scaled by t, each triangle's twice area 1 + b t + c t^2; t = 0 is the identity.
        double t = 1.0;
        for (int j = 0; j < m_grid.z; ++j) {
            for (int i = 0; i < m_grid.x; ++i) {
                const glm::dvec2 d00 = node[m_grid.node(i,     j)];
                const glm::dvec2 d10 = node[m_grid.node(i + 1, j)];
                const glm::dvec2 d01 = node[m_grid.node(i,     j + 1)];
                const glm::dvec2 d11 = node[m_grid.node(i + 1, j + 1)];
                const glm::dvec2 e11{1.0, 1.0};
                const glm::dvec2 e01{0.0, 1.0};
                const glm::dvec2 e10{1.0, 0.0};
                const glm::dvec2 f11 = d11 - d00;
                const glm::dvec2 f01 = d01 - d00;
                const glm::dvec2 f10 = d10 - d00;
                const auto cross = [](const glm::dvec2 p, const glm::dvec2 q) -> double {
                    return (p.x * q.y) - (p.y * q.x);
                };
                const double g0 = 1.0 - get_twice_area_floor(m_targets[m_grid.cell(i, j)]);
                t = std::min(t, get_first_crossing(g0, cross(e11, f01) + cross(f11, e01), cross(f11, f01))); // (00, 01, 11)
                t = std::min(t, get_first_crossing(g0, cross(e10, f11) + cross(f10, e11), cross(f10, f11))); // (00, 11, 10)
            }
        }
        t = last_resort_share * t;
        // Halving covers rounding at the crossing; t reaches 0, the identity, after finitely many halvings.
        std::copy(v.begin(), v.end(), scratch.begin());
        while (true) {
            for (std::size_t n = 0; n < v.size(); ++n) {
                v[n] = t * scratch[n];
            }
            make_node_displacements(m_grid, v, node);
            if (is_valid_map(m_grid, m_targets, node)) {
                break;
            }
            t = 0.5 * t;
        }
        report.relaxed_cells    = static_cast<int>(m_grid.cells());
        report.relaxation_scale = t;
    }

    // out = J delta, J the derivative of the cell determinants at v.
    void apply_jacobian(const std::span<const double> delta, const std::span<double> out)
    {
        const std::span<const double> current = m_current;
        for (int j = 0; j < m_grid.z; ++j) {
            for (int i = 0; i < m_grid.x; ++i) {
                const Cell_hessian h = get_cell_hessian(m_grid, current, i, j);
                const Cell_hessian d = get_second_differences(m_grid, delta, i, j);
                out[m_grid.cell(i, j)] = (h.zz * d.xx) + (h.xx * d.zz) - (2.0 * h.xz * d.xz);
            }
        }
        // The residual has sum zero: project the image onto that space too.
        double sum = 0.0;
        for (const double value : out) {
            sum += value;
        }
        const double mean = sum / static_cast<double>(out.size());
        for (double& value : out) {
            value -= mean;
        }
    }

    // The residual scale * target - det, scale making its sum zero, and its norm; infinity where the Hessian is not
    // positive definite.
    [[nodiscard]] auto residual_norm(const std::span<const double> v, const std::span<double> out_residual) const -> double
    {
        double det_sum = 0.0;
        for (int j = 0; j < m_grid.z; ++j) {
            for (int i = 0; i < m_grid.x; ++i) {
                const Cell_hessian h = get_cell_hessian(m_grid, v, i, j);
                if (!h.is_positive_definite()) {
                    return std::numeric_limits<double>::infinity();
                }
                out_residual[m_grid.cell(i, j)] = h.det();
                det_sum += h.det();
            }
        }
        const double scale = det_sum / static_cast<double>(m_grid.cells());
        double       sum   = 0.0;
        for (std::size_t n = 0; n < out_residual.size(); ++n) {
            const double r = (scale * m_equation[n]) - out_residual[n];
            out_residual[n] = r;
            sum += r * r;
        }
        return std::sqrt(sum);
    }

    // The largest |log(det / (scale * target))|; infinity where the Hessian is not positive definite.
    [[nodiscard]] auto equation_error(const std::span<const double> v) const -> double
    {
        double det_sum = 0.0;
        double largest = 0.0;
        double least   = std::numeric_limits<double>::infinity();
        for (int j = 0; j < m_grid.z; ++j) {
            for (int i = 0; i < m_grid.x; ++i) {
                const Cell_hessian h = get_cell_hessian(m_grid, v, i, j);
                if (!h.is_positive_definite()) {
                    return std::numeric_limits<double>::infinity();
                }
                const double ratio = h.det() / m_equation[m_grid.cell(i, j)];
                det_sum += h.det();
                largest = std::max(largest, ratio);
                least   = std::min(least, ratio);
            }
        }
        const double scale = det_sum / static_cast<double>(m_grid.cells());
        return std::max(std::log(largest / scale), std::log(scale / least));
    }

    // Preconditioned BiCGStab for J x = b, the Poisson solve as preconditioner; returns the iterations.
    [[nodiscard]] auto solve_linear(const std::span<const double> b, const std::span<double> x) -> int
    {
        const std::span<double> r     = cells(m_work.linear[1]);
        const std::span<double> r_hat = cells(m_work.linear[2]);
        const std::span<double> p     = cells(m_work.linear[3]);
        const std::span<double> v     = cells(m_work.linear[4]);
        const std::span<double> y     = cells(m_work.linear[5]);
        const std::span<double> t     = cells(m_work.linear[6]);
        const std::span<double> spectrum = cells(m_work.spectrum);
        std::fill(x.begin(), x.end(), 0.0);
        std::copy(b.begin(), b.end(), r.begin());
        std::copy(b.begin(), b.end(), r_hat.begin());
        std::fill(p.begin(), p.end(), 0.0);
        std::fill(v.begin(), v.end(), 0.0);
        const double b_norm = std::sqrt(dot(b, b));
        if (!(b_norm > 0.0)) {
            return 0;
        }
        double rho   = 1.0;
        double alpha = 1.0;
        double omega = 1.0;
        for (int iteration = 1; iteration <= linear_iterations; ++iteration) {
            const double rho_new = dot(r_hat, r);
            if (rho_new == 0.0) {
                return iteration;
            }
            const double beta = (rho_new / rho) * (alpha / omega);
            rho = rho_new;
            for (std::size_t n = 0; n < p.size(); ++n) {
                p[n] = r[n] + (beta * (p[n] - (omega * v[n])));
            }
            m_poisson.solve(p, spectrum, y);
            apply_jacobian(y, v);
            alpha = rho / dot(r_hat, v);
            for (std::size_t n = 0; n < x.size(); ++n) {
                x[n] += alpha * y[n];
                r[n] -= alpha * v[n];
            }
            if (std::sqrt(dot(r, r)) <= (linear_tolerance * b_norm)) {
                return iteration;
            }
            m_poisson.solve(r, spectrum, y);
            apply_jacobian(y, t);
            const double tt = dot(t, t);
            omega = (tt > 0.0) ? (dot(t, r) / tt) : 0.0;
            for (std::size_t n = 0; n < x.size(); ++n) {
                x[n] += omega * y[n];
                r[n] -= omega * t[n];
            }
            if ((std::sqrt(dot(r, r)) <= (linear_tolerance * b_norm)) || (omega == 0.0)) {
                return iteration;
            }
        }
        return linear_iterations;
    }

    // One damped Newton step: halves the step until the Hessian stays positive definite, every triangle stays over the
    // floor and the residual falls. False when no step does.
    [[nodiscard]] auto newton_step(std::vector<double>*& v, std::vector<double>*& v_spare, int& linear_count) -> bool
    {
        const std::span<double> current  = cells(*v);
        const std::span<double> residual = cells(m_work.linear[0]);
        const std::span<double> step     = cells(*v_spare);
        m_current = current;
        const double norm = residual_norm(current, residual);
        linear_count += solve_linear(residual, step);
        // The trial is written over v_spare: keep the step in the residual buffer.
        std::copy(step.begin(), step.end(), residual.begin());
        const std::span<double>     trial      = cells(*v_spare);
        const std::span<double>     scratch    = cells(m_work.linear[1]);
        const std::span<glm::dvec2> trial_node = nodes(m_work.node_a);
        double                      scale      = 1.0;
        for (int attempt = 0; attempt < line_search_steps; ++attempt) {
            for (std::size_t n = 0; n < trial.size(); ++n) {
                trial[n] = current[n] + (scale * residual[n]);
            }
            if (residual_norm(trial, scratch) < norm) {
                make_node_displacements(m_grid, trial, trial_node);
                if (is_valid_map(m_grid, m_targets, trial_node)) {
                    std::swap(v, v_spare);
                    return true;
                }
            }
            scale = 0.5 * scale;
        }
        return false;
    }

    [[nodiscard]] auto measure(const std::span<const double> v) -> Area_error
    {
        const std::span<glm::dvec2> node = nodes(m_work.node_a);
        make_node_displacements(m_grid, v, node);
        return measure_error(m_grid, m_targets, node);
    }

private:
    Grid                    m_grid;
    std::span<const double> m_targets;
    std::span<double>       m_equation; // the targets of the equation, after defect correction
    Poisson_solver          m_poisson;
    Work&                   m_work;
    std::span<const double> m_current; // v of the Jacobian
};

}

auto measure_area_error(
    const std::span<const double>     densities,
    const int                         cells_x,
    const int                         cells_z,
    const std::span<const glm::dvec2> displacements
) -> Area_error
{
    ERHE_VERIFY(is_valid_density_grid(densities, cells_x, cells_z));
    const Grid grid{.x = cells_x, .z = cells_z};
    ERHE_VERIFY(displacements.size() == grid.nodes());
    std::vector<double> targets{densities.begin(), densities.end()};
    normalize_targets(targets);
    return measure_error(grid, targets, displacements);
}

auto solve_area_transport(
    const std::span<const double> densities,
    const int                     cells_x,
    const int                     cells_z,
    const Transport_parameters&   parameters
) -> Transport_result
{
    ERHE_VERIFY(is_valid_density_grid(densities, cells_x, cells_z));
    ERHE_VERIFY((parameters.max_iterations_per_level >= 0) && (parameters.coarsest_cells >= 1));

    // Levels finest first: densities restricted by 2 x 2 means while both sides keep more cells than the coarsest.
    std::vector<Level> levels;
    levels.emplace_back();
    levels.back().grid      = Grid{.x = cells_x, .z = cells_z};
    levels.back().densities = std::vector<double>{densities.begin(), densities.end()};
    while ((levels.back().grid.x > parameters.coarsest_cells) && (levels.back().grid.z > parameters.coarsest_cells)) {
        Level coarse{};
        restrict_densities(levels.back(), coarse);
        levels.push_back(std::move(coarse));
    }
    for (Level& level : levels) {
        level.targets = level.densities;
        normalize_targets(level.targets);
        level.densities = std::vector<double>{};
    }
    std::reverse(levels.begin(), levels.end());

    const Grid finest = levels.back().grid;
    Work       work{finest};

    Transport_result result{};
    result.levels.resize(levels.size());
    std::vector<double>* v       = &work.v_a;
    std::vector<double>* v_spare = &work.v_b;
    std::fill(v->begin(), v->end(), 0.0);
    {
        const std::span<glm::dvec2> zero = std::span<glm::dvec2>{work.node_a}.first(finest.nodes());
        std::fill(zero.begin(), zero.end(), glm::dvec2{0.0, 0.0});
        result.planar_error = measure_error(finest, levels.back().targets, zero);
    }

    const int level_count = static_cast<int>(levels.size());
    for (int level_index = 0; level_index < level_count; ++level_index) {
        const Level&                                       level  = levels[static_cast<std::size_t>(level_index)];
        Transport_level_report&                            report = result.levels[static_cast<std::size_t>(level_index)];
        const std::chrono::steady_clock::time_point        start  = std::chrono::steady_clock::now();
        // Every level reports its start, also one that needs no iteration.
        const Transport_progress progress{.level_index = level_index, .level_count = level_count, .iteration = 0};
        if (parameters.cancel_requested && parameters.cancel_requested(progress)) {
            result.cancelled = true;
            return result;
        }
        if (level_index > 0) {
            const Grid coarse = levels[static_cast<std::size_t>(level_index - 1)].grid;
            prolong(coarse, std::span<const double>{*v}.first(coarse.cells()), level.grid, std::span<double>{*v_spare}.first(level.grid.cells()));
            std::swap(v, v_spare);
        }
        Level_solver solver{level, work};
        report.cells_x = level.grid.x;
        report.cells_z = level.grid.z;
        solver.relax(solver.cells(*v), solver.cells(*v_spare), report);
        result.relaxed_cells += report.relaxed_cells;
        result.last_resort_used = result.last_resort_used || (report.relaxation_scale < 1.0);
        report.start_error = solver.measure(solver.cells(*v));
        const Area_error error = solver.solve(v, v_spare, parameters, progress, report, result.cancelled);
        report.end_error = error;
        report.seconds   = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        log_terrain->debug(
            "area transport level {} ({} x {} cells, {}): {} relaxed (scale {}), {} iterations, {} inner, {} corrections, max log error {} -> {}, {:.3f} s",
            level_index, level.grid.x, level.grid.z, c_str(parameters.iteration), report.relaxed_cells, report.relaxation_scale, report.iterations,
            report.linear_iterations, report.corrections, report.start_error.max_abs_log, report.end_error.max_abs_log, report.seconds
        );
        if (result.cancelled) {
            return result;
        }
    }

    const Level& last = levels.back();
    result.displacements.resize(finest.nodes());
    make_node_displacements(finest, std::span<const double>{*v}.first(finest.cells()), result.displacements);
    result.error             = measure_error(finest, last.targets, result.displacements);
    result.tolerance_reached = (result.error.max_abs_log <= parameters.tolerance);
    return result;
}

}
