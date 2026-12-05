// Signed distance functions ported from Material Maker (addons/material_maker/nodes/
// sdf3d_morph.mmg, sdf3d_scale_xyz.mmg, sdf3d_elongation.mmg, sdf3d_rounded.mmg, sdf3d_bend.mmg),
// https://github.com/RodZill4/material-maker - MIT license,
// Copyright (c) 2018-present Rodolphe Suescun and contributors;
// license text in src/erhe/sdf/material_maker_license.txt.
// Parameter defaults are the values of the .mmg "parameters" block.
// Deviations (doc/plans/geometry_graph/sdf3d.md D4): sdf3d_scale_xyz clamps each factor s * sx, s * sy,
// s * sz to at least 0.001; sdf3d_morph clamps its amount to [0, 1] (the .mmg range) and reports id 0,
// as its sdf3d output carries no color; sdf3d_bend omits the unused constant k of Bend3d().

#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_sdf/sdf_glsl_emitter.hpp"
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

constexpr float min_scale = 0.001f;

auto float_value(const float value) -> Sdf_parameter_value
{
    return Sdf_parameter_value{.float_value = value};
}

// Aabb grown by a different amount on each axis; an unbounded box stays unbounded.
auto bounds_grown_xyz(const erhe::math::Aabb& bounds, const glm::vec3 amount) -> erhe::math::Aabb
{
    if (is_unbounded(bounds)) {
        return bounds;
    }
    return erhe::math::Aabb{.min = bounds.min - amount, .max = bounds.max + amount};
}

auto single_input(const std::string_view name, const std::string_view label, const Sdf_accepted_dimension dimension) -> Sdf_input_descriptor
{
    return Sdf_input_descriptor{
        .name      = std::string{name},
        .label     = std::string{label},
        .link_mode = Sdf_link_mode::single_link,
        .dimension = dimension
    };
}

// ---------------------------------------------------------------- GLSL library (the .mmg `global` text)

constexpr const char* c_glsl_bend3d =
    "vec3 Bend3d(vec3 uv, float r) {\n"
    "    float c = cos(r * uv.x);\n"
    "    float s = sin(r * uv.x);\n"
    "    mat2  m = mat2(vec2(c, -s), vec2(s, c));\n"
    "    return vec3(m * uv.xy, uv.z);\n"
    "}\n";

// ---------------------------------------------------------------- nodes

class Sdf_morph : public Sdf_function
{
public:
    Sdf_morph(const float amount, std::shared_ptr<const Sdf_function> a, std::shared_ptr<const Sdf_function> b)
        : m_amount{std::clamp(amount, 0.0f, 1.0f)}, m_a{std::move(a)}, m_b{std::move(b)}
    {
    }

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&                     scratch
    ) const override
    {
        const Sdf_scratch::Float_buffer b_distances{scratch, positions.size()};
        m_a->evaluate(positions, distances, std::span<float>{}, scratch);
        m_b->evaluate(positions, b_distances.get(), std::span<float>{}, scratch);
        const std::span<const float> bd = b_distances.get();
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            distances[i] = glm::mix(distances[i], bd[i], m_amount); // mix($in1($uv), $in2($uv), $amount)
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
        const Sdf_scratch::Float_buffer b_bounds{scratch, centers.size()};
        m_a->get_lipschitz(centers, radii, bounds, scratch);
        m_b->get_lipschitz(centers, radii, b_bounds.get(), scratch);
        for (std::size_t i = 0, end = centers.size(); i < end; ++i) {
            bounds[i] = std::max(bounds[i], b_bounds.get()[i]);
        }
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        return bounds_union(m_a->get_bounds(), m_b->get_bounds());
    }
    auto is_exact() const -> bool override
    {
        return false;
    }
    auto get_clamp_distance() const -> float override
    {
        // A mix of a clamped value and any other reads the clamp, whatever the result.
        if (m_amount == 0.0f) {
            return m_a->get_clamp_distance();
        }
        if (m_amount == 1.0f) {
            return m_b->get_clamp_distance();
        }
        return std::isinf(clamp_distance_min(*m_a, *m_b)) ? sdf_infinity : 0.0f;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        const std::string a      = emitter.emit_child(*m_a);
        const std::string b      = emitter.emit_child(*m_b);
        const std::string amount = emitter.add_float_parameter(m_amount);
        emitter.set_body("    return vec2(mix(" + a + "(p).x, " + b + "(p).x, " + amount + "), 0.0);\n");
    }

