// Signed distance functions ported from Material Maker (addons/material_maker/nodes/
// sdf3d_capsule.mmg, sdf3d_cylinder.mmg, sdf3d_ellipsoid.mmg, sdf3d_plane.mmg, sdf3d_cone.mmg,
// sdf3d_cone2.mmg, sdf3d_octahedron.mmg, sdf3d_box_frame.mmg, sdf3d_cut_sphere.mmg, sdf3d_hex_prism.mmg,
// sdf3d_link.mmg, sdf3d_pyramid.mmg, sdf3d_solid_angle.mmg, sdf3d_angle.mmg), https://github.com/RodZill4/material-maker - MIT license,
// Copyright (c) 2018-present Rodolphe Suescun and contributors;
// license text in src/erhe/sdf/material_maker_license.txt.
// sdEllipsoid and sdOctahedron are Inigo Quilez's (The MIT License, Copyright 2019 Inigo Quilez;
// https://www.shadertoy.com/view/tdS3DG and https://www.shadertoy.com/view/wsSGDG), as are sdBoxFrame
// (3ljcRh), sdCutSphere (stKSzc), sdLink (wlXSD7), sdPyramid (Ws3SDl) and sdSolidAngle (wtjSDW).
// Parameter defaults are the values of the .mmg "parameters" block.
// Deviations (doc/plans/geometry_graph/sdf3d.md D4): sdf3d_capsule takes the two end radii r0 and r1
// in place of `r` and the `profile` curve, and a length below 0 is 0; sdf3d_ellipsoid and sdf3d_cone2
// clamp their sizes to at least 0.001, and the ellipsoid returns -min(size) at the center where the
// .mmg code divides 0 by 0; sdf3d_pyramid clamps its height and radius to at least 0.001; sdf3d_angle
// computes the rotated y of rotate3d() directly.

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
constexpr float min_size           = 0.001f;

auto enum_value(const int index) -> Sdf_parameter_value
{
    return Sdf_parameter_value{.int_value = index};
}

auto float_value(const float value) -> Sdf_parameter_value
{
    return Sdf_parameter_value{.float_value = value};
}

// Axis swizzles of the .mmg enums; the axis of a primitive is index 0 x, 1 y, 2 z.
constexpr std::array<const char*, 3> c_axis_names{"x", "y", "z"};

// Smallest distance from the origin of the points of the sphere (center, radius).
auto distance_to_sphere_from_origin(const glm::vec3 center, const float radius) -> float
{
    return std::max(glm::length(center) - radius, 0.0f);
}

// Weight clamp(0.5 + 0.5 * x / l, 0, 1) of the capsule radius, with its limit at l = 0.
auto capsule_blend(const float x, const float l) -> float
{
    if (l > 0.0f) {
        return std::clamp(0.5f + ((0.5f * x) / l), 0.0f, 1.0f);
    }
    return (x > 0.0f) ? 1.0f : ((x < 0.0f) ? 0.0f : 0.5f);
}

// Material Maker sdCylinder(): axis along p.y
auto sd_cylinder(const glm::vec3 p, const float h, const float r) -> float
{
    const glm::vec2 d = glm::abs(glm::vec2{glm::length(glm::vec2{p.x, p.z}), p.y}) - glm::vec2{r, h};
    return std::min(std::max(d.x, d.y), 0.0f) + glm::length(glm::max(d, glm::vec2{0.0f}));
}

// Inigo Quilez sdEllipsoid(); the center is -min(r) instead of 0 / 0.
auto sd_ellipsoid(const glm::vec3 p, const glm::vec3 r) -> float
{
    const float k0 = glm::length(p / r);
    const float k1 = glm::length(p / (r * r));
    if (k1 == 0.0f) {
        return -std::min(r.x, std::min(r.y, r.z));
    }
    return (k0 * (k0 - 1.0f)) / k1;
}

// Inigo Quilez sdCone(), as in sdf3d_cone2.mmg
auto sd_cone(const glm::vec3 p, const glm::vec2 q) -> float
{
    const glm::vec2 w{glm::length(glm::vec2{p.x, p.z}), p.y};
    const glm::vec2 a = w - (q * std::clamp(glm::dot(w, q) / glm::dot(q, q), 0.0f, 1.0f));
    const glm::vec2 b = w - (q * glm::vec2{std::clamp(w.x / q.x, 0.0f, 1.0f), 1.0f});
    const float     k = glm::sign(q.y);
    const float     d = std::min(glm::dot(a, a), glm::dot(b, b));
    const float     s = std::max(k * ((w.x * q.y) - (w.y * q.x)), k * (w.y - q.y));
    return std::sqrt(d) * glm::sign(s);
}

// Inigo Quilez sdOctahedron(), the exact form
auto sd_octahedron(glm::vec3 p, const float s) -> float
{
    p = glm::abs(p);
    const float     m = (p.x + p.y + p.z) - s;
    const glm::vec3 r = (3.0f * p) - glm::vec3{m};
    glm::vec3       q;
    if (r.x < 0.0f) {
        q = glm::vec3{p.x, p.y, p.z};
    } else if (r.y < 0.0f) {
        q = glm::vec3{p.y, p.z, p.x};
    } else if (r.z < 0.0f) {
        q = glm::vec3{p.z, p.x, p.y};
    } else {
        return m * 0.57735027f;
    }
    const float k = std::clamp(0.5f * (q.z - q.y + s), 0.0f, s);
    return glm::length(glm::vec3{q.x, (q.y - s) + k, q.z - k});
}

auto min_max_clamp(const float x, const float low, const float high) -> float
{
    return std::min(std::max(x, low), high);
}

// Inigo Quilez sdBoxFrame()
auto sd_box_frame(glm::vec3 p, const glm::vec3 b, const float e) -> float
{
    p = glm::abs(p) - b;
    const glm::vec3 q = glm::abs(p + glm::vec3{e}) - glm::vec3{e};
    return std::min(
        std::min(
            glm::length(glm::max(glm::vec3{p.x, q.y, q.z}, glm::vec3{0.0f})) + std::min(std::max(p.x, std::max(q.y, q.z)), 0.0f),
            glm::length(glm::max(glm::vec3{q.x, p.y, q.z}, glm::vec3{0.0f})) + std::min(std::max(q.x, std::max(p.y, q.z)), 0.0f)
        ),
        glm::length(glm::max(glm::vec3{q.x, q.y, p.z}, glm::vec3{0.0f})) + std::min(std::max(q.x, std::max(q.y, p.z)), 0.0f)
    );
}

// Inigo Quilez sdCutSphere(): the part of the sphere of radius r above y = h
auto sd_cut_sphere(const glm::vec3 p, const float r, const float h) -> float
{
    const float     w = std::sqrt((r * r) - (h * h));
    const glm::vec2 q{glm::length(glm::vec2{p.x, p.z}), p.y};
    const float     s = std::max(((h - r) * q.x * q.x) + (w * w * ((h + r) - (2.0f * q.y))), (h * q.x) - (w * q.y));
    if (s < 0.0f) {
        return glm::length(q) - r;
    }
    if (q.x < w) {
        return h - q.y;
    }
    return glm::length(q - glm::vec2{w, h});
}

// Material Maker sdHexPrism(): hexagon in xy with apothem h.x, extent h.y along z
auto sd_hex_prism(const glm::vec3 p, const glm::vec2 h) -> float
{
    constexpr glm::vec3 k{-0.8660254f, 0.5f, 0.57735f};
    glm::vec3           a = glm::abs(p);
    const float         fold = 2.0f * std::min((k.x * a.x) + (k.y * a.y), 0.0f);
    a.x -= fold * k.x;
    a.y -= fold * k.y;
    const float     reach = k.z * h.x;
    const glm::vec2 d{
        glm::length(glm::vec2{a.x - min_max_clamp(a.x, -reach, reach), a.y - h.x}) * glm::sign(a.y - h.x),
        a.z - h.y
    };
    return std::min(std::max(d.x, d.y), 0.0f) + glm::length(glm::max(d, glm::vec2{0.0f}));
}

// Inigo Quilez sdLink()
auto sd_link(const glm::vec3 p, const float le, const float r1, const float r2) -> float
{
    const glm::vec2 q{p.x, std::max(std::abs(p.y) - le, 0.0f)};
    return glm::length(glm::vec2{glm::length(q) - r1, p.z}) - r2;
}

// Inigo Quilez sdPyramid(): square base of side 1 at y = 0, apex at y = h
auto sd_pyramid(glm::vec3 p, const float h) -> float
{
    if (p.y <= 0.0f) {
        return glm::length(glm::max(glm::abs(p) - glm::vec3{0.5f, 0.0f, 0.5f}, glm::vec3{0.0f}));
    }
    const float m2 = (h * h) + 0.25f;
    float       x  = std::abs(p.x);
    float       z  = std::abs(p.z);
    if (z > x) {
        std::swap(x, z);
    }
    x -= 0.5f;
    z -= 0.5f;
    const glm::vec3 q{z, (h * p.y) - (0.5f * x), (h * x) + (0.5f * p.y)};
    const float     s  = std::max(-q.x, 0.0f);
    const float     t  = std::clamp((q.y - (0.5f * q.x)) / (m2 + 0.25f), 0.0f, 1.0f);
    const float     a  = (m2 * (q.x + s) * (q.x + s)) + (q.y * q.y);
    const float     b  = (m2 * (q.x + (0.5f * t)) * (q.x + (0.5f * t))) + ((q.y - (m2 * t)) * (q.y - (m2 * t)));
    const float     d2 = (std::max(-q.y, (q.x * m2) + (q.y * 0.5f)) < 0.0f) ? 0.0f : std::min(a, b);
    return std::sqrt((d2 + (q.z * q.z)) / m2) * glm::sign(std::max(q.z, -p.y));
}

