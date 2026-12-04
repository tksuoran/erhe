#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_sdf/sdf_glsl_emitter.hpp"
#include "erhe_sdf/sdf_registration.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <string>

namespace erhe::sdf {

auto make_float_parameter(
    const std::string_view name,
    const std::string_view label,
    const float            default_value,
    const float            min_value,
    const float            max_value,
    const float            step
) -> Sdf_parameter_descriptor
{
    return Sdf_parameter_descriptor{
        .name          = std::string{name},
        .label         = std::string{label},
        .type          = Sdf_parameter_type::float_type,
        .default_value = Sdf_parameter_value{.float_value = default_value},
        .min_value     = min_value,
        .max_value     = max_value,
        .step          = step
    };
}

auto make_vec3_parameter(
    const std::string_view name,
    const std::string_view label,
    const glm::vec3        default_value,
    const float            min_value,
    const float            max_value,
    const float            step
) -> Sdf_parameter_descriptor
{
    return Sdf_parameter_descriptor{
        .name          = std::string{name},
        .label         = std::string{label},
        .type          = Sdf_parameter_type::vec3_type,
        .default_value = Sdf_parameter_value{.vec3_value = default_value},
        .min_value     = min_value,
        .max_value     = max_value,
        .step          = step
    };
}

auto make_int_parameter(
    const std::string_view name,
    const std::string_view label,
    const int              default_value,
    const int              min_value,
    const int              max_value
) -> Sdf_parameter_descriptor
{
    return Sdf_parameter_descriptor{
        .name          = std::string{name},
        .label         = std::string{label},
        .type          = Sdf_parameter_type::int_type,
        .default_value = Sdf_parameter_value{.int_value = default_value},
        .min_value     = static_cast<float>(min_value),
        .max_value     = static_cast<float>(max_value),
        .step          = 1.0f
    };
}

auto make_enum_parameter(
    const std::string_view                        name,
    const std::string_view                        label,
    const int                                     default_index,
    const std::initializer_list<std::string_view> enum_labels
) -> Sdf_parameter_descriptor
{
    Sdf_parameter_descriptor result{
        .name          = std::string{name},
        .label         = std::string{label},
        .type          = Sdf_parameter_type::enum_type,
        .default_value = Sdf_parameter_value{.int_value = default_index},
        .min_value     = 0.0f,
        .max_value     = static_cast<float>(enum_labels.size()) - 1.0f,
        .step          = 1.0f
    };
    for (const std::string_view enum_label : enum_labels) {
        result.enum_labels.emplace_back(enum_label);
    }
    return result;
}

auto make_bool_parameter(
    const std::string_view name,
    const std::string_view label,
    const int              default_value
) -> Sdf_parameter_descriptor
{
    return Sdf_parameter_descriptor{
        .name          = std::string{name},
        .label         = std::string{label},
        .type          = Sdf_parameter_type::bool_type,
        .default_value = Sdf_parameter_value{.int_value = (default_value != 0) ? 1 : 0},
        .min_value     = 0.0f,
        .max_value     = 1.0f,
        .step          = 1.0f
    };
}

auto make_polyline_parameter(
    const std::string_view           name,
    const std::string_view           label,
    const std::span<const glm::vec2> default_polyline
) -> Sdf_parameter_descriptor
{
    ERHE_VERIFY(default_polyline.size() >= 3); // a closed polyline
    return Sdf_parameter_descriptor{
        .name          = std::string{name},
        .label         = std::string{label},
        .type          = Sdf_parameter_type::polyline_type,
        .default_value = Sdf_parameter_value{.polyline_value = std::vector<glm::vec2>{default_polyline.begin(), default_polyline.end()}},
        .min_value     = 0.0f,
        .max_value     = 0.0f,
        .step          = 0.0f
    };
}

auto Sdf_function_descriptor::find_parameter(const std::string_view parameter_name) const -> std::optional<std::size_t>
{
    for (std::size_t i = 0, end = parameters.size(); i < end; ++i) {
        if (parameters[i].name == parameter_name) {
            return i;
        }
    }
    return {};
}

Sdf_parameter_values::Sdf_parameter_values(const Sdf_function_descriptor& descriptor)
    : m_descriptor{&descriptor}
{
    m_values.reserve(descriptor.parameters.size());
    for (const Sdf_parameter_descriptor& parameter : descriptor.parameters) {
        m_values.push_back(parameter.default_value);
    }
}

auto Sdf_parameter_values::get_descriptor() const -> const Sdf_function_descriptor&
{
    return *m_descriptor;
}

auto Sdf_parameter_values::get_values() const -> std::span<const Sdf_parameter_value>
{
    return m_values;
}

auto Sdf_parameter_values::get_index(const std::string_view name) const -> std::size_t
{
    const std::optional<std::size_t> index = m_descriptor->find_parameter(name);
    if (!index.has_value()) {
        ERHE_FATAL("Sdf_parameter_values: unknown parameter %.*s in %s", static_cast<int>(name.size()), name.data(), m_descriptor->name.c_str());
    }
    return index.value();
}

auto Sdf_parameter_values::get_value(const std::string_view name) const -> const Sdf_parameter_value&
{
    return m_values[get_index(name)];
}

auto Sdf_parameter_values::get_float(const std::string_view name) const -> float
{
    return get_value(name).float_value;
}

auto Sdf_parameter_values::get_vec3(const std::string_view name) const -> glm::vec3
{
    return get_value(name).vec3_value;
}

auto Sdf_parameter_values::get_int(const std::string_view name) const -> int
{
    return get_value(name).int_value;
}

auto Sdf_parameter_values::get_enum(const std::string_view name) const -> int
{
    return get_value(name).int_value;
}

auto Sdf_parameter_values::get_bool(const std::string_view name) const -> bool
{
    return get_value(name).int_value != 0;
}

auto Sdf_parameter_values::get_polyline(const std::string_view name) const -> std::span<const glm::vec2>
{
    return get_value(name).polyline_value;
}

void Sdf_parameter_values::set_value(const std::string_view name, const Sdf_parameter_value& value)
{
    m_values[get_index(name)] = value;
}

namespace {

auto build_table() -> std::vector<Sdf_function_descriptor>
{
    std::vector<Sdf_function_descriptor> table;
    register_sdf_exemplars (table);
    register_sdf_primitives(table);
    register_sdf_operations(table);
    register_sdf_repeat    (table);
    register_sdf_profiles  (table);
    register_sdf_from_curve(table);
    return table;
}

// Material Maker's default for an unconnected sdf3d input: vec2(100.0, 0.0).
class Sdf_unconnected_input : public Sdf_function
{
public:
    void evaluate(
        std::span<const glm::vec3>,
        const std::span<float> distances,
        const std::span<float> ids,
        Sdf_scratch&
    ) const override
    {
        std::fill(distances.begin(), distances.end(), 100.0f);
        std::fill(ids.begin(), ids.end(), 0.0f);
    }
    void get_lipschitz(std::span<const glm::vec3>, std::span<const float>, const std::span<float> bounds, Sdf_scratch&) const override
    {
        std::fill(bounds.begin(), bounds.end(), 0.0f);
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
        emitter.set_body("    return vec2(100.0, 0.0);\n");
    }
};

// Exact box or sphere (circle and rectangle in 2D) with a constant id.
class Sdf_test_input : public Sdf_function
{
public:
    enum class Shape : unsigned int {
        box    = 0,
        sphere = 1
    };