private:
    float                               m_amount;
    std::shared_ptr<const Sdf_function> m_a;
    std::shared_ptr<const Sdf_function> m_b;
};

class Sdf_scale_xyz : public Sdf_function
{
public:
    Sdf_scale_xyz(const float s, const glm::vec3 scale, std::shared_ptr<const Sdf_function> child)
        : m_scale{
            std::max(s * scale.x, min_scale), // D4: zero scale clamp
            std::max(s * scale.y, min_scale),
            std::max(s * scale.z, min_scale)
        }
        , m_min_scale{std::min(std::min(m_scale.x, m_scale.y), m_scale.z)}
        , m_child    {std::move(child)}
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
            q[i] = positions[i] / m_scale;
        }
        m_child->evaluate(q, distances, ids, scratch);
        for (float& distance : distances) {
            distance *= m_min_scale;
        }
    }
    void get_lipschitz(
        const std::span<const glm::vec3> centers,
        const std::span<const float>     radii,
        const std::span<float>           bounds,
        Sdf_scratch&                     scratch
    ) const override
    {
        // The image of a sphere lies in the sphere (center / scale, radius / smallest scale).
        const Sdf_scratch::Vec3_buffer  mapped      {scratch, centers.size()};
        const Sdf_scratch::Float_buffer mapped_radii{scratch, centers.size()};
        const std::span<glm::vec3>      q = mapped.get();
        const std::span<float>          r = mapped_radii.get();
        for (std::size_t i = 0, end = centers.size(); i < end; ++i) {
            q[i] = centers[i] / m_scale;
            r[i] = radii[i] / m_min_scale;
        }
        m_child->get_lipschitz(q, r, bounds, scratch);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        const erhe::math::Aabb child_bounds = m_child->get_bounds();
        if (is_unbounded(child_bounds)) {
            return child_bounds;
        }
        return erhe::math::Aabb{.min = child_bounds.min * m_scale, .max = child_bounds.max * m_scale};
    }
    auto is_exact() const -> bool override
    {
        return false;
    }
    auto get_clamp_distance() const -> float override
    {
        return m_child->get_clamp_distance() * m_min_scale;
    }
    auto get_dimension() const -> int override
    {
        return m_child->get_dimension();
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        const std::string child = emitter.emit_child(*m_child);
        const std::string s     = emitter.add_vec3_parameter(m_scale);
        emitter.set_body(
            "    vec3 s = " + s + ";\n"
            "    vec2 d = " + child + "(p / s);\n"
            "    return vec2(d.x * min(min(s.x, s.y), s.z), d.y);\n"
        );
    }

private:
    glm::vec3                           m_scale;
    float                               m_min_scale;
    std::shared_ptr<const Sdf_function> m_child;
};

class Sdf_elongation : public Sdf_function
{
public:
    Sdf_elongation(const glm::vec3 length, std::shared_ptr<const Sdf_function> child)
        : m_length{glm::abs(length)}, m_child{std::move(child)}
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
            q[i] = positions[i] - glm::clamp(positions[i], -m_length, m_length); // $uv - clamp($uv, -abs(v), abs(v))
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
        // The map is 1-Lipschitz, so the image of a sphere lies in (map(center), radius).
        const Sdf_scratch::Vec3_buffer mapped{scratch, centers.size()};
        const std::span<glm::vec3>     q = mapped.get();
        for (std::size_t i = 0, end = centers.size(); i < end; ++i) {
            q[i] = centers[i] - glm::clamp(centers[i], -m_length, m_length);
        }
        m_child->get_lipschitz(q, radii, bounds, scratch);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        return bounds_grown_xyz(m_child->get_bounds(), m_length);
    }
    auto is_exact() const -> bool override
    {
        return false;
    }
    auto get_clamp_distance() const -> float override
    {
        return m_child->get_clamp_distance();
    }
    auto get_dimension() const -> int override
    {
        return m_child->get_dimension();
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        const std::string child  = emitter.emit_child(*m_child);
        const std::string length = emitter.add_vec3_parameter(m_length);
        emitter.set_body("    vec3 e = abs(" + length + ");\n    return " + child + "(p - clamp(p, -e, e));\n");
    }

