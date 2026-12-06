#include "texture_graph/nodes/texture_node_builder.hpp"

#include "erhe_texgen/node_descriptor.hpp"

namespace editor {

namespace {

// Vec3 Math - ported from Material Maker math_v3.mmg (MIT).
auto build_math_v3() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "math_v3";
    d.label    = "Vec3 Math";
    d.category = "Filters";
    d.includes = {&mm_include_sdf3d_rotate()};
    add_input(d, "in1", Value_type::rgb, "vec3($d_in1_x, $d_in1_y, $d_in1_z)");
    add_input(d, "in2", Value_type::rgb, "vec3($d_in2_x, $d_in2_y, $d_in2_z)");
    add_enum(
        d, "op", "Operation",
        {
            Enum_value{"A+B", "$in1($uv)+$in2($uv)"},
            Enum_value{"A-B", "$in1($uv)-$in2($uv)"},
            Enum_value{"A*B", "$in1($uv)*$in2($uv)"},
            Enum_value{"A/B", "$in1($uv)/$in2($uv)"},
            Enum_value{"log(A)", "log($in1($uv))"},
            Enum_value{"log2(A)", "log2($in1($uv))"},
            Enum_value{"pow(A, B)", "pow($in1($uv),$in2($uv))"},
            Enum_value{"abs(A)", "abs($in1($uv))"},
            Enum_value{"round(A)", "round($in1($uv))"},
            Enum_value{"floor(A)", "floor($in1($uv))"},
            Enum_value{"ceil(A)", "ceil($in1($uv))"},
            Enum_value{"trunc(A)", "trunc($in1($uv))"},
            Enum_value{"fract(A)", "fract($in1($uv))"},
            Enum_value{"min(A, B)", "min($in1($uv),$in2($uv))"},
            Enum_value{"max(A, B)", "max($in1($uv),$in2($uv))"},
            Enum_value{"A<B", "step($in1($uv),$in2($uv))"},
            Enum_value{"cos(A*B)", "cos($in1($uv)*$in2($uv))"},
            Enum_value{"sin(A*B)", "sin($in1($uv)*$in2($uv))"},
            Enum_value{"tan(A*B)", "tan($in1($uv)*$in2($uv))"},
            Enum_value{"sqrt(1-A\xC2\xB2)", "sqrt(vec3(1.0)-$in1($uv)*$in1($uv))"},
            Enum_value{"length(A)", "vec3(length($in1($uv)))"},
            Enum_value{"distance(A, B)", "vec3(distance($in1($uv),$in2($uv)))"},
            Enum_value{"dot(A, B)", "vec3(dot($in1($uv),$in2($uv)))"},
            Enum_value{"cross(A, B)", "cross($in1($uv),$in2($uv))"},
            Enum_value{"normalize(A)", "normalize($in1($uv))"},
            Enum_value{"sign(A)", "sign($in1($uv))"},
            Enum_value{"mod(A, B)", "mod($in1($uv),$in2($uv))"},
            Enum_value{"snap(A, B)", "floor($in1($uv)/$in2($uv))*$in2($uv)"},
            Enum_value{"sinh(A)", "sinh($in1($uv))"},
            Enum_value{"cosh(A)", "cosh($in1($uv))"},
            Enum_value{"tanh(A)", "tanh($in1($uv))"},
            Enum_value{"log(A, B)", "log($in1($uv))/log($in2($uv))"},
            Enum_value{"rotate(A, B)", "rotate3d($in1($uv),$in2($uv))"}
        },
        0
    );
    add_float(d, "d_in1_x", "Default A", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "d_in1_y", "Default B", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "d_in1_z", "d_in1_z", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "d_in2_x", "d_in2_x", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "d_in2_y", "d_in2_y", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "d_in2_z", "d_in2_z", 0.0f, 0.0f, 1.0f, 0.01f);
    add_bool(d, "clamp", "Clamp", false);
    d.code =
        "vec3 $(name_uv)_clamp_false = $op;\n"
        "vec3 $(name_uv)_clamp_true = clamp($(name_uv)_clamp_false, vec3(0.0), vec3(1.0));\n";
    add_output(d, Value_type::rgb, "$(name_uv)_clamp_$clamp"); // Output
    return d;
}


// Smooth MinMax - ported from Material Maker smooth_minmax.mmg (MIT).
auto build_smooth_minmax() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "smooth_minmax";
    d.label    = "Smooth MinMax";
    d.category = "Filters";
    add_input(d, "in1", Value_type::grayscale, "$default_in1");
    add_input(d, "in2", Value_type::grayscale, "$default_in2");
    add_enum(
        d, "op", "Operation",
        {
            Enum_value{"Min", "smin"},
            Enum_value{"Max", "smax"}
        },
        0
    );
    add_float(d, "default_in1", "A", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "default_in2", "B", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "k", "Smoothness", 0.0f, 0.0f, 1.0f, 0.01f);
    add_bool(d, "clamp", "Clamp", false);
    d.global =
        "float smin(float d1, float d2, float k) {\n"
        "\tfloat h = clamp( 0.5 + 0.5*(d2-d1)/k, 0.0, 1.0 );\n"
        "\treturn mix( d2, d1, h ) - k*h*(1.0-h);\n"
        "}\n"
        "\n"
        "float smax(float d1, float d2, float k) {\n"
        "\tfloat h = clamp( 0.5 - 0.5*(d2-d1)/k, 0.0, 1.0 );\n"
        "\treturn mix( d2, d1, h ) + k*h*(1.0-h); \n"
        "}";
    d.code =
        "float $(name_uv)_clamp_false = $op($in1($uv), $in2($uv), $k);\n"
        "float $(name_uv)_clamp_true = clamp($(name_uv)_clamp_false, 0.0, 1.0);";
    add_output(d, Value_type::grayscale, "$(name_uv)_clamp_$clamp"); // Output
    return d;
}


