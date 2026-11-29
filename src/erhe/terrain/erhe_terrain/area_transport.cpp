#include "erhe_terrain/area_transport.hpp"
#include "erhe_terrain/cosine_transform.hpp"
#include "erhe_terrain/terrain_log.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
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

[[nodiscard]] auto has_fold(const Grid grid, const std::span<const glm::dvec2> nodes) -> bool
{
    for (int j = 0; j < grid.z; ++j) {
        for (int i = 0; i < grid.x; ++i) {
            double a = 0.0;
            double b = 0.0;
            get_triangle_areas(grid, nodes, i, j, a, b);
            if (!(a > 0.0) || !(b > 0.0)) {
                return true;
            }
        }
    }
    return false;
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

// 2 x 2 means; an odd side repeats its last cell, so the coarse grid covers one fine cell more.
void restrict_densities(const Level& fine, Level& coarse)
{
    coarse.grid = Grid{.x = (fine.grid.x + 1) / 2, .z = (fine.grid.z + 1) / 2};
    coarse.densities.resize(coarse.grid.cells());
    for (int j = 0; j < coarse.grid.z; ++j) {
        const int j0 = 2 * j;
        const int j1 = std::min((2 * j) + 1, fine.grid.z - 1);
        for (int i = 0; i < coarse.grid.x; ++i) {
            const int i0 = 2 * i;
            const int i1 = std::min((2 * i) + 1, fine.grid.x - 1);
            coarse.densities[coarse.grid.cell(i, j)] = 0.25 * (
                (fine.densities[fine.grid.cell(i0, j0)] + fine.densities[fine.grid.cell(i1, j0)]) +
                (fine.densities[fine.grid.cell(i0, j1)] + fine.densities[fine.grid.cell(i1, j1)])
            );
        }
    }
}

// v of the fine grid from v of the coarse one: bilinear between coarse cell centres; u scales by 4 with the cell size.
void prolong(const Grid coarse, const std::span<const double> v_coarse, const Grid fine, const std::span<double> v_fine)
{
    const auto split = [](const int fine_index, const int coarse_count, int& out_i0, int& out_i1, double& out_w) {
        const int half = fine_index / 2;
        const int i0   = ((fine_index % 2) == 0) ? (half - 1) : half;
        out_w  = ((fine_index % 2) == 0) ? 0.75 : 0.25;
        out_i0 = std::clamp(i0,     0, coarse_count - 1);
        out_i1 = std::clamp(i0 + 1, 0, coarse_count - 1);
    };
    for (int j = 0; j < fine.z; ++j) {
        int    j0 = 0;
        int    j1 = 0;
        double wz = 0.0;
        split(j, coarse.z, j0, j1, wz);
        for (int i = 0; i < fine.x; ++i) {
            int    i0 = 0;
            int    i1 = 0;
            double wx = 0.0;
            split(i, coarse.x, i0, i1, wx);
            const double low  = ((1.0 - wx) * v_coarse[coarse.cell(i0, j0)]) + (wx * v_coarse[coarse.cell(i1, j0)]);
            const double high = ((1.0 - wx) * v_coarse[coarse.cell(i0, j1)]) + (wx * v_coarse[coarse.cell(i1, j1)]);
            v_fine[fine.cell(i, j)] = 4.0 * (((1.0 - wz) * low) + (wz * high));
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
            } else {
                fixed_point_step(v);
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

    // One fixed point step of Benamou, Froese and Oberman: L v_new = sqrt(|H(u)|^2 + 2 target) - 2.
    void fixed_point_step(std::vector<double>*& v)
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
        m_poisson.solve(rhs, cells(m_work.spectrum), cells(*v));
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

    // One damped Newton step: halves the step until the Hessian stays positive definite, no triangle folds and the
    // residual falls. False when no step does.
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
                if (!has_fold(m_grid, trial_node)) {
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
        if (level_index > 0) {
            const Grid coarse = levels[static_cast<std::size_t>(level_index - 1)].grid;
            prolong(coarse, std::span<const double>{*v}.first(coarse.cells()), level.grid, std::span<double>{*v_spare}.first(level.grid.cells()));
            std::swap(v, v_spare);
        }
        Level_solver solver{level, work};
        report.cells_x     = level.grid.x;
        report.cells_z     = level.grid.z;
        report.start_error = solver.measure(solver.cells(*v));
        const Transport_progress progress{.level_index = level_index, .level_count = level_count, .iteration = 0};
        const Area_error error = solver.solve(v, v_spare, parameters, progress, report, result.cancelled);
        report.end_error = error;
        report.seconds   = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        log_terrain->debug(
            "area transport level {} ({} x {} cells, {}): {} iterations, {} inner, {} corrections, max log error {} -> {}, {:.3f} s",
            level_index, level.grid.x, level.grid.z, c_str(parameters.iteration), report.iterations, report.linear_iterations, report.corrections,
            report.start_error.max_abs_log, report.end_error.max_abs_log, report.seconds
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