    Sdf_test_input(const Shape shape, const glm::vec3 center, const glm::vec3 size, const float id, const int dimension)
        : m_shape    {shape}
        , m_center   {center}
        , m_size     {size}
        , m_id       {id}
        , m_dimension{dimension}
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
            glm::vec3 p = positions[i] - m_center;
            if (m_dimension == 2) {
                p.z = 0.0f;
            }
            if ((m_shape == Shape::box) && (m_dimension == 2)) {
                const glm::vec2 q = glm::abs(glm::vec2{p}) - glm::vec2{m_size};
                distances[i] = glm::length(glm::max(q, glm::vec2{0.0f})) + std::min(std::max(q.x, q.y), 0.0f);
            } else if (m_shape == Shape::box) {
                const glm::vec3 q = glm::abs(p) - m_size;
                distances[i] = glm::length(glm::max(q, glm::vec3{0.0f})) + std::min(std::max(q.x, std::max(q.y, q.z)), 0.0f);
            } else {
                distances[i] = glm::length(p) - m_size.x;
            }
        }
        std::fill(ids.begin(), ids.end(), m_id);
    }
    void get_lipschitz(std::span<const glm::vec3>, std::span<const float>, const std::span<float> bounds, Sdf_scratch&) const override
    {
        std::fill(bounds.begin(), bounds.end(), 1.0f);
    }
    auto get_bounds() const -> erhe::math::Aabb override
    {
        glm::vec3 half_size = (m_shape == Shape::box) ? m_size : glm::vec3{m_size.x};
        if (m_dimension == 2) {
            half_size.z = 0.0f; // a profile's bounds are its xy box
        }
        return erhe::math::Aabb{.min = m_center - half_size, .max = m_center + half_size};
    }
    auto is_exact() const -> bool override
    {
        return true;
    }
    auto get_dimension() const -> int override
    {
        return m_dimension;
    }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        const std::string center = emitter.add_vec3_parameter(m_center);
        std::string body = "    vec3 q = p - " + center + ";\n";
        if (m_dimension == 2) {
            body += "    q.z = 0.0;\n";
        }
        if (m_shape == Shape::box) {
            const std::string size = emitter.add_vec3_parameter(m_size);
            if (m_dimension == 2) {
                body +=
                    "    vec2 e = abs(q.xy) - " + size + ".xy;\n"
                    "    float d = length(max(e, 0.0)) + min(max(e.x, e.y), 0.0);\n";
            } else {
                body +=
                    "    vec3 e = abs(q) - " + size + ";\n"
                    "    float d = length(max(e, 0.0)) + min(max(e.x, max(e.y, e.z)), 0.0);\n";
            }
        } else {
            body += "    float d = length(q) - " + emitter.add_float_parameter(m_size.x) + ";\n";
        }
        body += "    return vec2(d, " + emitter.add_float_parameter(m_id) + ");\n";
        emitter.set_body(body);
    }

