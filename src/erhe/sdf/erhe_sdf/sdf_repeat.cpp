// Signed distance functions ported from Material Maker (addons/material_maker/nodes/
// sdf3d_repeat.mmg, sdf3d_circle_repeat.mmg, sdf3d_fbm.mmg, sdf3d_fbm2.mmg, smooth_minmax.mmg),
// https://github.com/RodZill4/material-maker - MIT license,
// Copyright (c) 2018-present Rodolphe Suescun and contributors;
// license text in src/erhe/sdf/material_maker_license.txt.
// Parameter defaults are the values Material Maker places a node with (its library entries).
// Deviations (doc/plans/geometry_graph/sdf3d.md D4): rand3 / rand31 are replaced by sdf_hash() with an
// int seed parameter; the `variations` toggle is left out; sdf3d_repeat passes z through and does not
// wrap the cell index modulo the cell count; rx, ry and the circle count are clamped to at least 1,
// the fbm iterations to [0, 10] and its smoothness to at least 0, where smin / smax take the limit;
// sdf3d_fbm reports id 0, as its sdf3d output carries no color; its `mode` enum covers sdf3d_fbm2.

#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_sdf/sdf_glsl_emitter.hpp"
#include "erhe_sdf/sdf_hash.hpp"
#include "erhe_sdf/sdf_registration.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <span>
#include <string>

