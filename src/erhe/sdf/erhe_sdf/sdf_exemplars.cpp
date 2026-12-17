// Signed distance functions ported from Material Maker (addons/material_maker/nodes/
// sdf3d_sphere.mmg, sdf3d_box.mmg, sdf3d_torus.mmg, sdf3d_boolean.mmg, sdf3d_smoothboolean.mmg,
// sdf3d_translate.mmg, sdf3d_rotate.mmg, sdf3d_scale.mmg, twist.mmg, rotate.mmg),
// https://github.com/RodZill4/material-maker - MIT license,
// Copyright (c) 2018-present Rodolphe Suescun and contributors;
// license text in src/erhe/sdf/material_maker_license.txt.
// Parameter defaults are the values Material Maker places a node with (its library entries).

#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_sdf/sdf_glsl_emitter.hpp"
#include "erhe_sdf/sdf_registration.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace erhe::sdf {

namespace {

constexpr float degrees_to_radians = 0.01745329251f;

// Material Maker box3d()
auto box3d(const glm::vec3 p, const glm::vec3 s) -> float
{
    const glm::vec3 q = glm::abs(p) - s;
    return glm::length(glm::max(q, glm::vec3{0.0f})) + std::min(std::max(q.x, std::max(q.y, q.z)), 0.0f);
}

// Material Maker rotate() of the 2D library
auto rotate2d(const glm::vec2 uv, const float angle) -> glm::vec2
{
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    return glm::vec2{(c * uv.x) + (s * uv.y), (-s * uv.x) + (c * uv.y)};
}

// Material Maker rotate3d(): x, then y, then z
auto rotate3d(const glm::vec3 p, const glm::vec3 a) -> glm::vec3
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

// ---------------------------------------------------------------- GLSL library (the .mmg `global` text)

constexpr const char* c_glsl_box3d =
    "float box3d(vec3 uv, vec3 s) {\n"
    "    vec3 q = abs(uv) - s;\n"
    "    return length(max(q, 0.0)) + min(max(q.x, max(q.y, q.z)), 0.0);\n"
    "}\n";

constexpr const char* c_glsl_sd_torus =
    "float sdTorus(vec3 p, vec2 t) {\n"
    "    vec2 q = vec2(length(p.xz) - t.x, p.y);\n"
    "    return length(q) - t.y;\n"
    "}\n";

constexpr const char* c_glsl_sdf3dc_boolean =
    "vec2 sdf3dc_union(vec2 a, vec2 b) {\n"
    "    return vec2(min(a.x, b.x), mix(b.y, a.y, step(a.x, b.x)));\n"
    "}\n"
    "vec2 sdf3dc_sub(vec2 a, vec2 b) {\n"
    "    return vec2(max(-a.x, b.x), a.y);\n"
    "}\n"
    "vec2 sdf3dc_inter(vec2 a, vec2 b) {\n"
    "    return vec2(max(a.x, b.x), mix(a.y, b.y, step(a.x, b.x)));\n"
    "}\n";

// sdf_smooth_weight() replaces the .mmg clamp(0.5 + 0.5 * x / k, 0, 1): k = 0 takes the limit, as smooth_weight().
constexpr const char* c_glsl_sdf3d_smooth_boolean =
    "float sdf_smooth_weight(float x, float k) {\n"
    "    if (k > 0.0) {\n"
    "        return clamp(0.5 + 0.5 * x / k, 0.0, 1.0);\n"
    "    }\n"
    "    return (x > 0.0) ? 1.0 : ((x < 0.0) ? 0.0 : 0.5);\n"
    "}\n"
    "vec2 sdf3d_smooth_union(vec2 d1, vec2 d2, float k) {\n"
    "    float h = sdf_smooth_weight(d2.x - d1.x, k);\n"
    "    return vec2(mix(d2.x, d1.x, h) - k * h * (1.0 - h), mix(d2.y, d1.y, step(d1.x, d2.x)));\n"
    "}\n"
    "vec2 sdf3d_smooth_subtraction(vec2 d1, vec2 d2, float k) {\n"
    "    float h = sdf_smooth_weight(-(d2.x + d1.x), k);\n"
    "    return vec2(mix(d2.x, -d1.x, h) + k * h * (1.0 - h), d2.y);\n"
    "}\n"
    "vec2 sdf3d_smooth_intersection(vec2 d1, vec2 d2, float k) {\n"
    "    float h = sdf_smooth_weight(d1.x - d2.x, k);\n"
    "    return vec2(mix(d2.x, d1.x, h) + k * h * (1.0 - h), mix(d1.y, d2.y, step(d1.x, d2.x)));\n"
    "}\n";

// rotate.mmg, which twist.mmg includes
constexpr const char* c_glsl_rotate =
    "vec2 sdf3d_rotate(vec2 uv, float rotate) {\n"
    "    vec2 rv;\n"
    "    rv.x = cos(rotate) * uv.x + sin(rotate) * uv.y;\n"
    "    rv.y = -sin(rotate) * uv.x + cos(rotate) * uv.y;\n"
    "    return rv;\n"
    "}\n";

// ---------------------------------------------------------------- primitives

class Sdf_sphere : public Sdf_function
{
public:
    explicit Sdf_sphere(const float r) : m_r{r} {}

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&
    ) const override
    {
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            distances[i] = glm::length(positions[i]) - m_r;
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    void get_lipschitz(std::span<const glm::vec3>, std::span<const float>, const std::span<float> bounds, Sdf_scratch&) const override
    {
        std::fill(bounds.begin(), bounds.end(), 1.0f);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        return erhe::math::Aabb{.min = glm::vec3{-m_r}, .max = glm::vec3{m_r}};
    }
    auto is_exact() const -> bool override
    {
        return true;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.set_body("    return vec2(length(p) - " + emitter.add_float_parameter(m_r) + ", 0.0);\n");
    }

private:
    float m_r;
};

class Sdf_box : public Sdf_function
{
public:
    Sdf_box(const glm::vec3 size, const float r) : m_size{size}, m_r{r} {}

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&
    ) const override
    {
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            distances[i] = box3d(positions[i], m_size) - m_r;
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    void get_lipschitz(std::span<const glm::vec3>, std::span<const float>, const std::span<float> bounds, Sdf_scratch&) const override
    {
        std::fill(bounds.begin(), bounds.end(), 1.0f);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        const glm::vec3 half_size = m_size + glm::vec3{m_r};
        return erhe::math::Aabb{.min = -half_size, .max = half_size};
    }
    auto is_exact() const -> bool override
    {
        return true;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.add_library_function("box3d", c_glsl_box3d);
        const std::string size = emitter.add_vec3_parameter(m_size);
        const std::string r    = emitter.add_float_parameter(m_r);
        emitter.set_body("    return vec2(box3d(p, " + size + ") - " + r + ", 0.0);\n");
    }

private:
    glm::vec3 m_size;
    float     m_r;
};

class Sdf_torus : public Sdf_function
{
public:
    // axis: 0 x, 1 y, 2 z (Material Maker swizzles zxy, xyz, yzx)
    Sdf_torus(const int axis, const float major_radius, const float minor_radius)
        : m_axis{std::clamp(axis, 0, 2)}, m_major_radius{major_radius}, m_minor_radius{minor_radius}
    {
    }

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&
    ) const override
    {
        const int u_axis = (m_axis + 1) % 3;
        const int v_axis = (m_axis + 2) % 3;
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            const glm::vec3 p = positions[i];
            const glm::vec2 q{glm::length(glm::vec2{p[u_axis], p[v_axis]}) - m_major_radius, p[m_axis]};
            distances[i] = glm::length(q) - m_minor_radius;
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    void get_lipschitz(std::span<const glm::vec3>, std::span<const float>, const std::span<float> bounds, Sdf_scratch&) const override
    {
        std::fill(bounds.begin(), bounds.end(), 1.0f);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        glm::vec3 half_size{m_major_radius + m_minor_radius};
        half_size[m_axis] = m_minor_radius;
        return erhe::math::Aabb{.min = -half_size, .max = half_size};
    }
    auto is_exact() const -> bool override
    {
        return true;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.add_library_function("sdTorus", c_glsl_sd_torus);
        static constexpr std::array<const char*, 3> c_swizzles{"zxy", "xyz", "yzx"}; // the .mmg axis values
        const std::string major_radius = emitter.add_float_parameter(m_major_radius);
        const std::string minor_radius = emitter.add_float_parameter(m_minor_radius);
        emitter.set_body(
            std::string{"    return vec2(sdTorus(p."} + c_swizzles[static_cast<std::size_t>(m_axis)] +
            ", vec2(" + major_radius + ", " + minor_radius + ")), 0.0);\n"
        );
    }

private:
    int   m_axis;
    float m_major_radius;
    float m_minor_radius;
};

// ---------------------------------------------------------------- booleans

enum class Boolean_operation : unsigned int {
    unite     = 0,
    subtract  = 1, // a minus b (D4)
    intersect = 2
};

// Combines two child trees; ids follow the .mmg code.
class Sdf_boolean : public Sdf_function
{
public:
    Sdf_boolean(
        const Boolean_operation             operation,
        const float                         k,
        std::shared_ptr<const Sdf_function> a,
        std::shared_ptr<const Sdf_function> b
    )
        : m_operation{operation}, m_k{k}, m_a{std::move(a)}, m_b{std::move(b)}
    {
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
    auto is_exact() const -> bool override
    {
        return false;
    }
    auto get_clamp_distance() const -> float override
    {
        // Both operands within their bands; a smooth blend also reads b up to 5 k / 4 above the result (doc/erhe/sdf.md).
        return clamp_distance_shrunk(clamp_distance_min(*m_a, *m_b), 1.25f * m_k);
    }
    auto get_dimension() const -> int override
    {
        // An unconnected operand has no dimension of its own (D6).
        return (m_a.get() == make_sdf_unconnected_input().get()) ? m_b->get_dimension() : m_a->get_dimension();
    }

protected:
    Boolean_operation                   m_operation;
    float                               m_k; // smoothness; 0 for the plain boolean
    std::shared_ptr<const Sdf_function> m_a;
    std::shared_ptr<const Sdf_function> m_b;
};

class Sdf_hard_boolean : public Sdf_boolean
{
public:
    Sdf_hard_boolean(const Boolean_operation operation, std::shared_ptr<const Sdf_function> a, std::shared_ptr<const Sdf_function> b)
        : Sdf_boolean{operation, 0.0f, std::move(a), std::move(b)}
    {
    }

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&                     scratch
    ) const override
    {
        const std::size_t               count = positions.size();
        const bool                      with_ids = !ids.empty();
        const Sdf_scratch::Float_buffer b_distances{scratch, count};
        const Sdf_scratch::Float_buffer b_ids      {scratch, ids.size()};
        m_a->evaluate(positions, distances, ids, scratch);
        m_b->evaluate(positions, b_distances.get(), b_ids.get(), scratch);
        const std::span<const float> bd = b_distances.get();
        const std::span<const float> bi = b_ids.get();
        switch (m_operation) {
            case Boolean_operation::unite: { // sdf3dc_union(a, b)
                for (std::size_t i = 0; i < count; ++i) {
                    const float a = distances[i];
                    distances[i] = std::min(a, bd[i]);
                    if (with_ids && (bd[i] < a)) {
                        ids[i] = bi[i];
                    }
                }
                break;
            }
            case Boolean_operation::subtract: { // sdf3dc_sub(b, a): the id of b
                for (std::size_t i = 0; i < count; ++i) {
                    distances[i] = std::max(-bd[i], distances[i]);
                    if (with_ids) {
                        ids[i] = bi[i];
                    }
                }
                break;
            }
            case Boolean_operation::intersect: { // sdf3dc_inter(a, b)
                for (std::size_t i = 0; i < count; ++i) {
                    const float a = distances[i];
                    distances[i] = std::max(a, bd[i]);
                    if (with_ids && (bd[i] >= a)) {
                        ids[i] = bi[i];
                    }
                }
                break;
            }
        }
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        switch (m_operation) {
            case Boolean_operation::unite:     return bounds_union(m_a->get_bounds(), m_b->get_bounds());
            case Boolean_operation::subtract:  return m_a->get_bounds();
            case Boolean_operation::intersect: return bounds_intersection(m_a->get_bounds(), m_b->get_bounds());
        }
        return erhe::math::Aabb{};
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.add_library_function("sdf3dc_boolean", c_glsl_sdf3dc_boolean);
        const std::string a = emitter.emit_child(*m_a);
        const std::string b = emitter.emit_child(*m_b);
        std::string body = "    vec2 a = " + a + "(p);\n    vec2 b = " + b + "(p);\n";
        switch (m_operation) {
            case Boolean_operation::unite:     body += "    return sdf3dc_union(a, b);\n"; break;
            case Boolean_operation::subtract:  body += "    return sdf3dc_sub(b, a);\n";   break;
            case Boolean_operation::intersect: body += "    return sdf3dc_inter(a, b);\n"; break;
        }
        emitter.set_body(body);
    }
};

// Mix weight of the polynomial smooth minimum: clamp(0.5 + 0.5 * x / k, 0, 1), with its limit at k = 0.
auto smooth_weight(const float x, const float k) -> float
{
    if (k > 0.0f) {
        return std::clamp(0.5f + ((0.5f * x) / k), 0.0f, 1.0f);
    }
    return (x > 0.0f) ? 1.0f : ((x < 0.0f) ? 0.0f : 0.5f);
}

class Sdf_smooth_boolean : public Sdf_boolean
{
public:
    Sdf_smooth_boolean(
        const Boolean_operation             operation,
        const float                         k,
        std::shared_ptr<const Sdf_function> a,
        std::shared_ptr<const Sdf_function> b
    )
        : Sdf_boolean{operation, std::max(k, 0.0f), std::move(a), std::move(b)}
    {
    }

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&                     scratch
    ) const override
    {
        const std::size_t               count = positions.size();
        const bool                      with_ids = !ids.empty();
        const Sdf_scratch::Float_buffer b_distances{scratch, count};
        const Sdf_scratch::Float_buffer b_ids      {scratch, ids.size()};
        m_a->evaluate(positions, distances, ids, scratch);
        m_b->evaluate(positions, b_distances.get(), b_ids.get(), scratch);
        const std::span<const float> bd = b_distances.get();
        const std::span<const float> bi = b_ids.get();
        const float                  k  = m_k;
        switch (m_operation) {
            case Boolean_operation::unite: { // sdf3d_smooth_union(a, b, k)
                for (std::size_t i = 0; i < count; ++i) {
                    const float a = distances[i];
                    const float b = bd[i];
                    const float h = smooth_weight(b - a, k);
                    distances[i] = (b + ((a - b) * h)) - (k * h * (1.0f - h));
                    if (with_ids && (b < a)) {
                        ids[i] = bi[i];
                    }
                }
                break;
            }
            case Boolean_operation::subtract: { // sdf3d_smooth_subtraction(b, a, k): the id of a
                for (std::size_t i = 0; i < count; ++i) {
                    const float a = distances[i];
                    const float b = bd[i];
                    const float h = smooth_weight(-(a + b), k);
                    distances[i] = (a + ((-b - a) * h)) + (k * h * (1.0f - h));
                }
                break;
            }
            case Boolean_operation::intersect: { // sdf3d_smooth_intersection(a, b, k)
                for (std::size_t i = 0; i < count; ++i) {
                    const float a = distances[i];
                    const float b = bd[i];
                    const float h = smooth_weight(a - b, k);
                    distances[i] = (b + ((a - b) * h)) + (k * h * (1.0f - h));
                    if (with_ids && (b >= a)) {
                        ids[i] = bi[i];
                    }
                }
                break;
            }
        }
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        switch (m_operation) {
            case Boolean_operation::unite: {
                // The polynomial smooth minimum lies up to k / 4 below the minimum.
                const float growth = 0.25f * m_k;
                return bounds_union(grown_in_plane(m_a->get_bounds(), growth), grown_in_plane(m_b->get_bounds(), growth));
            }
            case Boolean_operation::subtract:  return m_a->get_bounds();
            case Boolean_operation::intersect: return bounds_intersection(m_a->get_bounds(), m_b->get_bounds());
        }
        return erhe::math::Aabb{};
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.add_library_function("sdf3d_smooth_boolean", c_glsl_sdf3d_smooth_boolean);
        const std::string a = emitter.emit_child(*m_a);
        const std::string b = emitter.emit_child(*m_b);
        const std::string k = emitter.add_float_parameter(m_k);
        std::string body = "    vec2 a = " + a + "(p);\n    vec2 b = " + b + "(p);\n";
        switch (m_operation) {
            case Boolean_operation::unite:     body += "    return sdf3d_smooth_union(a, b, " + k + ");\n";        break;
            case Boolean_operation::subtract:  body += "    return sdf3d_smooth_subtraction(b, a, " + k + ");\n";  break;
            case Boolean_operation::intersect: body += "    return sdf3d_smooth_intersection(a, b, " + k + ");\n"; break;
        }
        emitter.set_body(body);
    }

private:
    // A profile's z extent stays [0, 0].
    [[nodiscard]] auto grown_in_plane(const erhe::math::Aabb& bounds, const float amount) const -> erhe::math::Aabb
    {
        erhe::math::Aabb result = bounds_grown(bounds, amount);
        if ((get_dimension() == 2) && !is_unbounded(bounds)) {
            result.min.z = bounds.min.z;
            result.max.z = bounds.max.z;
        }
        return result;
    }
};

