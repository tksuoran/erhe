#pragma once

#include "texture_graph/nodes/texture_node_descriptors.hpp"
#include "texture_graph/nodes/texture_node_includes.hpp"

#include "erhe_texgen/node_descriptor.hpp"
#include "erhe_texgen/value_type.hpp"

#include <cstddef>
#include <string_view>
#include <utility>
#include <vector>

namespace editor {

using erhe::texgen::Node_descriptor;
using erhe::texgen::Input_descriptor;
using erhe::texgen::Output_descriptor;
using erhe::texgen::Parameter_descriptor;
using erhe::texgen::Parameter_kind;
using erhe::texgen::Enum_value;
using erhe::texgen::Value_type;
using erhe::texgen::Gradient_stop;
using erhe::texgen::Curve_point;
using erhe::texgen::Gradient_interpolation;
using erhe::texgen::Point_2d;
using erhe::texgen::Spline_point;

// Collects node descriptors in registration order (doc/editor/texture_graph.md "Node descriptor sources").
class Texture_node_registry
{
public:
    class Entry
    {
    public:
        Node_descriptor    descriptor;
        Palette_visibility visibility;
        std::string_view   stem;
    };

    void add(Node_descriptor&& descriptor, Palette_visibility visibility, std::string_view stem)
    {
        m_entries.push_back(Entry{.descriptor = std::move(descriptor), .visibility = visibility, .stem = stem});
    }

