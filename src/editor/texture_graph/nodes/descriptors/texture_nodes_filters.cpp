#include "texture_graph/nodes/texture_node_builder.hpp"

#include "erhe_texgen/node_descriptor.hpp"

#include <string>

namespace editor {


namespace {


// ---------------------------------------------------------------------------
// Filters (with inputs)
// ---------------------------------------------------------------------------

// Blend - ported from Material Maker blend2.mmg (MIT).
auto build_blend() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "blend";
    d.label    = "Blend";
    d.category = "Filters";
    d.includes = {&mm_include_blend(), &mm_include_adjust_hsv()};
    add_input(d, "b", Value_type::rgba, "vec4($uv.x, 1.0, 1.0, 1.0)");
    add_input(d, "l1", Value_type::rgba, "vec4(1.0, $uv.y, 1.0, 1.0)");
    add_input(d, "a1", Value_type::grayscale, "1.0");
    add_enum(
        d, "blend_type1", "Blend mode",
        {
            Enum_value{"Normal", "normal"},
            Enum_value{"Dissolve", "dissolve"},
            Enum_value{"Multiply", "multiply"},
            Enum_value{"Screen", "screen"},
            Enum_value{"Overlay", "overlay"},
            Enum_value{"Hard Light", "hard_light"},
            Enum_value{"Soft Light", "soft_light"},
            Enum_value{"Burn", "burn"},
            Enum_value{"Dodge", "dodge"},
            Enum_value{"Lighten", "lighten"},
            Enum_value{"Darken", "darken"},
            Enum_value{"Difference", "difference"},
            Enum_value{"Additive", "additive"},
            Enum_value{"AddSub", "addsub"},
            Enum_value{"Linear Light", "linear_light"},
            Enum_value{"Vivid Light", "vivid_light"},
            Enum_value{"Pin Light", "pin_light"},
            Enum_value{"Hard Mix", "hard_mix"},
            Enum_value{"Exclusion", "exclusion"},
            Enum_value{"Hue", "hue"},
            Enum_value{"Saturation", "saturation"},
            Enum_value{"Color", "color"},
            Enum_value{"Value", "value"}
        },
        0
    );
    add_float(d, "amount1", "Opacity", 0.5f, 0.0f, 1.0f, 0.01f);
    d.global =
        "float blend_linear_light_f(float c1, float c2) {\n"
        "\treturn (c1 + 2.0 * c2) - 1.0;\n"
        "}\n"
        "\n"
        "vec3 blend_linear_light(vec2 uv, vec3 c1, vec3 c2, float opacity) {\n"
        "return opacity*vec3(blend_linear_light_f(c1.x, c2.x), blend_linear_light_f(c1.y, c2.y), blend_linear_light_f(c1.z, c2.z)) + (1.0-opacity)*c2;\n"
        "}\n"
        "\n"
        "float blend_vivid_light_f(float c1, float c2) {\n"
        "\treturn (c1 < 0.5) ? 1.0 - (1.0 - c2) / (2.0 * c1) : c2 / (2.0 * (1.0 - c1));\n"
        "}\n"
        "\n"
        "vec3 blend_vivid_light(vec2 uv, vec3 c1, vec3 c2, float opacity) {\n"
        "\treturn opacity*vec3(blend_vivid_light_f(c1.x, c2.x), blend_vivid_light_f(c1.y, c2.y), blend_vivid_light_f(c1.z, c2.z)) + (1.0-opacity)*c2;\n"
        "}\n"
        "\n"
        "float blend_pin_light_f( float c1, float c2) {\n"
        "\treturn (2.0 * c1 - 1.0 > c2) ? 2.0 * c1 - 1.0 : ((c1 < 0.5 * c2) ? 2.0 * c1 : c2);\n"
        "}\n"
        "\n"
        "vec3 blend_pin_light(vec2 uv, vec3 c1, vec3 c2, float opacity) {\n"
        "\treturn opacity*vec3(blend_pin_light_f(c1.x, c2.x), blend_pin_light_f(c1.y, c2.y), blend_pin_light_f(c1.z, c2.z)) + (1.0-opacity)*c2;\n"
        "}\n"
        "\n"
        "float blend_hard_mix_f(float c1, float c2) {\n"
        "\treturn floor(c1 + c2);\n"
        "}\n"
        "\n"
        "vec3 blend_hard_mix(vec2 uv, vec3 c1, vec3 c2, float opacity) {\n"
        "\t\treturn opacity*vec3(blend_hard_mix_f(c1.x, c2.x), blend_hard_mix_f(c1.y, c2.y), blend_hard_mix_f(c1.z, c2.z)) + (1.0-opacity)*c2;\n"
        "}\n"
        "\n"
        "float blend_exclusion_f(float c1, float c2) {\n"
        "\treturn c1 + c2 - 2.0 * c1 * c2;\n"
        "}\n"
        "\n"
        "vec3 blend_exclusion(vec2 uv, vec3 c1, vec3 c2, float opacity) {\n"
        "\treturn opacity*vec3(blend_exclusion_f(c1.x, c2.x), blend_exclusion_f(c1.y, c2.y), blend_exclusion_f(c1.z, c2.z)) + (1.0-opacity)*c2;\n"
        "}\n"
        "\n"
        "vec3 blend_hue(vec2 uv, vec3 c1, vec3 c2, float opacity) {\n"
        "\tvec3 outcol = c2;\n"
        "\n"
        "\tvec3 hsv, hsv2, tmp;\n"
        "\thsv2 = rgb_to_hsv(c1);\n"
        "\n"
        "\tif (hsv2.y != 0.0) {\n"
        "\t\thsv = rgb_to_hsv(outcol);\n"
        "\t\thsv.x = hsv2.x;\n"
        "\t\ttmp = hsv_to_rgb(hsv);\n"
        "\t\toutcol = mix(outcol, tmp, opacity);\n"
        "\t}\n"
        "\treturn outcol;\n"
        "}\n"
        "\n"
        "vec3 blend_saturation(vec2 uv, vec3 c1, vec3 c2, float opacity) {\n"
        "\tfloat facm = 1.0 - opacity;\n"
        "\n"
        "\tvec3 outcol = c2;\n"
        "\tvec3 hsv, hsv2;\n"
        "\n"
        "\thsv = rgb_to_hsv(outcol);\n"
        "\n"
        "\tif (hsv.y != 0.0) {\n"
        "\t\thsv2 = rgb_to_hsv(c1);\n"
        "\n"
        "\t\thsv.y = facm * hsv.y + opacity * hsv2.y;\n"
        "\t\toutcol = hsv_to_rgb(hsv);\n"
        "\t}\n"
        "\treturn outcol;\n"
        "}\n"
        "\n"
        "vec3 blend_color(vec2 uv, vec3 c1, vec3 c2, float opacity) {\n"
        "\tfloat facm = 1.0 - opacity;\n"
        "\n"
        "\tvec3 outcol = c2;\n"
        "\n"
        "\tvec3 hsv, hsv2, tmp;\n"
        "\thsv2 = rgb_to_hsv(c1);\n"
        "\n"
        "\tif (hsv2.y != 0.0) {\n"
        "\t\thsv = rgb_to_hsv(outcol);\n"
        "\t\thsv.x = hsv2.x;\n"
        "\t\thsv.y = hsv2.y;\n"
        "\t\ttmp = hsv_to_rgb(hsv);\n"
        "\n"
        "\t\toutcol = mix(outcol, tmp, opacity);\n"
        "\t}\n"
        "\treturn outcol;\n"
        "}\n"
        "\n"
        "vec3 blend_value(vec2 uv, vec3 c1, vec3 c2, float opacity) {\n"
        "\tfloat facm = 1.0 - opacity;\n"
        "\n"
        "\tvec3 hsv, hsv2;\n"
        "\thsv = rgb_to_hsv(c2);\n"
        "\thsv2 = rgb_to_hsv(c1);\n"
        "\n"
        "\thsv.z = facm * hsv.z + opacity * hsv2.z;\n"
        "\treturn hsv_to_rgb(hsv);\n"
        "}";
    d.code =
        "vec4 $(name_uv)_b = $b($uv);\n"
        "vec4 $(name_uv)_l;\n"
        "float $(name_uv)_a;\n"
        "\n"
        "$(name_uv)_l = $l1($uv);\n"
        "$(name_uv)_a = $amount1*$a1($uv);\n"
        "$(name_uv)_b = vec4(blend_$blend_type1($uv, $(name_uv)_l.rgb, $(name_uv)_b.rgb, $(name_uv)_a*$(name_uv)_l.a), min(1.0, $(name_uv)_b.a+$(name_uv)_a*$(name_uv)_l.a));\n"
        "\n";
    add_output(d, Value_type::rgba, "$(name_uv)_b"); // Output
    return d;
}


// Colorize - Material Maker colorize.mmg remaps a grayscale input through a
// gradient widget (types/gradient.gd, MIT). The gradient parameter emits a
// per-node "vec4 <fn>(float x)" and the output applies it to the grayscale
// input, exactly like Material Maker's "$gradient($input($uv))". The default
// gradient is a black@0 -> white@1 linear ramp, matching colorize.mmg.
auto build_colorize() -> Node_descriptor
{
    Node_descriptor d{};
    d.name  = "colorize";
    d.label = "Colorize";
    d.category = "Filters";
    add_input(d, "input", Value_type::grayscale, "$uv.x");
    add_gradient(
        d, "gradient", "Gradient",
        {
            Gradient_stop{.position = 0.0f, .color = {0.0f, 0.0f, 0.0f, 1.0f}},
            Gradient_stop{.position = 1.0f, .color = {1.0f, 1.0f, 1.0f, 1.0f}}
        },
        Gradient_interpolation::linear
    );
    add_output(d, Value_type::rgba, "$gradient(clamp($input($uv), 0.0, 1.0))");
    return d;
}


// Curve - a tone / levels node applying an editable Hermite curve (from
// Material Maker's curve widget, types/curve.gd, MIT) to each color channel of
// an rgba input; alpha passes through. The default curve is the identity
// 0,0 -> 1,1, so an unedited node is a no-op. The single sampled input local is
// reused across the four channel references (variant context dedups it).
auto build_curve() -> Node_descriptor
{
    Node_descriptor d{};
    d.name  = "curve";
    d.label = "Curve";
    d.category = "Filters";
    add_input(d, "in", Value_type::rgba, "vec4(vec3($uv.x), 1.0)");
    add_curve(
        d, "curve", "Curve",
        {
            Curve_point{.x = 0.0f, .y = 0.0f, .left_slope = 1.0f, .right_slope = 1.0f},
            Curve_point{.x = 1.0f, .y = 1.0f, .left_slope = 1.0f, .right_slope = 1.0f}
        }
    );
    d.code = "vec4 $(name_uv)_c = $in($uv);\n";
    add_output(
        d, Value_type::rgba,
        "vec4($curve($(name_uv)_c.r), $curve($(name_uv)_c.g), $curve($(name_uv)_c.b), $(name_uv)_c.a)"
    );
    return d;
}


// Transform - ported from Material Maker transform2.mmg (MIT).
auto build_transform() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "transform";
    d.label    = "Transform";
    d.category = "Transform";
    add_input(d, "i1", Value_type::rgba, "vec4($uv, 0.0, 1.0)");
    add_input(d, "tx", Value_type::grayscale, "1.0");
    add_input(d, "ty", Value_type::grayscale, "1.0");
    add_input(d, "r", Value_type::grayscale, "1.0");
    add_input(d, "sx", Value_type::grayscale, "1.0");
    add_input(d, "sy", Value_type::grayscale, "1.0");
    add_float(d, "translate_x", "Translate X", 0.0f, -1.0f, 1.0f, 0.005f);
    add_float(d, "translate_y", "Translate Y", 0.0f, -1.0f, 1.0f, 0.005f);
    add_float(d, "rotate", "Rotate", 0.0f, -720.0f, 720.0f, 0.005f);
    add_float(d, "scale_x", "Scale X", 1.0f, 0.0f, 50.0f, 0.005f);
    add_float(d, "scale_y", "Scale Y", 1.0f, 0.0f, 50.0f, 0.005f);
    add_enum(
        d, "mode", "Mode",
        {
            Enum_value{"Clamp", "transform2_clamp"},
            Enum_value{"Repeat", "fract"},
            Enum_value{"Extend", ""}
        },
        0
    );
    d.global =
        "vec2 transform2_clamp(vec2 uv) {\n"
        "\treturn clamp(uv, vec2(0.0), vec2(1.0));\n"
        "}\n"
        "\n"
        "vec2 transform2(vec2 uv, vec2 translate, float rotate, vec2 scale) {\n"
        " \tvec2 rv;\n"
        "\tuv -= translate;\n"
        "\tuv -= vec2(0.5);\n"
        "\trv.x = cos(rotate)*uv.x + sin(rotate)*uv.y;\n"
        "\trv.y = -sin(rotate)*uv.x + cos(rotate)*uv.y;\n"
        "\trv /= scale;\n"
        "\trv += vec2(0.5);\n"
        "\treturn rv;\t\n"
        "}";
    add_output(d, Value_type::rgba, "$i1($mode(transform2($uv, vec2($translate_x*(2.0*$tx($uv)-1.0), $translate_y*(2.0*$ty($uv)-1.0)), $rotate*0.01745329251*(2.0*$r($uv)-1.0), vec2($scale_x*(2.0*$sx($uv)-1.0), $scale_y*(2.0*$sy($uv)-1.0)))))"); // Output#
    return d;
}