// ---------------------------------------------------------------- transforms

class Sdf_translate : public Sdf_function
{
public:
    Sdf_translate(const glm::vec3 translation, std::shared_ptr<const Sdf_function> child)
        : m_translation{(child->get_dimension() == 2) ? glm::vec3{translation.x, translation.y, 0.0f} : translation} // a profile has no z
        , m_child      {std::move(child)}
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
            q[i] = positions[i] - m_translation;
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
        const Sdf_scratch::Vec3_buffer mapped{scratch, centers.size()};
        const std::span<glm::vec3>     q = mapped.get();
        for (std::size_t i = 0, end = centers.size(); i < end; ++i) {
            q[i] = centers[i] - m_translation;
        }
        m_child->get_lipschitz(q, radii, bounds, scratch);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        return bounds_transformed(m_child->get_bounds(), glm::translate(glm::mat4{1.0f}, m_translation));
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
        emitter.set_body("    return " + child + "(p - " + emitter.add_vec3_parameter(m_translation) + ");\n");
    }

private:
    glm::vec3                           m_translation;
    std::shared_ptr<const Sdf_function> m_child;
};

class Sdf_rotate : public Sdf_function
{
public:
    // The child is evaluated at rotate3d(p, -angles), angles in radians.
    Sdf_rotate(const glm::vec3 angles, std::shared_ptr<const Sdf_function> child)
        : m_child{std::move(child)}
    {
        m_matrix = glm::mat3{
            rotate3d(glm::vec3{1.0f, 0.0f, 0.0f}, -angles),
            rotate3d(glm::vec3{0.0f, 1.0f, 0.0f}, -angles),
            rotate3d(glm::vec3{0.0f, 0.0f, 1.0f}, -angles)
        };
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
            q[i] = m_matrix * positions[i];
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
        const Sdf_scratch::Vec3_buffer mapped{scratch, centers.size()};
        const std::span<glm::vec3>     q = mapped.get();
        for (std::size_t i = 0, end = centers.size(); i < end; ++i) {
            q[i] = m_matrix * centers[i];
        }
        m_child->get_lipschitz(q, radii, bounds, scratch);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        // The inverse of the orthonormal evaluation matrix maps the child box to world.
        return bounds_transformed(m_child->get_bounds(), glm::mat4{glm::transpose(m_matrix)});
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
        // The evaluation matrix as three columns, the same numbers the C++ form multiplies with.
        const std::string child = emitter.emit_child(*m_child);
        const std::string c0    = emitter.add_vec3_parameter(m_matrix[0]);
        const std::string c1    = emitter.add_vec3_parameter(m_matrix[1]);
        const std::string c2    = emitter.add_vec3_parameter(m_matrix[2]);
        emitter.set_body("    return " + child + "(mat3(" + c0 + ", " + c1 + ", " + c2 + ") * p);\n");
    }

private:
    glm::mat3                           m_matrix{1.0f};
    std::shared_ptr<const Sdf_function> m_child;
};