private:
    glm::vec3                           m_length;
    std::shared_ptr<const Sdf_function> m_child;
};

class Sdf_rounded : public Sdf_function
{
public:
    Sdf_rounded(const float radius, std::shared_ptr<const Sdf_function> child)
        : m_radius{radius}, m_child{std::move(child)}
    {
    }

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&                     scratch
    ) const override
    {
        m_child->evaluate(positions, distances, ids, scratch);
        for (float& distance : distances) {
            distance -= m_radius;
        }
    }
    void get_lipschitz(
        const std::span<const glm::vec3> centers,
        const std::span<const float>     radii,
        const std::span<float>           bounds,
        Sdf_scratch&                     scratch
    ) const override
    {
        m_child->get_lipschitz(centers, radii, bounds, scratch);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        const erhe::math::Aabb child_bounds = m_child->get_bounds();
        erhe::math::Aabb       result       = bounds_grown(child_bounds, m_radius);
        if ((m_child->get_dimension() == 2) && !is_unbounded(child_bounds)) {
            result.min.z = child_bounds.min.z; // a profile's z extent stays [0, 0]
            result.max.z = child_bounds.max.z;
        }
        return result;
    }
    auto is_exact() const -> bool override
    {
        return m_child->is_exact();
    }
    auto get_clamp_distance() const -> float override
    {
        return clamp_distance_shrunk(m_child->get_clamp_distance(), m_radius);
    }
    auto get_dimension() const -> int override
    {
        return m_child->get_dimension();
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        const std::string child  = emitter.emit_child(*m_child);
        const std::string radius = emitter.add_float_parameter(m_radius);
        emitter.set_body("    vec2 v = " + child + "(p);\n    return vec2(v.x - " + radius + ", v.y);\n");
    }

private:
    float                               m_radius;
    std::shared_ptr<const Sdf_function> m_child;
};

class Sdf_color : public Sdf_function
{
public:
    Sdf_color(const int id, std::shared_ptr<const Sdf_function> child)
        : m_id{id}, m_child{std::move(child)}
    {
    }

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&                     scratch
    ) const override
    {
        m_child->evaluate(positions, distances, ids, scratch);
        for (float& id : ids) {
            id = static_cast<float>(m_id);
        }
    }
    void get_lipschitz(
        const std::span<const glm::vec3> centers,
        const std::span<const float>     radii,
        const std::span<float>           bounds,
        Sdf_scratch&                     scratch
    ) const override
    {
        m_child->get_lipschitz(centers, radii, bounds, scratch);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        return m_child->get_bounds();
    }
    auto is_exact() const -> bool override
    {
        return m_child->is_exact();
    }
    auto get_clamp_distance() const -> float override
    {
        return m_child->get_clamp_distance();
    }
    auto get_dimension() const -> int override
    {
        return m_child->get_dimension();
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        const std::string child = emitter.emit_child(*m_child);
        const std::string id    = emitter.add_int_parameter(m_id);
        emitter.set_body("    vec2 v = " + child + "(p);\n    return vec2(v.x, float(" + id + "));\n");
    }

private:
    int                                 m_id;
    std::shared_ptr<const Sdf_function> m_child;
};

