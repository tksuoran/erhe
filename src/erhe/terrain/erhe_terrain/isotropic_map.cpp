#include "erhe_terrain/isotropic_map.hpp"
#include "erhe_terrain/terrain_log.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

namespace erhe::terrain {

auto is_valid_isotropic_map_parameters(const Isotropic_map_parameters& parameters) -> bool
{
    return
        std::isfinite(parameters.isotropy_weight) && (parameters.isotropy_weight >= 0.0) &&
        std::isfinite(parameters.tolerance) && (parameters.tolerance >= 0.0) &&
        (parameters.max_iterations_per_level >= 0) && (parameters.coarsest_cells >= 1) &&
        is_valid_curvature_parameters(parameters.curvature);
}

namespace {

constexpr double undrawn_weight        = 0.001; // of a quad the chunk mesh does not draw, against a drawn one
constexpr double barrier_onset         = 50.0; // (1 / s1^2 + 1 / s2^2) / 2 over which the barrier acts: s2 under about 0.1
constexpr double barrier_weight        = 1.0;
constexpr double linear_tolerance      = 1e-1; // relative residual of the conjugate gradient solve
constexpr int    max_linear_iterations = 400;
constexpr double step_fraction         = 0.9;  // of the largest step that keeps every triangle unfolded
constexpr double armijo_fraction       = 1e-4;
constexpr int    max_halvings          = 40;
constexpr double regularization        = 1e-8; // of each 2 x 2 diagonal block's mean eigenvalue
constexpr double energy_floor          = 1e-4; // per square metre, added to the energy in the convergence test

// The inverse of the rest edge matrix [[l1, a], [0, b]], so J = T D maps the rest triangle to the texture triangle.
class Rest_triangle
{
public:
    double d00     {0.0};
    double d01     {0.0};
    double d11     {0.0};
    double weight  {0.0}; // rest area times the drawn weight
    double isotropy{0.0}; // the isotropy weight times the flatness
};

[[nodiscard]] auto make_rest(const double l1, const double a, const double b) -> Rest_triangle
{
    return Rest_triangle{.d00 = 1.0 / l1, .d01 = -a / (l1 * b), .d11 = 1.0 / b, .weight = 0.5 * l1 * b, .isotropy = 0.0};
}

// From the three side lengths: l1 of edge 0-1, l2 of edge 0-2, l3 of edge 1-2 (Kahan's form of Heron's formula).
[[nodiscard]] auto make_rest_from_lengths(const double l1, const double l2, const double l3) -> Rest_triangle
{
    std::array<double, 3> sides{l1, l2, l3};
    std::sort(sides.begin(), sides.end(), [](const double x, const double y) { return x > y; });
    const double p = sides[0];
    const double q = sides[1];
    const double r = sides[2];
    const double product = (p + (q + r)) * (r - (p - q)) * (r + (p - q)) * (p + (q - r));
    const double area    = 0.25 * std::sqrt(std::max(product, 0.0));
    const double a       = ((l1 * l1) + (l2 * l2) - (l3 * l3)) / (2.0 * l1);
    return make_rest(l1, a, 2.0 * area / l1);
}

class Map_level
{
public:
    int                        x {0}; // cells
    int                        z {0};
    double                     sx{0.0}; // plan spacing of the grid points in metres
    double                     sz{0.0};
    std::vector<Rest_triangle> triangles;   // 2 per cell: (00, 11, 01), then (00, 10, 11)
    std::vector<double>        pin_weights; // per node
    double                     total_weight{0.0};

