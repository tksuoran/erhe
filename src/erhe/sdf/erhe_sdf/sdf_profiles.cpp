// Signed distance functions ported from Material Maker (addons/material_maker/nodes/
// sdcircle.mmg, sdbox.mmg, sdngon.mmg, sdrotate.mmg, sdcirclerepeat.mmg, sdf3d_revolution2.mmg,
// sdf3d_extrusion2.mmg), https://github.com/RodZill4/material-maker - MIT license,
// Copyright (c) 2018-present Rodolphe Suescun and contributors;
// license text in src/erhe/sdf/material_maker_license.txt.
// Parameter defaults are the values of the .mmg "parameters" block.
// Deviations (doc/plans/geometry_graph/sdf3d.md D4, D6): the profile plane drops the +0.5 uv offset, so a
// profile is centered on the origin (the circle, box and n-gon at (cx, cy), the revolution offset d from the
// axis); profiles read positions.xy and report id 0, as do the sdf3d outputs of the revolution and the
// extrusion; sdf2d_ngon clamps n to at least 3; the revolution and extrusion take the `axis` enum of the
// `2` variant of their .mmg (the swizzles yzx, xzy, xyz of its values).

#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_sdf/sdf_glsl_emitter.hpp"
#include "erhe_sdf/sdf_registration.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <span>
#include <string>