// Alter HSV - ported from Material Maker alter_hsv.mmg (MIT).
auto build_alter_hsv() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "alter_hsv";
    d.label    = "Alter HSV";
    d.category = "Filters";
    d.includes = {&mm_include_adjust_hsv()};
    add_input(d, "in", Value_type::rgba, "vec4($uv.x, $uv.y, 0.0, 1.0)");
    add_input(d, "hmap", Value_type::grayscale, "0.5");
    add_input(d, "vmap", Value_type::grayscale, "0.5");
    add_input(d, "smap", Value_type::grayscale, "0.5");
    add_float(d, "all", "All", 0.2f, 0.0f, 1.0f, 0.01f);
    add_float(d, "hue", "Hue", 0.1f, 0.0f, 1.0f, 0.01f);
    add_float(d, "value", "Value", 0.1f, 0.0f, 1.0f, 0.01f);
    add_float(d, "saturation", "Saturation", 0.1f, 0.0f, 1.0f, 0.01f);
    d.code =
        "vec4 $(name_uv)_rbga = $in($(uv));\n"
        "vec3 $(name_uv)_hsv = rgb_to_hsv($(name_uv)_rbga.rgb);\n"
        "$(name_uv)_hsv.x = fract($(name_uv)_hsv.x+$(hue)*$all*($hmap($uv)-0.5));\n"
        "$(name_uv)_hsv.y = clamp($(name_uv)_hsv.y+$(saturation)*$all*($smap($uv)-0.5), 0.0, 1.0);\n"
        "$(name_uv)_hsv.z = clamp($(name_uv)_hsv.z+$(value)*$all*($vmap($uv)-0.5), 0.0, 1.0);\n"
        "\t";
    add_output(d, Value_type::rgba, "vec4(hsv_to_rgb($(name_uv)_hsv), $(name_uv)_rbga.a)"); // Output
    return d;
}


// Set Alpha - ported from Material Maker set_alpha.mmg (MIT).
auto build_set_alpha() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "set_alpha";
    d.label    = "Set Alpha";
    d.category = "Filters";
    add_input(d, "in", Value_type::rgba, "vec4(0.0)");
    add_input(d, "a", Value_type::grayscale, "$in($uv).a");
    add_output(d, Value_type::rgba, "vec4($in($uv).rgb, $a($uv))"); // Output
    return d;
}