    [[nodiscard]] auto nodes() const -> std::size_t { return static_cast<std::size_t>(x + 1) * static_cast<std::size_t>(z + 1); }
    [[nodiscard]] auto node(const int a, const int b) const -> std::size_t
    {
        return (static_cast<std::size_t>(b) * static_cast<std::size_t>(x + 1)) + static_cast<std::size_t>(a);
    }
    [[nodiscard]] auto plan(const int a, const int b) const -> glm::dvec2
    {
        return glm::dvec2{static_cast<double>(a) * sx, static_cast<double>(b) * sz};
    }
    // The node indices of triangle t (0 or 1) of cell (i, j), in the order of the rest triangle.
    void get_corners(const int i, const int j, const int t, std::size_t out[3]) const
    {
        out[0] = node(i, j);
        out[1] = (t == 0) ? node(i + 1, j + 1) : node(i + 1, j);
        out[2] = (t == 0) ? node(i,     j + 1) : node(i + 1, j + 1);
    }
    // The plan edges 0-1 and 0-2 of triangle t as the columns of [[e1.x, e2.x], [e1.z, e2.z]].
    void get_plan_edges(const int t, double out[4]) const
    {
        out[0] = sx;
        out[1] = (t == 0) ? 0.0 : sx;
        out[2] = (t == 0) ? sz : 0.0;
        out[3] = sz;
    }
};

// The texture edge matrix T of a triangle (row major, rows u and v) from the node displacements.
void get_texture_edges(const Map_level& level, const std::span<const glm::dvec2> d, const int i, const int j, const int t, double out[4])
{
    std::size_t n[3];
    level.get_corners(i, j, t, n);
    level.get_plan_edges(t, out);
    const glm::dvec2 d1 = d[n[1]] - d[n[0]];
    const glm::dvec2 d2 = d[n[2]] - d[n[0]];
    out[0] += d1.x;
    out[1] += d2.x;
    out[2] += d1.y;
    out[3] += d2.y;
}

// J = T D, row major.
void get_jacobian(const double t[4], const Rest_triangle& rest, double out[4])
{
    out[0] = t[0] * rest.d00;
    out[1] = (t[0] * rest.d01) + (t[1] * rest.d11);
    out[2] = t[2] * rest.d00;
    out[3] = (t[2] * rest.d01) + (t[3] * rest.d11);
}

// The energy of a triangle as a function of n = |J|^2 and d = det J, with its derivatives.
class Triangle_terms
{
public:
    double value{0.0};
    double gn   {0.0};
    double gd   {0.0};
    double gnn  {0.0};
    double gnd  {0.0};
    double gdd  {0.0};
};

[[nodiscard]] auto get_terms(const double n, const double d, const Rest_triangle& rest) -> Triangle_terms
{
    Triangle_terms terms{};
    // Area: (log det)^2.
    const double log_d = std::log(d);
    terms.value = log_d * log_d;
    terms.gd    = 2.0 * log_d / d;
    terms.gdd   = (2.0 - (2.0 * log_d)) / (d * d);
    // Isotropy: (s1 - s2)^2 / (s1 s2) = n / d - 2.
    const double w = rest.isotropy;
    terms.value += w * ((n / d) - 2.0);
    terms.gn    += w / d;
    terms.gd    -= w * n / (d * d);
    terms.gnd   -= w / (d * d);
    terms.gdd   += 2.0 * w * n / (d * d * d);
    // Barrier: log(m / onset)^2 for m = (1 / s1^2 + 1 / s2^2) / 2 = n / (2 d^2) over the onset.
    const double m = n / (2.0 * d * d);
    if (m > barrier_onset) {
        const double l    = std::log(m / barrier_onset);
        const double b_m  = 2.0 * barrier_weight * l / m;
        const double b_mm = 2.0 * barrier_weight * (1.0 - l) / (m * m);
        const double m_n  = 1.0 / (2.0 * d * d);
        const double m_d  = -n / (d * d * d);
        const double m_nd = -1.0 / (d * d * d);
        const double m_dd = 3.0 * n / (d * d * d * d);
        terms.value += barrier_weight * l * l;
        terms.gn    += b_m * m_n;
        terms.gd    += b_m * m_d;
        terms.gnn   += b_mm * m_n * m_n;
        terms.gnd   += (b_mm * m_n * m_d) + (b_m * m_nd);
        terms.gdd   += (b_mm * m_d * m_d) + (b_m * m_dd);
    }
    terms.value *= rest.weight;
    terms.gn    *= rest.weight;
    terms.gd    *= rest.weight;
    terms.gnn   *= rest.weight;
    terms.gnd   *= rest.weight;
    terms.gdd   *= rest.weight;
    return terms;
}

// True when a Cholesky factorization of the symmetric 4 x 4 matrix succeeds, zero pivots allowed up to rounding.
[[nodiscard]] auto is_positive_semidefinite(const double h[4][4]) -> bool
{
    const double epsilon = 1e-12 * std::max({std::abs(h[0][0]), std::abs(h[1][1]), std::abs(h[2][2]), std::abs(h[3][3])});
    double l[4][4] = {};
    for (int c = 0; c < 4; ++c) {
        double pivot = h[c][c];
        for (int k = 0; k < c; ++k) {
            pivot -= l[c][k] * l[c][k];
        }
        if (pivot < -epsilon) {
            return false;
        }
        const bool zero = (pivot <= epsilon);
        l[c][c] = zero ? 0.0 : std::sqrt(pivot);
        for (int r = c + 1; r < 4; ++r) {
            double sum = h[r][c];
            for (int k = 0; k < c; ++k) {
                sum -= l[r][k] * l[c][k];
            }
            if (zero) {
                if (std::abs(sum) > epsilon) {
                    return false;
                }
                l[r][c] = 0.0;
            } else {
                l[r][c] = sum / l[c][c];
            }
        }
    }
    return true;
}

// The symmetric 4 x 4 matrix with its negative eigenvalues set to zero (cyclic Jacobi rotations).
void project_to_positive_semidefinite(double h[4][4])
{
    if (is_positive_semidefinite(h)) {
        return;
    }
    double a[4][4];
    double v[4][4];
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            a[r][c] = h[r][c];
            v[r][c] = (r == c) ? 1.0 : 0.0;
        }
    }
    for (int sweep = 0; sweep < 16; ++sweep) {
        double off  = 0.0;
        double diag = 0.0;
        for (int r = 0; r < 4; ++r) {
            diag += a[r][r] * a[r][r];
            for (int c = r + 1; c < 4; ++c) {
                off += a[r][c] * a[r][c];
            }
        }
        if (off <= (1e-30 * diag)) {
            break;
        }
        for (int p = 0; p < 3; ++p) {
            for (int q = p + 1; q < 4; ++q) {
                if (a[p][q] == 0.0) {
                    continue;
                }
                const double theta = (a[q][q] - a[p][p]) / (2.0 * a[p][q]);
                const double t     = ((theta >= 0.0) ? 1.0 : -1.0) / (std::abs(theta) + std::sqrt((theta * theta) + 1.0));
                const double c     = 1.0 / std::sqrt((t * t) + 1.0);
                const double s     = t * c;
                for (int k = 0; k < 4; ++k) {
                    const double akp = a[k][p];
                    const double akq = a[k][q];
                    a[k][p] = (c * akp) - (s * akq);
                    a[k][q] = (s * akp) + (c * akq);
                }
                for (int k = 0; k < 4; ++k) {
                    const double apk = a[p][k];
                    const double aqk = a[q][k];
                    a[p][k] = (c * apk) - (s * aqk);
                    a[q][k] = (s * apk) + (c * aqk);
                }
                for (int k = 0; k < 4; ++k) {
                    const double vkp = v[k][p];
                    const double vkq = v[k][q];
                    v[k][p] = (c * vkp) - (s * vkq);
                    v[k][q] = (s * vkp) + (c * vkq);
                }
            }
        }
    }
    double lambda[4];
    bool   negative = false;
    for (int k = 0; k < 4; ++k) {
        lambda[k] = std::max(a[k][k], 0.0);
        negative  = negative || (a[k][k] < 0.0);
    }
    if (!negative) {
        return;
    }
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            double sum = 0.0;
            for (int k = 0; k < 4; ++k) {
                sum += v[r][k] * lambda[k] * v[c][k];
            }
            h[r][c] = sum;
        }
    }
}

// The projected Hessian over the nodes: a 2 x 2 diagonal block and the blocks to the nodes +x, +z and +x+z.
class Node_blocks
{
public:
    std::array<double, 4>                diagonal{};
    std::array<std::array<double, 4>, 3> forward {};
};

class Work
{
public:
    explicit Work(const std::size_t nodes)
        : d       (nodes)
        , gradient(nodes)
        , step    (nodes)
        , trial   (nodes)
        , residual(nodes)
        , z       (nodes)
        , p       (nodes)
        , q       (nodes)
        , blocks  (nodes)
        , inverse (nodes)
    {
    }

    std::vector<glm::dvec2>            d; // node displacements from the plan positions, metres
    std::vector<glm::dvec2>            gradient;
    std::vector<glm::dvec2>            step;
    std::vector<glm::dvec2>            trial;
    std::vector<glm::dvec2>            residual;
    std::vector<glm::dvec2>            z;
    std::vector<glm::dvec2>            p;
    std::vector<glm::dvec2>            q;
    std::vector<Node_blocks>           blocks;
    std::vector<std::array<double, 4>> inverse; // of the regularized diagonal blocks
};