namespace erhe::sdf {

namespace {

using Inputs = std::span<const std::shared_ptr<const Sdf_function>>;

constexpr float degrees_to_radians = 0.01745329251f;
constexpr float half_pi            = 1.57079632679f;
constexpr float two_pi             = 6.28318530718f; // the .mmg constant of circle_repeat_transform_2d()

// The .mmg axis enum values X, Y, Z: the swizzle of uv that puts the (u, v, axis) of the operation in x, y, z.
constexpr std::array<std::array<int, 3>, 3> c_axis_swizzle{{{1, 2, 0}, {0, 2, 1}, {0, 1, 2}}};
constexpr std::array<const char*, 3>        c_axis_swizzle_glsl{"yzx", "xzy", "xyz"};

auto enum_value(const int index) -> Sdf_parameter_value
{
    return Sdf_parameter_value{.int_value = index};
}

auto float_value(const float value) -> Sdf_parameter_value
{
    return Sdf_parameter_value{.float_value = value};
}

auto profile_input(const std::string_view name, const std::string_view label) -> Sdf_input_descriptor
{
    return Sdf_input_descriptor{
        .name      = std::string{name},
        .label     = std::string{label},
        .link_mode = Sdf_link_mode::single_link,
        .dimension = Sdf_accepted_dimension::two
    };
}

// The box of a profile: its xy box, z extent [0, 0].
auto profile_bounds(const glm::vec2 center, const glm::vec2 half_size) -> erhe::math::Aabb
{
    return erhe::math::Aabb{
        .min = glm::vec3{center - half_size, 0.0f},
        .max = glm::vec3{center + half_size, 0.0f}
    };
}

// ---------------------------------------------------------------- GLSL library (the .mmg `global` text)

constexpr const char* c_glsl_sd_box =
    "float sdf3d_sd_box(vec2 uv, vec2 size) {\n"
    "    vec2 d = abs(uv) - size;\n"
    "    return length(max(d, vec2(0))) + min(max(d.x, d.y), 0.0);\n"
    "}\n";

constexpr const char* c_glsl_circle_repeat_transform_2d =
    "vec2 sdf3d_circle_repeat_transform_2d(vec2 p, float count) {\n"
    "    float r = 6.28318530718 / count;\n"
    "    float pa = atan(p.x, p.y);\n"
    "    float a = mod(pa + 0.5 * r, r) - 0.5 * r;\n"
    "    vec2 rv;\n"
    "    float c = cos(a - pa);\n"
    "    float s = sin(a - pa);\n"
    "    rv.x = p.x * c + p.y * s;\n"
    "    rv.y = -p.x * s + p.y * c;\n"
    "    return rv;\n"
    "}\n";

constexpr const char* c_glsl_sd_ngon =
    "float sdf3d_sdNgon(vec2 p, float r, float n) {\n"
    "    p = sdf3d_circle_repeat_transform_2d(p, n);\n"
    "    vec2 d = abs(p) - vec2(r * tan(3.14159265359 / n), r);\n"
    "    return p.y < r ? p.y - r : length(max(d, vec2(0))) + min(max(d.x, d.y), 0.0);\n"
    "}\n";

// ---------------------------------------------------------------- 2D shapes

class Sdf_circle_2d : public Sdf_function
{
public:
    Sdf_circle_2d(const float r, const glm::vec2 center) : m_r{r}, m_center{center} {}

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&
    ) const override
    {
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            distances[i] = glm::length(glm::vec2{positions[i]} - m_center) - m_r; // length(uv - c) - r
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    void get_lipschitz(std::span<const glm::vec3>, std::span<const float>, const std::span<float> bounds, Sdf_scratch&) const override
    {
        std::fill(bounds.begin(), bounds.end(), 1.0f);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        return profile_bounds(m_center, glm::vec2{std::max(m_r, 0.0f)});
    }
    auto is_exact() const -> bool override
    {
        return true;
    }
    auto get_dimension() const -> int override
    {
        return 2;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        const std::string r  = emitter.add_float_parameter(m_r);
        const std::string cx = emitter.add_float_parameter(m_center.x);
        const std::string cy = emitter.add_float_parameter(m_center.y);
        emitter.set_body("    return vec2(length(p.xy - vec2(" + cx + ", " + cy + ")) - " + r + ", 0.0);\n");
    }

private:
    float     m_r;
    glm::vec2 m_center;
};

class Sdf_box_2d : public Sdf_function
{
public:
    Sdf_box_2d(const glm::vec2 size, const glm::vec2 center) : m_size{size}, m_center{center} {}

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&
    ) const override
    {
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            const glm::vec2 d = glm::abs(glm::vec2{positions[i]} - m_center) - m_size; // sd_box(uv - c, (w, h))
            distances[i] = glm::length(glm::max(d, glm::vec2{0.0f})) + std::min(std::max(d.x, d.y), 0.0f);
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    void get_lipschitz(std::span<const glm::vec3>, std::span<const float>, const std::span<float> bounds, Sdf_scratch&) const override
    {
        std::fill(bounds.begin(), bounds.end(), 1.0f);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        return profile_bounds(m_center, glm::max(m_size, glm::vec2{0.0f}));
    }
    auto is_exact() const -> bool override
    {
        return true;
    }
    auto get_dimension() const -> int override
    {
        return 2;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.add_library_function("sdf3d_sd_box", c_glsl_sd_box);
        const std::string w  = emitter.add_float_parameter(m_size.x);
        const std::string h  = emitter.add_float_parameter(m_size.y);
        const std::string cx = emitter.add_float_parameter(m_center.x);
        const std::string cy = emitter.add_float_parameter(m_center.y);
        emitter.set_body("    return vec2(sdf3d_sd_box(p.xy - vec2(" + cx + ", " + cy + "), vec2(" + w + ", " + h + ")), 0.0);\n");
    }

private:
    glm::vec2 m_size;
    glm::vec2 m_center;
};

class Sdf_ngon_2d : public Sdf_function
{
public:
    Sdf_ngon_2d(const float n, const float r, const float rotation_degrees, const glm::vec2 center)
        : m_n       {std::max(n, 3.0f)}
        , m_r       {r}
        , m_rotation{(rotation_degrees * degrees_to_radians) - half_pi}
        , m_center  {center}
        , m_sector  {two_pi / m_n}
        , m_integer {std::floor(m_n) == m_n}
    {
    }

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&
    ) const override
    {
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            distances[i] = ngon(rotate(glm::vec2{positions[i]} - m_center));
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    void get_lipschitz(
        const std::span<const glm::vec3> centers,
        const std::span<const float>     radii,
        const std::span<float>           bounds,
        Sdf_scratch&
    ) const override
    {
        std::fill(bounds.begin(), bounds.end(), 1.0f);
        if (m_integer) {
            return; // the sectors tile the plane and the map is continuous across their boundaries
        }
        // A fractional n leaves a discontinuity along the atan() seam (-y of the rotated frame) and its origin.
        constexpr float pi = 3.14159265359f;
        for (std::size_t i = 0, end = centers.size(); i < end; ++i) {
            const glm::vec2 c   = rotate(glm::vec2{centers[i]} - m_center);
            const float     rho = glm::length(c);
            if (rho <= radii[i]) {
                bounds[i] = sdf_infinity;
                continue;
            }
            const float pa        = std::atan2(c.x, c.y);
            const float half_span = (std::asin(radii[i] / rho) * 1.001f) + 1.0e-6f; // margin for rounding
            if (((pa - half_span) <= -pi) || ((pa + half_span) >= pi)) {
                bounds[i] = sdf_infinity;
            }
        }
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        // The circle through the vertices, whose radius is r / cos(pi / n).
        const float circumradius = std::max(m_r, 0.0f) / std::cos(3.14159265359f / m_n);
        return profile_bounds(m_center, glm::vec2{circumradius});
    }
    auto is_exact() const -> bool override
    {
        return m_integer;
    }
    auto get_dimension() const -> int override
    {
        return 2;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.add_library_function("sdf3d_circle_repeat_transform_2d", c_glsl_circle_repeat_transform_2d);
        emitter.add_library_function("sdf3d_sdNgon", c_glsl_sd_ngon);
        const std::string n        = emitter.add_float_parameter(m_n);
        const std::string r        = emitter.add_float_parameter(m_r);
        const std::string rotation = emitter.add_float_parameter(m_rotation);
        const std::string cx       = emitter.add_float_parameter(m_center.x);
        const std::string cy       = emitter.add_float_parameter(m_center.y);
        emitter.set_body(
            "    vec2 uv = p.xy - vec2(" + cx + ", " + cy + ");\n"
            "    float c = cos(" + rotation + ");\n"
            "    float s = sin(" + rotation + ");\n"
            "    vec2 q = vec2(uv.x * c + uv.y * s, -uv.x * s + uv.y * c);\n"
            "    return vec2(sdf3d_sdNgon(q, " + r + ", " + n + "), 0.0);\n"
        );
    }

private:
    // The .mmg rotate(): uv by m_rotation.
    [[nodiscard]] auto rotate(const glm::vec2 uv) const -> glm::vec2
    {
        const float c = std::cos(m_rotation);
        const float s = std::sin(m_rotation);
        return glm::vec2{(uv.x * c) + (uv.y * s), (-uv.x * s) + (uv.y * c)};
    }
    // The .mmg sdNgon() with circle_repeat_transform_2d() inlined.
    [[nodiscard]] auto ngon(const glm::vec2 p) const -> float
    {
        const float r  = m_sector;
        const float pa = std::atan2(p.x, p.y);
        const float q  = pa + (0.5f * r);
        const float a  = (q - (r * std::floor(q / r))) - (0.5f * r);
        const float c  = std::cos(a - pa);
        const float s  = std::sin(a - pa);
        const glm::vec2 t{(p.x * c) + (p.y * s), (-p.x * s) + (p.y * c)};
        const glm::vec2 d = glm::abs(t) - glm::vec2{m_r * std::tan(3.14159265359f / m_n), m_r};
        return (t.y < m_r) ? (t.y - m_r) : (glm::length(glm::max(d, glm::vec2{0.0f})) + std::min(std::max(d.x, d.y), 0.0f));
    }

    float     m_n;
    float     m_r;
    float     m_rotation; // radians
    glm::vec2 m_center;
    float     m_sector;
    bool      m_integer;
};

// ---------------------------------------------------------------- 3D from a profile

// Revolves a profile around an axis: the profile coordinates are (distance from the axis - d, position along the axis).
class Sdf_revolution : public Sdf_function
{
public:
    Sdf_revolution(const int axis, const float d, std::shared_ptr<const Sdf_function> child)
        : m_axis{std::clamp(axis, 0, 2)}, m_d{d}, m_child{std::move(child)}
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
        map(positions, mapped.get());
        m_child->evaluate(mapped.get(), distances, std::span<float>{}, scratch);
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    void get_lipschitz(
        const std::span<const glm::vec3> centers,
        const std::span<const float>     radii,
        const std::span<float>           bounds,
        Sdf_scratch&                     scratch
    ) const override
    {
        // The map is 1-Lipschitz, so the image of a sphere lies in the sphere of the same radius around the image of its center.
        const Sdf_scratch::Vec3_buffer mapped{scratch, centers.size()};
        map(centers, mapped.get());
        m_child->get_lipschitz(mapped.get(), radii, bounds, scratch);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        const erhe::math::Aabb child_bounds = m_child->get_bounds();
        if (is_unbounded(child_bounds)) {
            return child_bounds;
        }
        const std::array<int, 3>& swizzle = c_axis_swizzle[static_cast<std::size_t>(m_axis)];
        const float               radius  = std::max(child_bounds.max.x + m_d, 0.0f);
        erhe::math::Aabb          result;
        result.min[swizzle[0]] = -radius;
        result.max[swizzle[0]] =  radius;
        result.min[swizzle[1]] = -radius;
        result.max[swizzle[1]] =  radius;
        result.min[swizzle[2]] = child_bounds.min.y;
        result.max[swizzle[2]] = child_bounds.max.y;
        return result;
    }
    auto is_exact() const -> bool override
    {
        return false; // a profile that crosses the axis or is itself a bound
    }
    auto get_clamp_distance() const -> float override
    {
        return m_child->get_clamp_distance();
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        const std::string child = emitter.emit_child(*m_child);
        const std::string d     = emitter.add_float_parameter(m_d);
        emitter.set_body(
            std::string{"    vec3 a = p."} + c_axis_swizzle_glsl[static_cast<std::size_t>(m_axis)] + ";\n"
            "    return vec2(" + child + "(vec3(length(a.xy) - " + d + ", a.z, 0.0)).x, 0.0);\n"
        );
    }

private:
    void map(const std::span<const glm::vec3> positions, const std::span<glm::vec3> mapped) const
    {
        const std::array<int, 3>& swizzle = c_axis_swizzle[static_cast<std::size_t>(m_axis)];
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            const glm::vec3 p = positions[i];
            mapped[i] = glm::vec3{glm::length(glm::vec2{p[swizzle[0]], p[swizzle[1]]}) - m_d, p[swizzle[2]], 0.0f};
        }
    }