// Color Conversion - ported from Material Maker color_conversion.mmg (MIT).
auto build_color_conversion() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "color_conversion";
    d.label    = "Color Conversion";
    d.category = "Filters";
    add_input(d, "in", Value_type::rgba, "vec4(vec3(0.0), 1.0)");
    add_enum(
        d, "mode", "Mode",
        {
            Enum_value{"Linear to sRGB", "fromLinear"},
            Enum_value{"sRGB to Linear", "toLinear"}
        },
        0
    );
    d.global =
        "// Converts a color from linear light gamma to sRGB gamma\n"
        "vec4 fromLinear(vec4 linearRGB)\n"
        "{\n"
        "\tbvec3 cutoff = lessThan(linearRGB.rgb, vec3(0.0031308));\n"
        "\tvec3 higher = vec3(1.055)*pow(linearRGB.rgb, vec3(1.0/2.4)) - vec3(0.055);\n"
        "\tvec3 lower = linearRGB.rgb * vec3(12.92);\n"
        "\n"
        "\treturn vec4(mix(higher, lower, cutoff), linearRGB.a);\n"
        "}\n"
        "\n"
        "// Converts a color from sRGB gamma to linear light gamma\n"
        "vec4 toLinear(vec4 sRGB)\n"
        "{\n"
        "\tbvec3 cutoff = lessThan(sRGB.rgb, vec3(0.04045));\n"
        "\tvec3 higher = pow((sRGB.rgb + vec3(0.055))/vec3(1.055), vec3(2.4));\n"
        "\tvec3 lower = sRGB.rgb/vec3(12.92);\n"
        "\n"
        "\treturn vec4(mix(higher, lower, cutoff), sRGB.a);\n"
        "}";
    add_output(d, Value_type::rgba, "$mode($in($uv))"); // Output
    return d;
}


// Convert Normal Map - ported from Material Maker normal_map_convert.mmg (MIT).
auto build_normal_map_convert() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "normal_map_convert";
    d.label    = "Convert Normal Map";
    d.category = "Filters";
    add_input(d, "in", Value_type::rgb, "vec3(0.5, 0.5, 1.0)");
    add_enum(
        d, "op", "Conversion",
        {
            Enum_value{"From/To OpenGL", "*vec3(-1.0, 1.0, -1.0)+vec3(1.0, 0.0, 1.0)"},
            Enum_value{"From/To DirectX", "*vec3(-1.0, -1.0, -1.0)+vec3(1.0, 1.0, 1.0)"}
        },
        0
    );
    add_output(d, Value_type::rgb, "$in($(uv))$op"); // Output
    return d;
}


// Pixelize - ported from Material Maker pixelize.mmg (MIT).
auto build_pixelize() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "pixelize";
    d.label    = "Pixelize";
    d.category = "Filters";
    add_input(d, "i", Value_type::rgb, "vec3(1.0)");
    add_float(d, "x", "Columns", 16.0f, 1.0f, 256.0f, 1.0f);
    add_float(d, "y", "Rows", 16.0f, 1.0f, 256.0f, 1.0f);
    add_float(d, "c", "Levels", 8.0f, 2.0f, 32.0f, 1.0f);
    add_float(d, "d", "Dither", 0.5f, 0.0f, 1.0f, 0.01f);
    add_enum(
        d, "t", "Dither type",
        {
            Enum_value{"Random", "fract(vec3(dot(vec2(171.0, 231.0), $(name_uv)_uv))/vec3(103.0, 71.0, 97.0))"},
            Enum_value{"Bayer 2x2", "vec3(bayer_matrix($(name_uv)_uv, 1))"},
            Enum_value{"Bayer 4x4", "vec3(bayer_matrix($(name_uv)_uv, 2))"},
            Enum_value{"Bayer 8x8", "vec3(bayer_matrix($(name_uv)_uv, 3))"},
            Enum_value{"Bayer 16x16", "vec3(bayer_matrix($(name_uv)_uv, 4))"}
        },
        0
    );
    d.global =
        "float bayer_matrix(vec2 uv, int rounds) {\n"
        "\tivec2 iuv = ivec2(uv);\n"
        "\tint b[4] = int[4]( 0, 2, 3, 1 );\n"
        "\tfloat divisor = 1.0;\n"
        "\tint rv = 0;\n"
        "\tfor (int i = 0; i < rounds; ++i) {\n"
        "\t\trv *= 4;\n"
        "\t\tdivisor *= 4.0;\n"
        "\t\trv += b[(iuv.x%2)+2*(iuv.y%2)];\n"
        "\t\tiuv >>= 1;\n"
        "\t}\n"
        "\treturn float(rv)/divisor;\n"
        "}";
    d.code =
        "vec2 $(name_uv)_uv = floor(($uv*vec2($x, $y)))+vec2(0.5);\n"
        "vec3 $(name_uv)_dither = $t;\n";
    add_output(d, Value_type::rgb, "floor($i($(name_uv)_uv/vec2($x, $y))*$c+$d*($(name_uv)_dither))/$c"); // Output
    return d;
}


