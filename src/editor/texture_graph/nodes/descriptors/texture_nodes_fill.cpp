#include "texture_graph/nodes/texture_node_builder.hpp"

#include "texture_graph/nodes/texture_node_includes.hpp"

#include "erhe_texgen/node_descriptor.hpp"

namespace editor {

namespace {

// Fill to Position - ported from Material Maker fill_to_position2.mmg (MIT).
auto build_fill_to_position2() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "fill_to_position2";
    d.label    = "Fill to Position";
    d.category = "Fill";
    add_input(d, "in", Value_type::fill, "vec4(0.0)");
    add_enum(
        d, "axis", "Position",
        {
            Enum_value{"X", "$(name_uv)_c.x"},
            Enum_value{"Y", "$(name_uv)_c.y"},
            Enum_value{"Radial", "length($(name_uv)_c-vec2(0.5))"}
        },
        0
    );
    d.code =
        "vec2 $(name_uv)_c = fract($in($uv).xy+0.5*$in($uv).zw);";
    add_output(d, Value_type::grayscale, "$axis"); // Output
    return d;
}

// Fill to Size - ported from Material Maker fill_to_size2.mmg (MIT).
auto build_fill_to_size2() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "fill_to_size2";
    d.label    = "Fill to Size";
    d.category = "Fill";
    add_input(d, "in", Value_type::fill, "vec4(0.0)");
    add_enum(
        d, "formula", "Size",
        {
            Enum_value{"Area", "sqrt($(name_uv)_bb.z*$(name_uv)_bb.w)"},
            Enum_value{"Width", "$(name_uv)_bb.z"},
            Enum_value{"Height", "$(name_uv)_bb.w"},
            Enum_value{"max(W, H)", "max($(name_uv)_bb.z, $(name_uv)_bb.w)"}
        },
        0
    );
    d.code =
        "vec4 $(name_uv)_bb = $in($uv);";
    add_output(d, Value_type::grayscale, "$formula"); // Output
    return d;
}

// Fill to Color - ported from Material Maker fill_to_color2.mmg (MIT).
auto build_fill_to_color2() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "fill_to_color2";
    d.label    = "Fill to Color";
    d.category = "Fill";
    add_input(d, "in", Value_type::fill, "vec4(0.0)");
    add_input(d, "map", Value_type::rgba, "vec4(1.0)");
    add_color(d, "edgecolor", "Edge Color", 0.0f, 0.0f, 0.0f, 1.0f);
    d.code =
        "vec4 $(name_uv)_bb = $in($uv);";
    add_output(d, Value_type::rgba, "mix($edgecolor, $map(fract($(name_uv)_bb.xy+0.5*$(name_uv)_bb.zw)), step(0.0000001, dot($(name_uv)_bb.zw, vec2(1.0))))"); // Output
    return d;
}

// Fill to Random Gray - ported from Material Maker fill_to_random_grey2.mmg (MIT).
auto build_fill_to_random_grey2() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "fill_to_random_grey2";
    d.label    = "Fill to Random Gray";
    d.category = "Fill";
    add_input(d, "in", Value_type::fill, "vec4(0.0)");
    add_float(d, "edgecolor", "Edge color", 1.0f, 0.0f, 1.0f, 0.01f);
    d.code =
        "vec4 $(name_uv)_bb = $in($uv);";
    add_output(d, Value_type::grayscale, "mix($edgecolor, rand(vec2(float($seed), rand(vec2(rand($(name_uv)_bb.xy), rand($(name_uv)_bb.zw))))), step(0.0000001, dot($(name_uv)_bb.zw, vec2(1.0))))"); // Output
    return d;
}