namespace erhe::sdf {

namespace {

using Inputs = std::span<const std::shared_ptr<const Sdf_function>>;

constexpr float two_pi = 6.28318530718f; // the .mmg constant of circle_repeat_transform()

auto float_value(const float value) -> Sdf_parameter_value
{
    return Sdf_parameter_value{.float_value = value};
}

auto int_value(const int value) -> Sdf_parameter_value
{
    return Sdf_parameter_value{.int_value = value};
}

auto single_input(const std::string_view name, const std::string_view label) -> Sdf_input_descriptor
{
    return Sdf_input_descriptor{
        .name      = std::string{name},
        .label     = std::string{label},
        .link_mode = Sdf_link_mode::single_link,
        .dimension = Sdf_accepted_dimension::three
    };
}

// The .mmg rotation of repeat(): about x, then y, then z.
auto rotate_xyz(const glm::vec3 p, const glm::vec3 a) -> glm::vec3
{
    glm::vec3 rv;
    glm::vec3 q;
    float c = std::cos(a.x);
    float s = std::sin(a.x);
    rv.x = p.x;
    rv.y = (p.y * c) + (p.z * s);
    rv.z = (-p.y * s) + (p.z * c);
    c = std::cos(a.y);
    s = std::sin(a.y);
    q.x = (rv.x * c) + (rv.z * s);
    q.y = rv.y;
    q.z = (-rv.x * s) + (rv.z * c);
    c = std::cos(a.z);
    s = std::sin(a.z);
    rv.x = (q.x * c) + (q.y * s);
    rv.y = (-q.x * s) + (q.y * c);
    rv.z = q.z;
    return rv;
}

// smooth_minmax.mmg smin() / smax(); k = 0 takes the limit (the plain min / max).
auto smooth_weight(const float x, const float k) -> float
{
    if (k > 0.0f) {
        return std::clamp(0.5f + ((0.5f * x) / k), 0.0f, 1.0f);
    }
    return (x > 0.0f) ? 1.0f : ((x < 0.0f) ? 0.0f : 0.5f);
}
auto mix(const float x, const float y, const float a) -> float
{
    return (x * (1.0f - a)) + (y * a);
}
auto smin(const float d1, const float d2, const float k) -> float
{
    const float h = smooth_weight(d2 - d1, k);
    return mix(d2, d1, h) - (k * h * (1.0f - h));
}
auto smax(const float d1, const float d2, const float k) -> float
{
    const float h = smooth_weight(d1 - d2, k);
    return mix(d2, d1, h) + (k * h * (1.0f - h));
}

// ---------------------------------------------------------------- GLSL library (the .mmg `global` text)

constexpr const char* c_glsl_sdf_repeat =
    "vec3 sdf_repeat(vec3 p, vec2 r, int seed, float randomness) {\n"
    "    vec2 q = p.xy + 0.5 * r;\n"
    "    vec2 k = floor(q / r);\n"
    "    vec3 a = (sdf_hash_float(ivec3(ivec2(k), 0), seed).xyz - 0.5) * 6.28 * randomness;\n"
    "    p = vec3(q - r * k - 0.5 * r, p.z);\n"
    "    vec3 rv;\n"
    "    float c;\n"
    "    float s;\n"
    "    c = cos(a.x);\n"
    "    s = sin(a.x);\n"
    "    rv.x = p.x;\n"
    "    rv.y = p.y * c + p.z * s;\n"
    "    rv.z = -p.y * s + p.z * c;\n"
    "    c = cos(a.y);\n"
    "    s = sin(a.y);\n"
    "    p.x = rv.x * c + rv.z * s;\n"
    "    p.y = rv.y;\n"
    "    p.z = -rv.x * s + rv.z * c;\n"
    "    c = cos(a.z);\n"
    "    s = sin(a.z);\n"
    "    rv.x = p.x * c + p.y * s;\n"
    "    rv.y = -p.x * s + p.y * c;\n"
    "    rv.z = p.z;\n"
    "    return rv;\n"
    "}\n";

constexpr const char* c_glsl_sdf_circle_repeat =
    "vec3 sdf_circle_repeat(vec3 p, float r) {\n"
    "    float pa = atan(p.x, p.y);\n"
    "    float q = pa + 0.5 * r;\n"
    "    float a = q - r * floor(q / r) - 0.5 * r;\n"
    "    float c = cos(a - pa);\n"
    "    float s = sin(a - pa);\n"
    "    return vec3(p.x * c + p.y * s, -p.x * s + p.y * c, p.z);\n"
    "}\n";

// https://iquilezles.org/www/articles/fbmsdf/fbmsdf.htm
constexpr const char* c_glsl_sdf_fbm =
    "float sdf_fbm_smooth_weight(float x, float k) {\n"
    "    if (k > 0.0) {\n"
    "        return clamp(0.5 + 0.5 * x / k, 0.0, 1.0);\n"
    "    }\n"
    "    return (x > 0.0) ? 1.0 : ((x < 0.0) ? 0.0 : 0.5);\n"
    "}\n"
    "float sdf_fbm_smin(float d1, float d2, float k) {\n"
    "    float h = sdf_fbm_smooth_weight(d2 - d1, k);\n"
    "    return d2 * (1.0 - h) + d1 * h - k * h * (1.0 - h);\n"
    "}\n"
    "float sdf_fbm_smax(float d1, float d2, float k) {\n"
    "    float h = sdf_fbm_smooth_weight(d1 - d2, k);\n"
    "    return d2 * (1.0 - h) + d1 * h + k * h * (1.0 - h);\n"
    "}\n"
    "float sdf_fbm_sph(ivec3 i, vec3 f, ivec3 c, int seed) {\n"
    "    float rad = 0.5 * sdf_hash_float(i + c, seed).x;\n"
    "    return length(f - vec3(c)) - rad;\n"
    "}\n"
    "float sdf_fbm_base(vec3 p, int seed) {\n"
    "    vec3  fp = floor(p);\n"
    "    ivec3 i  = ivec3(fp);\n"
    "    vec3  f  = p - fp;\n"
    "    return min(min(min(sdf_fbm_sph(i, f, ivec3(0, 0, 0), seed),\n"
    "                       sdf_fbm_sph(i, f, ivec3(0, 0, 1), seed)),\n"
    "                   min(sdf_fbm_sph(i, f, ivec3(0, 1, 0), seed),\n"
    "                       sdf_fbm_sph(i, f, ivec3(0, 1, 1), seed))),\n"
    "               min(min(sdf_fbm_sph(i, f, ivec3(1, 0, 0), seed),\n"
    "                       sdf_fbm_sph(i, f, ivec3(1, 0, 1), seed)),\n"
    "                   min(sdf_fbm_sph(i, f, ivec3(1, 1, 0), seed),\n"
    "                       sdf_fbm_sph(i, f, ivec3(1, 1, 1), seed))));\n"
    "}\n"
    "float sdf_fbm(vec3 p, float d, int iterations, float smoothness, int seed, float scaling, int mode) {\n"
    "    float s = 1.0;\n"
    "    for (int i = 0; i < iterations; i++) {\n"
    "        float n = s * sdf_fbm_base(p, seed);\n"
    "        if (mode == 0) {\n"
    "            n = sdf_fbm_smax(n, d - scaling * s, smoothness * s);\n"
    "            d = sdf_fbm_smin(n, d, smoothness * s);\n"
    "        } else {\n"
    "            d = sdf_fbm_smax(d - scaling * s, -n, smoothness * s);\n"
    "        }\n"
    "        p = vec3(\n"
    "            0.02 * p.x - 1.60 * p.y - 1.20 * p.z,\n"
    "            1.60 * p.x + 0.72 * p.y - 0.96 * p.z,\n"
    "            1.20 * p.x - 0.96 * p.y + 1.28 * p.z\n"
    "        );\n"
    "        s = 0.5 * s;\n"
    "    }\n"
    "    return d;\n"
    "}\n";

// ---------------------------------------------------------------- nodes

class Sdf_repeat : public Sdf_function
{
public:
    Sdf_repeat(const float rx, const float ry, const float randomness, const int seed, std::shared_ptr<const Sdf_function> child)
        : m_cell      {1.0f / std::max(rx, 1.0f), 1.0f / std::max(ry, 1.0f)}
        , m_randomness{randomness}
        , m_seed      {seed}
        , m_child     {std::move(child)}
    {
    }

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&                     scratch
    ) const override
    {
        const Sdf_scratch::Vec3_buffer mapped{scratch, positions.size()};
        const std::span<glm::vec3>     q = mapped.get();
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            q[i] = repeat(positions[i]);
        }
        m_child->evaluate(q, distances, ids, scratch);
    }
    void get_lipschitz(
        const std::span<const glm::vec3> centers,
        const std::span<const float>     radii,
        const std::span<float>           bounds,
        Sdf_scratch&                     scratch
    ) const override
    {
        // Within one cell the map is rigid; a sphere across a cell boundary sees a discontinuity.
        const std::size_t              count = centers.size();
        const Sdf_scratch::Vec3_buffer mapped{scratch, count};
        const std::span<glm::vec3>     q = mapped.get();
        for (std::size_t i = 0; i < count; ++i) {
            q[i] = repeat(centers[i]);
        }
        m_child->get_lipschitz(q, radii, bounds, scratch);
        const glm::vec2 half_cell = 0.5f * m_cell;
        for (std::size_t i = 0; i < count; ++i) {
            const glm::vec2 c{centers[i].x, centers[i].y};
            const glm::vec2 k_min = glm::floor(((c - glm::vec2{radii[i]}) + half_cell) / m_cell);
            const glm::vec2 k_max = glm::floor(((c + glm::vec2{radii[i]}) + half_cell) / m_cell);
            if ((k_min.x != k_max.x) || (k_min.y != k_max.y)) {
                bounds[i] = sdf_infinity;
            }
        }
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        return erhe::math::Aabb{}; // the repetition fills the xy plane
    }
    auto is_exact() const -> bool override
    {
        return false;
    }
    auto get_clamp_distance() const -> float override
    {
        return m_child->get_clamp_distance();
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.add_library_function(c_sdf_hash_glsl_name, c_sdf_hash_glsl);
        emitter.add_library_function("sdf_repeat", c_glsl_sdf_repeat);
        const std::string child      = emitter.emit_child(*m_child);
        const std::string cell_x     = emitter.add_float_parameter(m_cell.x);
        const std::string cell_y     = emitter.add_float_parameter(m_cell.y);
        const std::string randomness = emitter.add_float_parameter(m_randomness);
        const std::string seed       = emitter.add_int_parameter(m_seed);
        emitter.set_body(
            "    return " + child + "(sdf_repeat(p, vec2(" + cell_x + ", " + cell_y + "), " + seed + ", " + randomness + "));\n"
        );
    }

private:
    // The .mmg repeat(): the position in its cell, rotated by the cell's random angles.
    [[nodiscard]] auto repeat(const glm::vec3 p) const -> glm::vec3
    {
        const glm::vec2  q = glm::vec2{p.x, p.y} + (0.5f * m_cell);
        const glm::vec2  k = glm::floor(q / m_cell);
        const glm::ivec3 cell{static_cast<int>(k.x), static_cast<int>(k.y), 0};
        const glm::vec3  a = ((glm::vec3{sdf_hash_float(cell, m_seed)} - 0.5f) * 6.28f) * m_randomness;
        const glm::vec2  local = (q - (m_cell * k)) - (0.5f * m_cell);
        return rotate_xyz(glm::vec3{local, p.z}, a);
    }

