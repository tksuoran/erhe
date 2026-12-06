#include "texture_graph/nodes/texture_node_builder.hpp"

#include "erhe_texgen/node_descriptor.hpp"

namespace editor {

namespace {

// Edge Detect - ported from Material Maker edge_detect.mmg (MIT).
auto build_edge_detect() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "edge_detect";
    d.label    = "Edge Detect";
    d.category = "Filters";
    add_input(d, "in", Value_type::rgb, "vec3(0.0)", true);
    add_size(d, "size", "Size", 4, 12, 9);
    add_float(d, "width", "Width", 2.0f, 1.0f, 5.0f, 1.0f);
    add_float(d, "threshold", "Threshold", 0.4f, 0.0f, 1.0f, 0.01f);
    d.instance =
        "float $(name)_fct(vec2 uv) {\n"
        "\tvec3 e_base = vec3(1.0/$size, -1.0/$size, 0);\n"
        "\tvec3 ref = $in(uv);\n"
        "\tvec3 e = vec3(0);\n"
        "\tfloat rv = 0.0;\n"
        "\tfor (int i = 0; i < int($width); ++i) {\n"
        "\t\te += e_base;\n"
        "\t\trv += length($in(uv+e.xy)-ref);\n"
        "\t\trv += length($in(uv-e.xy)-ref);\n"
        "\t\trv += length($in(uv+e.xx)-ref);\n"
        "\t\trv += length($in(uv-e.xx)-ref);\n"
        "\t\trv += length($in(uv+e.xz)-ref);\n"
        "\t\trv += length($in(uv-e.xz)-ref);\n"
        "\t\trv += length($in(uv+e.zx)-ref);\n"
        "\t\trv += length($in(uv-e.zx)-ref);\n"
        "\t\trv *= 2.0;\n"
        "\t}\n"
        "\treturn rv*pow(2.0, -$width);\n"
        "}";
    add_output(d, Value_type::grayscale, "clamp(100.0*($(name)_fct($uv)-$threshold), 0.0, 1.0)"); // Output
    return d;
}


// Simple Edge Detect - ported from Material Maker edge_detect_1.mmg (MIT).
auto build_edge_detect_1() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "edge_detect_1";
    d.label    = "Simple Edge Detect";
    d.category = "Filters";
    add_input(d, "in", Value_type::rgb, "vec3(0.0)", true);
    add_size(d, "size", "Size", 4, 12, 6);
    d.instance =
        "float $(name)_fct(vec2 uv) {\n"
        "\tvec3 e = vec3(1.0/$size, -1.0/$size, 0);\n"
        "\tvec3 rv = 8.0*$in(uv);\n"
        "\trv -= $in(uv+e.xy);\n"
        "\trv -= $in(uv-e.xy);\n"
        "\trv -= $in(uv+e.xx);\n"
        "\trv -= $in(uv-e.xx);\n"
        "\trv -= $in(uv+e.xz);\n"
        "\trv -= $in(uv-e.xz);\n"
        "\trv -= $in(uv+e.zx);\n"
        "\trv -= $in(uv-e.zx);\n"
        "\trv = abs(rv);\n"
        "\treturn max(rv.x, max(rv.y ,rv.z))*$size;\n"
        "}";
    add_output(d, Value_type::grayscale, "clamp($(name)_fct($uv), 0.0, 1.0)"); // Output
    return d;
}


// AA Edge Detect - ported from Material Maker edge_detect_2.mmg (MIT).
auto build_edge_detect_2() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "edge_detect_2";
    d.label    = "AA Edge Detect";
    d.category = "Filters";
    add_input(d, "in", Value_type::rgb, "vec3(0.0)", true);
    add_size(d, "size", "Size", 4, 12, 6);
    d.instance =
        "float $(name)_fct(vec2 uv) {\n"
        "\tvec2 e = vec2(1.0/$size, 0.0);\n"
        "\tvec3 rv = 4.0*$in(uv);\n"
        "\trv -= $in(uv+e.xy);\n"
        "\trv -= $in(uv-e.xy);\n"
        "\trv -= $in(uv+e.yx);\n"
        "\trv -= $in(uv-e.yx);\n"
        "\trv = abs(rv);\n"
        "\treturn max(rv.x, max(rv.y ,rv.z))*$size;\n"
        "}";
    add_output(d, Value_type::grayscale, "clamp($(name)_fct($uv), 0.0, 1.0)"); // Output
    return d;
}