// Brightness / Contrast - ported from Material Maker brightness_contrast.mmg (MIT).
auto build_brightness_contrast() -> Node_descriptor
{
    Node_descriptor d{};
    d.name  = "brightness_contrast";
    d.label = "Brightness/Contrast";
    d.category = "Filters";
    add_input(d, "in", Value_type::rgba, "vec4(0.5, 0.5, 0.5, 1.0)");
    add_float(d, "brightness", "Brightness", 0.0f, -1.0f, 1.0f, 0.01f);
    add_float(d, "contrast",   "Contrast",   1.0f,  0.0f, 2.0f, 0.01f);
    add_output(
        d, Value_type::rgba,
        "vec4(clamp($in($uv).rgb*$contrast+vec3($brightness)+0.5-$contrast*0.5, vec3(0.0), vec3(1.0)), $in($uv).a)"
    );
    return d;
}


// Normal map - derivative-based normal generation ported from the edge-detect
// core of Material Maker normal_map.mmg (MIT). Material Maker's node is a
// compound graph (buffer + switch + edge-detect); this MVP flattens it to the
// edge-detect shader alone, with the height input sampled as a function-form
// input at eight offsets. All three of Material Maker's output formats are
// kept, but the DEFAULT here is "opengl" (+Z out of the surface), not
// Material Maker's "default": MM-default encodes -Z (its internal preview
// convention), which erhe's standard.frag - expecting the glTF/OpenGL
// tangent-space convention - decodes as a normal pointing into the surface.
auto build_normal_map() -> Node_descriptor
{
    Node_descriptor d{};
    d.name   = "normal_map";
    d.label  = "Normal Map";
    d.category = "Filters";
    d.global =
        "vec3 process_normal_default(vec3 v, float multiplier) {\n"
        "    return 0.5*normalize(v.xyz*multiplier+vec3(0.0, 0.0, -1.0))+vec3(0.5);\n"
        "}\n"
        "\n"
        "vec3 process_normal_opengl(vec3 v, float multiplier) {\n"
        "    return 0.5*normalize(v.xyz*multiplier+vec3(0.0, 0.0, 1.0))+vec3(0.5);\n"
        "}\n"
        "\n"
        "vec3 process_normal_directx(vec3 v, float multiplier) {\n"
        "    return 0.5*normalize(v.xyz*vec3(1.0, -1.0, 1.0)*multiplier+vec3(0.0, 0.0, 1.0))+vec3(0.5);\n"
        "}\n";
    add_input(d, "in", Value_type::grayscale, "0.0", true);
    add_enum(
        d, "format", "Format",
        {
            Enum_value{"Material Maker", "default"},
            Enum_value{"OpenGL",         "opengl"},
            Enum_value{"DirectX",        "directx"}
        },
        1 // OpenGL - what erhe's standard.frag expects
    );
    add_float(d, "amount", "Amount", 0.5f, 0.0f, 2.0f, 0.01f);
    add_size (d, "size",   "Size",   4, 12, 9);
    d.code =
        "vec3 $(name_uv)_e = vec3(1.0/$size, -1.0/$size, 0.0);\n"
        "vec2 $(name_uv)_rv = vec2(1.0, -1.0)*$in($uv+$(name_uv)_e.xy);\n"
        "$(name_uv)_rv += vec2(-1.0, 1.0)*$in($uv-$(name_uv)_e.xy);\n"
        "$(name_uv)_rv += vec2(1.0, 1.0)*$in($uv+$(name_uv)_e.xx);\n"
        "$(name_uv)_rv += vec2(-1.0, -1.0)*$in($uv-$(name_uv)_e.xx);\n"
        "$(name_uv)_rv += vec2(2.0, 0.0)*$in($uv+$(name_uv)_e.xz);\n"
        "$(name_uv)_rv += vec2(-2.0, 0.0)*$in($uv-$(name_uv)_e.xz);\n"
        "$(name_uv)_rv += vec2(0.0, 2.0)*$in($uv+$(name_uv)_e.zx);\n"
        "$(name_uv)_rv += vec2(0.0, -2.0)*$in($uv-$(name_uv)_e.zx);\n";
    add_output(d, Value_type::rgb, "process_normal_$format(vec3($(name_uv)_rv, 0.0), $amount*$size/128.0)");
    return d;
}


