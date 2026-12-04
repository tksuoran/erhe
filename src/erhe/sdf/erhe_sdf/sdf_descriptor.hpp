#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::sdf {

class Sdf_function;
class Sdf_function_descriptor;

enum class Sdf_link_mode : unsigned int {
    single_link = 0,
    multi_link  = 1  // the node accumulates the links as a union into one tree
};

enum class Sdf_accepted_dimension : unsigned int {
    three = 0,
    two   = 1,
    any   = 2
};

class Sdf_input_descriptor
{
public:
    std::string            name     {};
    std::string            label    {};
    Sdf_link_mode          link_mode{Sdf_link_mode::single_link};
    Sdf_accepted_dimension dimension{Sdf_accepted_dimension::three};
};

enum class Sdf_parameter_type : unsigned int {
    float_type = 0,
    vec3_type  = 1,
    int_type   = 2,
    enum_type     = 3, // int_value is the index into enum_labels
    bool_type     = 4, // int_value is 0 or 1
    polyline_type = 5  // polyline_value; filled by the node, no widget, not serialized
};

class Sdf_parameter_value
{
public:
    float                  float_value   {0.0f};
    glm::vec3              vec3_value    {0.0f};
    int                    int_value     {0};
    std::vector<glm::vec2> polyline_value{}; // a closed polyline, the last point joins the first
};

class Sdf_parameter_descriptor
{
public:
    std::string              name         {};
    std::string              label        {};
    Sdf_parameter_type       type         {Sdf_parameter_type::float_type};
    Sdf_parameter_value      default_value{};
    float                    min_value    {0.0f}; // float, vec3 (per component) and int
    float                    max_value    {1.0f};
    float                    step         {0.01f};
    std::vector<std::string> enum_labels  {};
};

[[nodiscard]] auto make_float_parameter(
    std::string_view name,
    std::string_view label,
    float            default_value,
    float            min_value,
    float            max_value,
    float            step
) -> Sdf_parameter_descriptor;

[[nodiscard]] auto make_vec3_parameter(
    std::string_view name,
    std::string_view label,
    glm::vec3        default_value,
    float            min_value,
    float            max_value,
    float            step
) -> Sdf_parameter_descriptor;

[[nodiscard]] auto make_int_parameter(
    std::string_view name,
    std::string_view label,
    int              default_value,
    int              min_value,
    int              max_value
) -> Sdf_parameter_descriptor;

[[nodiscard]] auto make_enum_parameter(
    std::string_view                        name,
    std::string_view                        label,
    int                                     default_index,
    std::initializer_list<std::string_view> enum_labels
) -> Sdf_parameter_descriptor;

[[nodiscard]] auto make_bool_parameter(
    std::string_view name,
    std::string_view label,
    int              default_value // 0 or 1, as stored in Sdf_parameter_value::int_value
) -> Sdf_parameter_descriptor;

// Most points of a polyline parameter (two per vec4 slot of its GLSL array, doc/erhe/sdf.md).
constexpr std::size_t sdf_polyline_max_points = 64;

// The default is a closed polyline, so that the table suites cover the function.
[[nodiscard]] auto make_polyline_parameter(
    std::string_view           name,
    std::string_view           label,
    std::span<const glm::vec2> default_polyline
) -> Sdf_parameter_descriptor;

// Parameter values of one node, in descriptor order; lookups by name are for cold code (make).
class Sdf_parameter_values
{
public:
    explicit Sdf_parameter_values(const Sdf_function_descriptor& descriptor); // the defaults

    [[nodiscard]] auto get_descriptor() const -> const Sdf_function_descriptor&;
    [[nodiscard]] auto get_values    () const -> std::span<const Sdf_parameter_value>;
    [[nodiscard]] auto get_value     (std::string_view name) const -> const Sdf_parameter_value&;
    [[nodiscard]] auto get_float     (std::string_view name) const -> float;
    [[nodiscard]] auto get_vec3      (std::string_view name) const -> glm::vec3;
    [[nodiscard]] auto get_int       (std::string_view name) const -> int;
    [[nodiscard]] auto get_enum      (std::string_view name) const -> int;
    [[nodiscard]] auto get_bool      (std::string_view name) const -> bool;
    [[nodiscard]] auto get_polyline  (std::string_view name) const -> std::span<const glm::vec2>;
    void set_value(std::string_view name, const Sdf_parameter_value& value);

private:
    [[nodiscard]] auto get_index(std::string_view name) const -> std::size_t;

    const Sdf_function_descriptor*   m_descriptor;
    std::vector<Sdf_parameter_value> m_values;
};

// Inputs in descriptor order; a null entry is an unconnected input.
using Sdf_make_function = auto (*)(
    std::span<const std::shared_ptr<const Sdf_function>> inputs,
    const Sdf_parameter_values&                          parameters
) -> std::shared_ptr<const Sdf_function>;

class Sdf_parameter_override
{
public:
    std::string         name {};
    Sdf_parameter_value value{};
};

class Sdf_sample_point
{
public:
    glm::vec3 position{0.0f};
    float     distance{0.0f};
    float     id      {0.0f};
};

// Expected values for the parameters (defaults plus overrides) with make_sdf_test_input() children.
class Sdf_sample_set
{
public:
    std::vector<Sdf_parameter_override> parameters{};
    std::vector<Sdf_sample_point>       points    {};
    // Dimension of the test children of the inputs that accept any (D6); other inputs use their own.
    Sdf_accepted_dimension              input_dimension{Sdf_accepted_dimension::three};
};

class Sdf_function_descriptor
{
public:
    std::string                           name       {}; // factory type name, the Material Maker name
    std::string                           label      {};
    std::string                           group      {};
    std::vector<Sdf_input_descriptor>     inputs     {};
    std::vector<Sdf_parameter_descriptor> parameters {};
    Sdf_make_function                     make       {nullptr};
    std::vector<Sdf_sample_set>           sample_sets{};

    [[nodiscard]] auto find_parameter(std::string_view parameter_name) const -> std::optional<std::size_t>;
};

[[nodiscard]] auto get_sdf_function_descriptors() -> std::span<const Sdf_function_descriptor>;
[[nodiscard]] auto find_sdf_function_descriptor(std::string_view name) -> const Sdf_function_descriptor*;

// Input `index` of `inputs`, or the unconnected-input function when it is null or missing.
[[nodiscard]] auto get_sdf_input(
    std::span<const std::shared_ptr<const Sdf_function>> inputs,
    std::size_t                                          index
) -> std::shared_ptr<const Sdf_function>;

// Material Maker's unconnected sdf3d input: distance 100, id 0, unbounded.
[[nodiscard]] auto make_sdf_unconnected_input() -> std::shared_ptr<const Sdf_function>;

// Exact children the table suites connect to input `index` (doc/erhe/sdf.md "Test inputs"):
// 3D: 0 box half extents (0.4, 0.3, 0.2) at the origin, id 1; 1 sphere radius 0.3 at (0.5, 0, 0), id 2;
// 2D: the same shapes in the xy plane. Further inputs repeat input 1 moved by 0.5 in y per index.
[[nodiscard]] auto make_sdf_test_input(std::size_t index, Sdf_accepted_dimension dimension) -> std::shared_ptr<const Sdf_function>;

// The test children of every input of `descriptor`, for the sample set (null: the defaults, 3D for `any` inputs).
[[nodiscard]] auto make_sdf_test_inputs(
    const Sdf_function_descriptor& descriptor,
    const Sdf_sample_set*          sample_set
) -> std::vector<std::shared_ptr<const Sdf_function>>;

} // namespace erhe::sdf