// Diagonal Edge Detect - ported from Material Maker edge_detect_3.mmg (MIT).
auto build_edge_detect_3() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "edge_detect_3";
    d.label    = "Diagonal Edge Detect";
    d.category = "Filters";
    add_input(d, "in", Value_type::rgb, "vec3(0.0)", true);
    add_size(d, "size", "Size", 4, 12, 6);
    d.instance =
        "float $(name)_fct(vec2 uv) {\n"
        "\tvec2 e = vec2(1.0/$size, -1.0/$size);\n"
        "\tvec3 rv = 4.0*$in(uv);\n"
        "\trv -= $in(uv+e.xy);\n"
        "\trv -= $in(uv-e.xy);\n"
        "\trv -= $in(uv+e.xx);\n"
        "\trv -= $in(uv-e.xx);\n"
        "\trv = abs(rv);\n"
        "\treturn max(rv.x, max(rv.y ,rv.z))*$size;\n"
        "}";
    add_output(d, Value_type::grayscale, "clamp($(name)_fct($uv), 0.0, 1.0)"); // Output
    return d;
}


// Sharpen - ported from Material Maker sharpen.mmg (MIT).
auto build_sharpen() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sharpen";
    d.label    = "Sharpen";
    d.category = "Filters";
    add_input(d, "in", Value_type::rgb, "vec3(0.0)", true);
    add_size(d, "size", "Size", 4, 12, 6);
    d.instance =
        "vec3 $(name)_fct(vec2 uv) {\n"
        "\tvec2 e = vec2(1.0/$size, 0.0);\n"
        "\tvec3 rv = 5.0*$in(uv);\n"
        "\trv -= $in(uv+e.xy);\n"
        "\trv -= $in(uv-e.xy);\n"
        "\trv -= $in(uv+e.yx);\n"
        "\trv -= $in(uv-e.yx);\n"
        "\treturn rv;\n"
        "}";
    add_output(d, Value_type::rgb, "$(name)_fct($uv)"); // Output
    return d;
}


// Make Tileable - ported from Material Maker make_tileable.mmg (MIT).
auto build_make_tileable() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "make_tileable";
    d.label    = "Make Tileable";
    d.category = "Filters";
    add_input(d, "in", Value_type::rgba, "vec4(1.0)", true);
    add_float(d, "w", "Width", 0.1f, 0.0f, 0.25f, 0.01f);
    d.instance =
        "vec4 make_tileable_$(name)(vec2 uv, float w) {\n"
        "\tvec4 a = $in(uv);\n"
        "\tvec4 b = $in(fract(uv+vec2(0.5)));\n"
        "\tfloat coef_ab = sin(1.57079632679*clamp((length(uv-vec2(0.5))-0.5+w)/w, 0.0, 1.0));\n"
        "\tvec4 c = $in(fract(uv+vec2(0.25)));\n"
        "\tfloat coef_abc = sin(1.57079632679*clamp((min(min(length(uv-vec2(0.0, 0.5)), length(uv-vec2(0.5, 0.0))), min(length(uv-vec2(1.0, 0.5)), length(uv-vec2(0.5, 1.0))))-w)/w, 0.0, 1.0));\n"
        "\treturn mix(c, mix(a, b, coef_ab), coef_abc);\n"
        "}\n";
    add_output(d, Value_type::rgba, "make_tileable_$(name)($uv, 0.5*$w)"); // Output
    return d;
}