// Inigo Quilez sdSolidAngle(); a is the half angle in radians
auto sd_solid_angle(const glm::vec3 p, const float a, const float ra) -> float
{
    const glm::vec2 c{std::sin(a), std::cos(a)};
    const glm::vec2 q{glm::length(glm::vec2{p.x, p.z}), p.y};
    const float     l = glm::length(q) - ra;
    const float     m = glm::length(q - (c * std::clamp(glm::dot(q, c), 0.0f, ra)));
    return std::max(l, m * glm::sign((c.y * q.x) - (c.x * q.y)));
}

// ---------------------------------------------------------------- GLSL library (the .mmg `global` text)

constexpr const char* c_glsl_capsule =
    "float sdf_capsule_blend(float x, float l) {\n"
    "    if (l > 0.0) {\n"
    "        return clamp(0.5 + 0.5 * x / l, 0.0, 1.0);\n"
    "    }\n"
    "    return (x > 0.0) ? 1.0 : ((x < 0.0) ? 0.0 : 0.5);\n"
    "}\n";

constexpr const char* c_glsl_sd_cylinder =
    "float sdCylinder(vec3 p, float h, float r) {\n"
    "    vec2 d = abs(vec2(length(p.xz), p.y)) - vec2(r, h);\n"
    "    return min(max(d.x, d.y), 0.0) + length(max(d, 0.0));\n"
    "}\n";

constexpr const char* c_glsl_sd_ellipsoid =
    "// The MIT License, Copyright 2019 Inigo Quilez\n"
    "// source: https://www.shadertoy.com/view/tdS3DG\n"
    "float sdEllipsoid(vec3 p, vec3 r) {\n"
    "    float k0 = length(p / r);\n"
    "    float k1 = length(p / (r * r));\n"
    "    if (k1 == 0.0) {\n"
    "        return -min(r.x, min(r.y, r.z));\n"
    "    }\n"
    "    return k0 * (k0 - 1.0) / k1;\n"
    "}\n";

constexpr const char* c_glsl_sd_cone =
    "float sdCone(vec3 p, vec2 q) {\n"
    "    vec2 w = vec2(length(p.xz), p.y);\n"
    "    vec2 a = w - q * clamp(dot(w, q) / dot(q, q), 0.0, 1.0);\n"
    "    vec2 b = w - q * vec2(clamp(w.x / q.x, 0.0, 1.0), 1.0);\n"
    "    float k = sign(q.y);\n"
    "    float d = min(dot(a, a), dot(b, b));\n"
    "    float s = max(k * (w.x * q.y - w.y * q.x), k * (w.y - q.y));\n"
    "    return sqrt(d) * sign(s);\n"
    "}\n";

constexpr const char* c_glsl_sd_octahedron =
    "// The MIT License, Copyright 2019 Inigo Quilez\n"
    "// https://www.shadertoy.com/view/wsSGDG\n"
    "float sdOctahedron(vec3 p, float s) {\n"
    "    p = abs(p);\n"
    "    float m = p.x + p.y + p.z - s;\n"
    "    vec3 r = 3.0 * p - m;\n"
    "    vec3 q;\n"
    "    if (r.x < 0.0) q = p.xyz;\n"
    "    else if (r.y < 0.0) q = p.yzx;\n"
    "    else if (r.z < 0.0) q = p.zxy;\n"
    "    else return m * 0.57735027;\n"
    "    float k = clamp(0.5 * (q.z - q.y + s), 0.0, s);\n"
    "    return length(vec3(q.x, q.y - s + k, q.z - k));\n"
    "}\n";

constexpr const char* c_glsl_sd_box_frame =
    "// The MIT License, Copyright 2020 Inigo Quilez\n"
    "// source: https://www.shadertoy.com/view/3ljcRh\n"
    "float sdBoxFrame(vec3 p, vec3 b, float e) {\n"
    "    p = abs(p) - b;\n"
    "    vec3 q = abs(p + e) - e;\n"
    "    return min(min(\n"
    "        length(max(vec3(p.x, q.y, q.z), 0.0)) + min(max(p.x, max(q.y, q.z)), 0.0),\n"
    "        length(max(vec3(q.x, p.y, q.z), 0.0)) + min(max(q.x, max(p.y, q.z)), 0.0)),\n"
    "        length(max(vec3(q.x, q.y, p.z), 0.0)) + min(max(q.x, max(q.y, p.z)), 0.0));\n"
    "}\n";

constexpr const char* c_glsl_sd_cut_sphere =
    "// The MIT License, Copyright 2021 Inigo Quilez\n"
    "// source: https://www.shadertoy.com/view/stKSzc\n"
    "float sdCutSphere(vec3 p, float r, float h) {\n"
    "    float w = sqrt(r * r - h * h);\n"
    "    vec2 q = vec2(length(p.xz), p.y);\n"
    "    float s = max((h - r) * q.x * q.x + w * w * (h + r - 2.0 * q.y), h * q.x - w * q.y);\n"
    "    float res = 0.0;\n"
    "    if (s < 0.0) {\n"
    "        res = length(q) - r;\n"
    "    } else {\n"
    "        if (q.x < w) {\n"
    "            res = h - q.y;\n"
    "        } else {\n"
    "            res = length(q - vec2(w, h));\n"
    "        }\n"
    "    }\n"
    "    return res;\n"
    "}\n";

constexpr const char* c_glsl_sd_hex_prism =
    "float sdHexPrism(vec3 p, vec2 h) {\n"
    "    const vec3 k = vec3(-0.8660254, 0.5, 0.57735);\n"
    "    p = abs(p);\n"
    "    p.xy -= 2.0 * min(dot(k.xy, p.xy), 0.0) * k.xy;\n"
    "    vec2 d = vec2(\n"
    "        length(p.xy - vec2(clamp(p.x, -k.z * h.x, k.z * h.x), h.x)) * sign(p.y - h.x),\n"
    "        p.z - h.y);\n"
    "    return min(max(d.x, d.y), 0.0) + length(max(d, 0.0));\n"
    "}\n";

constexpr const char* c_glsl_sd_link =
    "// The MIT License, Copyright 2019 Inigo Quilez\n"
    "// source: https://www.shadertoy.com/view/wlXSD7\n"
    "float sdLink(vec3 p, float le, float r1, float r2) {\n"
    "    vec3 q = vec3(p.x, max(abs(p.y) - le, 0.0), p.z);\n"
    "    return length(vec2(length(q.xy) - r1, q.z)) - r2;\n"
    "}\n";

constexpr const char* c_glsl_sd_pyramid =
    "// The MIT License, Copyright 2019 Inigo Quilez\n"
    "// https://www.shadertoy.com/view/Ws3SDl\n"
    "float sdPyramid(vec3 p, float h) {\n"
    "    if (p.y <= 0.0) {\n"
    "        return length(max(abs(p) - vec3(0.5, 0.0, 0.5), 0.0));\n"
    "    }\n"
    "    float m2 = h * h + 0.25;\n"
    "    p.xz = abs(p.xz);\n"
    "    p.xz = (p.z > p.x) ? p.zx : p.xz;\n"
    "    p.xz -= 0.5;\n"
    "    vec3 q = vec3(p.z, h * p.y - 0.5 * p.x, h * p.x + 0.5 * p.y);\n"
    "    float s = max(-q.x, 0.0);\n"
    "    float t = clamp((q.y - 0.5 * q.x) / (m2 + 0.25), 0.0, 1.0);\n"
    "    float a = m2 * (q.x + s) * (q.x + s) + q.y * q.y;\n"
    "    float b = m2 * (q.x + 0.5 * t) * (q.x + 0.5 * t) + (q.y - m2 * t) * (q.y - m2 * t);\n"
    "    float d2 = max(-q.y, q.x * m2 + q.y * 0.5) < 0.0 ? 0.0 : min(a, b);\n"
    "    return sqrt((d2 + q.z * q.z) / m2) * sign(max(q.z, -p.y));\n"
    "}\n";

constexpr const char* c_glsl_sd_solid_angle =
    "// The MIT License, Copyright 2019 Inigo Quilez\n"
    "// source: https://www.shadertoy.com/view/wtjSDW\n"
    "float sdSolidAngle(vec3 p, float a, float ra) {\n"
    "    vec2 c = vec2(sin(a), cos(a));\n"
    "    vec2 q = vec2(length(p.xz), p.y);\n"
    "    float l = length(q) - ra;\n"
    "    float m = length(q - c * clamp(dot(q, c), 0.0, ra));\n"
    "    return max(l, m * sign(c.y * q.x - c.x * q.y));\n"
    "}\n";