// The energy of the level; infinity when a triangle is folded or degenerate.
[[nodiscard]] auto get_energy(const Map_level& level, const std::span<const glm::dvec2> d) -> double
{
    double energy = 0.0;
    for (int j = 0; j < level.z; ++j) {
        for (int i = 0; i < level.x; ++i) {
            for (int t = 0; t < 2; ++t) {
                const Rest_triangle& rest = level.triangles[(2 * ((static_cast<std::size_t>(j) * static_cast<std::size_t>(level.x)) + static_cast<std::size_t>(i))) + static_cast<std::size_t>(t)];
                double edges[4];
                double jacobian[4];
                get_texture_edges(level, d, i, j, t, edges);
                get_jacobian(edges, rest, jacobian);
                const double det = (jacobian[0] * jacobian[3]) - (jacobian[1] * jacobian[2]);
                if (!(det > 0.0)) {
                    return std::numeric_limits<double>::infinity();
                }
                const double n = (jacobian[0] * jacobian[0]) + (jacobian[1] * jacobian[1]) + (jacobian[2] * jacobian[2]) + (jacobian[3] * jacobian[3]);
                energy += get_terms(n, det, rest).value;
            }
        }
    }
    return std::isfinite(energy) ? energy : std::numeric_limits<double>::infinity();
}

void add_block(const Map_level& level, Work& work, const std::size_t from, const std::size_t to, const double m[2][2])
{
    if (from == to) {
        Node_blocks& blocks = work.blocks[from];
        blocks.diagonal[0] += m[0][0];
        blocks.diagonal[1] += m[0][1];
        blocks.diagonal[2] += m[1][0];
        blocks.diagonal[3] += m[1][1];
        return;
    }
    const bool        forward = (from < to);
    const std::size_t low     = forward ? from : to;
    const std::size_t delta   = forward ? (to - from) : (from - to);
    const std::size_t width   = static_cast<std::size_t>(level.x + 1);
    const int         type    = (delta == 1) ? 0 : (delta == width) ? 1 : 2;
    std::array<double, 4>& block = work.blocks[low].forward[static_cast<std::size_t>(type)];
    if (forward) {
        block[0] += m[0][0];
        block[1] += m[0][1];
        block[2] += m[1][0];
        block[3] += m[1][1];
    } else {
        block[0] += m[0][0];
        block[1] += m[1][0];
        block[2] += m[0][1];
        block[3] += m[1][1];
    }
}

// Fills the gradient and the projected Hessian; returns the energy (finite: the map is valid).
auto assemble(const Map_level& level, Work& work) -> double
{
    const std::size_t nodes = level.nodes();
    std::fill_n(work.gradient.begin(), nodes, glm::dvec2{0.0, 0.0});
    std::fill_n(work.blocks.begin(), nodes, Node_blocks{});
    double energy = 0.0;
    for (int j = 0; j < level.z; ++j) {
        for (int i = 0; i < level.x; ++i) {
            for (int t = 0; t < 2; ++t) {
                const Rest_triangle& rest = level.triangles[(2 * ((static_cast<std::size_t>(j) * static_cast<std::size_t>(level.x)) + static_cast<std::size_t>(i))) + static_cast<std::size_t>(t)];
                double edges[4];
                double jv[4];
                get_texture_edges(level, work.d, i, j, t, edges);
                get_jacobian(edges, rest, jv);
                const double det = (jv[0] * jv[3]) - (jv[1] * jv[2]);
                const double n   = (jv[0] * jv[0]) + (jv[1] * jv[1]) + (jv[2] * jv[2]) + (jv[3] * jv[3]);
                const Triangle_terms terms = get_terms(n, det, rest);
                energy += terms.value;

                const double cofactor[4] = {jv[3], -jv[2], -jv[1], jv[0]};
                double gradient_j[4];
                for (int k = 0; k < 4; ++k) {
                    gradient_j[k] = (terms.gn * 2.0 * jv[k]) + (terms.gd * cofactor[k]);
                }
                double h[4][4];
                for (int r = 0; r < 4; ++r) {
                    for (int c = 0; c < 4; ++c) {
                        h[r][c] =
                            (terms.gnn * 4.0 * jv[r] * jv[c]) +
                            (terms.gnd * 2.0 * ((jv[r] * cofactor[c]) + (cofactor[r] * jv[c]))) +
                            (terms.gdd * cofactor[r] * cofactor[c]) +
                            ((r == c) ? (2.0 * terms.gn) : 0.0);
                    }
                }
                h[0][3] += terms.gd;
                h[3][0] += terms.gd;
                h[1][2] -= terms.gd;
                h[2][1] -= terms.gd;
                project_to_positive_semidefinite(h);

                // dJ[r][c] / dp[k][r] = g[k][c].
                const double g[3][2] = {{-rest.d00, -(rest.d01 + rest.d11)}, {rest.d00, rest.d01}, {0.0, rest.d11}};
                std::size_t corner[3];
                level.get_corners(i, j, t, corner);
                for (int k = 0; k < 3; ++k) {
                    work.gradient[corner[k]].x += (gradient_j[0] * g[k][0]) + (gradient_j[1] * g[k][1]);
                    work.gradient[corner[k]].y += (gradient_j[2] * g[k][0]) + (gradient_j[3] * g[k][1]);
                }
                for (int k = 0; k < 3; ++k) {
                    for (int l = 0; l < 3; ++l) {
                        if (corner[l] < corner[k]) {
                            continue; // the pair is added once, from its lower node, with the transpose
                        }
                        double m[2][2];
                        for (int r = 0; r < 2; ++r) {
                            for (int s = 0; s < 2; ++s) {
                                double sum = 0.0;
                                for (int c = 0; c < 2; ++c) {
                                    for (int e = 0; e < 2; ++e) {
                                        sum += g[k][c] * h[(2 * r) + c][(2 * s) + e] * g[l][e];
                                    }
                                }
                                m[r][s] = sum;
                            }
                        }
                        add_block(level, work, corner[k], corner[l], m);
                    }
                }
            }
        }
    }
    for (std::size_t n = 0; n < nodes; ++n) {
        std::array<double, 4>& block = work.blocks[n].diagonal;
        const double mu  = regularization * 0.5 * (block[0] + block[3]);
        const double a   = block[0] + mu;
        const double b   = block[1];
        const double c   = block[2];
        const double e   = block[3] + mu;
        block[0] = a;
        block[3] = e;
        const double det = (a * e) - (b * c);
        work.inverse[n] = (det > 0.0) ? std::array<double, 4>{e / det, -b / det, -c / det, a / det} : std::array<double, 4>{1.0, 0.0, 0.0, 1.0};
    }
    return energy;
}