// Supersample - ported from Material Maker supersample.mmg (MIT).
auto build_supersample() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "supersample";
    d.label    = "Supersample";
    d.category = "Filters";
    add_input(d, "in", Value_type::rgba, "vec4(1.0, 1.0, 1.0, 1.0)", true);
    add_size(d, "size", "Size", 4, 12, 9);
    add_float(d, "count", "Count", 2.0f, 2.0f, 5.0f, 1.0f);
    add_float(d, "width", "Width", 1.0f, 1.0f, 2.0f, 0.01f);
    d.instance =
        "vec4 supersample_$(name)(vec2 uv, float size, int count, float width) {\n"
        "\tvec4 rv = vec4(0.0);\n"
        "\tvec2 step_size = vec2(width)/size/float(count);\n"
        "\tuv -= vec2(0.5)/size;\n"
        "\tfor (int x = 0; x < count; ++x) {\n"
        "\t\tfor (int y = 0; y < count; ++y) {\n"
        "\t\t\trv += $in(uv+(vec2(float(x), float(y))+vec2(0.5))*step_size);\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn rv/float(count*count);\n"
        "}";
    add_output(d, Value_type::rgba, "supersample_$(name)($uv, $size, int($count), $width)"); // Output
    return d;
}


// Simple Normal to Height - ported from Material Maker normal2height_simple.mmg (MIT).
auto build_normal2height_simple() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "normal2height_simple";
    d.label    = "Simple Normal to Height";
    d.category = "Filters";
    add_input(d, "nm", Value_type::rgb, "vec3(0.5)", true);
    add_size(d, "size", "Size", 6, 12, 10);
    add_float(d, "center_height", "Base Height", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "scale", "Strength", 25.0f, 0.0f, 50.0f, 0.01f);
    d.instance =
        "float find_height_$name(vec2 uv, vec2 center, float center_height, int steps) {\n"
        "\tvec2 p;\n"
        "\tfloat height = center_height;\n"
        "\tfloat sum = 0.0;\n"
        "\tfor (int i = 0; i < steps; ++i) {\n"
        "\t\tp = mix(center, uv, float(i)/float(steps));\n"
        "\t\tvec2 nm = $nm(p).xy-vec2(0.5);\n"
        "\t\theight += $scale*dot((uv-center)/float(steps), nm);\n"
        "\t}\n"
        "\treturn height;\n"
        "}\n"
        "\n"
        "float height_$name(vec2 uv) {\n"
        "\tconst vec2 c = vec2(0.5);\n"
        "\tfloat center_height = $center_height;\n"
        "\tfloat l = length(uv-c)*$size;\n"
        "\tfloat lx = abs(uv.x-c.x)*$size;\n"
        "\tfloat ly = abs(uv.y-c.y)*$size;\n"
        "\tfloat h = find_height_$name(uv, c, center_height, int(l)+1);\n"
        "\tfloat hxi = find_height_$name(vec2(c.x, uv.y), c, center_height, int(ly)+1);\n"
        "\tfloat hx = find_height_$name(uv, vec2(c.x, uv.y), hxi, int(lx)+1);\n"
        "\tfloat hyi = find_height_$name(vec2(uv.x, c.y), c, center_height, int(lx)+1);\n"
        "\tfloat hy = find_height_$name(uv, vec2(uv.x, c.y), hyi, int(ly)+1);\n"
        "\treturn 0.5*h+0.25*(hx+hy);\n"
        "}\n";
    add_output(d, Value_type::grayscale, "height_$name($uv)");
    return d;
}