// ---------------------------------------------------------------- functions

class Sdf_primitive : public Sdf_function
{
public:
    void get_lipschitz(std::span<const glm::vec3>, std::span<const float>, const std::span<float> bounds, Sdf_scratch&) const override
    {
        std::fill(bounds.begin(), bounds.end(), 1.0f);
    }
};

// Axis x, y or z; the end radii r0 (at the negative end) and r1 replace the .mmg profile curve.
class Sdf_capsule : public Sdf_function
{
public:
    Sdf_capsule(const int axis, const float l, const float r0, const float r1)
        : m_axis{std::clamp(axis, 0, 2)}, m_l{std::max(l, 0.0f)}, m_r0{r0}, m_r1{r1}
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
            const float x = positions[i][m_axis];
            glm::vec3   q = positions[i];
            q[m_axis] = x - std::clamp(x, -m_l, m_l);
            distances[i] = glm::length(q) - (m_r0 + ((m_r1 - m_r0) * capsule_blend(x, m_l)));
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
        // Equal radii: a true distance. Else the radius slopes by g along the axis inside the segment.
        const float slope = (m_l > 0.0f) ? (std::abs(m_r1 - m_r0) / (2.0f * m_l)) : sdf_infinity;
        for (std::size_t i = 0, end = centers.size(); i < end; ++i) {
            if (m_r0 == m_r1) {
                bounds[i] = 1.0f;
            } else if (std::abs(centers[i][m_axis]) > (m_l + radii[i])) {
                bounds[i] = 1.0f; // the sphere is beyond the segment: end caps only
            } else {
                bounds[i] = std::sqrt(1.0f + (slope * slope));
            }
        }
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        const float r0 = std::max(m_r0, 0.0f);
        const float r1 = std::max(m_r1, 0.0f);
        const float rm = std::max(r0, r1);
        glm::vec3 min_corner{-rm};
        glm::vec3 max_corner{rm};
        min_corner[m_axis] = -m_l - r0;
        max_corner[m_axis] =  m_l + r1;
        return erhe::math::Aabb{.min = min_corner, .max = max_corner};
    }
    auto is_exact() const -> bool override
    {
        return m_r0 == m_r1;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.add_library_function("sdf_capsule_blend", c_glsl_capsule);
        const std::string l  = emitter.add_float_parameter(m_l);
        const std::string r0 = emitter.add_float_parameter(m_r0);
        const std::string r1 = emitter.add_float_parameter(m_r1);
        const std::string a  = c_axis_names[static_cast<std::size_t>(m_axis)];
        emitter.set_body(
            "    vec3 q = p;\n"
            "    q." + a + " -= clamp(q." + a + ", -" + l + ", " + l + ");\n"
            "    return vec2(length(q) - mix(" + r0 + ", " + r1 + ", sdf_capsule_blend(p." + a + ", " + l + ")), 0.0);\n"
        );
    }

private:
    int   m_axis;
    float m_l;
    float m_r0;
    float m_r1;
};

class Sdf_cylinder : public Sdf_primitive
{
public:
    // axis: 0 x, 1 y, 2 z (Material Maker swizzles yxz, xyz, xzy)
    Sdf_cylinder(const int axis, const float l, const float r) : m_axis{std::clamp(axis, 0, 2)}, m_l{l}, m_r{r} {}

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&
    ) const override
    {
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            const glm::vec3 p = positions[i];
            const glm::vec3 q{p[(m_axis + 1) % 3], p[m_axis], p[(m_axis + 2) % 3]};
            distances[i] = sd_cylinder(q, m_l, m_r);
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        glm::vec3 half_size{m_r};
        half_size[m_axis] = m_l;
        return erhe::math::Aabb{.min = -half_size, .max = half_size};
    }
    auto is_exact() const -> bool override
    {
        return true;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.add_library_function("sdCylinder", c_glsl_sd_cylinder);
        static constexpr std::array<const char*, 3> c_swizzles{"yxz", "xyz", "xzy"}; // the .mmg axis values
        const std::string l = emitter.add_float_parameter(m_l);
        const std::string r = emitter.add_float_parameter(m_r);
        emitter.set_body(
            std::string{"    return vec2(sdCylinder(p."} + c_swizzles[static_cast<std::size_t>(m_axis)] +
            ", " + l + ", " + r + "), 0.0);\n"
        );
    }

private:
    int   m_axis;
    float m_l;
    float m_r;
};

// A bound of the distance, not a distance (exact only for equal sizes).
class Sdf_ellipsoid : public Sdf_function
{
public:
    explicit Sdf_ellipsoid(const glm::vec3 size) : m_size{glm::max(size, glm::vec3{min_size})} {}

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&
    ) const override
    {
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            distances[i] = sd_ellipsoid(positions[i], m_size);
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
        // f = k0 (k0 - 1) / k1 has |grad f| <= 2 + kappa^2 max(1, rmax / rho - 1) at distance rho >= 0
        // from the center (kappa = rmax / rmin); the limit at the center depends on the direction.
        const float r_max = std::max(m_size.x, std::max(m_size.y, m_size.z));
        const float r_min = std::min(m_size.x, std::min(m_size.y, m_size.z));
        const float kappa = r_max / r_min;
        for (std::size_t i = 0, end = centers.size(); i < end; ++i) {
            if (r_max == r_min) {
                bounds[i] = 1.0f;
                continue;
            }
            const float rho = distance_to_sphere_from_origin(centers[i], radii[i]);
            bounds[i] = (rho > 0.0f) ? (2.0f + (kappa * kappa * std::max(1.0f, (r_max / rho) - 1.0f))) : sdf_infinity;
        }
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        return erhe::math::Aabb{.min = -m_size, .max = m_size};
    }
    auto is_exact() const -> bool override
    {
        return false;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.add_library_function("sdEllipsoid", c_glsl_sd_ellipsoid);
        const std::string size = emitter.add_vec3_parameter(m_size);
        emitter.set_body("    return vec2(sdEllipsoid(p, " + size + "), 0.0);\n");
    }

private:
    glm::vec3 m_size;
};

class Sdf_plane : public Sdf_primitive
{
public:
    explicit Sdf_plane(const int axis) : m_axis{std::clamp(axis, 0, 2)} {}

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&
    ) const override
    {
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            distances[i] = positions[i][m_axis];
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        return erhe::math::Aabb{};
    }
    auto is_exact() const -> bool override
    {
        return true;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.set_body(std::string{"    return vec2(p."} + c_axis_names[static_cast<std::size_t>(m_axis)] + ", 0.0);\n");
    }

private:
    int m_axis;
};

// Infinite cone: the angle between the cone axis and its surface is `a`; axis index 0..5 is +X, -X, +Y, -Y, +Z, -Z.
class Sdf_cone : public Sdf_primitive
{
public:
    Sdf_cone(const int axis, const float angle) : m_axis{std::clamp(axis, 0, 5)}, m_angle{angle} {}

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&
    ) const override
    {
        const int   along  = m_axis / 2;
        const int   u_axis = (along + 1) % 3;
        const int   v_axis = (along + 2) % 3;
        const float sign   = ((m_axis & 1) == 0) ? -1.0f : 1.0f; // +X: -x; -X: x; +Y: y; -Y: -y; +Z: -z; -Z: z
        const float height_sign = (along == 1) ? -sign : sign;     // the +Y / -Y pair is the other way round
        const float c = std::cos(m_angle * degrees_to_radians);
        const float s = std::sin(m_angle * degrees_to_radians);
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            const glm::vec3 p = positions[i];
            const float rho = glm::length(glm::vec2{p[u_axis], p[v_axis]});
            distances[i] = (c * rho) + (s * (height_sign * p[along]));
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        return erhe::math::Aabb{};
    }
    auto is_exact() const -> bool override
    {
        return false;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        static constexpr std::array<const char*, 6> c_arguments{ // the .mmg axis values
            "length(p.yz), -p.x", "length(p.yz), p.x",
            "length(p.xz), p.y",  "length(p.xz), -p.y",
            "length(p.xy), -p.z", "length(p.xy), p.z"
        };
        const std::string a = emitter.add_float_parameter(m_angle);
        emitter.set_body(
            "    float a = " + a + " * 0.01745329251;\n"
            "    return vec2(dot(vec2(cos(a), sin(a)), vec2(" + c_arguments[static_cast<std::size_t>(m_axis)] + ")), 0.0);\n"
        );
    }

private:
    int   m_axis;
    float m_angle; // degrees
};

// Cone with the apex at y = -h / 2 and the base of radius r at y = h / 2.
class Sdf_cone2 : public Sdf_primitive
{
public:
    Sdf_cone2(const float r, const float h) : m_r{std::max(r, min_size)}, m_h{std::max(h, min_size)} {}

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&
    ) const override
    {
        const glm::vec2 q{m_r, m_h};
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            distances[i] = sd_cone(positions[i] + glm::vec3{0.0f, 0.5f * m_h, 0.0f}, q);
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        return erhe::math::Aabb{.min = glm::vec3{-m_r, -0.5f * m_h, -m_r}, .max = glm::vec3{m_r, 0.5f * m_h, m_r}};
    }
    auto is_exact() const -> bool override
    {
        return true;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.add_library_function("sdCone", c_glsl_sd_cone);
        const std::string r = emitter.add_float_parameter(m_r);
        const std::string h = emitter.add_float_parameter(m_h);
        emitter.set_body("    return vec2(sdCone(p + vec3(0.0, 0.5 * " + h + ", 0.0), vec2(" + r + ", " + h + ")), 0.0);\n");
    }