// ---------------------------------------------------------------------------
// Phase 4b filters / math
// ---------------------------------------------------------------------------

// Math - ported from Material Maker math.mmg (MIT).
auto build_math() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "math";
    d.label    = "Math";
    d.category = "Filters";
    add_input(d, "in1", Value_type::grayscale, "$default_in1");
    add_input(d, "in2", Value_type::grayscale, "$default_in2");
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
            Enum_value{"A<B", "(1.0-step($in2($uv),$in1($uv)))"},
            Enum_value{"cos(A*B)", "cos($in1($uv)*$in2($uv))"},
            Enum_value{"sin(A*B)", "sin($in1($uv)*$in2($uv))"},
            Enum_value{"tan(A*B)", "tan($in1($uv)*$in2($uv))"},
            Enum_value{"sqrt(1-A\xC2\xB2)", "sqrt(1.0-$in1($uv)*$in1($uv))"},
            Enum_value{"smoothstep(0.0, 1.0, A)", "smoothstep(0.0, 1.0, $in1($uv))"},
            Enum_value{"ping-pong(A, B)", "pingpong($in1($uv),$in2($uv))"},
            Enum_value{"sign(A)", "sign($in1($uv))"},
            Enum_value{"mod(A, B)", "mod($in1($uv), $in2($uv))"},
            Enum_value{"atan2(A, B)", "atan($in1($uv),$in2($uv))"},
            Enum_value{"asin(A)", "asin($in1($uv))"},
            Enum_value{"acos(A)", "acos($in1($uv))"},
            Enum_value{"atan(A)", "atan($in1($uv))"},
            Enum_value{"sinh(A)", "sinh($in1($uv))"},
            Enum_value{"cosh(A)", "cosh($in1($uv))"},
            Enum_value{"tanh(A)", "tanh($in1($uv))"},
            Enum_value{"exp(A)", "exp($in1($uv))"},
            Enum_value{"snap(A, B)", "floor($in1($uv)/$in2($uv))*$in2($uv)"},
            Enum_value{"radians(A)", "radians($in1($uv))"},
            Enum_value{"degrees(A)", "degrees($in1($uv))"},
            Enum_value{"log(A, B)", "log($in1($uv))/log($in2($uv))"},
            Enum_value{"sqrt(A)", "sqrt($in1($uv))"}
        },
        0
    );
    add_float(d, "default_in1", "Default A", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "default_in2", "Default B", 0.0f, 0.0f, 1.0f, 0.01f);
    add_bool(d, "clamp", "Clamp", false);
    d.global =
        "float pingpong(float a, float b)\n"
        "{\n"
        "  return (b != 0.0) ? abs(fract((a - b) / (b * 2.0)) * b * 2.0 - b) : 0.0;\n"
        "}";
    d.code =
        "float $(name_uv)_clamp_false = $op;\n"
        "float $(name_uv)_clamp_true = clamp($(name_uv)_clamp_false, 0.0, 1.0);\n";
    add_output(d, Value_type::grayscale, "$(name_uv)_clamp_$clamp"); // Output
    return d;
}