// Height to Angle - ported from Material Maker height_to_angle.mmg (MIT).
auto build_height_to_angle() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "height_to_angle";
    d.label    = "Height to Angle";
    d.category = "Transform";
    add_input(d, "in", Value_type::grayscale, "0.0", true);
    add_float(d, "angle", "Angle", 0.0f, -180.0f, 180.0f, 0.01f);
    d.instance =
        "float $(name)_fct(vec2 uv, float epsilon) {\n"
        "\tvec3 e = vec3(epsilon, -epsilon, 0);\n"
        "\tfloat start = $in(uv);\n"
        "\tvec2 dh = vec2(1.0, 0.0)*$in(uv+e.xz);\n"
        "\tdh += vec2(0.0, 1.0)*$in(uv+e.zx);\n"
        "\tdh -= vec2(1.0, 0.0)*$in(uv-e.xz);\n"
        "\tdh -= vec2(0.0, 1.0)*$in(uv-e.zx);\n"
        "\treturn (dh == vec2(0.0)) ? 0.0 : (atan(dh.y, dh.x)/3.141592);\n"
        "}";
    add_output(d, Value_type::grayscale, "$(name)_fct($uv, 0.001)+$angle/180.0"); // Output
    return d;
}


// Height to Offset - ported from Material Maker height_to_offset.mmg (MIT).
auto build_height_to_offset() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "height_to_offset";
    d.label    = "Height to Offset";
    d.category = "Transform";
    add_input(d, "in", Value_type::grayscale, "0.0", true);
    add_float(d, "target", "Target", 0.0f, 0.0f, 1.0f, 0.01f);
    d.instance =
        "vec2 $(name)_fct(vec2 uv, float target, float epsilon) {\n"
        "\tvec3 e = vec3(epsilon, -epsilon, 0);\n"
        "\tfloat start = $in(uv);\n"
        "\tvec2 dh = vec2(1.0, 0.0)*$in(uv+e.xz);\n"
        "\tdh += vec2(0.0, 1.0)*$in(uv+e.zx);\n"
        "\tdh -= vec2(1.0, 0.0)*$in(uv-e.xz);\n"
        "\tdh -= vec2(0.0, 1.0)*$in(uv-e.zx);\n"
        "\tdh /= 2.0*epsilon;\n"
        "\tfloat dh2 = dot(dh, dh);\n"
        "\treturn (dh2 == 0.0) ? vec2(0.0) : (16.0*dh/dh2*(target-start));\n"
        "}";
    d.code =
        "vec2 $(name_uv)_xy = $(name)_fct($uv, $target, 0.001);\n";
    add_output(d, Value_type::grayscale, "$(name_uv)_xy.x"); // Offset.x
    add_output(d, Value_type::grayscale, "$(name_uv)_xy.y"); // Offset.y
    return d;
}


