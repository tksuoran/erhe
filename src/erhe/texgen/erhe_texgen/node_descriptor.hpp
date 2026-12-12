#pragma once

#include "erhe_texgen/value_type.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::texgen {

// Node_descriptor and its sub-descriptors mirror Material Maker's
// shader_model schema (.mmg node files / gen_shader.gd, MIT license).
// Descriptors are immutable data tables; Compose_node instances reference
// them and carry the per-instance parameter values and input bindings.

class Input_descriptor
{
public:
    std::string name              {};                    // referenced in templates as $name(coord)
    Value_type  type              {Value_type::rgba};    // expected value type at this input
    std::string default_expression{};                    // GLSL expression used when unconnected; may use $uv
    bool        function          {false};               // true: emit an input helper function (multiply-sampled inputs)
};

class Output_descriptor
{
public:
    Value_type  type      {Value_type::rgba};
    std::string expression{}; // GLSL expression template, e.g. "$color" or "perlin($uv, ...)"
};

enum class Parameter_kind : unsigned int {
    float_parameter    = 0, // becomes a float uniform - live editable
    color_parameter    = 1, // becomes a vec4 uniform - live editable
    enum_parameter     = 2, // substitutes its code fragment - edit recompiles
    bool_parameter     = 3, // substitutes "true"/"false" literal - edit recompiles
    size_parameter     = 4, // power-of-two exponent, substitutes the float literal pow(2, e) - edit recompiles
    gradient_parameter = 5, // emits a per-node "vec4 <name>(float x)" gradient function; $name resolves to it
    curve_parameter    = 6, // emits a per-node "float <name>(float x)" curve function; $name resolves to it
    polygon_parameter  = 7, // emits a const vec2 array; $name resolves to its name (polygon or polyline, see polygon_closed)
    splines_parameter  = 8, // emits a const vec4 array (4 per bezier); $name resolves to its name
    lattice_parameter  = 9  // emits a const vec2 array; $name resolves to its name, $name_size to an ivec2
};

// Interpolation between adjacent gradient stops. Ported from Material Maker's
// MMGradient.Interpolation (types/gradient.gd, MIT license).
enum class Gradient_interpolation : unsigned int {
    constant   = 0,
    linear     = 1,
    smoothstep = 2,
    cubic      = 3
};

// One gradient control point: a position on [0, 1] and its rgba color.
class Gradient_stop
{
public:
    float                position{0.0f};
    std::array<float, 4> color   {0.0f, 0.0f, 0.0f, 1.0f};
};

// One tone-curve control point: an (x, y) knot plus left / right tangent
// slopes (Hermite handles). Ported from Material Maker's MMCurve.Point
// (types/curve.gd, MIT license).
class Curve_point
{
public:
    float x          {0.0f};
    float y          {0.0f};
    float left_slope {0.0f};
    float right_slope{0.0f};
};

// One 2D point of a polygon, polyline or lattice (types/polygon.gd, types/lattice.gd, MIT license).
class Point_2d
{
public:
    float x{0.0f};
    float y{0.0f};
};

// One splines control point (types/splines.gd, MIT license). Four consecutive
// points form one cubic bezier.
class Spline_point
{
public:
    float x     {0.0f};
    float y     {0.0f};
    float width {0.01f};
    float offset{0.0f};
};

class Enum_value
{
public:
    std::string label{}; // UI label
    std::string code {}; // GLSL code fragment substituted for the parameter
};

class Parameter_descriptor
{
public:
    std::string    name {};
    std::string    label{};
    Parameter_kind kind {Parameter_kind::float_parameter};

    // float_parameter
    float default_float{0.0f};
    float min_value    {0.0f};
    float max_value    {1.0f};
    float step         {0.01f};

    // color_parameter
    std::array<float, 4> default_color{0.0f, 0.0f, 0.0f, 1.0f};

    // enum_parameter
    std::vector<Enum_value> enum_values       {};
    std::size_t             default_enum_index{0};

    // bool_parameter
    bool default_bool{false};

    // size_parameter (power-of-two exponent range)
    int min_size_exponent    {4};
    int max_size_exponent    {12};
    int default_size_exponent{8};