void multiply(const Map_level& level, const Work& work, const std::span<const glm::dvec2> x, const std::span<glm::dvec2> y)
{
    const std::size_t width = static_cast<std::size_t>(level.x + 1);
    for (int b = 0; b <= level.z; ++b) {
        for (int a = 0; a <= level.x; ++a) {
            const std::size_t            n = level.node(a, b);
            const std::array<double, 4>& m = work.blocks[n].diagonal;
            y[n] = glm::dvec2{(m[0] * x[n].x) + (m[1] * x[n].y), (m[2] * x[n].x) + (m[3] * x[n].y)};
        }
    }
    for (int b = 0; b <= level.z; ++b) {
        for (int a = 0; a <= level.x; ++a) {
            const std::size_t n = level.node(a, b);
            const bool has[3] = {a < level.x, b < level.z, (a < level.x) && (b < level.z)};
            const std::size_t other[3] = {n + 1, n + width, n + width + 1};
            for (int type = 0; type < 3; ++type) {
                if (!has[type]) {
                    continue;
                }
                const std::array<double, 4>& m = work.blocks[n].forward[static_cast<std::size_t>(type)];
                const std::size_t            o = other[type];
                y[n] += glm::dvec2{(m[0] * x[o].x) + (m[1] * x[o].y), (m[2] * x[o].x) + (m[3] * x[o].y)};
                y[o] += glm::dvec2{(m[0] * x[n].x) + (m[2] * x[n].y), (m[1] * x[n].x) + (m[3] * x[n].y)};
            }
        }
    }
}

[[nodiscard]] auto dot_nodes(const std::span<const glm::dvec2> a, const std::span<const glm::dvec2> b) -> double
{
    double sum = 0.0;
    for (std::size_t n = 0; n < a.size(); ++n) {
        sum += (a[n].x * b[n].x) + (a[n].y * b[n].y);
    }
    return sum;
}

[[nodiscard]] auto apply(const std::array<double, 4>& m, const glm::dvec2 x) -> glm::dvec2
{
    return glm::dvec2{(m[0] * x.x) + (m[1] * x.y), (m[2] * x.x) + (m[3] * x.y)};
}

[[nodiscard]] auto apply_transposed(const std::array<double, 4>& m, const glm::dvec2 x) -> glm::dvec2
{
    return glm::dvec2{(m[0] * x.x) + (m[2] * x.y), (m[1] * x.x) + (m[3] * x.y)};
}

// Symmetric block Gauss-Seidel: out = (D + U)^-1 D (D + L)^-1 r, nodes in row order.
void precondition(const Map_level& level, const Work& work, const std::span<const glm::dvec2> r, const std::span<glm::dvec2> out)
{
    const std::size_t width = static_cast<std::size_t>(level.x + 1);
    for (int b = 0; b <= level.z; ++b) {
        for (int a = 0; a <= level.x; ++a) {
            const std::size_t n   = level.node(a, b);
            glm::dvec2        sum = r[n];
            if (a > 0) {
                sum -= apply_transposed(work.blocks[n - 1].forward[0], out[n - 1]);
            }
            if (b > 0) {
                sum -= apply_transposed(work.blocks[n - width].forward[1], out[n - width]);
                if (a > 0) {
                    sum -= apply_transposed(work.blocks[n - width - 1].forward[2], out[n - width - 1]);
                }
            }
            out[n] = apply(work.inverse[n], sum);
        }
    }
    for (int b = level.z; b >= 0; --b) {
        for (int a = level.x; a >= 0; --a) {
            const std::size_t n = level.node(a, b);
            glm::dvec2        sum{0.0, 0.0};
            if (a < level.x) {
                sum += apply(work.blocks[n].forward[0], out[n + 1]);
            }
            if (b < level.z) {
                sum += apply(work.blocks[n].forward[1], out[n + width]);
                if (a < level.x) {
                    sum += apply(work.blocks[n].forward[2], out[n + width + 1]);
                }
            }
            out[n] -= apply(work.inverse[n], sum);
        }
    }
}

// Preconditioned conjugate gradient for H step = -gradient; returns its iterations. It also ends once the predicted
// decrease is under `negligible` and the last iteration added under a hundredth of that.
auto solve_step(const Map_level& level, Work& work, const double negligible) -> int
{
    const std::size_t           nodes    = level.nodes();
    const std::span<glm::dvec2> step     = std::span<glm::dvec2>{work.step}.first(nodes);
    const std::span<glm::dvec2> residual = std::span<glm::dvec2>{work.residual}.first(nodes);
    const std::span<glm::dvec2> z        = std::span<glm::dvec2>{work.z}.first(nodes);
    const std::span<glm::dvec2> p        = std::span<glm::dvec2>{work.p}.first(nodes);
    const std::span<glm::dvec2> q        = std::span<glm::dvec2>{work.q}.first(nodes);
    const std::span<const glm::dvec2> gradient = std::span<const glm::dvec2>{work.gradient}.first(nodes);
    for (std::size_t n = 0; n < nodes; ++n) {
        step[n]     = glm::dvec2{0.0, 0.0};
        residual[n] = -gradient[n];
    }
    precondition(level, work, residual, z);
    std::copy(z.begin(), z.end(), p.begin());
    double       rz        = dot_nodes(residual, z);
    const double threshold = linear_tolerance * std::sqrt(dot_nodes(gradient, gradient));
    double       decrease  = 0.0;
    int iteration = 0;
    while (iteration < max_linear_iterations) {
        multiply(level, work, p, q);
        const double pq = dot_nodes(p, q);
        ++iteration;
        if (!(pq > 0.0)) {
            if (iteration == 1) {
                std::copy(z.begin(), z.end(), step.begin()); // the preconditioned descent direction
            }
            break;
        }
        const double alpha = rz / pq;
        for (std::size_t n = 0; n < nodes; ++n) {
            step[n]     += alpha * p[n];
            residual[n] -= alpha * q[n];
        }
        decrease += alpha * rz;
        if (std::sqrt(dot_nodes(residual, residual)) <= threshold) {
            break;
        }
        if ((decrease <= negligible) && ((alpha * rz) <= (0.01 * negligible))) {
            break;
        }
        precondition(level, work, residual, z);
        const double rz_next = dot_nodes(residual, z);
        const double beta    = rz_next / rz;
        rz = rz_next;
        for (std::size_t n = 0; n < nodes; ++n) {
            p[n] = z[n] + (beta * p[n]);
        }
    }
    return iteration;
}