class Sdf_scale : public Sdf_function
{
public:
    Sdf_scale(const float scale, std::shared_ptr<const Sdf_function> child)
        : m_scale{std::max(scale, 0.001f)} // D4: zero scale clamp
        , m_child{std::move(child)}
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
            distance *= m_scale;
        }
    }
    void get_lipschitz(
        const std::span<const glm::vec3> centers,
        const std::span<const float>     radii,
        const std::span<float>           bounds,
        Sdf_scratch&                     scratch
    ) const override
    {
        const Sdf_scratch::Vec3_buffer  mapped       {scratch, centers.size()};
        const Sdf_scratch::Float_buffer mapped_radii {scratch, centers.size()};
        const std::span<glm::vec3>      q = mapped.get();
        const std::span<float>          r = mapped_radii.get();
        for (std::size_t i = 0, end = centers.size(); i < end; ++i) {
            q[i] = centers[i] / m_scale;
            r[i] = radii[i] / m_scale;
        }
        m_child->get_lipschitz(q, r, bounds, scratch);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        return bounds_transformed(m_child->get_bounds(), glm::scale(glm::mat4{1.0f}, glm::vec3{m_scale}));
    }
    auto is_exact() const -> bool override
    {
        return m_child->is_exact();
    }
    auto get_clamp_distance() const -> float override
    {
        return m_child->get_clamp_distance() * m_scale;
    }
    auto get_dimension() const -> int override
    {
        return m_child->get_dimension();
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        const std::string child = emitter.emit_child(*m_child);
        const std::string s     = emitter.add_float_parameter(m_scale);
        emitter.set_body(
            "    float s = " + s + ";\n"
            "    vec2 d = " + child + "(p / s);\n"
            "    return vec2(d.x * s, d.y);\n"
        );
    }