    [[nodiscard]] auto get_entries() const -> const std::vector<Entry>& { return m_entries; }

private:
    std::vector<Entry> m_entries;
};

// Builders that keep the descriptor tables readable; they mirror the fields of
// Material Maker's .mmg shader_model schema.

inline void add_input(Node_descriptor& descriptor, const char* name, Value_type type, const char* default_expression, bool function = false)
{
    Input_descriptor input{};
    input.name               = name;
    input.type               = type;
    input.default_expression = default_expression;
    input.function           = function;
    descriptor.inputs.push_back(input);
}

inline void add_output(Node_descriptor& descriptor, Value_type type, const char* expression)
{
    Output_descriptor output{};
    output.type       = type;
    output.expression = expression;
    descriptor.outputs.push_back(output);
}

inline void add_float(Node_descriptor& descriptor, const char* name, const char* label, float default_value, float min_value, float max_value, float step)
{
    Parameter_descriptor parameter{};
    parameter.name          = name;
    parameter.label         = label;
    parameter.kind          = Parameter_kind::float_parameter;
    parameter.default_float = default_value;
    parameter.min_value     = min_value;
    parameter.max_value     = max_value;
    parameter.step          = step;
    descriptor.parameters.push_back(parameter);
}

inline void add_color(Node_descriptor& descriptor, const char* name, const char* label, float r, float g, float b, float a)
{
    Parameter_descriptor parameter{};
    parameter.name          = name;
    parameter.label         = label;
    parameter.kind          = Parameter_kind::color_parameter;
    parameter.default_color = {r, g, b, a};
    descriptor.parameters.push_back(parameter);
}

inline void add_enum(Node_descriptor& descriptor, const char* name, const char* label, std::vector<Enum_value> values, std::size_t default_index)
{
    Parameter_descriptor parameter{};
    parameter.name               = name;
    parameter.label              = label;
    parameter.kind               = Parameter_kind::enum_parameter;
    parameter.enum_values        = std::move(values);
    parameter.default_enum_index = default_index;
    descriptor.parameters.push_back(parameter);
}

inline void add_bool(Node_descriptor& descriptor, const char* name, const char* label, bool default_value)
{
    Parameter_descriptor parameter{};
    parameter.name         = name;
    parameter.label        = label;
    parameter.kind         = Parameter_kind::bool_parameter;
    parameter.default_bool = default_value;
    descriptor.parameters.push_back(parameter);
}

inline void add_size(Node_descriptor& descriptor, const char* name, const char* label, int min_exponent, int max_exponent, int default_exponent)
{
    Parameter_descriptor parameter{};
    parameter.name                 = name;
    parameter.label                = label;
    parameter.kind                 = Parameter_kind::size_parameter;
    parameter.min_size_exponent    = min_exponent;
    parameter.max_size_exponent    = max_exponent;
    parameter.default_size_exponent = default_exponent;
    descriptor.parameters.push_back(parameter);
}

inline void add_gradient(
    Node_descriptor&                            descriptor,
    const char*                                 name,
    const char*                                 label,
    std::vector<erhe::texgen::Gradient_stop>    stops,
    erhe::texgen::Gradient_interpolation        interpolation
)
{
    Parameter_descriptor parameter{};
    parameter.name                           = name;
    parameter.label                          = label;
    parameter.kind                           = Parameter_kind::gradient_parameter;
    parameter.default_gradient_stops         = std::move(stops);
    parameter.default_gradient_interpolation = interpolation;
    descriptor.parameters.push_back(parameter);
}

inline void add_curve(
    Node_descriptor&                           descriptor,
    const char*                                name,
    const char*                                label,
    std::vector<erhe::texgen::Curve_point>     points
)
{
    Parameter_descriptor parameter{};
    parameter.name                 = name;
    parameter.label                = label;
    parameter.kind                 = Parameter_kind::curve_parameter;
    parameter.default_curve_points = std::move(points);
    descriptor.parameters.push_back(parameter);
}


inline void add_polygon(Node_descriptor& descriptor, const char* name, const char* label, std::vector<Point_2d> points)
{
    Parameter_descriptor parameter{};
    parameter.name                   = name;
    parameter.label                  = label;
    parameter.kind                   = Parameter_kind::polygon_parameter;
    parameter.polygon_closed         = true;
    parameter.default_polygon_points = std::move(points);
    descriptor.parameters.push_back(parameter);
}

// A polygon parameter edited as an open polyline (Material Maker's "polyline").
inline void add_polyline(Node_descriptor& descriptor, const char* name, const char* label, std::vector<Point_2d> points)
{
    Parameter_descriptor parameter{};
    parameter.name                   = name;
    parameter.label                  = label;
    parameter.kind                   = Parameter_kind::polygon_parameter;
    parameter.polygon_closed         = false;
    parameter.default_polygon_points = std::move(points);
    descriptor.parameters.push_back(parameter);
}

inline void add_splines(Node_descriptor& descriptor, const char* name, const char* label, std::vector<Spline_point> points)
{
    Parameter_descriptor parameter{};
    parameter.name                   = name;
    parameter.label                  = label;
    parameter.kind                   = Parameter_kind::splines_parameter;
    parameter.default_splines_points = std::move(points);
    descriptor.parameters.push_back(parameter);
}

inline void add_lattice(Node_descriptor& descriptor, const char* name, const char* label, int size_x, int size_y, std::vector<Point_2d> points)
{
    Parameter_descriptor parameter{};
    parameter.name                   = name;
    parameter.label                  = label;
    parameter.kind                   = Parameter_kind::lattice_parameter;
    parameter.default_lattice_size_x = size_x;
    parameter.default_lattice_size_y = size_y;
    parameter.default_lattice_points = std::move(points);
    descriptor.parameters.push_back(parameter);
}

// The black@0 -> white@1 linear ramp every gradient node defaults to (the same
// default gradient colorize uses).
inline void add_default_gradient(Node_descriptor& descriptor)
{
    add_gradient(
        descriptor, "gradient", "Gradient",
        {
            Gradient_stop{.position = 0.0f, .color = {0.0f, 0.0f, 0.0f, 1.0f}},
            Gradient_stop{.position = 1.0f, .color = {1.0f, 1.0f, 1.0f, 1.0f}}
        },
        Gradient_interpolation::linear
    );
}

void register_texture_nodes_generators(Texture_node_registry& registry);
void register_texture_nodes_gradients(Texture_node_registry& registry);
void register_texture_nodes_patterns(Texture_node_registry& registry);
void register_texture_nodes_filters(Texture_node_registry& registry);
void register_texture_nodes_transforms(Texture_node_registry& registry);
void register_texture_nodes_color(Texture_node_registry& registry);
void register_texture_nodes_channels(Texture_node_registry& registry);
void register_texture_nodes_utility(Texture_node_registry& registry);
void register_texture_nodes_filters_small(Texture_node_registry& registry);
void register_texture_nodes_filters_sampling(Texture_node_registry& registry);
void register_texture_nodes_patterns_more(Texture_node_registry& registry);
void register_texture_nodes_sdf_shapes_a(Texture_node_registry& registry);
void register_texture_nodes_sdf_shapes_b(Texture_node_registry& registry);
void register_texture_nodes_sdf_operators(Texture_node_registry& registry);
void register_texture_nodes_fill(Texture_node_registry& registry);
void register_texture_nodes_bricks_more(Texture_node_registry& registry);
void register_texture_nodes_tilers(Texture_node_registry& registry);
void register_texture_nodes_variations(Texture_node_registry& registry);
void register_texture_nodes_point_lists(Texture_node_registry& registry);
void register_texture_nodes_groups_plain(Texture_node_registry& registry);
void register_texture_nodes_groups_blur(Texture_node_registry& registry);
void register_texture_nodes_groups_height(Texture_node_registry& registry);
void register_texture_nodes_groups_warp(Texture_node_registry& registry);
void register_texture_nodes_groups_noise(Texture_node_registry& registry);
void register_texture_nodes_groups_iterate(Texture_node_registry& registry);
void register_texture_nodes_shapes_3d(Texture_node_registry& registry);
void register_texture_nodes_workflow(Texture_node_registry& registry);
void register_texture_nodes_values(Texture_node_registry& registry);
void register_texture_nodes_legacy(Texture_node_registry& registry);

} // namespace editor