class Sdf_bend : public Sdf_function
{
public:
    Sdf_bend(const float r, std::shared_ptr<const Sdf_function> child)
        : m_r{r}, m_child{std::move(child)}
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
            q[i] = bend(positions[i]);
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
        // Local bound of the map over each sphere: 1 + |r| * rho, rho the largest length(p.xy).
        const std::size_t               count = centers.size();
        const Sdf_scratch::Vec3_buffer  mapped      {scratch, count};
        const Sdf_scratch::Float_buffer mapped_radii{scratch, count};
        const Sdf_scratch::Float_buffer local       {scratch, count};
        const std::span<glm::vec3>      q = mapped.get();
        const std::span<float>          r = mapped_radii.get();
        const std::span<float>          l = local.get();
        for (std::size_t i = 0; i < count; ++i) {
            const glm::vec3 c   = centers[i];
            const float     rho = glm::length(glm::vec2{c.x, c.y}) + radii[i];
            l[i] = 1.0f + (std::abs(m_r) * rho);
            q[i] = bend(c);
            r[i] = l[i] * radii[i];
        }
        m_child->get_lipschitz(q, r, bounds, scratch);
        for (std::size_t i = 0; i < count; ++i) {
            bounds[i] *= l[i];
        }
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        // The map rotates xy about the z axis, so the region lies in the child's bounding cylinder around z.
        const erhe::math::Aabb child_bounds = m_child->get_bounds();
        if (is_unbounded(child_bounds) || (m_r == 0.0f)) {
            return child_bounds;
        }
        const float u = std::max(std::abs(child_bounds.min.x), std::abs(child_bounds.max.x));
        const float v = std::max(std::abs(child_bounds.min.y), std::abs(child_bounds.max.y));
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
    auto get_dimension() const -> int override
    {
        return m_child->get_dimension();
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.add_library_function("Bend3d", c_glsl_bend3d);
        const std::string child = emitter.emit_child(*m_child);
        const std::string r     = emitter.add_float_parameter(m_r);
        emitter.set_body("    return " + child + "(Bend3d(p, " + r + "));\n");
    }

private:
    // Material Maker Bend3d(): m = mat2(vec2(c, -s), vec2(s, c)) applied to uv.xy, c and s of r * uv.x.
    [[nodiscard]] auto bend(const glm::vec3 p) const -> glm::vec3
    {
        const float c = std::cos(m_r * p.x);
        const float s = std::sin(m_r * p.x);
        return glm::vec3{(c * p.x) + (s * p.y), (-s * p.x) + (c * p.y), p.z};
    }

    float                               m_r;
    std::shared_ptr<const Sdf_function> m_child;
};

// ---------------------------------------------------------------- make functions

auto make_morph(const Inputs inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_morph>(parameters.get_float("amount"), get_sdf_input(inputs, 0), get_sdf_input(inputs, 1));
}
auto make_scale_xyz(const Inputs inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_scale_xyz>(
        parameters.get_float("s"),
        glm::vec3{parameters.get_float("sx"), parameters.get_float("sy"), parameters.get_float("sz")},
        get_sdf_input(inputs, 0)
    );
}
auto make_elongation(const Inputs inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_elongation>(
        glm::vec3{parameters.get_float("x"), parameters.get_float("y"), parameters.get_float("z")},
        get_sdf_input(inputs, 0)
    );
}
auto make_rounded(const Inputs inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_rounded>(parameters.get_float("r"), get_sdf_input(inputs, 0));
}
auto make_color(const Inputs inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_color>(parameters.get_int("id"), get_sdf_input(inputs, 0));
}
auto make_bend(const Inputs inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_bend>(parameters.get_float("r"), get_sdf_input(inputs, 0));
}

} // anonymous namespace