    // gradient_parameter (default control points + interpolation). Defaults to
    // a black@0 -> white@1 linear ramp when left empty (see Compose_node ctor).
    std::vector<Gradient_stop> default_gradient_stops        {};
    Gradient_interpolation     default_gradient_interpolation{Gradient_interpolation::linear};

    // curve_parameter (default control points). Defaults to the identity
    // 0,0 -> 1,1 curve when left empty (see Compose_node ctor).
    std::vector<Curve_point> default_curve_points{};

    // polygon_parameter: polygon or polyline, for the editor widget; empty points become Material Maker's triangle.
    bool                  polygon_closed        {true};
    std::vector<Point_2d> default_polygon_points{};

    // splines_parameter: flat list, four points per bezier. Empty is allowed.
    std::vector<Spline_point> default_splines_points{};

    // lattice_parameter: (size_x + 1) * (size_y + 1) points, row major. Empty
    // points become the regular grid.
    int                   default_lattice_size_x{1};
    int                   default_lattice_size_y{1};
    std::vector<Point_2d> default_lattice_points{};
};

// Shared GLSL function library; Node_descriptor::includes references it.
class Global_chunk
{
public:
    std::string name{};
    std::string code{};
};

class Node_descriptor
{
public:
    std::string                       name      {}; // factory / type name
    std::string                       label     {}; // UI label
    std::string                       category  {}; // UI palette grouping (editor-only; empty for library test descriptors)
    std::vector<Input_descriptor>     inputs    {};
    std::vector<Output_descriptor>    outputs   {};
    std::vector<Parameter_descriptor> parameters{};
    std::vector<const Global_chunk*>  includes  {}; // not owning; emitted in order before global
    std::string                       global    {}; // GLSL function library injected once (deduplicated)
    std::string                       node_global{}; // per-node GLSL definitions emitted before instance; only $name is substituted
    std::string                       code      {}; // inline statements run before the output expressions
    std::string                       instance  {}; // per-node GLSL definitions; input references call helper functions

    // True when any template of this descriptor references $seed / $(seed)
    // or uses $rnd(...) - such nodes get a per-node seed uniform.
    [[nodiscard]] auto uses_seed() const -> bool;

    // True when a template reads input input_index as $in.texture or $in.size: the input needs a sampler source.
    [[nodiscard]] auto input_needs_sampler_source(std::size_t input_index) const -> bool;

    // True when an input or parameter name holds '#': the descriptor is a template of
    // ports that repeat per index (gen_shader.gd is_generic()); expand_generic() makes a node's descriptor.
    [[nodiscard]] auto is_generic() const -> bool;
};

// The largest arity of a generic node (doc/erhe/texgen.md "Ports that grow").
inline constexpr std::size_t max_generic_arity = 16;

// The run of template items that repeats per index: items [first, first + count); count 0 when none repeats.
class Generic_range
{
public:
    std::size_t first{0};
    std::size_t count{0};

    // The slot an item of an expansion at from_arity has at to_arity; nullopt for a dropped repeat.
    [[nodiscard]] auto map_slot(std::size_t slot, std::size_t from_arity, std::size_t to_arity) const -> std::optional<std::size_t>;
};

// The repeated runs of a template's inputs and parameters (by name) and outputs (by expression).
class Generic_layout
{
public:
    Generic_range inputs;
    Generic_range parameters;
    Generic_range outputs;
};

// gen_shader.gd get_generic_range() for each list; all ranges empty for a descriptor that is not generic.
[[nodiscard]] auto get_generic_layout(const Node_descriptor& generic_template) -> Generic_layout;

// gen_shader.gd expand_generic_code(): "#count" is the arity, each "#for" ... "#end" block repeats with '#' as the index.
[[nodiscard]] auto expand_generic_code(std::string_view code, std::size_t arity) -> std::string;

// gen_shader.gd expand_generic(): the descriptor of a node at arity (1 to max_generic_arity), indices from 1.
// A template that is not generic is returned unchanged.
[[nodiscard]] auto expand_generic(const Node_descriptor& generic_template, std::size_t arity) -> Node_descriptor;

// True when text references input input_name as "$input_name.member" (spaces allowed around the dot).
[[nodiscard]] auto references_input_member(std::string_view text, std::string_view input_name, std::string_view member) -> bool;

} // namespace erhe::texgen
