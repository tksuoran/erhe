// sdf2d_from_curve: the exact signed distance to a closed polyline (doc/erhe/sdf.md "2D profiles").

#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_sdf/sdf_glsl_emitter.hpp"
#include "erhe_sdf/sdf_registration.hpp"

#include "erhe_verify/verify.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace erhe::sdf {

namespace {

using Inputs = std::span<const std::shared_ptr<const Sdf_function>>;

constexpr std::size_t polyline_slot_capacity = sdf_polyline_max_points / 2; // two points per vec4
constexpr float       min_edge_length2      = 1.0e-30f;                    // a zero-length edge projects to its start
constexpr float       initial_distance2     = 1.0e30f;

// Closest edge distance with the crossing parity of the scan line +x from the point; the half-open
// rule (vi.y <= q.y < vj.y) counts a vertex on the scan line once. Negative inside, either winding.
class Sdf_polyline_2d : public Sdf_function
{
public:
    explicit Sdf_polyline_2d(const std::span<const glm::vec2> points)
        : m_points{points.begin(), points.end()}
    {
        ERHE_VERIFY((m_points.size() >= 3) && (m_points.size() <= sdf_polyline_max_points));
        m_min = m_points.front();
        m_max = m_points.front();
        for (const glm::vec2 point : m_points) {
            m_min = glm::min(m_min, point);
            m_max = glm::max(m_max, point);
        }
    }

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        Sdf_scratch&
    ) const override
    {
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            distances[i] = distance(glm::vec2{positions[i]});
        }
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    void get_lipschitz(std::span<const glm::vec3>, std::span<const float>, const std::span<float> bounds, Sdf_scratch&) const override
    {
        std::fill(bounds.begin(), bounds.end(), 1.0f);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        return erhe::math::Aabb{.min = glm::vec3{m_min, 0.0f}, .max = glm::vec3{m_max, 0.0f}};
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
        std::array<glm::vec4, polyline_slot_capacity> packed{};
        for (std::size_t i = 0, end = m_points.size(); i < end; ++i) {
            const glm::length_t component = static_cast<glm::length_t>(2 * (i % 2));
            packed[i / 2][component]     = m_points[i].x;
            packed[i / 2][component + 1] = m_points[i].y;
        }
        const std::string              count = emitter.add_int_parameter(static_cast<int>(m_points.size()));
        const Sdf_glsl_array_parameter array = emitter.add_vec4_array_parameter(
            std::span<const glm::vec4>{packed}.first((m_points.size() + 1) / 2),
            polyline_slot_capacity
        );
        emitter.set_body(
            "    vec2 q = p.xy;\n"
            "    int n = min(" + count + ", " + std::to_string(sdf_polyline_max_points) + ");\n"
            "    vec4 last_pair = " + array.get_element("(n - 1) / 2") + ";\n"
            "    vec2 previous = (((n - 1) % 2) == 0) ? last_pair.xy : last_pair.zw;\n"
            "    float d = 1.0e30;\n"
            "    float s = 1.0;\n"
            "    for (int i = 0; i < n; ++i) {\n"
            "        vec4 point_pair = " + array.get_element("i / 2") + ";\n"
            "        vec2 v = ((i % 2) == 0) ? point_pair.xy : point_pair.zw;\n"
            "        vec2 e = previous - v;\n"
            "        vec2 w = q - v;\n"
            "        vec2 b = w - e * clamp(dot(w, e) / max(dot(e, e), 1.0e-30), 0.0, 1.0);\n"
            "        d = min(d, dot(b, b));\n"
            "        bool c1 = q.y >= v.y;\n"
            "        bool c2 = q.y < previous.y;\n"
            "        bool c3 = (e.x * w.y) > (e.y * w.x);\n"
            "        if ((c1 && c2 && c3) || (!c1 && !c2 && !c3)) {\n"
            "            s = -s;\n"
            "        }\n"
            "        previous = v;\n"
            "    }\n"
            "    return vec2(s * sqrt(d), 0.0);\n"
        );
    }

private:
    // After Inigo Quilez's sdPolygon, https://iquilezles.org/articles/distfunctions2d/
    [[nodiscard]] auto distance(const glm::vec2 q) const -> float
    {
        float     d2       = initial_distance2;
        float     sign     = 1.0f;
        glm::vec2 previous = m_points.back();
        for (const glm::vec2 v : m_points) {
            const glm::vec2 e = previous - v;
            const glm::vec2 w = q - v;
            const float     t = std::clamp(glm::dot(w, e) / std::max(glm::dot(e, e), min_edge_length2), 0.0f, 1.0f);
            const glm::vec2 b = w - (e * t);
            d2 = std::min(d2, glm::dot(b, b));
            const bool c1 = (q.y >= v.y);
            const bool c2 = (q.y < previous.y);
            const bool c3 = ((e.x * w.y) > (e.y * w.x));
            if ((c1 && c2 && c3) || (!c1 && !c2 && !c3)) {
                sign = -sign;
            }
            previous = v;
        }
        return sign * std::sqrt(d2);
    }

    std::vector<glm::vec2> m_points;
    glm::vec2              m_min{0.0f};
    glm::vec2              m_max{0.0f};
};

auto make_polyline_2d(Inputs, const Sdf_parameter_values& parameters) -> std::shared_ptr<const Sdf_function>
{
    return std::make_shared<Sdf_polyline_2d>(parameters.get_polyline("points"));
}

auto polyline_value(std::initializer_list<glm::vec2> points) -> Sdf_parameter_value
{
    return Sdf_parameter_value{.polyline_value = std::vector<glm::vec2>{points}};
}