// Crop - ported from Material Maker crop.mmg (MIT).
auto build_crop() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "crop";
    d.label    = "Crop";
    d.category = "Transform";
    add_input(d, "in", Value_type::rgba, "vec4(0.0, 0.0, 0.0, 1.0)", true);
    add_enum(
        d, "edge", "Edge",
        {
            Enum_value{"Alpha", "0"},
            Enum_value{"Repeat", "1"},
            Enum_value{"Continous", "2"},
            Enum_value{"Color", "3"}
        },
        3
    );
    add_bool(d, "keep_aspect", "Keep Aspect", false);
    add_float(d, "x1", "Corner 1", -0.5f, -0.5f, 0.5f, 0.01f);
    add_float(d, "y1", "First Corner Y", -0.5f, -0.5f, 0.5f, 0.01f);
    add_float(d, "x2", "Corner 2", 0.5f, -0.5f, 0.5f, 0.01f);
    add_float(d, "y2", "Second Corner Y", 0.5f, -0.5f, 0.5f, 0.01f);
    add_float(d, "pa", "Preview", 0.5f, 0.0f, 1.0f, 0.01f);
    add_color(d, "edge_color", "Edge Color", 0.0f, 0.0f, 0.0f, 1.0f);
    d.instance =
        "vec4 $(name)_crop(vec2 uv) {\n"
        "\tvec2 new_uv = uv * vec2( $x2 - $x1, $y2 - $y1) + vec2($x1 + 0.5, $y1 + 0.5);\n"
        "\tfloat mask = float(floor(uv) == vec2(0.0));\n"
        "\tif ($edge == 0) {\n"
        "\t\tvec4 col = $in(new_uv);\n"
        "\t\treturn col * mask;\n"
        "\t} else if ($edge == 1) {\n"
        "\t\tnew_uv = fract(uv) * vec2( $x2 - $x1, $y2 - $y1) + vec2($x1 + 0.5, $y1 + 0.5);\n"
        "\t\treturn $in(new_uv);\n"
        "\t} else if ($edge == 2){\n"
        "\t\treturn $in(new_uv);\n"
        "\t} else {\n"
        "\t\tvec4 col = $in(new_uv);\n"
        "\t\treturn mix($edge_color, col, mask);\n"
        "\t}\n"
        "}\n"
        "\n"
        "vec2 $(name)_sca_fac(vec2 uv) {\n"
        "\tvec2 sca = abs(vec2($x2 - $x1, $y2 - $y1));\n"
        "\treturn sca / max(sca.x, sca.y) * 0.5 + 0.5;\n"
        "}\n"
        "\n"
        "vec4 $(name)_crop2(vec2 uv) {\n"
        "\tuv -= vec2($x1 + 0.5, $y1 + 0.5);\n"
        "\tvec2 new_uv = mod(uv, vec2( $x2 - $x1, $y2 - $y1) ) + vec2($x1 + 0.5, $y1 + 0.5);\n"
        "\treturn $in(new_uv);\n"
        "}\n"
        "\n"
        "vec4 $(name)_crop_preview(vec2 uv) {\n"
        "\tfloat mask = uv.x - 0.5 > $x1 && uv.x - 0.5 < $x2 && uv.y - 0.5 > $y1 && uv.y - 0.5 < $y2 ? 1.0 : $pa;\n"
        "\treturn $in(uv) * mask;\n"
        "}\n"
        "\n"
        "float $(name)_fade_mask(vec2 uv, float fade_width) {\n"
        "\tuv -= vec2($x1 + 0.5, $y1 + 0.5);\n"
        "\tfloat vertical_mask = clamp(uv.x / fade_width + 0.5, 0.0, 1.0);\n"
        "\tuv -= vec2( $x2 - $x1, $y2 - $y1);\n"
        "\tvertical_mask *= clamp(-uv.x / fade_width + 0.5, 0.0, 1.0);\n"
        "\treturn vertical_mask;\n"
        "} ";
    add_output(d, Value_type::rgba, "$(name)_crop_preview($uv)"); // Preview
    add_output(d, Value_type::rgba, "$keep_aspect ? $(name)_crop(($uv - 0.5) / (2.0*$(name)_sca_fac($uv)-1.0) + 0.5) : $(name)_crop($uv)"); // Cropped image
    return d;
}

} // anonymous namespace

void register_texture_nodes_filters_sampling(Texture_node_registry& registry)
{
    registry.add(build_edge_detect(), Palette_visibility::visible, "filters_sampling");
    registry.add(build_edge_detect_1(), Palette_visibility::visible, "filters_sampling");
    registry.add(build_edge_detect_2(), Palette_visibility::visible, "filters_sampling");
    registry.add(build_edge_detect_3(), Palette_visibility::visible, "filters_sampling");
    registry.add(build_sharpen(), Palette_visibility::visible, "filters_sampling");
    registry.add(build_make_tileable(), Palette_visibility::visible, "filters_sampling");
    registry.add(build_supersample(), Palette_visibility::visible, "filters_sampling");
    registry.add(build_normal2height_simple(), Palette_visibility::visible, "filters_sampling");
    registry.add(build_height_to_angle(), Palette_visibility::visible, "filters_sampling");
    registry.add(build_height_to_offset(), Palette_visibility::visible, "filters_sampling");
    registry.add(build_crop(), Palette_visibility::visible, "filters_sampling");
}

} // namespace editor