private:
    float                               m_scale;
    std::shared_ptr<const Sdf_function> m_child;
};

// ---------------------------------------------------------------- domain operations

class Sdf_twist : public Sdf_function
{
public:
    // axis: 0 x, 1 y, 2 z; rate in radians per unit along the axis
    Sdf_twist(const int axis, const float rate, std::shared_ptr<const Sdf_function> child)
        : m_axis  {std::clamp(axis, 0, 2)}
        , m_u_axis{(m_axis + 1) % 3}
        , m_v_axis{(m_axis + 2) % 3}
        , m_rate  {rate}
        , m_child {std::move(child)}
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
            q[i] = twist(positions[i]);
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
        // Local bound of the map over each sphere: 1 + |rate| * rho, rho the largest axis distance.
        // The child is queried on the image sphere (twist(center), l * radius) of each sphere.
        const std::size_t               count = centers.size();
        const Sdf_scratch::Vec3_buffer  mapped      {scratch, count};
        const Sdf_scratch::Float_buffer mapped_radii{scratch, count};
        const Sdf_scratch::Float_buffer local       {scratch, count};
        const std::span<glm::vec3>      q = mapped.get();
        const std::span<float>          r = mapped_radii.get();
        const std::span<float>          l = local.get();
        for (std::size_t i = 0; i < count; ++i) {
            const glm::vec3 c   = centers[i];
            const float     rho = glm::length(glm::vec2{c[m_u_axis], c[m_v_axis]}) + radii[i];
            l[i] = 1.0f + (std::abs(m_rate) * rho);
            q[i] = twist(c);
            r[i] = l[i] * radii[i];
        }
        m_child->get_lipschitz(q, r, bounds, scratch);
        for (std::size_t i = 0; i < count; ++i) {
            bounds[i] *= l[i];
        }
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        // The box of the child's bounding cylinder around the axis.
        const erhe::math::Aabb child_bounds = m_child->get_bounds();
        if (is_unbounded(child_bounds)) {
            return child_bounds;
        }
        const float u = std::max(std::abs(child_bounds.min[m_u_axis]), std::abs(child_bounds.max[m_u_axis]));
        const float v = std::max(std::abs(child_bounds.min[m_v_axis]), std::abs(child_bounds.max[m_v_axis]));
        const float r = std::sqrt((u * u) + (v * v));
        erhe::math::Aabb result{.min = glm::vec3{-r}, .max = glm::vec3{r}};
        result.min[m_axis] = child_bounds.min[m_axis];
        result.max[m_axis] = child_bounds.max[m_axis];
        return result;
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
        emitter.add_library_function("sdf3d_rotate", c_glsl_rotate);
        static constexpr std::array<const char*, 3> c_planes{"yz", "zx", "xy"}; // the .mmg axis values
        static constexpr std::array<const char*, 3> c_axes  {"x", "y", "z"};
        const std::size_t axis  = static_cast<std::size_t>(m_axis);
        const std::string child = emitter.emit_child(*m_child);
        const std::string rate  = emitter.add_float_parameter(m_rate);
        emitter.set_body(
            std::string{"    vec3 q = p;\n    q."} + c_planes[axis] + " = sdf3d_rotate(q." + c_planes[axis] + ", q." + c_axes[axis] + " * " + rate + ");\n"
            "    return " + child + "(q);\n"
        );
    }

private:
    // Material Maker: p.uv = rotate(p.uv, p.axis * angle), uv = yz, zx or xy.
    [[nodiscard]] auto twist(const glm::vec3 p) const -> glm::vec3
    {
        const glm::vec2 uv = rotate2d(glm::vec2{p[m_u_axis], p[m_v_axis]}, p[m_axis] * m_rate);
        glm::vec3 result = p;
        result[m_u_axis] = uv.x;
        result[m_v_axis] = uv.y;
        return result;
    }

    int                                 m_axis;
    int                                 m_u_axis;
    int                                 m_v_axis;
    float                               m_rate;
    std::shared_ptr<const Sdf_function> m_child;
};

// ---------------------------------------------------------------- make functions

using Inputs = std::span<const std::shared_ptr<const Sdf_function>>;

auto make_sphere(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_sphere>(parameters.get_float("r"));
}

auto make_box(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_box>(
        glm::vec3{parameters.get_float("sx"), parameters.get_float("sy"), parameters.get_float("sz")},
        parameters.get_float("r")
    );
}

auto make_torus(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_torus>(parameters.get_enum("axis"), parameters.get_float("R"), parameters.get_float("r"));
}

auto make_boolean(const Inputs inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_hard_boolean>(
        static_cast<Boolean_operation>(parameters.get_enum("op")),
        get_sdf_input(inputs, 0),
        get_sdf_input(inputs, 1)
    );
}

auto make_smooth_boolean(const Inputs inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_smooth_boolean>(
        static_cast<Boolean_operation>(parameters.get_enum("op")),
        parameters.get_float("k"),
        get_sdf_input(inputs, 0),
        get_sdf_input(inputs, 1)
    );
}

auto make_translate(const Inputs inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_translate>(
        glm::vec3{parameters.get_float("x"), parameters.get_float("y"), parameters.get_float("z")},
        get_sdf_input(inputs, 0)
    );
}

auto make_rotate(const Inputs inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    const glm::vec3 degrees{parameters.get_float("ax"), parameters.get_float("ay"), parameters.get_float("az")};
    return std::make_shared<Sdf_rotate>(degrees * degrees_to_radians, get_sdf_input(inputs, 0));
}