    int                                 m_axis;
    float                               m_d;
    std::shared_ptr<const Sdf_function> m_child;
};

// Extrudes a profile along an axis to the half length d on both sides.
class Sdf_extrusion : public Sdf_function
{
public:
    Sdf_extrusion(const int axis, const float d, std::shared_ptr<const Sdf_function> child)
        : m_axis{std::clamp(axis, 0, 2)}, m_d{d}, m_child{std::move(child)}
    {
    }

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&                     scratch
    ) const override
    {
        const std::array<int, 3>&      swizzle = c_axis_swizzle[static_cast<std::size_t>(m_axis)];
        const Sdf_scratch::Vec3_buffer mapped{scratch, positions.size()};
        map(positions, mapped.get());
        m_child->evaluate(mapped.get(), distances, std::span<float>{}, scratch);
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            const glm::vec2 w{distances[i], std::abs(positions[i][swizzle[2]]) - m_d};
            distances[i] = std::min(std::max(w.x, w.y), 0.0f) + glm::length(glm::max(w, glm::vec2{0.0f}));
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    void get_lipschitz(
        const std::span<const glm::vec3> centers,
        const std::span<const float>     radii,
        const std::span<float>           bounds,
        Sdf_scratch&                     scratch
    ) const override
    {
        // The gradient is a unit mix of the profile's gradient (in the profile plane) and the axis direction.
        const Sdf_scratch::Vec3_buffer mapped{scratch, centers.size()};
        map(centers, mapped.get());
        m_child->get_lipschitz(mapped.get(), radii, bounds, scratch);
        for (float& bound : bounds) {
            bound = std::max(bound, 1.0f);
        }
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        const erhe::math::Aabb child_bounds = m_child->get_bounds();
        if (is_unbounded(child_bounds)) {
            return child_bounds;
        }
        const std::array<int, 3>& swizzle = c_axis_swizzle[static_cast<std::size_t>(m_axis)];
        const float               half    = std::max(m_d, 0.0f);
        erhe::math::Aabb          result;
        result.min[swizzle[0]] = child_bounds.min.x;
        result.max[swizzle[0]] = child_bounds.max.x;
        result.min[swizzle[1]] = child_bounds.min.y;
        result.max[swizzle[1]] = child_bounds.max.y;
        result.min[swizzle[2]] = -half;
        result.max[swizzle[2]] =  half;
        return result;
    }
    auto is_exact() const -> bool override
    {
        return m_child->is_exact();
    }
    auto get_clamp_distance() const -> float override
    {
        return m_child->get_clamp_distance(); // max(w.x, w.y) form: a plateau of w.x stays a plateau
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        const std::string child = emitter.emit_child(*m_child);
        const std::string d     = emitter.add_float_parameter(m_d);
        emitter.set_body(
            std::string{"    vec3 a = p."} + c_axis_swizzle_glsl[static_cast<std::size_t>(m_axis)] + ";\n"
            "    vec2 w = vec2(" + child + "(vec3(a.xy, 0.0)).x, abs(a.z) - " + d + ");\n"
            "    return vec2(min(max(w.x, w.y), 0.0) + length(max(w, 0.0)), 0.0);\n"
        );
    }

private:
    void map(const std::span<const glm::vec3> positions, const std::span<glm::vec3> mapped) const
    {
        const std::array<int, 3>& swizzle = c_axis_swizzle[static_cast<std::size_t>(m_axis)];
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            mapped[i] = glm::vec3{positions[i][swizzle[0]], positions[i][swizzle[1]], 0.0f};
        }
    }