// The least t > 0 where c0 + c1 t + c2 t^2 reaches 0, c0 > 0; infinity when it does not.
[[nodiscard]] auto get_first_root(const double c0, const double c1, const double c2) -> double
{
    double root = std::numeric_limits<double>::infinity();
    if (c2 == 0.0) {
        if (c1 < 0.0) {
            root = c0 / -c1;
        }
        return root;
    }
    const double discriminant = (c1 * c1) - (4.0 * c2 * c0);
    if (discriminant < 0.0) {
        return root;
    }
    const double s  = std::sqrt(discriminant);
    const double q  = -0.5 * (c1 + ((c1 >= 0.0) ? s : -s));
    const double r0 = q / c2;
    const double r1 = (q != 0.0) ? (c0 / q) : std::numeric_limits<double>::infinity();
    for (const double r : {r0, r1}) {
        if (r > 0.0) {
            root = std::min(root, r);
        }
    }
    return root;
}

// The largest t for which d + t delta keeps every triangle unfolded on [0, t).
[[nodiscard]] auto get_largest_step(const Map_level& level, const std::span<const glm::dvec2> d, const std::span<const glm::dvec2> delta) -> double
{
    double largest = std::numeric_limits<double>::infinity();
    for (int j = 0; j < level.z; ++j) {
        for (int i = 0; i < level.x; ++i) {
            for (int t = 0; t < 2; ++t) {
                std::size_t n[3];
                level.get_corners(i, j, t, n);
                double e[4];
                get_texture_edges(level, d, i, j, t, e);
                const glm::dvec2 d1 = delta[n[1]] - delta[n[0]];
                const glm::dvec2 d2 = delta[n[2]] - delta[n[0]];
                const double c0 = (e[0] * e[3]) - (e[1] * e[2]);
                const double c1 = (e[0] * d2.y) + (d1.x * e[3]) - (e[1] * d1.y) - (d2.x * e[2]);
                const double c2 = (d1.x * d2.y) - (d2.x * d1.y);
                largest = std::min(largest, get_first_root(c0, c1, c2));
            }
        }
    }
    return largest;
}

[[nodiscard]] auto is_valid_map(const Map_level& level, const std::span<const glm::dvec2> d) -> bool
{
    return std::isfinite(get_energy(level, d));
}

// Fits d by a rotation and translation onto the plan positions (no reflection); returns the rotation.
auto pin(const Map_level& level, const std::span<glm::dvec2> d) -> double
{
    double     total = 0.0;
    glm::dvec2 plan_sum{0.0, 0.0};
    glm::dvec2 d_sum{0.0, 0.0};
    for (int b = 0; b <= level.z; ++b) {
        for (int a = 0; a <= level.x; ++a) {
            const std::size_t n = level.node(a, b);
            const double      w = level.pin_weights[n];
            total    += w;
            plan_sum += w * level.plan(a, b);
            d_sum    += w * d[n];
        }
    }
    const glm::dvec2 plan_mean = plan_sum / total;
    const glm::dvec2 d_mean    = d_sum / total;
    double cross_sum = 0.0;
    double dot_sum   = 0.0;
    for (int b = 0; b <= level.z; ++b) {
        for (int a = 0; a <= level.x; ++a) {
            const std::size_t n = level.node(a, b);
            const double      w = level.pin_weights[n];
            const glm::dvec2  q = level.plan(a, b) - plan_mean;
            const glm::dvec2  p = q + (d[n] - d_mean);
            cross_sum += w * ((p.x * q.y) - (p.y * q.x));
            dot_sum   += w * ((p.x * q.x) + (p.y * q.y));
        }
    }
    const double angle = std::atan2(cross_sum, dot_sum);
    const double sine  = std::sin(angle);
    const double half  = std::sin(0.5 * angle);
    const double cosine_less_one = -2.0 * half * half;
    for (int b = 0; b <= level.z; ++b) {
        for (int a = 0; a <= level.x; ++a) {
            const std::size_t n = level.node(a, b);
            const glm::dvec2  p = (level.plan(a, b) - plan_mean) + (d[n] - d_mean);
            const glm::dvec2  turn{(cosine_less_one * p.x) - (sine * p.y), (sine * p.x) + (cosine_less_one * p.y)};
            d[n] = (d[n] - d_mean) + turn;
        }
    }
    return angle;
}

// Coarse cell k of m spans [k n / m, (k + 1) n / m] fine cells: the fine cells it overlaps and the shares.
class Overlap
{
public:
    int    fine {0};
    double share{0.0};
};

void make_overlaps(const int n, const int m, std::vector<std::vector<Overlap>>& out)
{
    out.assign(static_cast<std::size_t>(m), {});
    const double ratio = static_cast<double>(n) / static_cast<double>(m);
    for (int k = 0; k < m; ++k) {
        const double begin = static_cast<double>(k * n) / static_cast<double>(m);
        const double end   = static_cast<double>((k + 1) * n) / static_cast<double>(m);
        const int    first = static_cast<int>(std::floor(begin));
        const int    last  = std::min(static_cast<int>(std::ceil(end)), n);
        for (int i = first; i < last; ++i) {
            const double overlap = std::min(static_cast<double>(i + 1), end) - std::max(static_cast<double>(i), begin);
            if (overlap > 0.0) {
                out[static_cast<std::size_t>(k)].push_back(Overlap{.fine = i, .share = overlap / ratio});
            }
        }
    }
}

// What a coarse level takes from each finest cell.
class Fine_cell
{
public:
    glm::dvec2 slope[2]; // height gradient of each triangle; zero where not drawn
    double     drawn   {0.0};
    double     flatness{1.0};
};