    glm::vec2                           m_cell;
    float                               m_randomness;
    int                                 m_seed;
    std::shared_ptr<const Sdf_function> m_child;
};

class Sdf_circle_repeat : public Sdf_function
{
public:
    Sdf_circle_repeat(const float count, std::shared_ptr<const Sdf_function> child)
        : m_sector        {two_pi / std::max(count, 1.0f)}
        , m_integer_count {std::floor(std::max(count, 1.0f)) == std::max(count, 1.0f)}
        , m_child         {std::move(child)}
    {
    }

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&                     scratch
    ) const override
    {
        const Sdf_scratch::Vec3_buffer mapped{scratch, positions.size()};
        const std::span<glm::vec3>     q = mapped.get();
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            q[i] = circle_repeat(positions[i]);
        }
        m_child->evaluate(q, distances, ids, scratch);
    }
    void get_lipschitz(
        const std::span<const glm::vec3> centers,
        const std::span<const float>     radii,
        const std::span<float>           bounds,
        Sdf_scratch&                     scratch
    ) const override
    {
        // Within one sector the map is a rotation; a sphere across a sector boundary or the axis
        // sees a discontinuity, and so does one across the atan() seam (-y) for a fractional count.
        constexpr float pi    = 3.14159265359f;
        const std::size_t              count = centers.size();
        const Sdf_scratch::Vec3_buffer mapped{scratch, count};
        const std::span<glm::vec3>     q = mapped.get();
        for (std::size_t i = 0; i < count; ++i) {
            q[i] = circle_repeat(centers[i]);
        }
        m_child->get_lipschitz(q, radii, bounds, scratch);
        for (std::size_t i = 0; i < count; ++i) {
            const glm::vec3 c   = centers[i];
            const float     rho = glm::length(glm::vec2{c.x, c.y});
            if (rho <= radii[i]) {
                bounds[i] = sdf_infinity;
                continue;
            }
            const float pa        = std::atan2(c.x, c.y);
            const float half_span = (std::asin(radii[i] / rho) * 1.001f) + 1.0e-6f; // margin for rounding
            const float low       = pa - half_span;
            const float high      = pa + half_span;
            const bool  crosses_seam = !m_integer_count && ((low <= -pi) || (high >= pi));
            const float k_low     = std::floor((low  + (0.5f * m_sector)) / m_sector);
            const float k_high    = std::floor((high + (0.5f * m_sector)) / m_sector);
            if (crosses_seam || (k_low != k_high)) {
                bounds[i] = sdf_infinity;
            }
        }
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        // The child box revolved around the z axis.
        const erhe::math::Aabb child_bounds = m_child->get_bounds();
        if (is_unbounded(child_bounds)) {
            return child_bounds;
        }
        const float u   = std::max(std::abs(child_bounds.min.x), std::abs(child_bounds.max.x));
        const float v   = std::max(std::abs(child_bounds.min.y), std::abs(child_bounds.max.y));
        const float rho = std::sqrt((u * u) + (v * v));
        return erhe::math::Aabb{.min = glm::vec3{-rho, -rho, child_bounds.min.z}, .max = glm::vec3{rho, rho, child_bounds.max.z}};
    }
    auto is_exact() const -> bool override
    {
        return false;
    }
    auto get_clamp_distance() const -> float override
    {
        return m_child->get_clamp_distance();
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.add_library_function("sdf_circle_repeat", c_glsl_sdf_circle_repeat);
        const std::string child  = emitter.emit_child(*m_child);
        const std::string sector = emitter.add_float_parameter(m_sector);
        emitter.set_body("    return " + child + "(sdf_circle_repeat(p, " + sector + "));\n");
    }