private:
    float m_r;
    float m_h;
};

class Sdf_octahedron : public Sdf_primitive
{
public:
    explicit Sdf_octahedron(const float r) : m_r{r} {}

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&
    ) const override
    {
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            distances[i] = sd_octahedron(positions[i], m_r);
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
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
        emitter.add_library_function("sdOctahedron", c_glsl_sd_octahedron);
        emitter.set_body("    return vec2(sdOctahedron(p, " + emitter.add_float_parameter(m_r) + "), 0.0);\n");
    }

private:
    float m_r;
};

class Sdf_box_frame : public Sdf_primitive
{
public:
    Sdf_box_frame(const glm::vec3 size, const float t, const float r) : m_size{size}, m_t{t}, m_r{r} {}

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&
    ) const override
    {
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            distances[i] = sd_box_frame(positions[i], m_size, m_t) - m_r;
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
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
        emitter.add_library_function("sdBoxFrame", c_glsl_sd_box_frame);
        const std::string size = emitter.add_vec3_parameter(m_size);
        const std::string t    = emitter.add_float_parameter(m_t);
        const std::string r    = emitter.add_float_parameter(m_r);
        emitter.set_body("    return vec2(sdBoxFrame(p, " + size + ", " + t + ") - " + r + ", 0.0);\n");
    }

private:
    glm::vec3 m_size;
    float     m_t;
    float     m_r;
};

// h is the cut height, from the .mmg amount; the part with y >= h remains.
class Sdf_cut_sphere : public Sdf_primitive
{
public:
    Sdf_cut_sphere(const float r, const float amount)
        : m_r{std::max(r, 0.0f)}, m_h{m_r * std::min((std::max(amount, 0.0f) * 2.0f) - 1.0f, 1.0f - 1e-6f)}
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
            distances[i] = sd_cut_sphere(positions[i], m_r, m_h);
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        const float radial = (m_h >= 0.0f) ? std::sqrt(std::max((m_r * m_r) - (m_h * m_h), 0.0f)) : m_r;
        return erhe::math::Aabb{.min = glm::vec3{-radial, m_h, -radial}, .max = glm::vec3{radial, m_r, radial}};
    }
    auto is_exact() const -> bool override
    {
        return true;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.add_library_function("sdCutSphere", c_glsl_sd_cut_sphere);
        const std::string r = emitter.add_float_parameter(m_r);
        const std::string h = emitter.add_float_parameter(m_h);
        emitter.set_body("    return vec2(sdCutSphere(p, " + r + ", " + h + "), 0.0);\n");
    }

private:
    float m_r;
    float m_h;
};

// Hexagon of circumradius about r in xy, h half height along z.
class Sdf_hex_prism : public Sdf_primitive
{
public:
    Sdf_hex_prism(const float r, const float h) : m_r{r}, m_h{h} {}

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&
    ) const override
    {
        const glm::vec2 h{m_r * 0.866f, m_h};
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            distances[i] = sd_hex_prism(positions[i], h);
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        const float apothem = m_r * 0.866f;
        const glm::vec3 half_size{apothem * 1.1548f, apothem, m_h}; // the corners are at apothem / cos(30 deg)
        return erhe::math::Aabb{.min = -half_size, .max = half_size};
    }
    auto is_exact() const -> bool override
    {
        return true;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.add_library_function("sdHexPrism", c_glsl_sd_hex_prism);
        const std::string r = emitter.add_float_parameter(m_r);
        const std::string h = emitter.add_float_parameter(m_h);
        emitter.set_body("    return vec2(sdHexPrism(p, vec2(" + r + " * 0.866, " + h + ")), 0.0);\n");
    }

private:
    float m_r;
    float m_h;
};

class Sdf_link : public Sdf_primitive
{
public:
    Sdf_link(const float le, const float major_radius, const float minor_radius)
        : m_le{le}, m_major_radius{major_radius}, m_minor_radius{minor_radius}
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
            distances[i] = sd_link(positions[i], m_le, m_major_radius, m_minor_radius);
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        const float outer = m_major_radius + m_minor_radius;
        return erhe::math::Aabb{.min = glm::vec3{-outer, -(m_le + outer), -m_minor_radius}, .max = glm::vec3{outer, m_le + outer, m_minor_radius}};
    }
    auto is_exact() const -> bool override
    {
        return true;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.add_library_function("sdLink", c_glsl_sd_link);
        const std::string le = emitter.add_float_parameter(m_le);
        const std::string r1 = emitter.add_float_parameter(m_major_radius);
        const std::string r2 = emitter.add_float_parameter(m_minor_radius);
        emitter.set_body("    return vec2(sdLink(p, " + le + ", " + r1 + ", " + r2 + "), 0.0);\n");
    }

private:
    float m_le;
    float m_major_radius;
    float m_minor_radius;
};

// Square base of half width b at +r along the axis, apex at -r (axis 0 x, 1 y, 2 z; Material Maker swizzles yxz, -p, xzy).
class Sdf_pyramid : public Sdf_function
{
public:
    Sdf_pyramid(const int axis, const float r, const float b)
        : m_axis{std::clamp(axis, 0, 2)}, m_r{std::max(r, min_size)}, m_b{std::max(b, min_size)}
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
            const glm::vec3 p = positions[i];
            glm::vec3       a;
            switch (m_axis) {
                case 0:  a = glm::vec3{p.y, p.x, p.z}; break;
                case 1:  a = -p;                       break;
                default: a = glm::vec3{p.x, p.z, p.y}; break;
            }
            const glm::vec3 scaled = (0.5f * (a - glm::vec3{0.0f, -m_r, 0.0f})) / m_b;
            distances[i] = sd_pyramid(scaled, m_r / m_b) * m_b * 2.0f;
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
        // Inside the footprint the value jumps from the face distance to 0 across the base plane (the .mmg code).
        const float base = (m_axis == 1) ? m_r : -m_r;
        for (std::size_t i = 0, end = centers.size(); i < end; ++i) {
            bounds[i] = (std::abs(centers[i][m_axis] - base) <= radii[i]) ? sdf_infinity : 1.0f;
        }
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        glm::vec3 half_size{m_b};
        half_size[m_axis] = m_r;
        return erhe::math::Aabb{.min = -half_size, .max = half_size};
    }
    auto is_exact() const -> bool override
    {
        return false;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.add_library_function("sdPyramid", c_glsl_sd_pyramid);
        static constexpr std::array<const char*, 3> c_axis_values{"p.yxz", "-p", "p.xzy"}; // the .mmg axis values
        const std::string r = emitter.add_float_parameter(m_r);
        const std::string b = emitter.add_float_parameter(m_b);
        emitter.set_body(
            "    return vec2(sdPyramid(0.5 * (" + std::string{c_axis_values[static_cast<std::size_t>(m_axis)]} +
            " - vec3(0.0, -" + r + ", 0.0)) / " + b + ", " + r + " / " + b + ") * " + b + " * 2.0, 0.0);\n"
        );
    }

private:
    int   m_axis;
    float m_r;
    float m_b;
};

// A bound of the distance: the ball of radius r cut by a cone around +y.
class Sdf_solid_angle : public Sdf_primitive
{
public:
    Sdf_solid_angle(const float angle, const float r) : m_angle{std::clamp(angle, 0.0f, 360.0f)}, m_r{std::max(r, 0.0f)} {}

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&
    ) const override
    {
        const float a = m_angle * 0.008725f;
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            distances[i] = sd_solid_angle(positions[i], a, m_r);
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        return erhe::math::Aabb{.min = glm::vec3{-m_r}, .max = glm::vec3{m_r}};
    }
    auto is_exact() const -> bool override
    {
        return false;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.add_library_function("sdSolidAngle", c_glsl_sd_solid_angle);
        const std::string a = emitter.add_float_parameter(m_angle);
        const std::string r = emitter.add_float_parameter(m_r);
        emitter.set_body("    return vec2(sdSolidAngle(p, clamp(" + a + ", 0.0, 360.0) * 0.008725, " + r + "), 0.0);\n");
    }

private:
    float m_angle; // degrees
    float m_r;
};