void build_coarse_level(
    const std::vector<Fine_cell>& fine,
    const int                     fine_x,
    const int                     fine_z,
    const double                  spacing,
    const double                  isotropy_weight,
    Map_level&                    level
)
{
    std::vector<std::vector<Overlap>> overlap_x;
    std::vector<std::vector<Overlap>> overlap_z;
    make_overlaps(fine_x, level.x, overlap_x);
    make_overlaps(fine_z, level.z, overlap_z);
    level.sx = static_cast<double>(fine_x) * spacing / static_cast<double>(level.x);
    level.sz = static_cast<double>(fine_z) * spacing / static_cast<double>(level.z);
    const double     diagonal_length = std::sqrt((level.sx * level.sx) + (level.sz * level.sz));
    const glm::dvec2 diagonal        = glm::dvec2{level.sx, level.sz} / diagonal_length;
    level.triangles.resize(2 * static_cast<std::size_t>(level.x) * static_cast<std::size_t>(level.z));
    std::vector<double> drawn_share(static_cast<std::size_t>(level.x) * static_cast<std::size_t>(level.z), 0.0);
    for (int j = 0; j < level.z; ++j) {
        for (int i = 0; i < level.x; ++i) {
            // Mean lengths per plan length along x, z and the cell diagonal.
            double lx       = 0.0;
            double lz       = 0.0;
            double ld       = 0.0;
            double drawn    = 0.0;
            double flatness = 0.0;
            for (const Overlap& oz : overlap_z[static_cast<std::size_t>(j)]) {
                for (const Overlap& ox : overlap_x[static_cast<std::size_t>(i)]) {
                    const Fine_cell& cell  = fine[(static_cast<std::size_t>(oz.fine) * static_cast<std::size_t>(fine_x)) + static_cast<std::size_t>(ox.fine)];
                    const double     share = ox.share * oz.share;
                    for (const glm::dvec2 slope : cell.slope) {
                        const double along = glm::dot(slope, diagonal);
                        lx += 0.5 * share * std::sqrt(1.0 + (slope.x * slope.x));
                        lz += 0.5 * share * std::sqrt(1.0 + (slope.y * slope.y));
                        ld += 0.5 * share * std::sqrt(1.0 + (along * along));
                    }
                    drawn    += share * ((cell.drawn > 0.0) ? 1.0 : undrawn_weight);
                    flatness += share * cell.flatness;
                    drawn_share[(static_cast<std::size_t>(j) * static_cast<std::size_t>(level.x)) + static_cast<std::size_t>(i)] += share * cell.drawn;
                }
            }
            const double length_x = lx * level.sx;
            const double length_z = lz * level.sz;
            const double length_d = ld * diagonal_length;
            Rest_triangle a = make_rest_from_lengths(length_d, length_z, length_x); // (00, 11, 01)
            Rest_triangle b = make_rest_from_lengths(length_x, length_d, length_z); // (00, 10, 11)
            for (Rest_triangle* rest : {&a, &b}) {
                rest->weight  *= drawn;
                rest->isotropy = isotropy_weight * flatness;
            }
            const std::size_t first = 2 * ((static_cast<std::size_t>(j) * static_cast<std::size_t>(level.x)) + static_cast<std::size_t>(i));
            level.triangles[first]     = a;
            level.triangles[first + 1] = b;
        }
    }
    level.pin_weights.assign(level.nodes(), 0.0);
    for (int j = 0; j < level.z; ++j) {
        for (int i = 0; i < level.x; ++i) {
            const double share = drawn_share[(static_cast<std::size_t>(j) * static_cast<std::size_t>(level.x)) + static_cast<std::size_t>(i)];
            for (const std::size_t n : {level.node(i, j), level.node(i + 1, j), level.node(i, j + 1), level.node(i + 1, j + 1)}) {
                level.pin_weights[n] = std::max(level.pin_weights[n], share);
            }
        }
    }
}

void finish_level(Map_level& level)
{
    level.total_weight = 0.0;
    for (const Rest_triangle& rest : level.triangles) {
        level.total_weight += rest.weight;
    }
    double pin_total = 0.0;
    for (const double w : level.pin_weights) {
        pin_total += w;
    }
    if (!(pin_total > 0.0)) {
        std::fill(level.pin_weights.begin(), level.pin_weights.end(), 1.0);
    }
}

// The coarse map at the fine grid points: linear on each coarse triangle.
void prolong(const Map_level& coarse, const std::span<const glm::dvec2> d_coarse, const Map_level& fine, const std::span<glm::dvec2> d_fine)
{
    for (int b = 0; b <= fine.z; ++b) {
        const double z  = static_cast<double>(b * coarse.z) / static_cast<double>(fine.z);
        const int    cj = std::min(static_cast<int>(std::floor(z)), coarse.z - 1);
        const double fz = z - static_cast<double>(cj);
        for (int a = 0; a <= fine.x; ++a) {
            const double x  = static_cast<double>(a * coarse.x) / static_cast<double>(fine.x);
            const int    ci = std::min(static_cast<int>(std::floor(x)), coarse.x - 1);
            const double fx = x - static_cast<double>(ci);
            const glm::dvec2 p00 = d_coarse[coarse.node(ci,     cj)];
            const glm::dvec2 p10 = d_coarse[coarse.node(ci + 1, cj)];
            const glm::dvec2 p01 = d_coarse[coarse.node(ci,     cj + 1)];
            const glm::dvec2 p11 = d_coarse[coarse.node(ci + 1, cj + 1)];
            d_fine[fine.node(a, b)] = (fz > fx)
                ? (p00 + (fx * (p11 - p01)) + (fz * (p01 - p00)))
                : (p00 + (fx * (p10 - p00)) + (fz * (p11 - p10)));
        }
    }
}

// Scales d toward the planar map (d = 0, always valid) until no triangle folds; returns the scale.
auto repair(const Map_level& level, const std::span<glm::dvec2> d) -> double
{
    if (is_valid_map(level, d)) {
        return 1.0;
    }
    double scale = 1.0;
    for (int j = 0; j < level.z; ++j) {
        for (int i = 0; i < level.x; ++i) {
            for (int t = 0; t < 2; ++t) {
                std::size_t n[3];
                level.get_corners(i, j, t, n);
                double e[4];
                level.get_plan_edges(t, e);
                const glm::dvec2 d1 = d[n[1]] - d[n[0]];
                const glm::dvec2 d2 = d[n[2]] - d[n[0]];
                const double c0 = (e[0] * e[3]) - (e[1] * e[2]);
                const double c1 = (e[0] * d2.y) + (d1.x * e[3]) - (e[1] * d1.y) - (d2.x * e[2]);
                const double c2 = (d1.x * d2.y) - (d2.x * d1.y);
                scale = std::min(scale, get_first_root(c0, c1, c2));
            }
        }
    }
    scale *= step_fraction;
    std::vector<glm::dvec2> original{d.begin(), d.end()};
    for (;;) {
        for (std::size_t k = 0; k < d.size(); ++k) {
            d[k] = scale * original[k];
        }
        if (is_valid_map(level, d)) {
            return scale;
        }
        scale *= 0.5;
    }
}

}