// Invert - ported from Material Maker invert.mmg (MIT). Inverts RGB, keeps A.
auto build_invert() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "invert";
    d.label    = "Invert";
    d.category = "Filters";
    add_input(d, "in", Value_type::rgba, "vec4(1.0, 1.0, 1.0, 1.0)");
    add_output(d, Value_type::rgba, "vec4(vec3(1.0)-$in($uv).rgb, $in($uv).a)");
    return d;
}


// Quantize / posterize - ported from Material Maker quantize.mmg (MIT).
auto build_quantize() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "quantize";
    d.label    = "Quantize";
    d.category = "Filters";
    add_input(d, "in", Value_type::rgba, "vec4(2.0*vec3(length($uv-vec2(0.5))), 1.0)");
    add_float(d, "steps", "Steps", 4.0f, 2.0f, 32.0f, 1.0f);
    add_output(d, Value_type::rgba, "vec4(floor($in($uv).rgb*$steps)/$steps, $in($uv).a)");
    return d;
}


// Adjust HSV - ported from Material Maker adjust_hsv.mmg (MIT), its global as the adjust_hsv chunk.
auto build_adjust_hsv() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "adjust_hsv";
    d.label    = "Adjust HSV";
    d.category = "Filters";
    d.includes = {&mm_include_adjust_hsv()};
    add_input(d, "in", Value_type::rgba, "vec4($uv.x, $uv.y, 0.0, 1.0)");
    add_float(d, "hue",        "Hue",        0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "saturation", "Saturation", 1.0f,  0.0f, 2.0f, 0.01f);
    add_float(d, "value",      "Value",      1.0f,  0.0f, 2.0f, 0.01f);
    d.code =
        "vec4 $(name_uv)_rgba = $in($uv);\n"
        "vec3 $(name_uv)_hsv = rgb_to_hsv($(name_uv)_rgba.rgb);\n"
        "$(name_uv)_hsv.x += $hue;\n"
        "$(name_uv)_hsv.y = clamp($(name_uv)_hsv.y*$saturation, 0.0, 1.0);\n"
        "$(name_uv)_hsv.z = clamp($(name_uv)_hsv.z*$value, 0.0, 1.0);\n";
    add_output(d, Value_type::rgba, "vec4(hsv_to_rgb($(name_uv)_hsv), $(name_uv)_rgba.a)");
    return d;
}