// Fill to Random Color         - ported from Material Maker fill_to_random_color3.mmg (MIT).
auto build_fill_to_random_color3() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "fill_to_random_color3";
    d.label    = "Fill to Random Color        ";
    d.category = "Fill";
    add_input(d, "in", Value_type::fill, "vec4(0.0)");
    add_color(d, "edgecolor", "Edge Color", 1.0f, 1.0f, 1.0f, 1.0f);
    d.code =
        "vec4 $(name_uv)_bb = $in($uv);";
    add_output(d, Value_type::rgb, "mix($edgecolor.rgb, rand3_4d(vec4($(name_uv)_bb.xy, $(name_uv)_bb.z + float($seed), $(name_uv)_bb.w)), step(0.0000001, dot($(name_uv)_bb.zw, vec2(1.0))))"); // Output
    return d;
}

// Fill to UV       - ported from Material Maker fill_to_uv2.mmg (MIT).
auto build_fill_to_uv2() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "fill_to_uv2";
    d.label    = "Fill to UV      ";
    d.category = "Fill";
    d.includes = {&mm_include_fill_to_uv()};
    add_input(d, "in", Value_type::fill, "vec4(0.0)");
    add_enum(
        d, "mode", "Mode",
        {
            Enum_value{"Stretch", "stretch"},
            Enum_value{"Square", "square"}
        },
        0
    );
    d.code =
        "vec4 $(name_uv)_bb = $in($uv);";
    add_output(d, Value_type::rgb, "fill_to_uv_$mode($uv, $(name_uv)_bb, float($seed))"); // Output
    return d;
}

// Fill to Orientation - ported from Material Maker fill_to_orientation2.mmg (MIT).
auto build_fill_to_orientation2() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "fill_to_orientation2";
    d.label    = "Fill to Orientation";
    d.category = "Fill";
    add_input(d, "in", Value_type::fill, "vec4(1.0)");
    add_bool(d, "invert", "Invert", false);
    d.code =
        "vec2 $(name_uv)_size = $in($uv).zw;\n"
        "float $(name_uv)orientation = $(name_uv)_size.x < $(name_uv)_size.y ? 0.0 : 1.0;";
    add_output(d, Value_type::grayscale, "$invert ? 1.0 - $(name_uv)orientation : $(name_uv)orientation"); // Output
    return d;
}

// Fill to Gradient - ported from Material Maker fill_to_gradient2.mmg (MIT).
auto build_fill_to_gradient2() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "fill_to_gradient2";
    d.label    = "Fill to Gradient";
    d.category = "Fill";
    d.includes = {&mm_include_fill_to_uv()};
    add_input(d, "in", Value_type::fill, "vec4(0.0, 0.0, 1.0, 1.0)", true);
    add_gradient(
        d, "grad", "Gradient",
        {
            Gradient_stop{.position = 0.0f, .color = {0.0f, 0.0f, 0.0f, 1.0f}},
            Gradient_stop{.position = 1.0f, .color = {1.0f, 1.0f, 1.0f, 1.0f}}
        },
        Gradient_interpolation::linear
    );
    add_enum(
        d, "mode", "Mode",
        {
            Enum_value{"Stretch", "stretch"},
            Enum_value{"Square", "square"}
        },
        0
    );
    add_float(d, "layers", "Layers", 1.0f, 1.0f, 20.0f, 1.0f);
    add_float(d, "rotate", "Rotate", 0.0f, 0.0f, 360.0f, 0.01f);
    add_float(d, "r_rotate", "Rnd Rotate", 180.0f, 0.0f, 180.0f, 0.01f);
    add_float(d, "r_offset", "Rnd Offset", 0.0f, 0.0f, 1.0f, 0.01f);
    d.global =
        "vec2 gradient_uv(vec2 uv, float rotate, float rnd_rotate, float rnd_offset, vec2 seed) {\n"
        "\tseed = rand2(seed);\n"
        "\tuv -= vec2(0.5);\n"
        "\tfloat angle = (rotate + (seed.x * 2.0 - 1.0) * rnd_rotate) * 0.01745329251;\n"
        "\tfloat ca = cos(angle);\n"
        "\tfloat sa = sin(angle);\n"
        "\tuv = vec2(ca*uv.x+sa*uv.y, -sa*uv.x+ca*uv.y);\n"
        "\tuv.x += seed.y * rnd_offset;\n"
        "\tuv /= sqrt(2.0); // square root of 2 is the diagonal of a 1x1 square, to ensure full coverate of gradient\n"
        "\tuv += vec2(0.5);\n"
        "\treturn clamp(uv, vec2(0.0), vec2(1.0));\n"
        "}\n";
    d.instance =
        "vec4 $(name)_multiple_gradients(vec2 uv) {\n"
        "\tvec4 bb = $in(fract(uv));\n"
        "\tvec3 custom_uv = fill_to_uv_$mode(uv, bb, float($seed));\n"
        "\tfloat rnd =  float($seed)+custom_uv.z;\n"
        "\n"
        "\tvec4 value = vec4(1.0);\n"
        "\tfor( int i = 0; i < int($layers); i++) {\n"
        "\t\tvec2 grad_uv = gradient_uv(custom_uv.xy, $rotate, $r_rotate, $r_offset, vec2(custom_uv.z, $seed + float(i)));\n"
        "\t\tvec4 gradient = $grad(grad_uv.x);\n"
        "\t\t//if (grad_uv.x > 0.99999)\n"
        "\t\t//\tgradient = $grad(0.0);\n"
        "\t\tvalue = min(value, gradient);\n"
        "\t}\n"
        "\treturn value;\n"
        "}";
    add_output(d, Value_type::rgba, "$(name)_multiple_gradients($uv)"); // Output
    return d;
}

