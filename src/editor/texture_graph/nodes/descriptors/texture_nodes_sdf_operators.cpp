#include "texture_graph/nodes/texture_node_builder.hpp"

#include "texture_graph/nodes/texture_node_includes.hpp"

#include "erhe_texgen/node_descriptor.hpp"

namespace editor {

namespace {

// sdBoolean - ported from Material Maker sdboolean_v.mmg (MIT).
auto build_sdboolean_v() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdboolean_v";
    d.label    = "sdBoolean";
    d.category = "SDF";
    add_input(d, "b", Value_type::sdf2d, "0.0");
    add_input(d, "s#", Value_type::sdf2d, "0.0");
    add_enum(
        d, "op#", "Operation",
        {
            Enum_value{"Union", "min("},
            Enum_value{"Subtraction", "max(-"},
            Enum_value{"Intersection", "max("}
        },
        0
    );
    d.code =
        "float $(name_uv)_b = $b($uv);\n"
        "\n"
        "#for\n"
        "$(name_uv)_b = $op# $s#($uv), $(name_uv)_b);\n"
        "#end";
    add_output(d, Value_type::sdf2d, "$(name_uv)_b"); // Output
    return d;
}

// sdSmoothBoolean - ported from Material Maker sdsmoothboolean_v.mmg (MIT).
auto build_sdsmoothboolean_v() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdsmoothboolean_v";
    d.label    = "sdSmoothBoolean";
    d.category = "SDF";
    add_input(d, "b", Value_type::sdf2d, "0.0");
    add_input(d, "s#", Value_type::sdf2d, "0.0");
    add_enum(
        d, "op#", "Operation#",
        {
            Enum_value{"Union", "Union"},
            Enum_value{"Subtraction", "Subtraction"},
            Enum_value{"Intersection", "Intersection"}
        },
        0
    );
    add_float(d, "k#", "Smoothness#", 0.15f, 0.0f, 1.0f, 0.01f);
    d.global =
        "float sdSmoothUnion( float d1, float d2, float k ) {\n"
        "\tfloat h = clamp( 0.5 + 0.5*(d2-d1)/k, 0.0, 1.0 );\n"
        "\treturn mix( d2, d1, h ) - k*h*(1.0-h); }\n"
        "\n"
        "float sdSmoothSubtraction( float d1, float d2, float k ) {\n"
        "\tfloat h = clamp( 0.5 - 0.5*(d2+d1)/k, 0.0, 1.0 );\n"
        "\treturn mix( d2, -d1, h ) + k*h*(1.0-h); }\n"
        "\n"
        "float sdSmoothIntersection( float d1, float d2, float k ) {\n"
        "\tfloat h = clamp( 0.5 - 0.5*(d2-d1)/k, 0.0, 1.0 );\n"
        "\treturn mix( d2, d1, h ) + k*h*(1.0-h); }\n";
    d.code =
        "float $(name_uv)_b = $b($uv);\n"
        "\n"
        "#for\n"
        "$(name_uv)_b = sdSmooth$op#($s#($uv), $(name_uv)_b, $k#);\n"
        "#end";
    add_output(d, Value_type::sdf2d, "$(name_uv)_b"); // Output
    return d;
}

// sdRoundedShape - ported from Material Maker sdroundedshape.mmg (MIT).
auto build_sdroundedshape() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdroundedshape";
    d.label    = "sdRoundedShape";
    d.category = "SDF";
    add_input(d, "in", Value_type::sdf2d, "0.0");
    add_float(d, "r", "Radius", 0.2f, 0.0f, 1.0f, 0.01f);
    add_output(d, Value_type::sdf2d, "$in($uv)-$r"); // Output
    return d;
}

// sdAnnularShape - ported from Material Maker sdannularshape.mmg (MIT).
auto build_sdannularshape() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdannularshape";
    d.label    = "sdAnnularShape";
    d.category = "SDF";
    add_input(d, "in", Value_type::sdf2d, "0.0");
    add_float(d, "r", "Width", 0.1f, 0.0f, 1.0f, 0.01f);
    add_float(d, "ripples", "Ripples", 1.0f, 0.0f, 16.0f, 1.0f);
    d.global =
        "float sdRipples(float d, float w, int r) {\n"
        "\tfor (int i = 0; i < r; ++i) {\n"
        "\t\td = abs(d)-w;\n"
        "\t}\n"
        "\treturn d;\n"
        "}\n";
    add_output(d, Value_type::sdf2d, "sdRipples($in($uv), $r, int($ripples))"); // Output
    return d;
}

// sdMorph - ported from Material Maker sdmorph.mmg (MIT).
auto build_sdmorph() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdmorph";
    d.label    = "sdMorph";
    d.category = "SDF";
    add_input(d, "in1", Value_type::sdf2d, "0.0");
    add_input(d, "in2", Value_type::sdf2d, "0.0");
    add_float(d, "amount", "Amount", 0.5f, 0.0f, 1.0f, 0.01f);
    add_output(d, Value_type::sdf2d, "mix($in1($uv), $in2($uv), $amount)"); // Output
    return d;
}