// Color Pick - ported from Material Maker color_pick.mmg (MIT).
auto build_color_pick() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "color_pick";
    d.label    = "Color Pick";
    d.category = "Filters";
    add_input(d, "in", Value_type::rgb, "vec3(1.0)");
    add_color(d, "color#", "Color #", 1.0f, 1.0f, 1.0f, 1.0f);
    add_float(d, "threshold", "Threshold", 0.01f, 0.0f, 1.0f, 0.01f);
    add_float(d, "falloff", "Falloff", 0.0f, 0.0f, 1.0f, 0.01f);
    add_output(d, Value_type::grayscale, "1.0 - clamp((dot(abs($in($uv) - $color#.rgb), vec3(1.0/3.0)) - $threshold) / max($falloff, 0.00001), 0.0, 1.0)"); // Output #
    return d;
}


// Normal Blend - ported from Material Maker normal_blend2.mmg (MIT).
auto build_normal_blend2() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "normal_blend2";
    d.label    = "Normal Blend";
    d.category = "Filters";
    add_input(d, "b", Value_type::rgb, "vec3(0.5, 0.5, 0.0)");
    add_input(d, "l#", Value_type::rgb, "vec3(0.5, 0.5, 0.0)");
    add_input(d, "a#", Value_type::grayscale, "1.0");
    add_float(d, "amount#", "amount#", 0.5f, 0.0f, 1.0f, 0.01f);
    d.global =
        "vec3 normal_blend(vec2 uv, vec3 n1, vec3 n2, float opacity) {\n"
        "\tn1.z = 1.0 - n1.z; // inverting z channel before calculations\n"
        "\tn2.z = 1.0 - n2.z; // inverting z channel before calculations\n"
        "\tvec3 t = n1*vec3( 2,  2, 2) + vec3(-1, -1,  0);\n"
        "\tvec3 u = n2*vec3(-2, -2, 2) + vec3( 1,  1, -1);\n"
        "\tvec3 r = mix(n2 * 2.0 - 1.0, t * dot(t, u) / t.z - u, opacity);\n"
        "\tr.z = r.z * -1.0; // inverting z channel after calculations\n"
        "\treturn r * 0.5 + 0.5;\n"
        "}";
    d.code =
        "vec3 $(name_uv)_b = $b($uv);\n"
        "vec3 $(name_uv)_l;\n"
        "float $(name_uv)_a;\n"
        "#for\n"
        "$(name_uv)_l = $l#($uv);\n"
        "$(name_uv)_a = $amount# * $a#($uv);\n"
        "$(name_uv)_b = normal_blend($uv, $(name_uv)_l, $(name_uv)_b, $(name_uv)_a);\n"
        "#end";
    add_output(d, Value_type::rgb, "$(name_uv)_b");
    return d;
}