// The default: a counterclockwise square of half size 0.3.
const std::array<glm::vec2, 4> c_default_square{
    glm::vec2{-0.3f, -0.3f}, glm::vec2{0.3f, -0.3f}, glm::vec2{0.3f, 0.3f}, glm::vec2{-0.3f, 0.3f}
};

// A regular polygon of sdf_polyline_max_points points, radius 0.4: every slot of the GLSL array.
auto make_regular_polyline() -> Sdf_parameter_value
{
    Sdf_parameter_value value{};
    value.polyline_value.reserve(sdf_polyline_max_points);
    for (std::size_t i = 0; i < sdf_polyline_max_points; ++i) {
        const float angle = (6.28318530718f * static_cast<float>(i)) / static_cast<float>(sdf_polyline_max_points);
        value.polyline_value.push_back(glm::vec2{0.4f * std::cos(angle), 0.4f * std::sin(angle)});
    }
    return value;
}

} // anonymous namespace

// Expected distances computed in float64 from the segment distances and a winding number of angle sums.
void register_sdf_from_curve(std::vector<Sdf_function_descriptor>& table)
{
    table.push_back(Sdf_function_descriptor{
        .name       = "sdf2d_from_curve",
        .label      = "From Curve (2D)",
        .group      = "Profiles",
        .inputs     = {},
        .parameters = {
            make_polyline_parameter("points", "Points", c_default_square)
        },
        .make        = &make_polyline_2d,
        .sample_sets = {
            // Convex square (the default).
            Sdf_sample_set{
                .parameters = {},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.3f},
                    {.position = {1.0f, 0.0f, 0.0f}, .distance = 0.7f},
                    {.position = {0.0f, 0.4f, 0.5f}, .distance = 0.1f},
                    {.position = {0.3f, 0.4f, -0.7f}, .distance = 0.1f},
                    {.position = {-0.5f, 0.2f, 0.0f}, .distance = 0.2f},
                    {.position = {0.15f, -0.25f, 0.2f}, .distance = -0.05f},
                    {.position = {0.6f, 0.65f, 0.0f}, .distance = 0.460977223f},
                    {.position = {-0.2f, -0.1f, 1.0f}, .distance = -0.1f}
                }
            },
            // Concave L, clockwise; (-0.25, -0.1) and (0.6, -0.1) lie on the scan line of two vertices.
            Sdf_sample_set{
                .parameters = {{"points", polyline_value({
                    {-0.4f, 0.4f}, {-0.1f, 0.4f}, {-0.1f, -0.1f}, {0.4f, -0.1f}, {0.4f, -0.4f}, {-0.4f, -0.4f}
                })}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = 0.1f},
                    {.position = {-0.3f, 0.3f, 0.2f}, .distance = -0.1f},
                    {.position = {0.3f, -0.3f, 0.0f}, .distance = -0.1f},
                    {.position = {0.2f, 0.2f, 0.0f}, .distance = 0.3f},
                    {.position = {0.05f, 0.05f, -0.5f}, .distance = 0.15f},
                    {.position = {-0.25f, -0.1f, 0.0f}, .distance = -0.15f},
                    {.position = {0.6f, -0.1f, 0.0f}, .distance = 0.2f},
                    {.position = {-0.1f, 0.6f, 0.0f}, .distance = 0.2f}
                }
            },
            // A square with a notch whose vertex (0, 0) is a local minimum of the top boundary: the probes at
            // y = 0 see the scan line touch that vertex, those at y = +-0.5 pass through two vertices.
            Sdf_sample_set{
                .parameters = {{"points", polyline_value({
                    {-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {0.0f, 0.0f}, {-0.5f, 0.5f}
                })}},
                .points = {
                    {.position = {-0.25f, 0.0f, 0.0f}, .distance = -0.176776695f},
                    {.position = {0.2f, 0.0f, 0.0f}, .distance = -0.141421356f},
                    {.position = {-0.7f, 0.0f, 0.0f}, .distance = 0.2f},
                    {.position = {0.0f, 0.2f, 0.0f}, .distance = 0.141421356f},
                    {.position = {0.7f, 0.5f, 0.0f}, .distance = 0.2f},
                    {.position = {0.0f, 0.25f, 0.3f}, .distance = 0.176776695f},
                    {.position = {-0.8f, -0.5f, 0.0f}, .distance = 0.3f},
                    {.position = {0.8f, -0.5f, 0.1f}, .distance = 0.3f}
                }
            },
            // The 64-point polygon; (0.5, 0), (0.399, 0) and (-0.45, 0) lie on the scan line of two vertices.
            Sdf_sample_set{
                .parameters = {{"points", make_regular_polyline()}},
                .points = {
                    {.position = {0.0f, 0.0f, 0.0f}, .distance = -0.399518162f},
                    {.position = {0.5f, 0.0f, 0.0f}, .distance = 0.0999999940f},
                    {.position = {-0.3f, 0.0f, 0.2f}, .distance = -0.0998795480f},
                    {.position = {0.38f, 0.02f, 0.0f}, .distance = -0.0189945530f},
                    {.position = {0.3f, 0.15f, -0.1f}, .distance = -0.0641881377f},
                    {.position = {0.0f, 0.33f, 0.0f}, .distance = -0.0699156895f},
                    {.position = {-0.2f, -0.3f, 0.4f}, .distance = -0.0393790752f},
                    {.position = {0.1f, -0.6f, 0.0f}, .distance = 0.208660766f},
                    {.position = {-0.45f, 0.0f, 0.0f}, .distance = 0.0499999933f},
                    {.position = {0.399f, 0.0f, 0.0f}, .distance = -0.000998801435f}
                }
            }
        }
    });
}

} // namespace erhe::sdf