private:
    // The .mmg circle_repeat_transform(): p rotated into the sector around the +y direction.
    [[nodiscard]] auto circle_repeat(const glm::vec3 p) const -> glm::vec3
    {
        const float r  = m_sector;
        const float pa = std::atan2(p.x, p.y);
        const float q  = pa + (0.5f * r);
        const float a  = (q - (r * std::floor(q / r))) - (0.5f * r);
        const float c  = std::cos(a - pa);
        const float s  = std::sin(a - pa);
        return glm::vec3{(p.x * c) + (p.y * s), (-p.x * s) + (p.y * c), p.z};
    }

    float                               m_sector;
    bool                                m_integer_count;
    std::shared_ptr<const Sdf_function> m_child;
};

enum class Fbm_mode : int {
    add      = 0,
    subtract = 1
};

class Sdf_fbm : public Sdf_function
{
public:
    Sdf_fbm(
        const int                           mode,
        const float                         iterations,
        const float                         smoothness,
        const float                         scaling,
        const int                           seed,
        std::shared_ptr<const Sdf_function> child
    )
        : m_mode      {(mode == 1) ? Fbm_mode::subtract : Fbm_mode::add}
        , m_iterations{static_cast<int>(std::clamp(iterations, 0.0f, 10.0f))} // int($iterations)
        , m_smoothness{std::max(smoothness, 0.0f)}
        , m_scaling   {scaling}
        , m_seed      {seed}
        , m_child     {std::move(child)}
    {
    }

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&                     scratch
    ) const override
    {
        m_child->evaluate(positions, distances, std::span<float>{}, scratch);
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            distances[i] = fbm(positions[i], distances[i]);
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    void get_lipschitz(
        const std::span<const glm::vec3>,
        const std::span<const float>,
        const std::span<float> bounds,
        Sdf_scratch&
    ) const override
    {
        std::fill(bounds.begin(), bounds.end(), sdf_infinity); // the sphere lattice changes at every cell face
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        // Each octave lowers d by at most s * (max(scaling, 0) + smoothness / 4); s halves per octave.
        return bounds_grown(m_child->get_bounds(), (2.0f * std::abs(m_scaling)) + (0.5f * m_smoothness));
    }
    auto is_exact() const -> bool override
    {
        return false;
    }
    auto get_clamp_distance() const -> float override
    {
        const float child = m_child->get_clamp_distance();
        if ((m_iterations == 0) || std::isinf(child)) {
            return child;
        }
        // Add lowers the value by at most the bounds growth; subtract carves the interior plateau.
        return (m_mode == Fbm_mode::add) ? clamp_distance_shrunk(child, (2.0f * std::abs(m_scaling)) + (0.5f * m_smoothness)) : 0.0f;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.add_library_function(c_sdf_hash_glsl_name, c_sdf_hash_glsl);
        emitter.add_library_function("sdf_fbm", c_glsl_sdf_fbm);
        const std::string child      = emitter.emit_child(*m_child);
        const std::string iterations = emitter.add_int_parameter(m_iterations);
        const std::string smoothness = emitter.add_float_parameter(m_smoothness);
        const std::string seed       = emitter.add_int_parameter(m_seed);
        const std::string scaling    = emitter.add_float_parameter(m_scaling);
        const std::string mode       = (m_mode == Fbm_mode::subtract) ? "1" : "0";
        emitter.set_body(
            "    return vec2(sdf_fbm(p, " + child + "(p).x, " + iterations + ", " + smoothness + ", " + seed + ", " +
            scaling + ", " + mode + "), 0.0);\n"
        );
    }

private:
    [[nodiscard]] auto sphere(const glm::ivec3 i, const glm::vec3 f, const glm::ivec3 c) const -> float
    {
        const float rad = 0.5f * sdf_hash_float(i + c, m_seed).x;
        return glm::length(f - glm::vec3{c}) - rad;
    }
    [[nodiscard]] auto base(const glm::vec3 p) const -> float
    {
        const glm::vec3  fp = glm::floor(p);
        const glm::ivec3 i{fp};
        const glm::vec3  f  = p - fp;
        return std::min(
            std::min(
                std::min(sphere(i, f, glm::ivec3{0, 0, 0}), sphere(i, f, glm::ivec3{0, 0, 1})),
                std::min(sphere(i, f, glm::ivec3{0, 1, 0}), sphere(i, f, glm::ivec3{0, 1, 1}))
            ),
            std::min(
                std::min(sphere(i, f, glm::ivec3{1, 0, 0}), sphere(i, f, glm::ivec3{1, 0, 1})),
                std::min(sphere(i, f, glm::ivec3{1, 1, 0}), sphere(i, f, glm::ivec3{1, 1, 1}))
            )
        );
    }
    // The .mmg sdFbm().
    [[nodiscard]] auto fbm(glm::vec3 p, float d) const -> float
    {
        float s = 1.0f;
        for (int i = 0; i < m_iterations; ++i) {
            float n = s * base(p);
            if (m_mode == Fbm_mode::add) {
                n = smax(n, d - (m_scaling * s), m_smoothness * s);
                d = smin(n, d, m_smoothness * s);
            } else {
                d = smax(d - (m_scaling * s), -n, m_smoothness * s);
            }
            p = glm::vec3{
                ((0.02f * p.x) - (1.60f * p.y)) - (1.20f * p.z),
                ((1.60f * p.x) + (0.72f * p.y)) - (0.96f * p.z),
                ((1.20f * p.x) - (0.96f * p.y)) + (1.28f * p.z)
            };
            s = 0.5f * s;
        }
        return d;
    }

    Fbm_mode                            m_mode;
    int                                 m_iterations;
    float                               m_smoothness;
    float                               m_scaling;
    int                                 m_seed;
    std::shared_ptr<const Sdf_function> m_child;
};