// Wedge between the plane y = 0 and that plane rotated about the axis by (angle - 180) degrees.
class Sdf_angle : public Sdf_primitive
{
public:
    // axis: 0 x, 1 y, 2 z (Material Maker swizzles xyz, yzx, zxy)
    Sdf_angle(const int axis, const float angle) : m_axis{std::clamp(axis, 0, 2)}, m_angle{angle} {}

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&
    ) const override
    {
        const float rotation = (m_angle - 180.0f) * degrees_to_radians;
        const float c        = std::cos(rotation);
        const float s        = std::sin(rotation);
        const bool  convex   = (m_angle - (360.0f * std::floor(m_angle / 360.0f))) < 180.0f;
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            const glm::vec3 p       = positions[i];
            const float     y       = p[(m_axis + 1) % 3];
            const float     z       = p[(m_axis + 2) % 3];
            const float     rotated = (y * c) + (z * s);
            distances[i] = convex ? std::max(y, rotated) : std::min(y, rotated);
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        return erhe::math::Aabb{};
    }
    auto is_exact() const -> bool override
    {
        return false;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        static constexpr std::array<const char*, 3> c_swizzles{"xyz", "yzx", "zxy"}; // the .mmg axis values
        const std::string a = emitter.add_float_parameter(m_angle);
        emitter.set_body(
            std::string{"    vec3 u = p."} + c_swizzles[static_cast<std::size_t>(m_axis)] + ";\n"
            "    float rotation = (" + a + " - 180.0) * 0.01745329251;\n"
            "    float rotated = u.y * cos(rotation) + u.z * sin(rotation);\n"
            "    float d1 = max(u.y, rotated);\n"
            "    float d2 = min(u.y, rotated);\n"
            "    return vec2((mod(" + a + ", 360.0) < 180.0) ? d1 : d2, 0.0);\n"
        );
    }

private:
    int   m_axis;
    float m_angle; // degrees
};

// ---------------------------------------------------------------- make functions

auto make_capsule(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_capsule>(
        parameters.get_enum("axis"), parameters.get_float("l"), parameters.get_float("r0"), parameters.get_float("r1")
    );
}

auto make_cylinder(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_cylinder>(parameters.get_enum("axis"), parameters.get_float("l"), parameters.get_float("r"));
}

auto make_ellipsoid(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_ellipsoid>(glm::vec3{parameters.get_float("sx"), parameters.get_float("sy"), parameters.get_float("sz")});
}

auto make_plane(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_plane>(parameters.get_enum("axis"));
}

auto make_cone(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_cone>(parameters.get_enum("axis"), parameters.get_float("a"));
}

auto make_cone2(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_cone2>(parameters.get_float("r"), parameters.get_float("h"));
}

auto make_octahedron(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_octahedron>(parameters.get_float("r"));
}

auto make_box_frame(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_box_frame>(
        glm::vec3{parameters.get_float("sx"), parameters.get_float("sy"), parameters.get_float("sz")},
        parameters.get_float("t"),
        parameters.get_float("r")
    );
}

auto make_cut_sphere(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_cut_sphere>(parameters.get_float("r"), parameters.get_float("h"));
}

auto make_hex_prism(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_hex_prism>(parameters.get_float("r"), parameters.get_float("h"));
}

auto make_link(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_link>(parameters.get_float("le"), parameters.get_float("R"), parameters.get_float("r"));
}

auto make_pyramid(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_pyramid>(parameters.get_enum("axis"), parameters.get_float("r"), parameters.get_float("b"));
}

auto make_solid_angle(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_solid_angle>(parameters.get_float("a"), parameters.get_float("r"));
}

auto make_angle(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_angle>(parameters.get_enum("axis"), parameters.get_float("angle"));
}

} // anonymous namespace