void register_sdf_operations(std::vector<Sdf_function_descriptor>& table)
{
    // Children: a = box3d(p, (0.4, 0.3, 0.2)) id 1, b = length(p - (0.5, 0, 0)) - 0.3 id 2.
    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_morph",
        .label      = "Morph",
        .group      = "Booleans",
        .inputs     = {
            single_input("in1", "A", Sdf_accepted_dimension::three),
            single_input("in2", "B", Sdf_accepted_dimension::three)
        },
        .parameters = {
            make_float_parameter("amount", "Amount", 0.5f, 0.0f, 1.0f, 0.01f)
        },
        .make        = &make_morph,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // mix(a, b, 0.5), id 0
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.0f, .id = 0.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = -0.1f, .id = 0.0f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.0649218941f, .id = 0.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.374209216f, .id = 0.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.759016994f, .id = 0.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.809016994f, .id = 0.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.549170405f, .id = 0.0f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.0370828693f, .id = 0.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"amount", float_value(0.25f)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.1f, .id = 0.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.0f, .id = 0.0f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.107460947f, .id = 0.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.442055584f, .id = 0.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.729508497f, .id = 0.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.804508497f, .id = 0.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.386388601f, .id = 0.0f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.0185414347f, .id = 0.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"amount", float_value(1.0f)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.2f, .id = 0.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = -0.3f, .id = 0.0f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = 0.0201562119f, .id = 0.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.238516481f, .id = 0.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.818033989f, .id = 0.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.818033989f, .id = 0.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.874734012f, .id = 0.0f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.0741657387f, .id = 0.0f}
                }
            }
        }
    });
    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_scale_xyz",
        .label      = "Scale XYZ",
        .group      = "Transforms",
        .inputs     = {single_input("in", "", Sdf_accepted_dimension::three)},
        .parameters = {
            make_float_parameter("s",  "Scale",   1.0f, 0.0f, 5.0f, 0.001f),
            make_float_parameter("sx", "Scale X", 1.0f, 0.0f, 5.0f, 0.001f),
            make_float_parameter("sy", "Scale Y", 1.0f, 0.0f, 5.0f, 0.001f),
            make_float_parameter("sz", "Scale Z", 1.0f, 0.0f, 5.0f, 0.001f)
        },
        .make        = &make_scale_xyz,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // identity
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.2f, .id = 1.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.1f, .id = 1.0f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.15f, .id = 1.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.509901951f, .id = 1.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.7f, .id = 1.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.8f, .id = 1.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.223606798f, .id = 1.0f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.0f, .id = 1.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"sx", float_value(2.0f)}, {"sy", float_value(0.5f)}, {"sz", float_value(1.5f)}},
                .points = { // box3d(p / (2, 0.5, 1.5), h) * 0.5
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.1f, .id = 1.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = -0.075f, .id = 1.0f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.05f, .id = 1.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.0559016994f, .id = 1.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.85f, .id = 1.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.233333333f, .id = 1.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.25f, .id = 1.0f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.15f, .id = 1.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"s", float_value(1.5f)}, {"sy", float_value(2.0f)}, {"sz", float_value(0.5f)}},
                .points = { // factors (1.5, 3, 0.75), smallest 0.75
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.15f, .id = 1.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = -0.05f, .id = 1.0f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.1f, .id = 1.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.212132034f, .id = 1.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.025f, .id = 1.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.85f, .id = 1.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.0f, .id = 1.0f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.05f, .id = 1.0f}
                }
            }
        }
    });
    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_elongation",
        .label      = "Elongation",
        .group      = "Domain operations",
        .inputs     = {single_input("in", "", Sdf_accepted_dimension::three)},
        .parameters = {
            make_float_parameter("x", "X", 0.2f, 0.0f, 1.0f, 0.01f),
            make_float_parameter("y", "Y", 0.0f, 0.0f, 1.0f, 0.01f),
            make_float_parameter("z", "Z", 0.0f, 0.0f, 1.0f, 0.01f)
        },
        .make        = &make_elongation,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // box3d(p - clamp(p, -(0.2, 0, 0), (0.2, 0, 0)), h)
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.2f, .id = 1.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = -0.1f, .id = 1.0f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.15f, .id = 1.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.316227766f, .id = 1.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.7f, .id = 1.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.8f, .id = 1.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.1f, .id = 1.0f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.0f, .id = 1.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"x", float_value(0.1f)}, {"y", float_value(0.2f)}, {"z", float_value(0.3f)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.2f, .id = 1.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.0f, .id = 1.0f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.2f, .id = 1.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.4f, .id = 1.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.5f, .id = 1.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.5f, .id = 1.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.1f, .id = 1.0f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = -0.1f, .id = 1.0f}
                }
            }
        }
    });
    // Input dimension any (D6): the node takes a 2D or a 3D function.
    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_rounded",
        .label      = "Rounded",
        .group      = "Domain operations",
        .inputs     = {single_input("in", "", Sdf_accepted_dimension::any)},
        .parameters = {
            make_float_parameter("r", "Radius", 0.15f, 0.0f, 1.0f, 0.01f)
        },
        .make        = &make_rounded,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // box3d(p, h) - 0.15
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.35f, .id = 1.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = -0.05f, .id = 1.0f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.3f, .id = 1.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.359901951f, .id = 1.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.55f, .id = 1.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.65f, .id = 1.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.0736067977f, .id = 1.0f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = -0.15f, .id = 1.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"r", float_value(0.3f)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.5f, .id = 1.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = -0.2f, .id = 1.0f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.45f, .id = 1.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.209901951f, .id = 1.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.4f, .id = 1.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.5f, .id = 1.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = -0.0763932023f, .id = 1.0f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = -0.3f, .id = 1.0f}
                }
            },
            // 2D child: rectangle (0.4, 0.3) minus r
            Sdf_sample_set{
                .parameters = {{"r", float_value(0.15f)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.45f, .id = 1.0f},
                    {.position = {0.9f, 0.0f, 0.3f}, .distance = 0.35f, .id = 1.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = -0.05f, .id = 1.0f},
                    {.position = {0.0f, 1.0f, -0.5f}, .distance = 0.55f, .id = 1.0f},
                    {.position = {0.5f, 0.5f, 0.1f}, .distance = 0.0736067977f, .id = 1.0f},
                    {.position = {0.45f, 0.25f, 0.4f}, .distance = -0.1f, .id = 1.0f},
                    {.position = {-0.3f, 0.0f, 0.0f}, .distance = -0.25f, .id = 1.0f},
                    {.position = {0.35f, 0.0f, 0.2f}, .distance = -0.2f, .id = 1.0f}
                },
                .input_dimension = Sdf_accepted_dimension::two
            }
        }
    });
    // The id is a parameter slot; distance, bounds and exactness are the child's.
    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_color",
        .label      = "Color",
        .group      = "Material id",
        .inputs     = {single_input("in", "", Sdf_accepted_dimension::any)},
        .parameters = {
            make_int_parameter("id", "Material id", 0, 0, 7)
        },
        .make        = &make_color,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {{"id", Sdf_parameter_value{.int_value = 5}}}, // box3d(p, h)
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.2f, .id = 5.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.1f, .id = 5.0f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.15f, .id = 5.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.509901951f, .id = 5.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.7f, .id = 5.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.8f, .id = 5.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.223606798f, .id = 5.0f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.0f, .id = 5.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"id", Sdf_parameter_value{.int_value = 7}}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.2f, .id = 7.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.1f, .id = 7.0f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.15f, .id = 7.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.509901951f, .id = 7.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.7f, .id = 7.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.8f, .id = 7.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.223606798f, .id = 7.0f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.0f, .id = 7.0f}
                }
            }
        }
    });
    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_bend",
        .label      = "Bend",
        .group      = "Domain operations",
        .inputs     = {single_input("in", "", Sdf_accepted_dimension::three)},
        .parameters = {
            make_float_parameter("r", "Radius", 0.5f, 0.0f, 1.0f, 0.01f)
        },
        .make        = &make_bend,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // p.xy rotated by 0.5 * p.x, then the box
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.2f, .id = 1.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.0844562109f, .id = 1.0f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.15f, .id = 1.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.507348285f, .id = 1.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.7f, .id = 1.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.8f, .id = 1.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.291409976f, .id = 1.0f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.0516274304f, .id = 1.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"r", float_value(1.0f)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.2f, .id = 1.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.0387912809f, .id = 1.0f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.15f, .id = 1.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.434402097f, .id = 1.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.7f, .id = 1.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.8f, .id = 1.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.321058358f, .id = 1.0f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.0852499003f, .id = 1.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"r", float_value(0.0f)}}, // identity
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.2f, .id = 1.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.1f, .id = 1.0f},
                    {.position = {0.2f, 0.1f, 0.05f}, .distance = -0.15f, .id = 1.0f},
                    {.position = {0.9f, 0.2f, -0.3f}, .distance = 0.509901951f, .id = 1.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.7f, .id = 1.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.8f, .id = 1.0f},
                    {.position = {-0.6f, 0.4f, 0.1f}, .distance = 0.223606798f, .id = 1.0f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.0f, .id = 1.0f}
                }
            }
        }
    });
}

} // namespace erhe::sdf