    int                                 m_axis;
    float                               m_d;
    std::shared_ptr<const Sdf_function> m_child;
};

// ---------------------------------------------------------------- factories

auto make_circle_2d(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_circle_2d>(parameters.get_float("r"), glm::vec2{parameters.get_float("cx"), parameters.get_float("cy")});
}

auto make_box_2d(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_box_2d>(
        glm::vec2{parameters.get_float("w"), parameters.get_float("h")},
        glm::vec2{parameters.get_float("cx"), parameters.get_float("cy")}
    );
}

auto make_ngon_2d(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_ngon_2d>(
        parameters.get_float("n"),
        parameters.get_float("r"),
        parameters.get_float("rot"),
        glm::vec2{parameters.get_float("cx"), parameters.get_float("cy")}
    );
}

auto make_revolution(const Inputs inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_revolution>(parameters.get_enum("axis"), parameters.get_float("d"), get_sdf_input(inputs, 0));
}

auto make_extrusion(const Inputs inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_extrusion>(parameters.get_enum("axis"), parameters.get_float("d"), get_sdf_input(inputs, 0));
}

} // anonymous namespace

void register_sdf_profiles(std::vector<Sdf_function_descriptor>& table)
{
    // Profiles read positions.xy, so the sample points carry arbitrary z.
    table.push_back(Sdf_function_descriptor{
        .name       = "sdf2d_circle",
        .label      = "Circle (2D)",
        .group      = "Profiles",
        .inputs     = {},
        .parameters = {
            make_float_parameter("r",  "Radius",   0.4f, 0.0f, 1.0f,  0.01f),
            make_float_parameter("cx", "Center X", 0.0f, -1.0f, 1.0f, 0.01f),
            make_float_parameter("cy", "Center Y", 0.0f, -1.0f, 1.0f, 0.01f)
        },
        .make        = &make_circle_2d,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.4f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.6f},
                    {.position = {0.0f, 0.4f, 0.5f}, .distance = 0.0f},
                    {.position = {0.3f, 0.4f, -0.7f}, .distance = 0.1f},
                    {.position = {-0.5f, 0.2f, 0.0f}, .distance = 0.138516481f},
                    {.position = {0.15f, -0.35f, 0.2f}, .distance = -0.0192113447f},
                    {.position = {0.6f, 0.65f, 0.0f}, .distance = 0.484590301f},
                    {.position = {-0.2f, -0.1f, 1.0f}, .distance = -0.176393202f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"cx", float_value(0.2f)}, {"cy", float_value(-0.1f)}, {"r", float_value(0.25f)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.0263932023f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.556225775f},
                    {.position = {0.0f, 0.4f, 0.5f}, .distance = 0.288516481f},
                    {.position = {0.3f, 0.4f, -0.7f}, .distance = 0.259901951f},
                    {.position = {-0.5f, 0.2f, 0.0f}, .distance = 0.511577311f},
                    {.position = {0.15f, -0.35f, 0.2f}, .distance = 0.00495097568f},
                    {.position = {0.6f, 0.65f, 0.0f}, .distance = 0.6f},
                    {.position = {-0.2f, -0.1f, 1.0f}, .distance = 0.15f}
                }
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf2d_box",
        .label      = "Box (2D)",
        .group      = "Profiles",
        .inputs     = {},
        .parameters = {
            make_float_parameter("w",  "Width",    0.3f, 0.0f, 1.0f,  0.01f),
            make_float_parameter("h",  "Height",   0.2f, 0.0f, 1.0f,  0.01f),
            make_float_parameter("cx", "Center X", 0.0f, -1.0f, 1.0f, 0.01f),
            make_float_parameter("cy", "Center Y", 0.0f, -1.0f, 1.0f, 0.01f)
        },
        .make        = &make_box_2d,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.2f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.7f},
                    {.position = {0.0f, 0.4f, 0.5f}, .distance = 0.2f},
                    {.position = {0.3f, 0.4f, -0.7f}, .distance = 0.2f},
                    {.position = {-0.5f, 0.2f, 0.0f}, .distance = 0.2f},
                    {.position = {0.15f, -0.35f, 0.2f}, .distance = 0.15f},
                    {.position = {0.6f, 0.65f, 0.0f}, .distance = 0.540832691f},
                    {.position = {-0.2f, -0.1f, 1.0f}, .distance = -0.1f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"w", float_value(0.15f)}, {"h", float_value(0.35f)}, {"cx", float_value(-0.1f)}, {"cy", float_value(0.2f)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.05f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.95f},
                    {.position = {0.0f, 0.4f, 0.5f}, .distance = -0.05f},
                    {.position = {0.3f, 0.4f, -0.7f}, .distance = 0.25f},
                    {.position = {-0.5f, 0.2f, 0.0f}, .distance = 0.25f},
                    {.position = {0.15f, -0.35f, 0.2f}, .distance = 0.223606798f},
                    {.position = {0.6f, 0.65f, 0.0f}, .distance = 0.559016994f},
                    {.position = {-0.2f, -0.1f, 1.0f}, .distance = -0.05f}
                }
            }
        }
    });

    // Sets 1 - 4 are exact polygons (the apothem direction is rot degrees from +x); set 5 has a fractional n.
    table.push_back(Sdf_function_descriptor{
        .name       = "sdf2d_ngon",
        .label      = "N-gon (2D)",
        .group      = "Profiles",
        .inputs     = {},
        .parameters = {
            make_float_parameter("n",   "N",        5.0f, 3.0f, 12.0f,   1.0f),
            make_float_parameter("r",   "Radius",   0.4f, 0.0f, 1.0f,    0.01f),
            make_float_parameter("rot", "Rotation", 0.0f, -180.0f, 180.0f, 0.01f),
            make_float_parameter("cx",  "Center X", 0.0f, -0.5f, 0.5f,   0.01f),
            make_float_parameter("cy",  "Center Y", 0.0f, -0.5f, 0.5f,   0.01f)
        },
        .make        = &make_ngon_2d,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.4f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.6f},
                    {.position = {0.0f, 0.4f, 0.5f}, .distance = -0.0195773935f},
                    {.position = {0.3f, 0.4f, -0.7f}, .distance = 0.0731277048f},
                    {.position = {-0.5f, 0.2f, 0.0f}, .distance = 0.122065548f},
                    {.position = {0.15f, -0.35f, 0.2f}, .distance = -0.0207776701f},
                    {.position = {0.6f, 0.65f, 0.0f}, .distance = 0.41128595f},
                    {.position = {-0.2f, -0.1f, 1.0f}, .distance = -0.179418076f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"n", float_value(4.0f)}, {"r", float_value(0.3f)}, {"rot", float_value(45.0f)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.3f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.575735931f},
                    {.position = {0.0f, 0.4f, 0.5f}, .distance = -0.0171572875f},
                    {.position = {0.3f, 0.4f, -0.7f}, .distance = 0.194974747f},
                    {.position = {-0.5f, 0.2f, 0.0f}, .distance = 0.194974747f},
                    {.position = {0.15f, -0.35f, 0.2f}, .distance = 0.0535533906f},
                    {.position = {0.6f, 0.65f, 0.0f}, .distance = 0.583883476f},
                    {.position = {-0.2f, -0.1f, 1.0f}, .distance = -0.0878679656f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"n", float_value(3.0f)}, {"r", float_value(0.25f)}, {"rot", float_value(-30.0f)}, {"cx", float_value(0.1f)}, {"cy", float_value(-0.2f)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.05f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.469656403f},
                    {.position = {0.0f, 0.4f, 0.5f}, .distance = 0.35f},
                    {.position = {0.3f, 0.4f, -0.7f}, .distance = 0.35f},
                    {.position = {-0.5f, 0.2f, 0.0f}, .distance = 0.224465493f},
                    {.position = {0.15f, -0.35f, 0.2f}, .distance = -0.13169873f},
                    {.position = {0.6f, 0.65f, 0.0f}, .distance = 0.603727834f},
                    {.position = {-0.2f, -0.1f, 1.0f}, .distance = -0.0401923789f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"n", float_value(6.0f)}, {"r", float_value(0.35f)}, {"rot", float_value(90.0f)}, {"cx", float_value(-0.1f)}, {"cy", float_value(0.15f)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.18839746f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.711838408f},
                    {.position = {0.0f, 0.4f, 0.5f}, .distance = -0.1f},
                    {.position = {0.3f, 0.4f, -0.7f}, .distance = 0.121410162f},
                    {.position = {-0.5f, 0.2f, 0.0f}, .distance = 0.0214101615f},
                    {.position = {0.15f, -0.35f, 0.2f}, .distance = 0.157470747f},
                    {.position = {0.6f, 0.65f, 0.0f}, .distance = 0.506217783f},
                    {.position = {-0.2f, -0.1f, 1.0f}, .distance = -0.1f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"n", float_value(4.5f)}, {"r", float_value(0.3f)}, {"rot", float_value(20.0f)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.3f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.646033265f},
                    {.position = {0.0f, 0.4f, 0.5f}, .distance = 0.0939231012f},
                    {.position = {0.3f, 0.4f, -0.7f}, .distance = 0.120654346f},
                    {.position = {-0.5f, 0.2f, 0.0f}, .distance = 0.2f},
                    {.position = {0.15f, -0.35f, 0.2f}, .distance = 0.0781088913f},
                    {.position = {0.6f, 0.65f, 0.0f}, .distance = 0.509895513f},
                    {.position = {-0.2f, -0.1f, 1.0f}, .distance = -0.0825123504f}
                }
            }
        }
    });

    // Child: rectangle (0.4, 0.3) in the profile plane. Profile coordinates (length(a.xy) - d, a.z), a = p.<axis swizzle>.
    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_revolution",
        .label      = "Revolution",
        .group      = "From profiles",
        .inputs     = {profile_input("in", "")},
        .parameters = {
            make_enum_parameter ("axis", "Axis", 2, {"X", "Y", "Z"}),
            make_float_parameter("d",    "Offset", 0.25f, 0.0f, 1.0f, 0.01f)
        },
        .make        = &make_revolution,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.15f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = -0.15f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.25f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.271954446f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.35f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.7f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.0711102551f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = -0.1f},
                    {.position = {0.1f, 0.3f, 0.4f}, .distance = 0.1f},
                    {.position = {0.3f, -0.2f, 0.6f}, .distance = 0.3f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(0)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.15f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.2f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.1f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.6f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.35f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.35f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.3f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.1f},
                    {.position = {0.1f, 0.3f, 0.4f}, .distance = -0.15f},
                    {.position = {0.3f, -0.2f, 0.6f}, .distance = 0.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(1)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.15f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = -0.15f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.2f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.298683298f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.7f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.35f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.1f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.0f},
                    {.position = {0.1f, 0.3f, 0.4f}, .distance = 0.0f},
                    {.position = {0.3f, -0.2f, 0.6f}, .distance = 0.0208203932f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"d", float_value(0.6f)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.2f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = -0.3f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.0236067977f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.728010989f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = -0.2f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = -0.1f},
                    {.position = {0.1f, 0.3f, 0.4f}, .distance = 0.1f},
                    {.position = {0.3f, -0.2f, 0.6f}, .distance = 0.3f}
                }
            }
        }
    });

    // Child: rectangle (0.4, 0.3). w = (profile(a.xy), abs(a.z) - d), a = p.<axis swizzle>.
    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_extrusion",
        .label      = "Extrusion",
        .group      = "From profiles",
        .inputs     = {profile_input("in", "")},
        .parameters = {
            make_enum_parameter ("axis", "Axis", 1, {"X", "Y", "Z"}),
            make_float_parameter("d",    "Length", 0.3f, 0.0f, 1.0f, 0.01f)
        },
        .make        = &make_extrusion,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.3f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.1f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.2f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.5f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.7f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.7f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.223606798f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.0f},
                    {.position = {0.1f, 0.3f, 0.4f}, .distance = 0.1f},
                    {.position = {0.3f, -0.2f, 0.6f}, .distance = 0.3f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(0)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.3f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.2f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.1f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.6f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.6f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.7f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.3f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.1f},
                    {.position = {0.1f, 0.3f, 0.4f}, .distance = 0.1f},
                    {.position = {0.3f, -0.2f, 0.6f}, .distance = 0.3f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(2)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.3f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.1f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.2f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.5f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.7f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.7f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.223606798f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.0f},
                    {.position = {0.1f, 0.3f, 0.4f}, .distance = 0.1f},
                    {.position = {0.3f, -0.2f, 0.6f}, .distance = 0.3f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"d", float_value(0.1f)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.1f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.1f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = 0.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.509901951f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.9f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.7f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.360555128f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.2f},
                    {.position = {0.1f, 0.3f, 0.4f}, .distance = 0.223606798f},
                    {.position = {0.3f, -0.2f, 0.6f}, .distance = 0.316227766f}
                }
            }
        }
    });
}

} // namespace erhe::sdf