auto measure_texture_map(
    const Height_grid&                grid,
    const std::span<const double>     flatness,
    const std::span<const glm::dvec2> displacements
) -> Texture_map_quality
{
    ERHE_VERIFY(is_valid_height_grid(grid));
    const int         width = grid.cells_x + 1;
    const std::size_t nodes = static_cast<std::size_t>(width) * static_cast<std::size_t>(grid.cells_z + 1);
    ERHE_VERIFY((flatness.size() == nodes) && (displacements.size() == nodes));
    const double s = grid.spacing;
    const auto node = [width](const int a, const int b) -> std::size_t {
        return (static_cast<std::size_t>(b) * static_cast<std::size_t>(width)) + static_cast<std::size_t>(a);
    };
    class Sample
    {
    public:
        double surface_area;
        double texture_area;
        double log_anisotropy;
        double flatness;
    };
    std::vector<Sample> samples;
    samples.reserve(2 * static_cast<std::size_t>(grid.cells_x) * static_cast<std::size_t>(grid.cells_z));
    Texture_map_quality quality{};
    double surface_total = 0.0;
    double texture_total = 0.0;
    for (int j = 0; j < grid.cells_z; ++j) {
        for (int i = 0; i < grid.cells_x; ++i) {
            if (grid.drawn[(static_cast<std::size_t>(j) * static_cast<std::size_t>(grid.cells_x)) + static_cast<std::size_t>(i)] == 0) {
                continue;
            }
            const int corners[2][3][2] = {{{i, j}, {i + 1, j + 1}, {i, j + 1}}, {{i, j}, {i + 1, j}, {i + 1, j + 1}}};
            for (const int (&triangle)[3][2] : corners) {
                glm::dvec3 p[3];
                glm::dvec2 uv[3];
                double     triangle_flatness = 0.0;
                for (int k = 0; k < 3; ++k) {
                    const int         a = triangle[k][0];
                    const int         b = triangle[k][1];
                    const std::size_t n = node(a, b);
                    p[k]  = glm::dvec3{static_cast<double>(a) * s, grid.heights[n], static_cast<double>(b) * s};
                    uv[k] = (glm::dvec2{static_cast<double>(a), static_cast<double>(b)} + displacements[n]) * s;
                    triangle_flatness += flatness[n] / 3.0;
                }
                const glm::dvec3 e1    = p[1] - p[0];
                const glm::dvec3 e2    = p[2] - p[0];
                const double     l1    = glm::length(e1);
                const double     along = glm::dot(e1, e2) / l1;
                const double     up    = glm::length(glm::cross(e1, e2)) / l1;
                const Rest_triangle rest = make_rest(l1, along, up);
                const glm::dvec2 t1 = uv[1] - uv[0];
                const glm::dvec2 t2 = uv[2] - uv[0];
                const double     edges[4] = {t1.x, t2.x, t1.y, t2.y};
                double jv[4];
                get_jacobian(edges, rest, jv);
                const double det = (jv[0] * jv[3]) - (jv[1] * jv[2]);
                if (!(det > 0.0)) {
                    ++quality.folded_triangle_count;
                    continue;
                }
                const double q  = 0.5 * std::sqrt(((jv[0] + jv[3]) * (jv[0] + jv[3])) + ((jv[2] - jv[1]) * (jv[2] - jv[1])));
                const double r  = 0.5 * std::sqrt(((jv[0] - jv[3]) * (jv[0] - jv[3])) + ((jv[2] + jv[1]) * (jv[2] + jv[1])));
                const double s1 = q + r;
                const double s2 = det / s1;
                samples.push_back(Sample{
                    .surface_area   = rest.weight,
                    .texture_area   = 0.5 * ((t1.x * t2.y) - (t1.y * t2.x)),
                    .log_anisotropy = std::log(s1 / s2),
                    .flatness       = triangle_flatness
                });
                surface_total += rest.weight;
                texture_total += samples.back().texture_area;
            }
        }
    }
    if (quality.folded_triangle_count > 0) {
        const double infinity = std::numeric_limits<double>::infinity();
        quality.max_abs_log_area        = infinity;
        quality.rms_log_area            = infinity;
        quality.max_log_anisotropy      = infinity;
        quality.rms_log_anisotropy      = infinity;
        quality.flat_max_log_anisotropy = infinity;
        quality.flat_rms_log_anisotropy = infinity;
        return quality;
    }
    double area_squares     = 0.0;
    double aniso_squares    = 0.0;
    double flat_squares     = 0.0;
    double flatness_total   = 0.0;
    for (const Sample& sample : samples) {
        const double log_area = std::log((sample.texture_area / texture_total) / (sample.surface_area / surface_total));
        quality.max_abs_log_area        = std::max(quality.max_abs_log_area, std::abs(log_area));
        quality.max_log_anisotropy      = std::max(quality.max_log_anisotropy, sample.log_anisotropy);
        quality.flat_max_log_anisotropy = std::max(quality.flat_max_log_anisotropy, sample.flatness * sample.log_anisotropy);
        area_squares   += log_area * log_area;
        aniso_squares  += sample.log_anisotropy * sample.log_anisotropy;
        flat_squares   += sample.flatness * sample.log_anisotropy * sample.log_anisotropy;
        flatness_total += sample.flatness;
    }
    if (!samples.empty()) {
        const double count = static_cast<double>(samples.size());
        quality.rms_log_area            = std::sqrt(area_squares / count);
        quality.rms_log_anisotropy      = std::sqrt(aniso_squares / count);
        quality.flat_rms_log_anisotropy = (flatness_total > 0.0) ? std::sqrt(flat_squares / flatness_total) : 0.0;
    }
    return quality;
}