// ---------------------------------------------------------------- make functions

auto make_repeat(const Inputs inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_repeat>(
        parameters.get_float("rx"),
        parameters.get_float("ry"),
        parameters.get_float("r"),
        parameters.get_int("seed"),
        get_sdf_input(inputs, 0)
    );
}
auto make_circle_repeat(const Inputs inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_circle_repeat>(parameters.get_float("c"), get_sdf_input(inputs, 0));
}
auto make_fbm(const Inputs inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_fbm>(
        parameters.get_enum("mode"),
        parameters.get_float("iterations"),
        parameters.get_float("smoothness"),
        parameters.get_float("scaling"),
        parameters.get_int("seed"),
        get_sdf_input(inputs, 0)
    );
}

} // anonymous namespace

void register_sdf_repeat(std::vector<Sdf_function_descriptor>& table)
{
    // Child: box3d(p, (0.4, 0.3, 0.2)) id 1. Expected values are float64 closed forms, with the
    // hashed angles and radii from sdf_hash() in integer arithmetic.
    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_repeat",
        .label      = "Repeat",
        .group      = "Domain operations",
        .inputs     = {single_input("in", "")},
        .parameters = {
            make_float_parameter("rx", "X", 3.0f, 1.0f, 32.0f, 1.0f),
            make_float_parameter("ry", "Y", 3.0f, 1.0f, 32.0f, 1.0f),
            make_float_parameter("r",  "R", 0.3f, 0.0f, 1.0f, 0.01f),
            make_int_parameter  ("seed", "Seed", 0, 0, 65535)
        },
        .make        = &make_repeat,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // rx = ry = 3, r = 0.3, seed 0
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.2f, .id = 1.0f},
                    {.position = {0.1f, 0.05f, 0.02f}, .distance = -0.101472386f, .id = 1.0f},
                    {.position = {0.2f, -0.1f, 0.05f}, .distance = -0.167021214f, .id = 1.0f},
                    {.position = {0.45f, 0.3f, -0.1f}, .distance = -0.0542252216f, .id = 1.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = -0.0724224991f, .id = 1.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.0146882565f, .id = 1.0f},
                    {.position = {0.0f, 0.0f, 0.6f}, .distance = 0.237812439f, .id = 1.0f},
                    {.position = {-0.35f, -0.7f, 0.15f}, .distance = -0.0692406733f, .id = 1.0f},
                    {.position = {1.3f, -1.1f, 0.12f}, .distance = -0.0660126004f, .id = 1.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"r", float_value(0.0f)}}, // no rotation: box3d(p in its cell)
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.2f, .id = 1.0f},
                    {.position = {0.1f, 0.05f, 0.02f}, .distance = -0.18f, .id = 1.0f},
                    {.position = {0.2f, -0.1f, 0.05f}, .distance = -0.149999999f, .id = 1.0f},
                    {.position = {0.45f, 0.3f, -0.1f}, .distance = -0.0999999985f, .id = 1.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = -0.0999999985f, .id = 1.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.100000012f, .id = 1.0f},
                    {.position = {0.0f, 0.0f, 0.6f}, .distance = 0.400000024f, .id = 1.0f},
                    {.position = {-0.35f, -0.7f, 0.15f}, .distance = -0.049999994f, .id = 1.0f},
                    {.position = {1.3f, -1.1f, 0.12f}, .distance = -0.0800000027f, .id = 1.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"rx", float_value(4.0f)}, {"ry", float_value(2.0f)}, {"r", float_value(1.0f)}, {"seed", int_value(7)}}, // exact cells at large coordinates
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.2f, .id = 1.0f},
                    {.position = {0.1f, 0.05f, 0.02f}, .distance = -0.122090028f, .id = 1.0f},
                    {.position = {0.2f, -0.1f, 0.05f}, .distance = -0.100880959f, .id = 1.0f},
                    {.position = {0.45f, 0.3f, -0.1f}, .distance = -0.0646431761f, .id = 1.0f},
                    {.position = {1024.0625f, -2047.875f, 0.125f}, .distance = -0.0362840494f, .id = 1.0f},
                    {.position = {-4096.1875f, 512.0625f, 0.0625f}, .distance = -0.144661552f, .id = 1.0f},
                    {.position = {65536.06f, 0.0625f, -0.03125f}, .distance = -0.108083258f, .id = 1.0f},
                    {.position = {-0.0625f, -131072.12f, 0.15625f}, .distance = -0.0404040081f, .id = 1.0f}
                }
            }
        }
    });
    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_circle_repeat",
        .label      = "Circle Repeat",
        .group      = "Domain operations",
        .inputs     = {single_input("in", "")},
        .parameters = {
            make_float_parameter("c", "Count", 5.0f, 1.0f, 32.0f, 1.0f)
        },
        .make        = &make_circle_repeat,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // count 5
                .points = {
                    {.position = {0.0f, 0.3f, 0.0f}, .distance = 1.1920929e-08f, .id = 1.0f},
                    {.position = {0.1f, 0.05f, 0.02f}, .distance = -0.18f, .id = 1.0f},
                    {.position = {0.2f, -0.1f, 0.05f}, .distance = -0.101541254f, .id = 1.0f},
                    {.position = {0.45f, 0.3f, -0.1f}, .distance = 0.220680518f, .id = 1.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.394240725f, .id = 1.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.625795741f, .id = 1.0f},
                    {.position = {0.05f, 0.1f, 0.6f}, .distance = 0.400000024f, .id = 1.0f},
                    {.position = {-0.35f, -0.7f, 0.15f}, .distance = 0.47203673f, .id = 1.0f},
                    {.position = {0.3f, -0.9f, 0.0f}, .distance = 0.604450878f, .id = 1.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"c", float_value(3.0f)}},
                .points = {
                    {.position = {0.0f, 0.3f, 0.0f}, .distance = 1.1920929e-08f, .id = 1.0f},
                    {.position = {0.1f, 0.05f, 0.02f}, .distance = -0.18f, .id = 1.0f},
                    {.position = {0.2f, -0.1f, 0.05f}, .distance = -0.0767949167f, .id = 1.0f},
                    {.position = {0.45f, 0.3f, -0.1f}, .distance = 0.0499999881f, .id = 1.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.223606822f, .id = 1.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.451422406f, .id = 1.0f},
                    {.position = {0.05f, 0.1f, 0.6f}, .distance = 0.400000024f, .id = 1.0f},
                    {.position = {-0.35f, -0.7f, 0.15f}, .distance = 0.354486172f, .id = 1.0f},
                    {.position = {0.3f, -0.9f, 0.0f}, .distance = 0.4696564f, .id = 1.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"c", float_value(2.5f)}}, // fractional count
                .points = {
                    {.position = {0.0f, 0.3f, 0.0f}, .distance = 1.1920929e-08f, .id = 1.0f},
                    {.position = {0.1f, 0.05f, 0.02f}, .distance = -0.18f, .id = 1.0f},
                    {.position = {0.2f, -0.1f, 0.05f}, .distance = -0.101541254f, .id = 1.0f},
                    {.position = {0.45f, 0.3f, -0.1f}, .distance = 0.0499999881f, .id = 1.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.223606822f, .id = 1.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.461671015f, .id = 1.0f},
                    {.position = {0.05f, 0.1f, 0.6f}, .distance = 0.400000024f, .id = 1.0f},
                    {.position = {-0.35f, -0.7f, 0.15f}, .distance = 0.47203673f, .id = 1.0f},
                    {.position = {0.3f, -0.9f, 0.0f}, .distance = 0.604450878f, .id = 1.0f}
                }
            }
        }
    });
    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_fbm",
        .label      = "SDF FBM",
        .group      = "Domain operations",
        .inputs     = {single_input("distance", "")},
        .parameters = {
            make_enum_parameter ("mode", "Mode", 0, {"Add", "Subtract"}),
            make_float_parameter("iterations", "Iterations", 5.0f, 0.0f, 10.0f, 1.0f),
            make_float_parameter("smoothness", "Smoothness", 0.3f, 0.0f, 1.0f, 0.01f),
            make_float_parameter("scaling", "Scaling", 0.0f, -1.0f, 1.0f, 0.01f),
            make_int_parameter  ("seed", "Seed", 0, 0, 65535)
        },
        .make        = &make_fbm,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // add, 5 octaves, smoothness 0.3, seed 0
                .points = {
                    {.position = {0.013f, 0.021f, 0.034f}, .distance = -0.175907223f, .id = 0.0f},
                    {.position = {0.31f, 0.13f, 0.06f}, .distance = -0.0899999976f, .id = 0.0f},
                    {.position = {0.43f, 0.27f, 0.17f}, .distance = 0.00889742649f, .id = 0.0f},
                    {.position = {-0.46f, 0.11f, 0.24f}, .distance = 0.0306259052f, .id = 0.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.372790976f, .id = 0.0f},
                    {.position = {0.02f, 0.04f, 0.61f}, .distance = 0.279124268f, .id = 0.0f},
                    {.position = {-0.35f, -0.7f, 0.15f}, .distance = 0.269716324f, .id = 0.0f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = -0.00908792508f, .id = 0.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"mode", int_value(1)}, {"scaling", float_value(0.2f)}, {"seed", int_value(3)}}, // subtract
                .points = {
                    {.position = {0.013f, 0.021f, 0.034f}, .distance = 0.0960829427f, .id = 0.0f},
                    {.position = {0.31f, 0.13f, 0.06f}, .distance = 0.0244197382f, .id = 0.0f},
                    {.position = {0.43f, 0.27f, 0.17f}, .distance = 0.00381234228f, .id = 0.0f},
                    {.position = {-0.46f, 0.11f, 0.24f}, .distance = 0.00836838077f, .id = 0.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.122401925f, .id = 0.0f},
                    {.position = {0.02f, 0.04f, 0.61f}, .distance = 0.0293211331f, .id = 0.0f},
                    {.position = {-0.35f, -0.7f, 0.15f}, .distance = 0.013536786f, .id = 0.0f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = -0.00992686697f, .id = 0.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"iterations", float_value(3.0f)}, {"smoothness", float_value(0.0f)}, {"scaling", float_value(-0.1f)}, {"seed", int_value(12345)}}, // plain min / max
                .points = {
                    {.position = {0.013f, 0.021f, 0.034f}, .distance = -0.165999998f, .id = 0.0f},
                    {.position = {0.31f, 0.13f, 0.06f}, .distance = -0.0899999976f, .id = 0.0f},
                    {.position = {0.43f, 0.27f, 0.17f}, .distance = 0.0300000072f, .id = 0.0f},
                    {.position = {-0.46f, 0.11f, 0.24f}, .distance = 0.0721110295f, .id = 0.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.50990193f, .id = 0.0f},
                    {.position = {0.02f, 0.04f, 0.61f}, .distance = 0.410000014f, .id = 0.0f},
                    {.position = {-0.35f, -0.7f, 0.15f}, .distance = 0.399999988f, .id = 0.0f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 1.36571398e-08f, .id = 0.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"iterations", float_value(0.0f)}}, // no octave: the child
                .points = {
                    {.position = {0.013f, 0.021f, 0.034f}, .distance = -0.165999998f, .id = 0.0f},
                    {.position = {0.31f, 0.13f, 0.06f}, .distance = -0.0899999976f, .id = 0.0f},
                    {.position = {0.43f, 0.27f, 0.17f}, .distance = 0.0300000072f, .id = 0.0f},
                    {.position = {-0.46f, 0.11f, 0.24f}, .distance = 0.0721110295f, .id = 0.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.50990193f, .id = 0.0f},
                    {.position = {0.02f, 0.04f, 0.61f}, .distance = 0.410000014f, .id = 0.0f}
                }
            }
        }
    });
}

} // namespace erhe::sdf