void register_sdf_primitives(std::vector<Sdf_function_descriptor>& table)
{
    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_capsule",
        .label      = "Capsule",
        .group      = "Primitives",
        .inputs     = {},
        .parameters = {
            make_enum_parameter ("axis", "Axis", 1, {"X", "Y", "Z"}),
            make_float_parameter("l",  "Length",   0.3f, 0.0f, 1.0f, 0.01f),
            make_float_parameter("r0", "Radius 0", 0.2f, 0.0f, 1.0f, 0.01f),
            make_float_parameter("r1", "Radius 1", 0.2f, 0.0f, 1.0f, 0.01f)
        },
        .make        = &make_capsule,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // axis y, l 0.3, r0 = r1 = 0.2
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.2f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.8f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.5f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.8f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.3f},
                    {.position = {0.0f, 0.5f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.0f, 0.5f}, .distance = 0.3f},
                    {.position = {0.0f, -0.45f, 0.0f}, .distance = -0.05f},
                    {.position = {0.1f, 0.2f, 0.3f}, .distance = 0.116227766f},
                    {.position = {0.2f, 0.3f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, -0.3f, 0.2f}, .distance = 0.0f},
                    {.position = {0.1f, -0.1f, 0.0f}, .distance = -0.1f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(0)}, {"l", float_value(0.25f)}, {"r0", float_value(0.1f)}, {"r1", float_value(0.3f)}}, // axis x, l 0.25, end radii 0.1 and 0.3
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.2f},
                    {.position = {0.25f, 0.0f, 0.0f}, .distance = -0.3f},
                    {.position = {-0.25f, 0.0f, 0.0f}, .distance = -0.1f},
                    {.position = {0.6f, 0.0f, 0.0f}, .distance = 0.05f},
                    {.position = {-0.5f, 0.0f, 0.0f}, .distance = 0.15f},
                    {.position = {0.0f, 0.3f, 0.0f}, .distance = 0.1f},
                    {.position = {0.0f, 0.0f, 0.15f}, .distance = -0.05f},
                    {.position = {0.1f, 0.2f, 0.1f}, .distance = -0.0163932023f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.8f},
                    {.position = {0.0f, 0.0f, -0.2f}, .distance = 0.0f},
                    {.position = {0.2f, 0.0f, 0.3f}, .distance = 0.02f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(2)}, {"l", float_value(0.0f)}}, // axis z, l 0: a sphere of radius 0.2
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.2f},
                    {.position = {0.0f, 0.0f, 0.5f}, .distance = 0.3f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.3f},
                    {.position = {0.0f, 0.5f, 0.0f}, .distance = 0.3f},
                    {.position = {0.0f, 0.0f, -0.2f}, .distance = 0.0f},
                    {.position = {0.1f, 0.1f, 0.1f}, .distance = -0.0267949192f},
                    {.position = {0.0f, 0.15f, 0.0f}, .distance = -0.05f}
                }
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_cylinder",
        .label      = "Cylinder",
        .group      = "Primitives",
        .inputs     = {},
        .parameters = {
            make_enum_parameter ("axis", "Axis", 1, {"X", "Y", "Z"}),
            make_float_parameter("l", "Length", 0.25f, 0.0f, 1.0f, 0.01f),
            make_float_parameter("r", "Radius", 0.25f, 0.0f, 1.0f, 0.01f)
        },
        .make        = &make_cylinder,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // axis y, l 0.25, r 0.25
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.25f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.75f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.75f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.75f},
                    {.position = {0.25f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.25f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.0f, 0.25f}, .distance = 0.0f},
                    {.position = {0.5f, 0.5f, 0.0f}, .distance = 0.353553391f},
                    {.position = {0.3f, 0.1f, 0.0f}, .distance = 0.05f},
                    {.position = {0.0f, 0.4f, 0.1f}, .distance = 0.15f},
                    {.position = {0.1f, -0.1f, 0.1f}, .distance = -0.108578644f},
                    {.position = {0.2f, 0.3f, 0.2f}, .distance = 0.0598217666f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(0)}, {"l", float_value(0.4f)}, {"r", float_value(0.15f)}}, // axis x, l 0.4, r 0.15
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.15f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.6f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.85f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.85f},
                    {.position = {0.4f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.15f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.0f, -0.15f}, .distance = 0.0f},
                    {.position = {0.6f, 0.3f, 0.0f}, .distance = 0.25f},
                    {.position = {0.3f, 0.05f, 0.1f}, .distance = -0.0381966011f},
                    {.position = {-0.5f, 0.0f, 0.05f}, .distance = 0.1f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(2)}, {"l", float_value(0.1f)}, {"r", float_value(0.5f)}}, // axis z, l 0.1, r 0.5
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.1f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.5f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.5f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.9f},
                    {.position = {0.0f, 0.0f, 0.1f}, .distance = 0.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, -0.5f, 0.0f}, .distance = 0.0f},
                    {.position = {0.6f, 0.0f, 0.3f}, .distance = 0.223606798f},
                    {.position = {0.2f, 0.2f, -0.05f}, .distance = -0.05f},
                    {.position = {0.1f, 0.1f, 0.5f}, .distance = 0.4f}
                }
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_ellipsoid",
        .label      = "Ellipsoid",
        .group      = "Primitives",
        .inputs     = {},
        .parameters = {
            make_float_parameter("sx", "Size X", 0.3f,  0.0f, 1.0f, 0.01f),
            make_float_parameter("sy", "Size Y", 0.25f, 0.0f, 1.0f, 0.01f),
            make_float_parameter("sz", "Size Z", 0.25f, 0.0f, 1.0f, 0.01f)
        },
        .make        = &make_ellipsoid,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // (0.3, 0.25, 0.25)
                .points = {
                    {.position = {0.3f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.25f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.0f, 0.25f}, .distance = 0.0f},
                    {.position = {-0.3f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.1f, 0.05f, 0.05f}, .distance = -0.155165176f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.7f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.75f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.75f},
                    {.position = {0.2f, 0.2f, 0.1f}, .distance = 0.0306048081f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.260032384f},
                    {.position = {0.0f, -0.5f, 0.5f}, .distance = 0.457106781f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"sx", float_value(0.6f)}, {"sy", float_value(0.2f)}, {"sz", float_value(0.4f)}}, // (0.6, 0.2, 0.4)
                .points = {
                    {.position = {0.6f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, -0.2f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.0f, 0.4f}, .distance = 0.0f},
                    {.position = {0.3f, 0.1f, 0.1f}, .distance = -0.0692307692f},
                    {.position = {0.2f, 0.05f, -0.1f}, .distance = -0.166100597f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.4f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.8f},
                    {.position = {0.0f, 0.0f, -1.0f}, .distance = 0.6f},
                    {.position = {0.5f, 0.3f, 0.4f}, .distance = 0.243981361f},
                    {.position = {-0.9f, 0.1f, 0.2f}, .distance = 0.291116695f}
                }
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_plane",
        .label      = "Plane",
        .group      = "Primitives",
        .inputs     = {},
        .parameters = {
            make_enum_parameter("axis", "Axis", 0, {"X", "Y", "Z"})
        },
        .make        = &make_plane,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // axis x: p.x
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 1.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.0f},
                    {.position = {-0.5f, 0.25f, 0.75f}, .distance = -0.5f},
                    {.position = {0.3f, -0.4f, 0.1f}, .distance = 0.3f},
                    {.position = {-1.0f, -2.0f, -3.0f}, .distance = -1.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(1)}}, // axis y: p.y
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 1.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.0f},
                    {.position = {-0.5f, 0.25f, 0.75f}, .distance = 0.25f},
                    {.position = {0.3f, -0.4f, 0.1f}, .distance = -0.4f},
                    {.position = {-1.0f, -2.0f, -3.0f}, .distance = -2.0f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(2)}}, // axis z: p.z
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 1.0f},
                    {.position = {-0.5f, 0.25f, 0.75f}, .distance = 0.75f},
                    {.position = {0.3f, -0.4f, 0.1f}, .distance = 0.1f},
                    {.position = {-1.0f, -2.0f, -3.0f}, .distance = -3.0f}
                }
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_cone",
        .label      = "Cone",
        .group      = "Primitives",
        .inputs     = {},
        .parameters = {
            make_enum_parameter ("axis", "Axis", 5, {"+X", "-X", "+Y", "-Y", "+Z", "-Z"}),
            make_float_parameter("a", "Angle", 30.0f, 0.0f, 90.0f, 1.0f)
        },
        .make        = &make_cone,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // axis -Z, angle 30
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.866025404f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.866025404f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.5f},
                    {.position = {0.0f, 0.0f, -1.0f}, .distance = -0.5f},
                    {.position = {0.3f, 0.2f, 0.5f}, .distance = 0.5622499f},
                    {.position = {0.0f, 0.0f, 0.5f}, .distance = 0.25f},
                    {.position = {0.5f, 0.0f, 0.1f}, .distance = 0.483012702f},
                    {.position = {0.0f, 0.4f, -0.2f}, .distance = 0.246410162f},
                    {.position = {0.2f, -0.1f, -0.7f}, .distance = -0.156350832f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(0)}, {"a", float_value(45.0f)}}, // axis +X, angle 45
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = -0.707106781f},
                    {.position = {-1.0f, 0.0f, 0.0f}, .distance = 0.707106781f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.707106782f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.707106782f},
                    {.position = {0.5f, 0.2f, 0.1f}, .distance = -0.195439507f},
                    {.position = {0.3f, 0.3f, 0.0f}, .distance = 1.89836258e-10f},
                    {.position = {-0.2f, 0.1f, 0.4f}, .distance = 0.432968951f},
                    {.position = {0.8f, 0.0f, 0.5f}, .distance = -0.212132034f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(1)}, {"a", float_value(60.0f)}}, // axis -X, angle 60
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.866025403f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.500000001f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.500000001f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.526687725f},
                    {.position = {-0.5f, -0.4f, 0.3f}, .distance = -0.183012701f},
                    {.position = {0.1f, 0.6f, -0.2f}, .distance = 0.402830307f},
                    {.position = {0.0f, 0.0f, -1.0f}, .distance = 0.500000001f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(2)}, {"a", float_value(60.0f)}}, // axis +Y, angle 60
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.500000001f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.866025403f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.500000001f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.483414419f},
                    {.position = {-0.5f, -0.4f, 0.3f}, .distance = -0.0548625664f},
                    {.position = {0.1f, 0.6f, -0.2f}, .distance = 0.631418641f},
                    {.position = {0.0f, 0.0f, -1.0f}, .distance = 0.500000001f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(3)}, {"a", float_value(60.0f)}}, // axis -Y, angle 60
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.500000001f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = -0.866025403f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.500000001f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = -0.0362008231f},
                    {.position = {-0.5f, -0.4f, 0.3f}, .distance = 0.637957756f},
                    {.position = {0.1f, 0.6f, -0.2f}, .distance = -0.407811843f},
                    {.position = {0.0f, 0.0f, -1.0f}, .distance = 0.500000001f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(4)}, {"a", float_value(60.0f)}}, // axis +Z, angle 60
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.500000001f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.500000001f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = -0.866025403f},
                    {.position = {0.4f, 0.3f, 0.2f}, .distance = 0.0767949196f},
                    {.position = {-0.5f, -0.4f, 0.3f}, .distance = 0.0603485912f},
                    {.position = {0.1f, 0.6f, -0.2f}, .distance = 0.477343208f},
                    {.position = {0.0f, 0.0f, -1.0f}, .distance = 0.866025403f}
                }
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_cone2",
        .label      = "Cone 2",
        .group      = "Primitives",
        .inputs     = {},
        .parameters = {
            make_float_parameter("r", "Radius", 0.5f, 0.0f, 1.0f, 0.01f),
            make_float_parameter("h", "Height", 1.0f, 0.0f, 1.0f, 0.01f)
        },
        .make        = &make_cone2,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // r 0.5, h 1: apex at y = -0.5, base at y = 0.5
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.223606798f},
                    {.position = {0.0f, -0.5f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.5f, 0.0f}, .distance = 0.0f},
                    {.position = {0.5f, 0.5f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.670820393f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.5f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.670820393f},
                    {.position = {0.0f, -1.0f, 0.0f}, .distance = 0.5f},
                    {.position = {0.2f, 0.0f, 0.0f}, .distance = -0.0447213595f},
                    {.position = {0.3f, 0.5f, 0.1f}, .distance = 0.0f},
                    {.position = {0.4f, -0.2f, 0.0f}, .distance = 0.223606798f},
                    {.position = {0.1f, 0.7f, 0.1f}, .distance = 0.2f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"r", float_value(0.3f)}, {"h", float_value(0.4f)}}, // r 0.3, h 0.4
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.12f},
                    {.position = {0.0f, -0.2f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.2f, 0.0f}, .distance = 0.0f},
                    {.position = {0.3f, 0.2f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.728010989f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.8f},
                    {.position = {0.0f, 0.0f, -1.0f}, .distance = 0.728010989f},
                    {.position = {0.1f, 0.0f, 0.1f}, .distance = -0.00686291501f},
                    {.position = {0.2f, 0.3f, 0.0f}, .distance = 0.1f},
                    {.position = {0.4f, -0.1f, 0.2f}, .distance = 0.297770876f}
                }
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_octahedron",
        .label      = "Octahedron",
        .group      = "Primitives",
        .inputs     = {},
        .parameters = {
            make_float_parameter("r", "Radius", 0.4f, 0.0f, 1.0f, 0.01f)
        },
        .make        = &make_octahedron,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // r 0.4
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.230940108f},
                    {.position = {0.4f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.4f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.0f, -0.4f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.6f},
                    {.position = {0.0f, -1.0f, 0.0f}, .distance = 0.6f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.6f},
                    {.position = {0.2f, 0.2f, 0.0f}, .distance = 0.0f},
                    {.position = {0.3f, 0.3f, 0.3f}, .distance = 0.288675135f},
                    {.position = {0.1f, 0.1f, 0.1f}, .distance = -0.057735027f},
                    {.position = {0.5f, 0.5f, 0.5f}, .distance = 0.635085297f},
                    {.position = {0.6f, 0.1f, 0.0f}, .distance = 0.223606798f},
                    {.position = {0.1f, 0.7f, 0.2f}, .distance = 0.374165739f},
                    {.position = {0.2f, 0.1f, 0.9f}, .distance = 0.547722558f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"r", float_value(0.25f)}}, // r 0.25
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.144337568f},
                    {.position = {0.25f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.25f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.0f, 0.25f}, .distance = 0.0f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.25f},
                    {.position = {0.3f, 0.3f, 0.0f}, .distance = 0.247487373f},
                    {.position = {0.1f, 0.2f, -0.1f}, .distance = 0.0866025405f},
                    {.position = {0.0f, 0.5f, 0.4f}, .distance = 0.459619408f}
                }
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_box_frame",
        .label      = "Box Frame",
        .group      = "Primitives",
        .inputs     = {},
        .parameters = {
            make_float_parameter("sx", "Size X",    0.3f,  0.0f, 1.0f, 0.01f),
            make_float_parameter("sy", "Size Y",    0.25f, 0.0f, 1.0f, 0.01f),
            make_float_parameter("sz", "Size Z",    0.25f, 0.0f, 1.0f, 0.01f),
            make_float_parameter("t",  "Thickness", 0.04f, 0.0f, 1.0f, 0.01f),
            make_float_parameter("r",  "Radius",    0.0f,  0.0f, 1.0f, 0.01f)
        },
        .make        = &make_box_frame,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // (0.3, 0.25, 0.25), t 0.04, r 0
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.240416306f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.720347139f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.769025357f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.769025357f},
                    {.position = {0.3f, 0.25f, 0.25f}, .distance = 0.0f},
                    {.position = {0.3f, 0.25f, 0.0f}, .distance = 0.0f},
                    {.position = {0.3f, 0.0f, 0.0f}, .distance = 0.17f},
                    {.position = {0.3f, 0.0f, 0.25f}, .distance = 0.0f},
                    {.position = {0.25f, 0.2f, 0.2f}, .distance = -0.03f},
                    {.position = {0.2f, 0.2f, 0.0f}, .distance = 0.02f},
                    {.position = {0.5f, 0.4f, 0.1f}, .distance = 0.25f},
                    {.position = {0.1f, 0.1f, 0.35f}, .distance = 0.122065556f},
                    {.position = {0.0f, 0.25f, 0.3f}, .distance = 0.05f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"sx", float_value(0.2f)}, {"sy", float_value(0.4f)}, {"sz", float_value(0.1f)}, {"t", float_value(0.06f)}, {"r", float_value(0.03f)}}, // (0.2, 0.4, 0.1), t 0.06, r 0.03
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.05f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.77f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.57f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.87354856f},
                    {.position = {0.2f, 0.4f, 0.1f}, .distance = -0.03f},
                    {.position = {0.2f, 0.0f, 0.1f}, .distance = -0.03f},
                    {.position = {0.0f, 0.4f, 0.1f}, .distance = -0.03f},
                    {.position = {0.2f, 0.4f, 0.0f}, .distance = -0.03f},
                    {.position = {0.1f, 0.3f, 0.05f}, .distance = -0.05f},
                    {.position = {0.35f, 0.5f, 0.2f}, .distance = 0.176155281f},
                    {.position = {0.0f, 0.45f, 0.0f}, .distance = 0.02f}
                }
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_cut_sphere",
        .label      = "Cut Sphere",
        .group      = "Primitives",
        .inputs     = {},
        .parameters = {
            make_float_parameter("r", "Radius", 0.4f, 0.0f, 1.0f, 0.01f),
            make_float_parameter("h", "Amount", 0.5f, 0.0f, 1.0f, 0.01f)
        },
        .make        = &make_cut_sphere,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // r 0.4, amount 0.5: the whole sphere
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.6f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.6f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.6f},
                    {.position = {0.0f, 0.4f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, -0.4f, 0.0f}, .distance = 0.4f},
                    {.position = {0.4f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.1f, 0.1f, 0.1f}, .distance = -0.1f},
                    {.position = {0.3f, -0.2f, 0.2f}, .distance = 0.2f},
                    {.position = {0.0f, 0.2f, 0.5f}, .distance = 0.138516481f},
                    {.position = {-0.6f, 0.1f, 0.0f}, .distance = 0.208276253f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"h", float_value(0.8f)}}, // r 0.4, amount 0.8: cut at y = 0.24
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.24f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.721110255f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.6f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.721110255f},
                    {.position = {0.0f, 0.24f, 0.0f}, .distance = 5.55111512e-17f},
                    {.position = {0.0f, 0.4f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, -0.1f, 0.0f}, .distance = 0.34f},
                    {.position = {0.3f, 0.24f, 0.0f}, .distance = 5.55111512e-17f},
                    {.position = {0.1f, 0.3f, 0.1f}, .distance = -0.06f},
                    {.position = {0.5f, 0.3f, 0.0f}, .distance = 0.18973666f},
                    {.position = {0.2f, 0.5f, 0.2f}, .distance = 0.174456265f},
                    {.position = {0.0f, 0.2f, 0.4f}, .distance = 0.0894427191f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"h", float_value(0.2f)}}, // r 0.4, amount 0.2: cut at y = -0.16
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.24f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.6f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.6f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.6f},
                    {.position = {0.0f, -0.16f, 0.0f}, .distance = -0.08f},
                    {.position = {0.0f, 0.4f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, -0.3f, 0.0f}, .distance = 0.06f},
                    {.position = {0.4f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.1f, -0.2f, 0.1f}, .distance = -0.04f},
                    {.position = {0.5f, -0.3f, 0.0f}, .distance = 0.183095189f},
                    {.position = {0.2f, 0.1f, 0.2f}, .distance = -0.1f},
                    {.position = {0.3f, -0.15f, 0.3f}, .distance = 0.05f}
                }
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_hex_prism",
        .label      = "Hexagonal Prism",
        .group      = "Primitives",
        .inputs     = {},
        .parameters = {
            make_float_parameter("r", "Radius", 0.36f, 0.0f, 1.0f, 0.01f),
            make_float_parameter("h", "Height", 0.25f, 0.0f, 1.0f, 0.01f)
        },
        .make        = &make_hex_prism,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // r 0.36, h 0.25
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.25f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.640010592f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.68824f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.75f},
                    {.position = {0.36f, 0.0f, 0.0f}, .distance = 1.05988029e-05f},
                    {.position = {0.0f, 0.3118f, 0.0f}, .distance = 4e-05f},
                    {.position = {0.0f, 0.0f, 0.25f}, .distance = 0.0f},
                    {.position = {0.1f, 0.1f, 0.1f}, .distance = -0.15f},
                    {.position = {0.3f, 0.1f, 0.0f}, .distance = -0.00195238f},
                    {.position = {0.2f, 0.35f, 0.1f}, .distance = 0.0431568325f},
                    {.position = {0.5f, 0.5f, 0.4f}, .distance = 0.400421873f},
                    {.position = {-0.2f, -0.2f, 0.3f}, .distance = 0.05f},
                    {.position = {0.35f, 0.2f, 0.0f}, .distance = 0.09134889f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"r", float_value(0.6f)}, {"h", float_value(0.1f)}}, // r 0.6, h 0.1
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.1f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.40001766f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.4804f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.9f},
                    {.position = {0.6f, 0.0f, 0.0f}, .distance = 1.76646716e-05f},
                    {.position = {0.0f, 0.5196f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.0f, 0.1f}, .distance = 0.0f},
                    {.position = {0.2f, 0.2f, 0.05f}, .distance = -0.05f},
                    {.position = {0.5f, 0.3f, 0.0f}, .distance = 0.0634127f},
                    {.position = {0.4f, 0.6f, 0.2f}, .distance = 0.162683513f},
                    {.position = {-0.6f, 0.1f, 0.3f}, .distance = 0.206158978f}
                }
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_link",
        .label      = "Link",
        .group      = "Primitives",
        .inputs     = {},
        .parameters = {
            make_float_parameter("le", "Length",       0.19f, 0.0f, 1.0f, 0.01f),
            make_float_parameter("R",  "Major Radius", 0.15f, 0.0f, 1.0f, 0.01f),
            make_float_parameter("r",  "Minor Radius", 0.07f, 0.0f, 1.0f, 0.01f)
        },
        .make        = &make_link,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // le 0.19, R 0.15, r 0.07
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.08f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.78f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.59f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.941187421f},
                    {.position = {0.15f, 0.0f, 0.0f}, .distance = -0.07f},
                    {.position = {0.22f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.34f, 0.0f}, .distance = -0.07f},
                    {.position = {0.15f, 0.19f, 0.0f}, .distance = -0.07f},
                    {.position = {0.15f, 0.5f, 0.0f}, .distance = 0.124383507f},
                    {.position = {0.0f, 0.0f, 0.07f}, .distance = 0.0955294536f},
                    {.position = {0.1f, 0.1f, 0.05f}, .distance = 0.000710678119f},
                    {.position = {0.3f, -0.4f, 0.1f}, .distance = 0.168203693f},
                    {.position = {0.0f, 0.45f, 0.0f}, .distance = 0.04f},
                    {.position = {0.2f, 0.3f, 0.0f}, .distance = 0.00825424421f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"le", float_value(0.4f)}, {"R", float_value(0.25f)}, {"r", float_value(0.1f)}}, // le 0.4, R 0.25, r 0.1
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.15f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.65f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.25f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.930776406f},
                    {.position = {0.25f, 0.0f, 0.0f}, .distance = -0.1f},
                    {.position = {0.35f, 0.2f, 0.0f}, .distance = -2.77555756e-17f},
                    {.position = {0.0f, 0.65f, 0.0f}, .distance = -0.1f},
                    {.position = {0.25f, 0.4f, 0.1f}, .distance = 0.0f},
                    {.position = {0.0f, 0.9f, 0.0f}, .distance = 0.15f},
                    {.position = {0.3f, 0.3f, 0.3f}, .distance = 0.204138127f},
                    {.position = {0.0f, -0.7f, 0.0f}, .distance = -0.05f}
                }
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_pyramid",
        .label      = "Pyramid",
        .group      = "Primitives",
        .inputs     = {},
        .parameters = {
            make_enum_parameter ("axis", "Axis", 1, {"X", "Y", "Z"}),
            make_float_parameter("r", "Height", 0.4f, 0.0f, 1.0f, 0.01f),
            make_float_parameter("b", "Radius", 0.3f, 0.0f, 1.0f, 0.01f)
        },
        .make        = &make_pyramid,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // axis y, r 0.4, b 0.3: base y = 0.4, apex y = -0.4
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.140449377f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.795879801f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.6f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.795879801f},
                    {.position = {0.0f, 0.4f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, -0.4f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.140449377f},
                    {.position = {0.3f, 0.4f, 0.0f}, .distance = 0.0f},
                    {.position = {0.15f, 0.0f, 0.1f}, .distance = 0.0f},
                    {.position = {0.2f, 0.6f, 0.1f}, .distance = 0.2f},
                    {.position = {0.5f, 0.0f, 0.5f}, .distance = 0.437286533f},
                    {.position = {0.1f, -0.2f, 0.05f}, .distance = 0.0234082294f},
                    {.position = {0.0f, 0.1f, -0.2f}, .distance = 0.0117041147f},
                    {.position = {0.4f, 0.3f, 0.4f}, .distance = 0.171791138f},
                    {.position = {0.1f, -0.5f, 0.0f}, .distance = 0.141421356f},
                    {.position = {0.0f, -0.3f, 0.2f}, .distance = 0.152153491f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(0)}}, // axis x: base x = -0.4, apex x = 0.4
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.140449377f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.6f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.795879801f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.795879801f},
                    {.position = {-0.4f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.4f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.140449377f},
                    {.position = {-0.4f, 0.3f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.1f, 0.1f}, .distance = -0.0468164589f},
                    {.position = {-0.6f, 0.1f, 0.1f}, .distance = 0.2f},
                    {.position = {0.2f, 0.05f, 0.0f}, .distance = -0.0234082294f},
                    {.position = {0.1f, 0.4f, 0.4f}, .distance = 0.359199652f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.1f},
                    {.position = {-0.2f, -0.2f, 0.2f}, .distance = -0.0234082294f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(2)}, {"r", float_value(0.25f)}, {"b", float_value(0.2f)}}, // axis z, r 0.25, b 0.2: base z = -0.25, apex z = 0.25
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.0928476691f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.838152731f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.838152731f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.75f},
                    {.position = {0.0f, 0.0f, -0.25f}, .distance = 0.0f},
                    {.position = {0.0f, 0.0f, 0.25f}, .distance = 0.0f},
                    {.position = {0.2f, 0.0f, -0.25f}, .distance = 0.0f},
                    {.position = {0.05f, 0.05f, 0.0f}, .distance = -0.0464238345f},
                    {.position = {0.0f, 0.0f, -0.4f}, .distance = 0.15f},
                    {.position = {0.3f, 0.3f, 0.0f}, .distance = 0.246182982f},
                    {.position = {0.1f, 0.0f, 0.2f}, .distance = 0.0742781353f},
                    {.position = {0.0f, 0.1f, 0.1f}, .distance = 0.0371390676f},
                    {.position = {0.2f, 0.2f, -0.1f}, .distance = 0.0738548946f}
                }
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_solid_angle",
        .label      = "Solid Angle",
        .group      = "Primitives",
        .inputs     = {},
        .parameters = {
            make_float_parameter("a", "Angle",  90.0f, 0.0f, 360.0f, 1.0f),
            make_float_parameter("r", "Radius", 0.4f,  0.0f, 1.0f,   0.01f)
        },
        .make        = &make_solid_angle,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // a 90, r 0.4
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.77097237f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.6f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.77097237f},
                    {.position = {0.0f, 0.4f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, -0.4f, 0.0f}, .distance = 0.4f},
                    {.position = {0.4f, 0.0f, 0.0f}, .distance = 0.282884616f},
                    {.position = {0.1f, 0.2f, 0.1f}, .distance = -0.041385586f},
                    {.position = {0.2f, 0.1f, 0.0f}, .distance = 0.0707421075f},
                    {.position = {0.1f, -0.1f, 0.1f}, .distance = 0.170715016f},
                    {.position = {0.0f, 0.2f, 0.0f}, .distance = -0.141400401f},
                    {.position = {0.3f, 0.3f, 0.3f}, .distance = 0.142494884f},
                    {.position = {0.0f, 0.1f, -0.2f}, .distance = 0.0707421075f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"a", float_value(40.0f)}, {"r", float_value(0.5f)}}, // a 40, r 0.5
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.939715141f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.5f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.939715141f},
                    {.position = {0.0f, 0.5f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.3f, 0.0f}, .distance = -0.102587479f},
                    {.position = {0.1f, 0.3f, 0.0f}, .distance = -0.00861596494f},
                    {.position = {0.3f, 0.3f, 0.0f}, .distance = 0.179327063f},
                    {.position = {0.2f, 0.6f, 0.1f}, .distance = 0.140380637f},
                    {.position = {0.0f, -0.2f, 0.0f}, .distance = 0.2f},
                    {.position = {0.1f, 0.1f, -0.1f}, .distance = 0.0986999634f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"a", float_value(250.0f)}}, // a 250, r 0.4
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.6f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.6f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.6f},
                    {.position = {0.0f, 0.4f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, -0.4f, 0.0f}, .distance = 0.327755216f},
                    {.position = {0.3f, 0.0f, 0.0f}, .distance = -0.1f},
                    {.position = {0.1f, 0.2f, 0.1f}, .distance = -0.155051026f},
                    {.position = {0.1f, -0.3f, 0.0f}, .distance = 0.188492486f},
                    {.position = {0.3f, 0.1f, 0.2f}, .distance = -0.0258342613f},
                    {.position = {0.0f, 0.1f, 0.3f}, .distance = -0.083772234f}
                }
            }
        }
    });

    table.push_back(Sdf_function_descriptor{
        .name       = "sdf3d_angle",
        .label      = "Angle",
        .group      = "Primitives",
        .inputs     = {},
        .parameters = {
            make_enum_parameter ("axis", "Axis", 2, {"X", "Y", "Z"}),
            make_float_parameter("angle", "Angle", 135.0f, 0.0f, 360.0f, 0.1f)
        },
        .make        = &make_angle,
        .sample_sets = {
            Sdf_sample_set{
                .parameters = {}, // axis z, angle 135
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 1.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.0f},
                    {.position = {0.3f, -0.2f, 0.4f}, .distance = 0.353553391f},
                    {.position = {-0.5f, 0.4f, 0.2f}, .distance = -0.5f},
                    {.position = {0.1f, 0.6f, -0.3f}, .distance = 0.1f},
                    {.position = {0.2f, -0.5f, -0.1f}, .distance = 0.494974747f},
                    {.position = {0.0f, -0.3f, 0.3f}, .distance = 0.212132034f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(0)}}, // axis x, angle 135
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 1.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.0f},
                    {.position = {0.3f, -0.2f, 0.4f}, .distance = -0.2f},
                    {.position = {-0.5f, 0.4f, 0.2f}, .distance = 0.4f},
                    {.position = {0.1f, 0.6f, -0.3f}, .distance = 0.636396103f},
                    {.position = {0.2f, -0.5f, -0.1f}, .distance = -0.282842713f},
                    {.position = {0.0f, -0.3f, 0.3f}, .distance = -0.3f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"axis", enum_value(1)}}, // axis y, angle 135
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 1.0f},
                    {.position = {0.3f, -0.2f, 0.4f}, .distance = 0.4f},
                    {.position = {-0.5f, 0.4f, 0.2f}, .distance = 0.494974747f},
                    {.position = {0.1f, 0.6f, -0.3f}, .distance = -0.282842713f},
                    {.position = {0.2f, -0.5f, -0.1f}, .distance = -0.1f},
                    {.position = {0.0f, -0.3f, 0.3f}, .distance = 0.3f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"angle", float_value(250.0f)}}, // angle 250 (the min branch)
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.342020144f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.0f},
                    {.position = {0.3f, -0.2f, 0.4f}, .distance = -0.0853324809f},
                    {.position = {-0.5f, 0.4f, 0.2f}, .distance = -0.5f},
                    {.position = {0.1f, 0.6f, -0.3f}, .distance = 0.1f},
                    {.position = {0.2f, -0.5f, -0.1f}, .distance = -0.401442281f}
                }
            },
            Sdf_sample_set{
                .parameters = {{"angle", float_value(60.0f)}, {"axis", enum_value(0)}}, // axis x, angle 60
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.0f},
                    {.position = {0.0f, 1.0f, 0.0f}, .distance = 1.0f},
                    {.position = {0.0f, 0.0f, 1.0f}, .distance = 0.0f},
                    {.position = {0.3f, -0.2f, 0.4f}, .distance = -0.2f},
                    {.position = {-0.5f, 0.4f, 0.2f}, .distance = 0.4f},
                    {.position = {0.1f, 0.6f, -0.3f}, .distance = 0.6f},
                    {.position = {0.2f, -0.5f, -0.1f}, .distance = 0.33660254f}
                }
            }
        }
    });
}

} // namespace erhe::sdf