auto solve_isotropic_map(const Height_grid& grid, const Isotropic_map_parameters& parameters) -> Isotropic_map_result
{
    ERHE_VERIFY(is_valid_height_grid(grid));
    ERHE_VERIFY(is_valid_isotropic_map_parameters(parameters));
    Isotropic_map_result result{};
    compute_curvature(grid, parameters.curvature, result.curvature);
    const std::vector<double>& flatness = result.curvature.flatness;

    // The finest level: every triangle at its true shape, an undrawn one at its plan shape.
    const double s     = grid.spacing;
    const int    width = grid.cells_x + 1;
    const auto   node  = [width](const int a, const int b) -> std::size_t {
        return (static_cast<std::size_t>(b) * static_cast<std::size_t>(width)) + static_cast<std::size_t>(a);
    };
    std::vector<Map_level> levels;
    levels.emplace_back();
    std::vector<Fine_cell> fine(static_cast<std::size_t>(grid.cells_x) * static_cast<std::size_t>(grid.cells_z));
    {
        Map_level& level = levels.back();
        level.x  = grid.cells_x;
        level.z  = grid.cells_z;
        level.sx = s;
        level.sz = s;
        level.triangles.resize(2 * fine.size());
        level.pin_weights.assign(level.nodes(), 0.0);
        for (int j = 0; j < grid.cells_z; ++j) {
            for (int i = 0; i < grid.cells_x; ++i) {
                const std::size_t cell  = (static_cast<std::size_t>(j) * static_cast<std::size_t>(grid.cells_x)) + static_cast<std::size_t>(i);
                const bool        drawn = (grid.drawn[cell] != 0);
                Fine_cell&        fine_cell = fine[cell];
                fine_cell.drawn    = drawn ? 1.0 : 0.0;
                fine_cell.flatness = 0.25 * (flatness[node(i, j)] + flatness[node(i + 1, j)] + flatness[node(i, j + 1)] + flatness[node(i + 1, j + 1)]);
                for (int t = 0; t < 2; ++t) {
                    std::size_t n[3];
                    level.get_corners(i, j, t, n);
                    double plan[4];
                    level.get_plan_edges(t, plan);
                    const double     h0 = drawn ? grid.heights[n[0]] : 0.0;
                    const double     h1 = drawn ? grid.heights[n[1]] : 0.0;
                    const double     h2 = drawn ? grid.heights[n[2]] : 0.0;
                    const glm::dvec3 e1{plan[0], h1 - h0, plan[2]};
                    const glm::dvec3 e2{plan[1], h2 - h0, plan[3]};
                    const double     l1 = glm::length(e1);
                    Rest_triangle    rest = make_rest(l1, glm::dot(e1, e2) / l1, glm::length(glm::cross(e1, e2)) / l1);
                    rest.weight  *= drawn ? 1.0 : undrawn_weight;
                    rest.isotropy = parameters.isotropy_weight * ((flatness[n[0]] + flatness[n[1]] + flatness[n[2]]) / 3.0);
                    level.triangles[(2 * cell) + static_cast<std::size_t>(t)] = rest;
                    // The plane's gradient from the plan edges and the rises along them.
                    const double det = (plan[0] * plan[3]) - (plan[1] * plan[2]);
                    fine_cell.slope[t] = glm::dvec2{
                        (((h1 - h0) * plan[3]) - ((h2 - h0) * plan[2])) / det,
                        (((h2 - h0) * plan[0]) - ((h1 - h0) * plan[1])) / det
                    };
                    if (drawn) {
                        for (const std::size_t k : n) {
                            level.pin_weights[k] = 1.0;
                        }
                    }
                }
            }
        }
        finish_level(level);
    }
    while ((levels.back().x > parameters.coarsest_cells) && (levels.back().z > parameters.coarsest_cells)) {
        Map_level coarse{};
        coarse.x = (levels.back().x + 1) / 2;
        coarse.z = (levels.back().z + 1) / 2;
        build_coarse_level(fine, grid.cells_x, grid.cells_z, s, parameters.isotropy_weight, coarse);
        finish_level(coarse);
        levels.push_back(std::move(coarse));
    }
    fine.clear();
    fine.shrink_to_fit();
    std::reverse(levels.begin(), levels.end());

    const std::size_t finest_nodes = levels.back().nodes();
    Work work{finest_nodes};
    std::vector<glm::dvec2> spare(finest_nodes, glm::dvec2{0.0, 0.0});
    std::fill(work.d.begin(), work.d.end(), glm::dvec2{0.0, 0.0});
    {
        const std::vector<glm::dvec2> zero(finest_nodes, glm::dvec2{0.0, 0.0});
        result.planar_quality = measure_texture_map(grid, flatness, zero);
    }

    const int level_count = static_cast<int>(levels.size());
    result.levels.resize(levels.size());
    result.converged = true;
    for (int level_index = 0; level_index < level_count; ++level_index) {
        const Map_level&                            level  = levels[static_cast<std::size_t>(level_index)];
        Isotropic_level_report&                     report = result.levels[static_cast<std::size_t>(level_index)];
        const std::chrono::steady_clock::time_point start  = std::chrono::steady_clock::now();
        const std::size_t                           nodes  = level.nodes();
        const std::span<glm::dvec2>                 d      = std::span<glm::dvec2>{work.d}.first(nodes);
        report.cells_x = level.x;
        report.cells_z = level.z;
        if (level_index > 0) {
            const Map_level& coarse = levels[static_cast<std::size_t>(level_index - 1)];
            std::copy_n(work.d.begin(), coarse.nodes(), spare.begin());
            prolong(coarse, std::span<const glm::dvec2>{spare}.first(coarse.nodes()), level, d);
            report.repair_scale = repair(level, d);
        }
        double energy = assemble(level, work);
        report.start_energy = energy / level.total_weight;
        for (;;) {
            const Transport_progress progress{.level_index = level_index, .level_count = level_count, .iteration = report.iterations};
            if (parameters.cancel_requested && parameters.cancel_requested(progress)) {
                result.cancelled = true;
                result.converged = false;
                return result;
            }
            if (report.iterations >= parameters.max_iterations_per_level) {
                break;
            }
            const double negligible = parameters.tolerance * (energy + (energy_floor * level.total_weight));
            report.linear_iterations += solve_step(level, work, negligible);
            const std::span<const glm::dvec2> step      = std::span<const glm::dvec2>{work.step}.first(nodes);
            const double                      decrease  = -dot_nodes(std::span<const glm::dvec2>{work.gradient}.first(nodes), step);
            ++report.iterations;
            if (!(decrease > negligible)) {
                report.converged = true;
                break;
            }
            double alpha = std::min(1.0, step_fraction * get_largest_step(level, d, step));
            const std::span<glm::dvec2> trial = std::span<glm::dvec2>{work.trial}.first(nodes);
            bool accepted = false;
            for (int halving = 0; halving < max_halvings; ++halving) {
                for (std::size_t n = 0; n < nodes; ++n) {
                    trial[n] = d[n] + (alpha * step[n]);
                }
                const double trial_energy = get_energy(level, trial);
                if (trial_energy <= (energy - (armijo_fraction * alpha * decrease))) {
                    accepted = true;
                    break;
                }
                alpha *= 0.5;
            }
            if (!accepted) {
                report.stalled = true;
                break;
            }
            std::copy(trial.begin(), trial.end(), d.begin());
            energy = assemble(level, work);
        }
        report.end_energy = energy / level.total_weight;
        result.converged  = result.converged && report.converged;
        const double angle = pin(level, d);
        if (level_index == (level_count - 1)) {
            result.pinning_rotation = angle;
        }
        report.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        log_terrain->debug(
            "isotropic map level {} ({} x {} cells): repair scale {}, {} iterations, {} inner, energy {} -> {}, converged {}, stalled {}, {:.3f} s",
            level_index, level.x, level.z, report.repair_scale, report.iterations, report.linear_iterations,
            report.start_energy, report.end_energy, report.converged, report.stalled, report.seconds
        );
    }

    const Map_level& finest = levels.back();
    result.displacements.resize(finest_nodes);
    double residual_sum = 0.0;
    double weight_sum   = 0.0;
    for (std::size_t n = 0; n < finest_nodes; ++n) {
        result.displacements[n] = work.d[n] / s;
        residual_sum += finest.pin_weights[n] * glm::dot(result.displacements[n], result.displacements[n]);
        weight_sum   += finest.pin_weights[n];
    }
    result.pinning_residual = std::sqrt(residual_sum / weight_sum);
    result.quality          = measure_texture_map(grid, flatness, result.displacements);
    return result;
}

}