// Remap / levels - ported from Material Maker remap.mmg (MIT). Rescales a
// grayscale input to [min, max] with optional stepping.
auto build_remap() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "remap";
    d.label    = "Remap";
    d.category = "Filters";
    add_input(d, "in", Value_type::grayscale, "$uv.x");
    add_float(d, "min",  "Min",  0.0f, -10.0f, 10.0f, 0.01f);
    add_float(d, "max",  "Max",  1.0f, -10.0f, 10.0f, 0.01f);
    add_float(d, "step", "Step", 0.0f,   0.0f,  1.0f, 0.01f);
    d.code = "float $(name_uv)_x = $in($uv)*($max-$min);\n";
    add_output(d, Value_type::grayscale, "$min+$(name_uv)_x-mod($(name_uv)_x, max($step, 0.00000001))");
    return d;
}


// ---------------------------------------------------------------------------
// Phase 4b utility
// ---------------------------------------------------------------------------

// Gaussian Blur - a buffer-dependent filter (doc/editor/texture_graph.md),
// concept ported from Material Maker gaussian_blur_x.mmg (MIT). Material Maker's
// node is a separable X/Y pair wrapped around buffers; this is a self-contained
// single-node 2D Gaussian: the rgba input is a FUNCTION-form input (function =
// true), sampled at a (2R+1)x(2R+1) kernel of texel offsets weighted by a
// Gaussian. Because it samples its input dozens of times, feeding it through a
// Buffer node makes each tap a cheap texture fetch instead of re-inlining the
// whole upstream subtree per tap; without a buffer it still composes and renders
// correctly, just expensively. The loop bound is the (clamped) integer radius,
// so a live radius edit only updates the uniform where the count is unchanged.
auto build_blur() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "blur";
    d.label    = "Gaussian Blur";
    d.category = "Filters";
    add_input(d, "in", Value_type::rgba, "vec4($uv, 0.0, 1.0)", true);
    add_float(d, "radius", "Radius", 0.05f, 0.0f, 0.5f, 0.005f); // blur radius in uv (image fraction)
    // Fixed (2K+1)x(2K+1) tap grid spanning [-radius, radius] in uv, Gaussian
    // weighted (sigma = radius/2). K is a compile-time constant so the loops
    // unroll and a live radius edit only re-uploads the uniform (no recompile).
    d.code =
        "const int $(name_uv)_K = 6;\n"
        "float $(name_uv)_step  = $radius / float($(name_uv)_K);\n"
        "float $(name_uv)_sigma = max(1.0e-4, $radius * 0.5);\n"
        "vec4  $(name_uv)_sum   = vec4(0.0);\n"
        "float $(name_uv)_wsum  = 0.0;\n"
        "for (int $(name_uv)_y = -$(name_uv)_K; $(name_uv)_y <= $(name_uv)_K; ++$(name_uv)_y) {\n"
        "    for (int $(name_uv)_x = -$(name_uv)_K; $(name_uv)_x <= $(name_uv)_K; ++$(name_uv)_x) {\n"
        "        vec2  $(name_uv)_o = vec2(float($(name_uv)_x), float($(name_uv)_y)) * $(name_uv)_step;\n"
        "        float $(name_uv)_c = exp(-0.5*dot($(name_uv)_o, $(name_uv)_o)/($(name_uv)_sigma*$(name_uv)_sigma));\n"
        "        $(name_uv)_sum  += $in($uv + $(name_uv)_o) * $(name_uv)_c;\n"
        "        $(name_uv)_wsum += $(name_uv)_c;\n"
        "    }\n"
        "}\n";
    add_output(d, Value_type::rgba, "$(name_uv)_sum / max($(name_uv)_wsum, 1.0e-4)");
    return d;
}

} // anonymous namespace

void register_texture_nodes_filters(Texture_node_registry& registry)
{
    registry.add(build_blend(), Palette_visibility::visible, "filters");
    registry.add(build_colorize(), Palette_visibility::visible, "filters");
    registry.add(build_curve(), Palette_visibility::visible, "filters");
    registry.add(build_transform(), Palette_visibility::visible, "filters");
    registry.add(build_brightness_contrast(), Palette_visibility::visible, "filters");
    registry.add(build_normal_map(), Palette_visibility::visible, "filters");
    registry.add(build_blur(), Palette_visibility::visible, "filters");
    registry.add(build_math(), Palette_visibility::visible, "filters");
    registry.add(build_invert(), Palette_visibility::visible, "filters");
    registry.add(build_quantize(), Palette_visibility::visible, "filters");
    registry.add(build_adjust_hsv(), Palette_visibility::visible, "filters");
    registry.add(build_remap(), Palette_visibility::visible, "filters");
}

} // namespace editor