private:
    Shape     m_shape;
    glm::vec3 m_center;
    glm::vec3 m_size;   // box half extents, or the radius in x
    float     m_id;
    int       m_dimension;
};

} // anonymous namespace

auto get_sdf_function_descriptors() -> std::span<const Sdf_function_descriptor>
{
    static const std::vector<Sdf_function_descriptor> table = build_table();
    return table;
}

auto find_sdf_function_descriptor(const std::string_view name) -> const Sdf_function_descriptor*
{
    for (const Sdf_function_descriptor& descriptor : get_sdf_function_descriptors()) {
        if (descriptor.name == name) {
            return &descriptor;
        }
    }
    return nullptr;
}

auto make_sdf_unconnected_input() -> std::shared_ptr<const Sdf_function>
{
    static const std::shared_ptr<const Sdf_function> unconnected = std::make_shared<Sdf_unconnected_input>();
    return unconnected;
}

auto get_sdf_input(
    const std::span<const std::shared_ptr<const Sdf_function>> inputs,
    const std::size_t                                          index
) -> std::shared_ptr<const Sdf_function>
{
    if ((index < inputs.size()) && inputs[index]) {
        return inputs[index];
    }
    return make_sdf_unconnected_input();
}

auto make_sdf_test_input(const std::size_t index, const Sdf_accepted_dimension dimension) -> std::shared_ptr<const Sdf_function>
{
    const int dimension_value = (dimension == Sdf_accepted_dimension::two) ? 2 : 3;
    if (index == 0) {
        const glm::vec3 half_extents = (dimension_value == 2) ? glm::vec3{0.4f, 0.3f, 0.0f} : glm::vec3{0.4f, 0.3f, 0.2f};
        return std::make_shared<Sdf_test_input>(Sdf_test_input::Shape::box, glm::vec3{0.0f}, half_extents, 1.0f, dimension_value);
    }
    const glm::vec3 center{0.5f, 0.5f * static_cast<float>(index - 1), 0.0f};
    return std::make_shared<Sdf_test_input>(
        Sdf_test_input::Shape::sphere, center, glm::vec3{0.3f}, static_cast<float>(index + 1), dimension_value
    );
}

auto make_sdf_test_inputs(
    const Sdf_function_descriptor& descriptor,
    const Sdf_sample_set* const    sample_set
) -> std::vector<std::shared_ptr<const Sdf_function>>
{
    const Sdf_accepted_dimension any_dimension = (sample_set != nullptr) ? sample_set->input_dimension : Sdf_accepted_dimension::three;
    std::vector<std::shared_ptr<const Sdf_function>> inputs;
    for (std::size_t i = 0, end = descriptor.inputs.size(); i < end; ++i) {
        const Sdf_accepted_dimension accepted = descriptor.inputs[i].dimension;
        inputs.push_back(make_sdf_test_input(i, (accepted == Sdf_accepted_dimension::any) ? any_dimension : accepted));
    }
    return inputs;
}

} // namespace erhe::sdf
