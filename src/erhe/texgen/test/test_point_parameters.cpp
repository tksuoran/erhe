#include "test_point_nodes_glsl.hpp"

#include "erhe_texgen/compose_node.hpp"
#include "erhe_texgen/composer.hpp"
#include "erhe_texgen/node_descriptor.hpp"

#include <gtest/gtest.h>

#include <cstdlib>
#include <fstream>
#include <string>

namespace erhe::texgen::test {

namespace {

[[nodiscard]] auto contains(const std::string& haystack, const std::string& needle) -> bool
{
    return haystack.find(needle) != std::string::npos;
}

[[nodiscard]] auto joined_globals(const Shader_code& shader_code) -> std::string
{
    std::string result;
    for (const std::string& global : shader_code.get_globals()) {
        result += global;
    }
    return result;
}

[[nodiscard]] auto make_parameter(const char* name, const Parameter_kind kind) -> Parameter_descriptor
{
    Parameter_descriptor parameter{};
    parameter.name = name;
    parameter.kind = kind;
    return parameter;
}

// One float output built from a point-list parameter's name; the instance text
// is what the parameter substitutes into.
[[nodiscard]] auto make_descriptor(const Parameter_descriptor& parameter, const char* instance, const char* expression) -> Node_descriptor
{
    Node_descriptor descriptor{};
    descriptor.name = "point_test";
    descriptor.parameters.push_back(parameter);
    descriptor.instance = instance;
    Output_descriptor output{};
    output.type       = Value_type::grayscale;
    output.expression = expression;
    descriptor.outputs.push_back(output);
    return descriptor;
}

constexpr const char* c_polygon_instance = "float $(name)_f(vec2 p) { vec2 v[] = $poly; return v[0].x + float(v.length()); }";
constexpr const char* c_polygon_output   = "$(name)_f($uv)";

// The four Material Maker nodes whose GLSL the arrays must satisfy.
[[nodiscard]] auto make_sdpolygon_descriptor() -> Node_descriptor
{
    Node_descriptor descriptor{};
    descriptor.name     = "sdpolygon";
    descriptor.global   = c_sdpolygon_global;
    descriptor.instance = c_sdpolygon_instance;
    descriptor.parameters.push_back(make_parameter("polygon", Parameter_kind::polygon_parameter));
    descriptor.outputs.push_back(Output_descriptor{.type = Value_type::sdf2d, .expression = "sdPolygon_$(name)($uv)"});
    return descriptor;
}

[[nodiscard]] auto make_polycurve_descriptor() -> Node_descriptor
{
    Node_descriptor descriptor{};
    descriptor.name     = "polycurve";
    descriptor.global   = c_polycurve_global;
    descriptor.instance = c_polycurve_instance;
    Parameter_descriptor curve = make_parameter("curve", Parameter_kind::polygon_parameter);
    curve.polygon_closed = false;
    descriptor.parameters.push_back(curve);
    Parameter_descriptor width = make_parameter("width", Parameter_kind::float_parameter);
    width.default_float = 0.1f;
    descriptor.parameters.push_back(width);
    Parameter_descriptor repeat = make_parameter("repeat", Parameter_kind::float_parameter);
    repeat.default_float = 1.0f;
    descriptor.parameters.push_back(repeat);
    descriptor.parameters.push_back(make_parameter("ends", Parameter_kind::bool_parameter));
    descriptor.inputs.push_back(Input_descriptor{.name = "in", .type = Value_type::rgba, .default_expression = "vec4(vec3(step(abs($uv.y-0.5), 0.4999)), 1.0)"});
    descriptor.inputs.push_back(Input_descriptor{.name = "width_map", .type = Value_type::grayscale, .default_expression = "1.0"});
    descriptor.outputs.push_back(Output_descriptor{.type = Value_type::rgba, .expression = "$in(bezier_uv_$name($uv, $ends))"});
    return descriptor;
}

[[nodiscard]] auto make_splines_descriptor() -> Node_descriptor
{
    Node_descriptor descriptor{};
    descriptor.name     = "splines";
    descriptor.global   = c_splines_global;
    descriptor.instance = c_splines_instance;
    descriptor.parameters.push_back(make_parameter("splines", Parameter_kind::splines_parameter));
    descriptor.inputs.push_back(Input_descriptor{.name = "in_edge",  .type = Value_type::rgba, .default_expression = "vec4(1.0)"});
    descriptor.inputs.push_back(Input_descriptor{.name = "in_fill",  .type = Value_type::rgba, .default_expression = "vec4(0.0)"});
    descriptor.inputs.push_back(Input_descriptor{.name = "in_guide", .type = Value_type::rgba, .default_expression = "vec4(0.0)"});
    descriptor.outputs.push_back(Output_descriptor{.type = Value_type::rgba, .expression = "mix($(name)_splines($uv), $in_guide($uv), 0.5*$in_guide($uv).a)"});
    return descriptor;
}

[[nodiscard]] auto make_distort_descriptor() -> Node_descriptor
{
    Node_descriptor descriptor{};
    descriptor.name     = "distort";
    descriptor.global   = c_distort_global;
    descriptor.instance = c_distort_instance;
    descriptor.parameters.push_back(make_parameter("lattice", Parameter_kind::lattice_parameter));
    descriptor.inputs.push_back(Input_descriptor{.name = "in", .type = Value_type::rgba, .default_expression = "vec4(0.0)"});
    descriptor.outputs.push_back(Output_descriptor{.type = Value_type::rgba, .expression = "distort_$(name)($uv)"});
    return descriptor;
}

// Diagnostic: with ERHE_TEXGEN_DUMP_DIR set, the assembled fragment is written
// there so glslangValidator can compile it.
void dump_fragment(const Composer& composer, const Shader_code& shader_code, const char* file_name)
{
    const char* directory = std::getenv("ERHE_TEXGEN_DUMP_DIR");
    if (directory == nullptr) {
        return;
    }
    std::ofstream file{std::string{directory} + "/" + file_name};
    file << composer.assemble_fragment(shader_code);
}

} // anonymous namespace

TEST(Point_parameters, polygon_emits_const_vec2_array)
{
    Parameter_descriptor parameter = make_parameter("poly", Parameter_kind::polygon_parameter);
    parameter.default_polygon_points = {Point_2d{0.25f, 0.5f}, Point_2d{1.0f, 0.0f}};
    const Node_descriptor descriptor = make_descriptor(parameter, c_polygon_instance, c_polygon_output);
    const Compose_node    node{descriptor, 4};
    const Composer        composer{};
    const Shader_code     shader_code = composer.compose(node, 0);

    EXPECT_TRUE(shader_code.get_uniforms().empty());
    EXPECT_TRUE(contains(joined_globals(shader_code), "const vec2 o4_poly_pos[2] = vec2[2](vec2(0.250000000, 0.500000000), vec2(1.000000000, 0.000000000));"));
    EXPECT_TRUE(contains(shader_code.get_defs(), "vec2 v[] = o4_poly_pos;"));
}

TEST(Point_parameters, polygon_and_polyline_emit_the_same_array)
{
    Parameter_descriptor closed = make_parameter("poly", Parameter_kind::polygon_parameter);
    Parameter_descriptor open   = closed;
    open.polygon_closed = false;
    const Node_descriptor closed_descriptor = make_descriptor(closed, c_polygon_instance, c_polygon_output);
    const Node_descriptor open_descriptor   = make_descriptor(open,   c_polygon_instance, c_polygon_output);
    const Composer        composer{};
    const Shader_code     closed_code = composer.compose(Compose_node{closed_descriptor, 1}, 0);
    const Shader_code     open_code   = composer.compose(Compose_node{open_descriptor,   1}, 0);
    EXPECT_EQ(joined_globals(closed_code), joined_globals(open_code));
    EXPECT_TRUE(closed_descriptor.parameters[0].polygon_closed);
    EXPECT_FALSE(open_descriptor.parameters[0].polygon_closed);
}

TEST(Point_parameters, default_polygon_is_the_material_maker_triangle)
{
    const Node_descriptor descriptor = make_descriptor(make_parameter("poly", Parameter_kind::polygon_parameter), c_polygon_instance, c_polygon_output);
    const Compose_node    node{descriptor, 1};
    const Composer        composer{};
    EXPECT_TRUE(contains(joined_globals(composer.compose(node, 0)), "const vec2 o1_poly_pos[3] = vec2[3](vec2(0.200000003"));
}

TEST(Point_parameters, empty_and_one_point_polygon)
{
    const Node_descriptor descriptor = make_descriptor(make_parameter("poly", Parameter_kind::polygon_parameter), c_polygon_instance, c_polygon_output);
    Compose_node          node{descriptor, 1};
    const Composer        composer{};

    node.set_polygon("poly", {});
    EXPECT_TRUE(contains(joined_globals(composer.compose(node, 0)), "const vec2 o1_poly_pos[1] = vec2[1](vec2(0.0, 0.0));"));

    node.set_polygon("poly", {Point_2d{0.5f, 0.75f}});
    EXPECT_TRUE(contains(joined_globals(composer.compose(node, 0)), "const vec2 o1_poly_pos[1] = vec2[1](vec2(0.500000000, 0.750000000));"));
}

TEST(Point_parameters, live_points_override_defaults)
{
    Parameter_descriptor parameter = make_parameter("poly", Parameter_kind::polygon_parameter);
    parameter.default_polygon_points = {Point_2d{0.1f, 0.1f}, Point_2d{0.2f, 0.2f}, Point_2d{0.3f, 0.3f}};
    const Node_descriptor descriptor = make_descriptor(parameter, c_polygon_instance, c_polygon_output);
    Compose_node          node{descriptor, 1};
    node.set_polygon("poly", {Point_2d{0.9f, 0.9f}, Point_2d{0.8f, 0.8f}, Point_2d{0.7f, 0.7f}, Point_2d{0.6f, 0.6f}});
    const Composer    composer{};
    const std::string globals = joined_globals(composer.compose(node, 0));
    EXPECT_TRUE(contains(globals, "o1_poly_pos[4]"));
    EXPECT_FALSE(contains(globals, "0.100000001"));
    EXPECT_TRUE(contains(globals, "vec2(0.899999976, 0.899999976)"));
}

TEST(Point_parameters, splines_emit_vec4_array_four_per_bezier)
{
    const Node_descriptor descriptor = make_descriptor(
        make_parameter("sp", Parameter_kind::splines_parameter),
        "float $(name)_f(vec2 p) { return float($sp.length()) + $sp[1].x; }",
        "$(name)_f($uv)"
    );
    Compose_node node{descriptor, 2};
    const Composer composer{};

    // Default: no splines -> one all-zero bezier.
    std::string globals = joined_globals(composer.compose(node, 0));
    EXPECT_TRUE(contains(globals, "const vec4 o2_sp_points[4] = vec4[4](vec4(0.000000000, 0.000000000, 0.000000000, 0.000000000), vec4(0.000000000, 0.000000000, 0.000000000, 0.000000000), vec4(0.000000000, 0.000000000, 0.000000000, 0.000000000), vec4(0.000000000, 0.000000000, 0.000000000, 0.000000000));"));

    std::vector<Spline_point> points;
    for (int i = 0; i < 9; ++i) { // 9 points: the trailing one is dropped
        points.push_back(Spline_point{static_cast<float>(i) * 0.1f, 0.5f, 0.01f, 0.0f});
    }
    node.set_splines("sp", points);
    const Shader_code shader_code = composer.compose(node, 0);
    globals = joined_globals(shader_code);
    EXPECT_TRUE(contains(globals, "const vec4 o2_sp_points[8] = vec4[8](vec4(0.000000000, 0.500000000, 0.010000000"));
    EXPECT_TRUE(contains(shader_code.get_defs(), "float(o2_sp_points.length()) + o2_sp_points[1].x"));
}

TEST(Point_parameters, lattice_emits_array_and_size)
{
    const Node_descriptor descriptor = make_descriptor(
        make_parameter("lat", Parameter_kind::lattice_parameter),
        "float $(name)_f(vec2 p) { vec2 q[] = $lat; ivec2 s = $lat_size; return q[0].x + float(s.x); }",
        "$(name)_f($uv)"
    );
    Compose_node node{descriptor, 6};
    const Composer composer{};

    // Default 1x1: regular grid, row major.
    Shader_code shader_code = composer.compose(node, 0);
    EXPECT_TRUE(contains(joined_globals(shader_code),
        "const vec2 o6_lat_pos[4] = vec2[4](vec2(0.000000000, 0.000000000), vec2(1.000000000, 0.000000000), vec2(0.000000000, 1.000000000), vec2(1.000000000, 1.000000000));"));
    EXPECT_TRUE(contains(shader_code.get_defs(), "ivec2 s = ivec2(1, 1);"));
    EXPECT_TRUE(contains(shader_code.get_defs(), "vec2 q[] = o6_lat_pos;"));

    // 2x1 with one given point: the rest is filled in; sizes below 1 clamp.
    node.set_lattice("lat", 2, 1, {Point_2d{0.25f, 0.25f}});
    shader_code = composer.compose(node, 0);
    EXPECT_TRUE(contains(joined_globals(shader_code), "o6_lat_pos[6] = vec2[6](vec2(0.250000000, 0.250000000), vec2(0.500000000, 0.000000000), vec2(1.000000000, 0.000000000), vec2(0.000000000, 1.000000000)"));
    EXPECT_TRUE(contains(shader_code.get_defs(), "ivec2 s = ivec2(2, 1);"));
    node.set_lattice("lat", 0, -3, {});
    EXPECT_TRUE(contains(composer.compose(node, 0).get_defs(), "ivec2 s = ivec2(1, 1);"));
}

TEST(Point_parameters, two_nodes_with_point_lists_in_one_composition)
{
    Parameter_descriptor first_parameter = make_parameter("poly", Parameter_kind::polygon_parameter);
    first_parameter.default_polygon_points = {Point_2d{0.1f, 0.2f}};
    Node_descriptor first_descriptor = make_descriptor(first_parameter, c_polygon_instance, c_polygon_output);
    first_descriptor.name = "first";
    Node_descriptor sum_descriptor{};
    sum_descriptor.name = "sum";
    sum_descriptor.inputs.push_back(Input_descriptor{.name = "a", .type = Value_type::grayscale, .default_expression = "0.0"});
    sum_descriptor.inputs.push_back(Input_descriptor{.name = "b", .type = Value_type::grayscale, .default_expression = "0.0"});
    sum_descriptor.outputs.push_back(Output_descriptor{.type = Value_type::grayscale, .expression = "$a($uv) + $b($uv)"});
    const Node_descriptor lattice_descriptor = make_descriptor(
        make_parameter("poly", Parameter_kind::lattice_parameter),
        "float $(name)_f(vec2 p) { vec2 q[] = $poly; return q[0].x + float($poly_size.x); }", "$(name)_f($uv)"
    );

    const Compose_node first{first_descriptor, 1};
    const Compose_node second{lattice_descriptor, 2};
    Compose_node       sum{sum_descriptor, 3};
    sum.set_input(sum.get_input_index("a"), &first, 0);
    sum.set_input(sum.get_input_index("b"), &second, 0);
    const Composer    composer{};
    const Shader_code shader_code = composer.compose(sum, 0);
    const std::string globals     = joined_globals(shader_code);
    EXPECT_TRUE(contains(globals, "o1_poly_pos[1]"));
    EXPECT_TRUE(contains(globals, "o2_poly_pos[4]"));
    EXPECT_TRUE(contains(shader_code.get_defs(), "vec2 v[] = o1_poly_pos;"));
    EXPECT_TRUE(contains(shader_code.get_defs(), "vec2 q[] = o2_poly_pos;"));
    EXPECT_TRUE(contains(shader_code.get_defs(), "ivec2(1, 1).x"));
}

TEST(Point_parameters, material_maker_nodes_compose)
{
    const Composer composer{};
    {
        const Node_descriptor descriptor = make_sdpolygon_descriptor();
        const Compose_node    node{descriptor, 1};
        const Shader_code     shader_code = composer.compose(node, 0);
        EXPECT_TRUE(contains(shader_code.get_defs(), "vec2 v[] = o1_polygon_pos;"));
        EXPECT_FALSE(contains(shader_code.get_defs(), "error:"));
        dump_fragment(composer, shader_code, "sdpolygon.frag");
    }
    {
        const Node_descriptor descriptor = make_polycurve_descriptor();
        Compose_node          node{descriptor, 2};
        node.set_polygon("curve", {Point_2d{0.1f, 0.1f}, Point_2d{0.3f, 0.5f}, Point_2d{0.5f, 0.5f}, Point_2d{0.8f, 0.2f}});
        const Shader_code shader_code = composer.compose(node, 0);
        EXPECT_TRUE(contains(shader_code.get_defs(), "vec2 v[] = o2_curve_pos;"));
        EXPECT_FALSE(contains(shader_code.get_defs(), "error:"));
        dump_fragment(composer, shader_code, "polycurve.frag");
    }
    {
        const Node_descriptor descriptor = make_splines_descriptor();
        Compose_node          node{descriptor, 3};
        node.set_splines("splines", {
            Spline_point{0.1f, 0.1f, 0.02f, 0.0f}, Spline_point{0.3f, 0.2f, 0.02f, 0.0f},
            Spline_point{0.6f, 0.8f, 0.02f, 0.0f}, Spline_point{0.9f, 0.9f, 0.02f, 0.0f}
        });
        const Shader_code shader_code = composer.compose(node, 0);
        EXPECT_TRUE(contains(shader_code.get_defs(), "i < o3_splines_points.length()"));
        EXPECT_TRUE(contains(shader_code.get_defs(), "o3_splines_points[i+1]"));
        EXPECT_FALSE(contains(shader_code.get_defs(), "error:"));
        dump_fragment(composer, shader_code, "splines.frag");
    }
    {
        const Node_descriptor descriptor = make_distort_descriptor();
        const Compose_node    node{descriptor, 4};
        const Shader_code     shader_code = composer.compose(node, 0);
        EXPECT_TRUE(contains(shader_code.get_defs(), "vec2 p[] = o4_lattice_pos;"));
        EXPECT_TRUE(contains(shader_code.get_defs(), "ivec2 lsize = ivec2(1, 1);"));
        EXPECT_FALSE(contains(shader_code.get_defs(), "error:"));
        dump_fragment(composer, shader_code, "distort.frag");
    }
}

} // namespace erhe::texgen::test