// Fill Select - ported from Material Maker fill_select.mmg (MIT).
auto build_fill_select() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "fill_select";
    d.label    = "Fill Select";
    d.category = "Fill";
    add_input(d, "in", Value_type::fill, "vec4(0.0)");
    add_float(d, "x", "X", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "y", "Y", 0.0f, -0.5f, 0.5f, 0.01f);
    d.code =
        "vec4 $(name_uv)_f = $in($uv);\n"
        "vec4 $(name_uv)_p = $in(fract(vec2($x+0.5, $y+0.5)));\n"
        "float $(name_uv)_m = step(dot(abs($(name_uv)_f-$(name_uv)_p), vec4(1.0)), 0.001);";
    add_output(d, Value_type::grayscale, "$(name_uv)_m"); // Mask
    return d;
}

// Fill to RGBA - ported from Material Maker fill_to_rgba.mmg (MIT).
auto build_fill_to_rgba() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "fill_to_rgba";
    d.label    = "Fill to RGBA";
    d.category = "Fill";
    add_input(d, "in", Value_type::fill, "vec4(0.0)");
    add_output(d, Value_type::rgba, "$in($uv)"); // Output
    return d;
}

// Fill from RGBA - ported from Material Maker rgba_to_fill.mmg (MIT).
auto build_rgba_to_fill() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "rgba_to_fill";
    d.label    = "Fill from RGBA";
    d.category = "Fill";
    add_input(d, "in", Value_type::rgba, "vec4(0.0)");
    add_output(d, Value_type::fill, "$in($uv)"); // Output
    return d;
}

} // namespace

void register_texture_nodes_fill(Texture_node_registry& registry)
{
    registry.add(build_fill_to_position2(), Palette_visibility::visible, "fill");
    registry.add(build_fill_to_size2(), Palette_visibility::visible, "fill");
    registry.add(build_fill_to_color2(), Palette_visibility::visible, "fill");
    registry.add(build_fill_to_random_grey2(), Palette_visibility::visible, "fill");
    registry.add(build_fill_to_random_color3(), Palette_visibility::visible, "fill");
    registry.add(build_fill_to_uv2(), Palette_visibility::visible, "fill");
    registry.add(build_fill_to_orientation2(), Palette_visibility::visible, "fill");
    registry.add(build_fill_to_gradient2(), Palette_visibility::visible, "fill");
    registry.add(build_fill_select(), Palette_visibility::visible, "fill");
    registry.add(build_fill_to_rgba(), Palette_visibility::visible, "fill");
    registry.add(build_rgba_to_fill(), Palette_visibility::visible, "fill");
}

} // namespace editor