// Randomize - ported from Material Maker randomize.mmg (MIT).
auto build_randomize() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "randomize";
    d.label    = "Randomize";
    d.category = "Utility";
    add_input(d, "in", Value_type::rgb, "vec3(0.0)");
    d.code =
        "vec3 $(name_uv)_rand = $in($uv);";
    add_output(d, Value_type::rgb, "rand3( vec2( float($seed) + $(name_uv)_rand.x, rand( $(name_uv)_rand.yz ) ) )"); // Output
    return d;
}


// pack 1x32 to 2x16 - ported from Material Maker pack_1x32_to_2x16.mmg (MIT).
auto build_pack_1x32_to_2x16() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "pack_1x32_to_2x16";
    d.label    = "pack 1x32 to 2x16";
    d.category = "Utility";
    d.includes = {&mm_include_pack_1x32_to_2x16()};
    add_input(d, "source", Value_type::grayscale, "1.0", true);
    add_output(d, Value_type::rgb, "vec3(pack_1x32_to_2x16($source($uv)), 0.0)"); // source_big
    return d;
}


// pack 2x16 to 1x32 - ported from Material Maker pack_2x16_to_1x32.mmg (MIT).
auto build_pack_2x16_to_1x32() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "pack_2x16_to_1x32";
    d.label    = "pack 2x16 to 1x32";
    d.category = "Utility";
    d.includes = {&mm_include_pack_1x32_to_2x16()};
    add_input(d, "source", Value_type::rgb, "vec3(1.0)", true);
    add_output(d, Value_type::grayscale, "pack_2x16_to_1x32($source($uv).xy)"); // source_big
    return d;
}


// pack 2x32 to 4x16 - ported from Material Maker pack_2x32_to_4x16.mmg (MIT).
auto build_pack_2x32_to_4x16() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "pack_2x32_to_4x16";
    d.label    = "pack 2x32 to 4x16";
    d.category = "Utility";
    d.includes = {&mm_include_pack_1x32_to_2x16()};
    add_input(d, "source", Value_type::rgb, "vec3(1.0)", true);
    add_output(d, Value_type::rgba, "pack_2x32_to_4x16($source($uv).xy)"); // source_big
    return d;
}


// pack 4x16 to 2x32 - ported from Material Maker pack_4x16_to_2x32.mmg (MIT).
auto build_pack_4x16_to_2x32() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "pack_4x16_to_2x32";
    d.label    = "pack 4x16 to 2x32";
    d.category = "Utility";
    d.includes = {&mm_include_pack_1x32_to_2x16()};
    add_input(d, "source", Value_type::rgba, "vec4(1.0)", true);
    add_output(d, Value_type::rgb, "vec3(pack_4x16_to_2x32($source($uv)), 0.0)"); // source_big
    return d;
}

} // anonymous namespace

void register_texture_nodes_filters_small(Texture_node_registry& registry)
{
    registry.add(build_math_v3(), Palette_visibility::visible, "filters_small");
    registry.add(build_smooth_minmax(), Palette_visibility::visible, "filters_small");
    registry.add(build_alter_hsv(), Palette_visibility::visible, "filters_small");
    registry.add(build_set_alpha(), Palette_visibility::visible, "filters_small");
    registry.add(build_color_conversion(), Palette_visibility::visible, "filters_small");
    registry.add(build_normal_map_convert(), Palette_visibility::visible, "filters_small");
    registry.add(build_pixelize(), Palette_visibility::visible, "filters_small");
    registry.add(build_color_pick(), Palette_visibility::visible, "filters_small");
    registry.add(build_normal_blend2(), Palette_visibility::visible, "filters_small");
    registry.add(build_randomize(), Palette_visibility::visible, "filters_small");
    registry.add(build_pack_1x32_to_2x16(), Palette_visibility::visible, "filters_small");
    registry.add(build_pack_2x16_to_1x32(), Palette_visibility::visible, "filters_small");
    registry.add(build_pack_2x32_to_4x16(), Palette_visibility::visible, "filters_small");
    registry.add(build_pack_4x16_to_2x32(), Palette_visibility::visible, "filters_small");
}

} // namespace editor