auto make_scale(const Inputs inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_scale>(parameters.get_float("s"), get_sdf_input(inputs, 0));
}

auto make_twist(const Inputs inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_twist>(
        parameters.get_enum("axis"),
        parameters.get_float("angle") * degrees_to_radians,
        get_sdf_input(inputs, 0)
    );
}

auto enum_value(const int index) -> Sdf_parameter_value
{
    return Sdf_parameter_value{.int_value = index};
}

auto float_value(const float value) -> Sdf_parameter_value
{
    return Sdf_parameter_value{.float_value = value};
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

// Boolean operands (D4): a single-link, b multi-link (the node unites the links).
auto boolean_inputs() -> std::vector<Sdf_input_descriptor>
{
    return {
        single_input("in1", "A", Sdf_accepted_dimension::any),
        Sdf_input_descriptor{
            .name      = "in2",
            .label     = "B",
            .link_mode = Sdf_link_mode::multi_link,
            .dimension = Sdf_accepted_dimension::any
        }
    };
}

} // anonymous namespace

void register_sdf_exemplars(std::vector<Sdf_function_descriptor>& table)
{
    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_sphere",
        .label      = "Sphere",
        .group      = "Primitives",
        .inputs     = {},
        .parameters = {
            make_float_parameter("r", "Radius", 0.4f, 0.0f, 1.0f, 0.01f)
        },
        .make        = &make_sphere,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {},
                .points = { // length(p) - r
                    {.position = { 0.0f,  0.0f,  0.0f}, .distance = -0.4f},
                    {.position = { 1.0f,  0.0f,  0.0f}, .distance =  0.6f},
                    {.position = { 0.0f,  0.4f,  0.0f}, .distance =  0.0f},
                    {.position = { 0.0f,  0.0f, -2.0f}, .distance =  1.6f},
                    {.position = { 0.3f,  0.4f,  0.0f}, .distance =  0.1f},
                    {.position = { 0.0f, -0.1f,  0.0f}, .distance = -0.3f}
                }
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_box",
        .label      = "Box",
        .group      = "Primitives",
        .inputs     = {},
        .parameters = {
            make_float_parameter("sx", "Size X", 0.3f,  0.0f, 1.0f, 0.01f),
            make_float_parameter("sy", "Size Y", 0.25f, 0.0f, 1.0f, 0.01f),
            make_float_parameter("sz", "Size Z", 0.25f, 0.0f, 1.0f, 0.01f),
            make_float_parameter("r",  "Radius", 0.01f, 0.0f, 1.0f, 0.01f)
        },
        .make        = &make_box,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {},
                .points = { // box3d(p, (0.3, 0.25, 0.25)) - 0.01
                    {.position = {0.0f, 0.0f,   0.0f }, .distance = -0.26f},
                    {.position = {1.0f, 0.0f,   0.0f }, .distance =  0.69f},
                    {.position = {0.0f, 0.5f,   0.0f }, .distance =  0.24f},
                    {.position = {0.0f, 0.0f,  -0.25f}, .distance = -0.01f},
                    {.position = {0.6f, 0.65f,  0.0f }, .distance =  0.49f}, // corner region: length(0.3, 0.4)
                    {.position = {0.6f, 0.65f,  1.45f}, .distance =  1.29f}, // length(0.3, 0.4, 1.2)
                    {.position = {0.2f, 0.0f,   0.0f }, .distance = -0.11f}
                }
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_torus",
        .label      = "Torus",
        .group      = "Primitives",
        .inputs     = {},
        .parameters = {
            make_enum_parameter ("axis", "Axis", 2, {"X", "Y", "Z"}),
            make_float_parameter("R", "R", 0.3f,  0.0f, 1.0f, 0.01f),
            make_float_parameter("r", "r", 0.15f, 0.0f, 0.5f, 0.01f)
        },
        .make        = &make_torus,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // axis z: length(vec2(length(p.xy) - 0.3, p.z)) - 0.15
                .points = {
                    {.position = { 0.0f,  0.0f,  0.0f}, .distance =  0.15f},
                    {.position = { 0.3f,  0.0f,  0.0f}, .distance = -0.15f},
                    {.position = { 0.0f,  0.45f, 0.0f}, .distance =  0.0f},
                    {.position = { 0.0f,  0.0f,  1.0f}, .distance =  0.894030651f}, // sqrt(1.09) - 0.15
                    {.position = { 0.3f,  0.0f,  0.4f}, .distance =  0.25f},
                    {.position = {-0.9f,  0.0f,  0.0f}, .distance =  0.45f},
                    {.position = { 0.0f, -0.3f, -0.1f}, .distance = -0.05f},
                    {.position = { 0.0f,  0.0f,  0.3f}, .distance =  0.274264069f} // sqrt(0.18) - 0.15
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(0)}}, // axis x: ring in the yz plane
                .points = {
                    {.position = { 0.0f,  0.3f,  0.0f}, .distance = -0.15f},
                    {.position = { 0.0f,  0.0f,  0.3f}, .distance = -0.15f},
                    {.position = { 0.3f,  0.0f,  0.0f}, .distance =  0.274264069f},
                    {.position = { 0.4f,  0.0f,  0.3f}, .distance =  0.25f},
                    {.position = { 0.0f,  0.0f,  1.0f}, .distance =  0.55f},
                    {.position = {-0.9f,  0.0f,  0.0f}, .distance =  0.798683298f} // sqrt(0.9) - 0.15
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(1)}}, // axis y: ring in the zx plane
                .points = {
                    {.position = { 0.3f,  0.0f,  0.0f}, .distance = -0.15f},
                    {.position = { 0.0f,  0.0f,  0.3f}, .distance = -0.15f},
                    {.position = { 0.0f,  0.3f,  0.0f}, .distance =  0.274264069f},
                    {.position = { 0.3f,  0.0f,  0.4f}, .distance =  0.05f},
                    {.position = { 0.0f,  0.45f, 0.0f}, .distance =  0.390832691f}, // sqrt(0.2925) - 0.15
                    {.position = { 0.0f, -0.3f, -0.1f}, .distance =  0.210555128f}  // sqrt(0.13) - 0.15
                }
            }
        }
    });

    // Boolean sample points: a = box3d(p, (0.4, 0.3, 0.2)) id 1, b = length(p - (0.5, 0, 0)) - 0.3 id 2.
    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_boolean",
        .label      = "Boolean",
        .group      = "Booleans",
        .inputs     = boolean_inputs(),
        .parameters = {
            make_enum_parameter("op", "Operation", 0, {"Union", "Subtraction", "Intersection"})
        },
        .make        = &make_boolean,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // min(a, b), id of the smaller
                .points = {
                    {.position = { 0.0f,  0.0f,  0.0f}, .distance = -0.2f,         .id = 1.0f},
                    {.position = { 0.9f,  0.0f,  0.0f}, .distance =  0.1f,         .id = 2.0f},
                    {.position = { 0.5f,  0.0f,  0.0f}, .distance = -0.3f,         .id = 2.0f},
                    {.position = { 0.0f,  1.0f,  0.0f}, .distance =  0.7f,         .id = 1.0f},
                    {.position = { 0.5f,  0.5f,  0.0f}, .distance =  0.2f,         .id = 2.0f},
                    {.position = {0.45f, 0.25f,  0.1f}, .distance = -0.026138721f, .id = 2.0f},
                    {.position = {-0.3f,  0.0f,  0.0f}, .distance = -0.1f,         .id = 1.0f},
                    {.position = {0.35f,  0.0f,  0.0f}, .distance = -0.15f,        .id = 2.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"op", enum_value(1)}}, // max(a, -b), id of b
                .points = {
                    {.position = { 0.9f,  0.0f,  0.0f}, .distance =  0.5f,         .id = 2.0f},
                    {.position = { 0.5f,  0.0f,  0.0f}, .distance =  0.3f,         .id = 2.0f},
                    {.position = { 0.0f,  1.0f,  0.0f}, .distance =  0.7f,         .id = 2.0f},
                    {.position = { 0.5f,  0.5f,  0.0f}, .distance =  0.223606798f, .id = 2.0f},
                    {.position = {0.45f, 0.25f,  0.1f}, .distance =  0.05f,        .id = 2.0f},
                    {.position = {-0.3f,  0.0f,  0.0f}, .distance = -0.1f,         .id = 2.0f},
                    {.position = {0.35f,  0.0f,  0.0f}, .distance =  0.15f,        .id = 2.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"op", enum_value(2)}}, // max(a, b), id of the larger
                .points = {
                    {.position = { 0.0f,  0.0f,  0.0f}, .distance =  0.2f,         .id = 2.0f},
                    {.position = { 0.9f,  0.0f,  0.0f}, .distance =  0.5f,         .id = 1.0f},
                    {.position = { 0.5f,  0.0f,  0.0f}, .distance =  0.1f,         .id = 1.0f},
                    {.position = { 0.0f,  1.0f,  0.0f}, .distance =  0.818033989f, .id = 2.0f},
                    {.position = { 0.5f,  0.5f,  0.0f}, .distance =  0.223606798f, .id = 1.0f},
                    {.position = {-0.3f,  0.0f,  0.0f}, .distance =  0.5f,         .id = 2.0f},
                    {.position = {0.35f,  0.0f,  0.0f}, .distance = -0.05f,        .id = 1.0f}
                }
            },
            // 2D children: a = rectangle (0.4, 0.3) id 1, b = circle r 0.3 at (0.5, 0) id 2; z is ignored
            Sdf_sample_set{
                .parameters = {{"op", enum_value(0)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.3f, .id = 1.0f},
                    {.position = {0.9f, 0.0f, 0.3f}, .distance = 0.1f, .id = 2.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = -0.3f, .id = 2.0f},
                    {.position = {0.0f, 1.0f, -0.5f}, .distance = 0.7f, .id = 1.0f},
                    {.position = {0.5f, 0.5f, 0.1f}, .distance = 0.2f, .id = 2.0f},
                    {.position = {0.45f, 0.25f, 0.4f}, .distance = -0.0450490243f, .id = 2.0f},
                    {.position = {-0.3f, 0.0f, 0.0f}, .distance = -0.1f, .id = 1.0f},
                    {.position = {0.35f, 0.0f, 0.2f}, .distance = -0.15f, .id = 2.0f}
                },
                .input_dimension = Sdf_accepted_dimension::two
            },
            Sdf_sample_set{
                .parameters = {{"op", enum_value(1)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.2f, .id = 2.0f},
                    {.position = {0.9f, 0.0f, 0.3f}, .distance = 0.5f, .id = 2.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.3f, .id = 2.0f},
                    {.position = {0.0f, 1.0f, -0.5f}, .distance = 0.7f, .id = 2.0f},
                    {.position = {0.5f, 0.5f, 0.1f}, .distance = 0.223606798f, .id = 2.0f},
                    {.position = {0.45f, 0.25f, 0.4f}, .distance = 0.05f, .id = 2.0f},
                    {.position = {-0.3f, 0.0f, 0.0f}, .distance = -0.1f, .id = 2.0f},
                    {.position = {0.35f, 0.0f, 0.2f}, .distance = 0.15f, .id = 2.0f}
                },
                .input_dimension = Sdf_accepted_dimension::two
            },
            Sdf_sample_set{
                .parameters = {{"op", enum_value(2)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.2f, .id = 2.0f},
                    {.position = {0.9f, 0.0f, 0.3f}, .distance = 0.5f, .id = 1.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.1f, .id = 1.0f},
                    {.position = {0.0f, 1.0f, -0.5f}, .distance = 0.818033989f, .id = 2.0f},
                    {.position = {0.5f, 0.5f, 0.1f}, .distance = 0.223606798f, .id = 1.0f},
                    {.position = {0.45f, 0.25f, 0.4f}, .distance = 0.05f, .id = 1.0f},
                    {.position = {-0.3f, 0.0f, 0.0f}, .distance = 0.5f, .id = 2.0f},
                    {.position = {0.35f, 0.0f, 0.2f}, .distance = -0.05f, .id = 1.0f}
                },
                .input_dimension = Sdf_accepted_dimension::two
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_smoothboolean",
        .label      = "Smooth Boolean",
        .group      = "Booleans",
        .inputs     = boolean_inputs(),
        .parameters = {
            make_enum_parameter ("op", "Operation", 0, {"Union", "Subtraction", "Intersection"}),
            make_float_parameter("k", "Smoothness", 0.15f, 0.0f, 1.0f, 0.01f)
        },
        .make        = &make_smooth_boolean,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // h = clamp(0.5 + 0.5 (b - a) / k), mix(b, a, h) - k h (1 - h)
                .points = {
                    {.position = { 0.0f,  0.0f,  0.0f}, .distance = -0.2f,         .id = 1.0f},
                    {.position = { 0.9f,  0.0f,  0.0f}, .distance =  0.1f,         .id = 2.0f},
                    {.position = { 0.5f,  0.0f,  0.0f}, .distance = -0.3f,         .id = 2.0f},
                    {.position = { 0.0f,  1.0f,  0.0f}, .distance =  0.698296957f, .id = 1.0f},
                    {.position = { 0.5f,  0.5f,  0.0f}, .distance =  0.173374597f, .id = 2.0f},
                    {.position = {0.45f, 0.25f,  0.1f}, .distance = -0.035231202f, .id = 2.0f},
                    {.position = {-0.3f,  0.0f,  0.0f}, .distance = -0.1f,         .id = 1.0f},
                    {.position = {0.35f,  0.0f,  0.0f}, .distance = -0.154166667f, .id = 2.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"op", enum_value(1)}}, // h = clamp(0.5 - 0.5 (a + b) / k), mix(a, -b, h) + k h (1 - h), id of a
                .points = {
                    {.position = { 0.0f,  0.0f,  0.0f}, .distance = -0.1625f,      .id = 1.0f},
                    {.position = { 0.9f,  0.0f,  0.0f}, .distance =  0.5f,         .id = 1.0f},
                    {.position = { 0.5f,  0.0f,  0.0f}, .distance =  0.3f,         .id = 1.0f},
                    {.position = { 0.0f,  1.0f,  0.0f}, .distance =  0.7f,         .id = 1.0f},
                    {.position = {0.45f, 0.25f,  0.1f}, .distance =  0.076518295f, .id = 1.0f},
                    {.position = {-0.3f,  0.0f,  0.0f}, .distance = -0.1f,         .id = 1.0f},
                    {.position = {0.35f,  0.0f,  0.0f}, .distance =  0.15f,        .id = 1.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"op", enum_value(2)}}, // h = clamp(0.5 - 0.5 (b - a) / k), mix(b, a, h) + k h (1 - h)
                .points = {
                    {.position = { 0.0f,  0.0f,  0.0f}, .distance =  0.2f,         .id = 2.0f},
                    {.position = { 0.9f,  0.0f,  0.0f}, .distance =  0.5f,         .id = 1.0f},
                    {.position = { 0.5f,  0.0f,  0.0f}, .distance =  0.1f,         .id = 1.0f},
                    {.position = { 0.0f,  1.0f,  0.0f}, .distance =  0.819737032f, .id = 2.0f},
                    {.position = { 0.5f,  0.5f,  0.0f}, .distance =  0.2502322f,   .id = 1.0f},
                    {.position = {0.45f, 0.25f,  0.1f}, .distance =  0.059092481f, .id = 1.0f},
                    {.position = {0.35f,  0.0f,  0.0f}, .distance = -0.045833333f, .id = 1.0f}
                }
            },
            // 2D children as for sdf3d_boolean, k 0.15
            Sdf_sample_set{
                .parameters = {{"op", enum_value(0)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.3f, .id = 1.0f},
                    {.position = {0.9f, 0.0f, 0.3f}, .distance = 0.1f, .id = 2.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = -0.3f, .id = 2.0f},
                    {.position = {0.0f, 1.0f, -0.5f}, .distance = 0.698296957f, .id = 1.0f},
                    {.position = {0.5f, 0.5f, 0.1f}, .distance = 0.173374597f, .id = 2.0f},
                    {.position = {0.45f, 0.25f, 0.4f}, .distance = -0.0500817072f, .id = 2.0f},
                    {.position = {-0.3f, 0.0f, 0.0f}, .distance = -0.1f, .id = 1.0f},
                    {.position = {0.35f, 0.0f, 0.2f}, .distance = -0.154166667f, .id = 2.0f}
                },
                .input_dimension = Sdf_accepted_dimension::two
            },
            Sdf_sample_set{
                .parameters = {{"op", enum_value(1)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.195833333f, .id = 1.0f},
                    {.position = {0.9f, 0.0f, 0.3f}, .distance = 0.5f, .id = 1.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.3f, .id = 1.0f},
                    {.position = {0.0f, 1.0f, -0.5f}, .distance = 0.7f, .id = 1.0f},
                    {.position = {0.5f, 0.5f, 0.1f}, .distance = 0.223606798f, .id = 1.0f},
                    {.position = {0.45f, 0.25f, 0.4f}, .distance = 0.0850653658f, .id = 1.0f},
                    {.position = {-0.3f, 0.0f, 0.0f}, .distance = -0.1f, .id = 1.0f},
                    {.position = {0.35f, 0.0f, 0.2f}, .distance = 0.15f, .id = 1.0f}
                },
                .input_dimension = Sdf_accepted_dimension::two
            },
            Sdf_sample_set{
                .parameters = {{"op", enum_value(2)}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.2f, .id = 2.0f},
                    {.position = {0.9f, 0.0f, 0.3f}, .distance = 0.5f, .id = 1.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.1f, .id = 1.0f},
                    {.position = {0.0f, 1.0f, -0.5f}, .distance = 0.819737032f, .id = 2.0f},
                    {.position = {0.5f, 0.5f, 0.1f}, .distance = 0.2502322f, .id = 1.0f},
                    {.position = {0.45f, 0.25f, 0.4f}, .distance = 0.0550326829f, .id = 1.0f},
                    {.position = {-0.3f, 0.0f, 0.0f}, .distance = 0.5f, .id = 2.0f},
                    {.position = {0.35f, 0.0f, 0.2f}, .distance = -0.0458333333f, .id = 1.0f}
                },
                .input_dimension = Sdf_accepted_dimension::two
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_translate",
        .label      = "Translate",
        .group      = "Transforms",
        .inputs     = {single_input("in", "", Sdf_accepted_dimension::any)},
        .parameters = {
            make_float_parameter("x", "X", 0.0f, -1.0f, 1.0f, 0.01f),
            make_float_parameter("y", "Y", 0.0f, -1.0f, 1.0f, 0.01f),
            make_float_parameter("z", "Z", 0.0f, -1.0f, 1.0f, 0.01f)
        },
        .make        = &make_translate,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {{"x", float_value(0.2f)}, {"y", float_value(-0.1f)}, {"z", float_value(0.3f)}},
                .points = { // box3d(p - (0.2, -0.1, 0.3), (0.4, 0.3, 0.2))
                    {.position = { 0.2f, -0.1f, 0.3f}, .distance = -0.2f,         .id = 1.0f},
                    {.position = { 1.2f, -0.1f, 0.3f}, .distance =  0.6f,         .id = 1.0f},
                    {.position = { 0.2f,  0.3f, 0.3f}, .distance =  0.1f,         .id = 1.0f},
                    {.position = { 0.2f, -0.1f, 0.5f}, .distance =  0.0f,         .id = 1.0f},
                    {.position = { 0.0f,  0.0f, 0.0f}, .distance =  0.1f,         .id = 1.0f},
                    {.position = {-0.5f,  0.5f, 1.0f}, .distance =  0.655743852f, .id = 1.0f}
                }
            },
            // 2D child: rectangle (0.4, 0.3); a profile has no z, so the z translation is dropped
            Sdf_sample_set{
                .parameters = {{"x", float_value(0.2f)}, {"y", float_value(-0.1f)}, {"z", float_value(0.3f)}},
                .points = {
                    {.position = {0.2f, -0.1f, 0.3f}, .distance = -0.3f, .id = 1.0f},
                    {.position = {1.2f, -0.1f, 0.0f}, .distance = 0.6f, .id = 1.0f},
                    {.position = {0.2f, 0.3f, -0.5f}, .distance = 0.1f, .id = 1.0f},
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.2f, .id = 1.0f},
                    {.position = {-0.5f, 0.5f, 1.0f}, .distance = 0.424264069f, .id = 1.0f},
                    {.position = {0.5f, -0.1f, 0.9f}, .distance = -0.1f, .id = 1.0f}
                },
                .input_dimension = Sdf_accepted_dimension::two
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_rotate",
        .label      = "Rotate",
        .group      = "Transforms",
        .inputs     = {single_input("in", "", Sdf_accepted_dimension::three)},
        .parameters = {
            make_float_parameter("ax", "X", 0.0f, -180.0f, 180.0f, 1.0f),
            make_float_parameter("ay", "Y", 0.0f, -180.0f, 180.0f, 1.0f),
            make_float_parameter("az", "Z", 0.0f, -180.0f, 180.0f, 1.0f)
        },
        .make        = &make_rotate,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {{"az", float_value(90.0f)}}, // box long side along y
                .points = {
                    {.position = { 0.0f,  0.0f,  0.0f}, .distance = -0.2f,         .id = 1.0f},
                    {.position = {0.35f,  0.0f,  0.0f}, .distance =  0.05f,        .id = 1.0f},
                    {.position = { 0.0f, 0.45f,  0.0f}, .distance =  0.05f,        .id = 1.0f},
                    {.position = { 1.0f,  0.0f,  0.0f}, .distance =  0.7f,         .id = 1.0f},
                    {.position = { 0.0f,  0.0f,  0.5f}, .distance =  0.3f,         .id = 1.0f},
                    {.position = { 0.5f,  0.5f,  0.5f}, .distance =  0.374165739f, .id = 1.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"ax", float_value(30.0f)}, {"ay", float_value(45.0f)}, {"az", float_value(60.0f)}},
                .points = { // box3d(rotate3d(p, -(30, 45, 60) degrees), (0.4, 0.3, 0.2))
                    {.position = { 0.0f,  0.0f,  0.0f}, .distance = -0.2f,         .id = 1.0f},
                    {.position = {0.35f,  0.0f,  0.0f}, .distance =  0.047487373f, .id = 1.0f},
                    {.position = { 0.0f, 0.45f,  0.0f}, .distance =  0.017049513f, .id = 1.0f},
                    {.position = { 1.0f,  0.0f,  0.0f}, .distance =  0.595595354f, .id = 1.0f},
                    {.position = { 0.0f,  0.0f,  0.5f}, .distance =  0.13930272f,  .id = 1.0f},
                    {.position = { 0.5f,  0.5f,  0.5f}, .distance =  0.636516304f, .id = 1.0f},
                    {.position = {-0.3f,  0.2f, -0.1f}, .distance =  0.0026586f,   .id = 1.0f}
                }
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_scale",
        .label      = "Scale",
        .group      = "Transforms",
        .inputs     = {single_input("in", "", Sdf_accepted_dimension::three)},
        .parameters = {
            make_float_parameter("s", "Scale", 1.0f, 0.0f, 5.0f, 0.01f)
        },
        .make        = &make_scale,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {{"s", float_value(2.0f)}},
                .points = { // box3d(p / 2, (0.4, 0.3, 0.2)) * 2
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.4f,         .id = 1.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance =  0.2f,         .id = 1.0f},
                    {.position = {0.0f, 0.6f, 0.0f}, .distance =  0.0f,         .id = 1.0f},
                    {.position = {0.0f, 0.0f, 0.5f}, .distance =  0.1f,         .id = 1.0f},
                    {.position = {2.0f, 2.0f, 0.0f}, .distance =  1.843908891f, .id = 1.0f}, // 2 length(0.6, 0.7)
                    {.position = {0.7f, 0.0f, 0.0f}, .distance = -0.1f,         .id = 1.0f}
                }
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_twist",
        .label      = "Twist",
        .group      = "Domain operations",
        .inputs     = {single_input("in", "", Sdf_accepted_dimension::three)},
        .parameters = {
            make_enum_parameter ("axis",  "Axis",  0, {"X", "Y", "Z"}),
            make_float_parameter("angle", "Angle", 0.0f, -360.0f, 360.0f, 0.1f)
        },
        .make        = &make_twist,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(1)}, {"angle", float_value(90.0f)}},
                .points = { // p.zx = rotate(p.zx, p.y * 90 degrees), then the box
                    {.position = { 0.0f,  0.0f,  0.0f}, .distance = -0.2f,         .id = 1.0f},
                    {.position = { 0.5f,  0.0f,  0.0f}, .distance =  0.1f,         .id = 1.0f},
                    {.position = { 0.0f,  0.0f,  0.3f}, .distance =  0.1f,         .id = 1.0f},
                    {.position = { 0.3f, 0.25f,  0.1f}, .distance =  0.007192983f, .id = 1.0f},
                    {.position = {0.35f,  0.2f,  0.0f}, .distance = -0.067130219f, .id = 1.0f},
                    {.position = { 0.0f,  0.5f,  0.0f}, .distance =  0.2f,         .id = 1.0f},
                    {.position = { 0.6f,  0.1f, -0.4f}, .distance =  0.274526328f, .id = 1.0f},
                    {.position = { 0.0f, 0.25f, 0.35f}, .distance =  0.123357836f, .id = 1.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(0)}, {"angle", float_value(45.0f)}},
                .points = { // p.yz = rotate(p.yz, p.x * 45 degrees)
                    {.position = { 0.0f,  0.0f,  0.0f}, .distance = -0.2f,         .id = 1.0f},
                    {.position = { 0.5f,  0.0f,  0.0f}, .distance =  0.1f,         .id = 1.0f},
                    {.position = { 0.0f, 0.35f,  0.0f}, .distance =  0.05f,        .id = 1.0f},
                    {.position = { 0.3f, 0.25f,  0.1f}, .distance = -0.033562984f, .id = 1.0f},
                    {.position = { 0.6f,  0.1f, -0.4f}, .distance =  0.284119534f, .id = 1.0f},
                    {.position = {-0.2f, 0.25f, 0.35f}, .distance =  0.184799535f, .id = 1.0f},
                    {.position = { 0.1f, -0.2f,  0.5f}, .distance =  0.314150486f, .id = 1.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(2)}, {"angle", float_value(-60.0f)}},
                .points = { // p.xy = rotate(p.xy, p.z * -60 degrees)
                    {.position = { 0.0f,  0.0f,  0.0f}, .distance = -0.2f,         .id = 1.0f},
                    {.position = { 0.5f,  0.0f,  0.0f}, .distance =  0.1f,         .id = 1.0f},
                    {.position = { 0.0f, 0.35f,  0.0f}, .distance =  0.05f,        .id = 1.0f},
                    {.position = { 0.3f, 0.25f,  0.1f}, .distance = -0.020010987f, .id = 1.0f},
                    {.position = { 0.6f,  0.1f, -0.4f}, .distance =  0.275037806f, .id = 1.0f},
                    {.position = {-0.2f, 0.25f, 0.35f}, .distance =  0.15f,        .id = 1.0f},
                    {.position = { 0.1f, -0.2f,  0.5f}, .distance =  0.3f,         .id = 1.0f}
                }
            }
        }
    });
}

} // namespace erhe::sdf