// Translate - ported from Material Maker sdtranslate.mmg (MIT).
auto build_sdtranslate() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdtranslate";
    d.label    = "Translate";
    d.category = "SDF";
    add_input(d, "in#", Value_type::sdf2d, "0.0");
    add_float(d, "x", "X", 0.0f, -1.0f, 1.0f, 0.01f);
    add_float(d, "y", "Y", 0.0f, -1.0f, 1.0f, 0.01f);
    add_output(d, Value_type::sdf2d, "$in#($uv-vec2($x, $y))"); // Output#
    return d;
}

// Rotate - ported from Material Maker sdrotate.mmg (MIT).
auto build_sdrotate() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdrotate";
    d.label    = "Rotate";
    d.category = "SDF";
    add_input(d, "in#", Value_type::sdf2d, "0.0");
    add_float(d, "a", "Angle", 0.0f, -180.0f, 180.0f, 1.0f);
    d.global =
        "vec2 sdf2d_rotate(vec2 uv, float a) {\n"
        "\tvec2 rv;\n"
        "\tfloat c = cos(a);\n"
        "\tfloat s = sin(a);\n"
        "\tuv -= vec2(0.5);\n"
        "\trv.x = uv.x*c+uv.y*s;\n"
        "\trv.y = -uv.x*s+uv.y*c;\n"
        "\treturn rv+vec2(0.5);\n"
        "}\n";
    add_output(d, Value_type::sdf2d, "$in#(sdf2d_rotate($uv, $a*0.01745329251))"); // Output#
    return d;
}

// Scale - ported from Material Maker sdscale.mmg (MIT).
auto build_sdscale() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdscale";
    d.label    = "Scale";
    d.category = "SDF";
    add_input(d, "in#", Value_type::sdf2d, "0.0");
    add_float(d, "s", "Scale", 1.0f, 0.0f, 5.0f, 0.01f);
    add_output(d, Value_type::sdf2d, "$in#(($uv-vec2(0.5))/$s+vec2(0.5))*$s"); // Output#
    return d;
}

// Scale XY - ported from Material Maker sdscalexy.mmg (MIT).
auto build_sdscalexy() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdscalexy";
    d.label    = "Scale XY";
    d.category = "SDF";
    add_input(d, "in#", Value_type::sdf2d, "0.0");
    add_float(d, "s", "Scale", 1.0f, 0.0f, 5.0f, 0.001f);
    add_float(d, "sx", "Scale X", 1.0f, 0.0f, 5.0f, 0.001f);
    add_float(d, "sy", "Scale Y", 1.0f, 0.0f, 5.0f, 0.001f);
    add_output(d, Value_type::sdf2d, "$in#(vec2(($uv.x-0.5)/($sx*$s),($uv.y-0.5)/($sy*$s))+vec2(0.5))*min(abs($sx*$s),abs($sy*$s))"); // Output#
    return d;
}

// sdShow - ported from Material Maker sdshow.mmg (MIT).
auto build_sdshow() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdshow";
    d.label    = "sdShow";
    d.category = "SDF";
    add_input(d, "in", Value_type::sdf2d, "0.0");
    add_float(d, "bevel", "Bevel", 0.1f, 0.0f, 1.0f, 0.01f);
    add_float(d, "base", "Base", 0.0f, 0.0f, 1.0f, 0.01f);
    add_output(d, Value_type::grayscale, "clamp($base-$in($uv)/max($bevel, 0.00001), 0.0, 1.0)"); // Output
    return d;
}

// sdShow 2 - ported from Material Maker sdshow2.mmg (MIT).
auto build_sdshow2() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdshow2";
    d.label    = "sdShow 2";
    d.category = "SDF";
    add_input(d, "in", Value_type::sdf2d, "0.0", true);
    add_float(d, "bevel", "Bevel", 0.1f, 0.0f, 1.0f, 0.01f);
    add_float(d, "base", "Base", 0.0f, 0.0f, 1.0f, 0.01f);
    d.instance =
        "float $(name)_d(vec2 uv) {\n"
        "\tfloat e = 0.0001;\n"
        "\tfloat d = $in(uv);\n"
        "\tfloat k = length(vec2($in(uv+vec2(e, 0.0))-d, $in(uv+vec2(0.0, e))-d))/e;\n"
        "\treturn d/max(k, 1.0e-10);\n"
        "}\n";
    add_output(d, Value_type::grayscale, "clamp($base-$(name)_d($uv)/max($bevel, 0.00001), 0.0, 1.0)"); // Output
    return d;
}

} // namespace

void register_texture_nodes_sdf_operators(Texture_node_registry& registry)
{
    registry.add(build_sdboolean_v(), Palette_visibility::visible, "sdf_operators");
    registry.add(build_sdsmoothboolean_v(), Palette_visibility::visible, "sdf_operators");
    registry.add(build_sdroundedshape(), Palette_visibility::visible, "sdf_operators");
    registry.add(build_sdannularshape(), Palette_visibility::visible, "sdf_operators");
    registry.add(build_sdmorph(), Palette_visibility::visible, "sdf_operators");
    registry.add(build_sdtranslate(), Palette_visibility::visible, "sdf_operators");
    registry.add(build_sdrotate(), Palette_visibility::visible, "sdf_operators");
    registry.add(build_sdscale(), Palette_visibility::visible, "sdf_operators");
    registry.add(build_sdscalexy(), Palette_visibility::visible, "sdf_operators");
    registry.add(build_sdshow(), Palette_visibility::visible, "sdf_operators");
    registry.add(build_sdshow2(), Palette_visibility::visible, "sdf_operators");
}

} // namespace editor
