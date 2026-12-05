#include "texture_graph/nodes/texture_node_builder.hpp"

#include "erhe_texgen/node_descriptor.hpp"

namespace editor {

namespace {

// Sixteen Segment Display - ported from Material Maker sixteen_segment.mmg (MIT).
auto build_sixteen_segment() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sixteen_segment";
    d.label    = "Sixteen Segment Display";
    d.category = "Generators";
    add_input(d, "bevel_map", Value_type::grayscale, "1.0");
    add_enum(
        d, "t", "Display",
        {
            Enum_value{"ASCII", "ascii"},
            Enum_value{"Custom", "custom"}
        },
        0
    );
    add_float(d, "a", "Character Code", 31.0f, 31.0f, 125.0f, 1.0f);
    add_float(d, "sl", "Gap", 0.15f, 0.0f, 1.0f, 0.01f);
    add_float(d, "st", "Thickness", 0.2f, 0.0f, 1.0f, 0.01f);
    add_float(d, "dps", "DP Size", 0.65f, 0.0f, 1.0f, 0.001f);
    add_float(d, "dpx", "DP Position", 0.3f, 0.0f, 1.0f, 0.001f);
    add_float(d, "dpy", "Decimal point position on the y axis", 0.415f, 0.0f, 1.0f, 0.001f);
    add_float(d, "da", "Diagonals Rotation", 60.0f, 0.0f, 180.0f, 1.0f);
    add_float(d, "b", "Bevel", 0.0f, 0.0f, 1.0f, 0.01f);
    add_bool(d, "dp", "Decimal Point", false);
    d.global =
        "// Display modes\n"
        "const bool ASCII_DISPLAY = true;\n"
        "const bool CUSTOM_DISPLAY = false;\n"
        "\n"
        "// ASCII Character configurations (31-125)\n"
        "// 31 reserved to display all segments\n"
        "\n"
        "const float CHARS[] = {\n"
        "\tfloat(0xFFFF), float(0x0000), float(0x0202), float(0x0022),\n"
        "\tfloat(0xE722), float(0xE774), float(0xCF71), float(0xB1E8),\n"
        "\tfloat(0x0020), float(0x0081), float(0x0808), float(0xCCA9),\n"
        "\tfloat(0xC420), float(0x0800), float(0x8400), float(0x0000),\n"
        "\tfloat(0x0801), float(0x3B57), float(0x0203), float(0xB546),\n"
        "\tfloat(0x2746), float(0x8612), float(0xA1D4), float(0xB754),\n"
        "\tfloat(0x0246), float(0xB756), float(0xA756), float(0x4020),\n"
        "\tfloat(0x0820), float(0x8081), float(0xA500), float(0x0C08),\n"
        "\tfloat(0x4446), float(0x3576), float(0x9656), float(0x6766),\n"
        "\tfloat(0x3154), float(0x6366), float(0xB154), float(0x9054),\n"
        "\tfloat(0x3754), float(0x9612), float(0x6164), float(0x3302),\n"
        "\tfloat(0x9091), float(0x3110), float(0x121B), float(0x129A),\n"
        "\tfloat(0x3356), float(0x9456), float(0x33D6), float(0x94D6),\n"
        "\tfloat(0xA754), float(0x4064), float(0x3312), float(0x1811),\n"
        "\tfloat(0x1A92), float(0x0889), float(0xA712), float(0x2945),\n"
        "\tfloat(0x4124), float(0x0088), float(0x6060), float(0x0880),\n"
        "\tfloat(0x2100), float(0x0008), float(0xF100), float(0xF010),\n"
        "\tfloat(0xB000), float(0x4702), float(0xB800), float(0xC424),\n"
        "\tfloat(0xE070), float(0xD010), float(0x4000), float(0x7020),\n"
        "\tfloat(0x40A1), float(0x1010), float(0xD600), float(0xD000),\n"
        "\tfloat(0xF000), float(0x9070), float(0x0626), float(0x9000),\n"
        "\tfloat(0xE050), float(0xB010), float(0x7000), float(0x1800),\n"
        "\tfloat(0x1A80), float(0x0889), float(0x0722), float(0xA800),\n"
        "\tfloat(0xC124), float(0x4020), float(0x6460)\n"
        "};\n"
        "\n"
        "/*\n"
        " bit position mapping:\n"
        "  _10__ __14__\n"
        " | \\   |   /  |\n"
        " 12 13 11 16  15\n"
        " |\t\\|/\t |\n"
        "  __1__ __6___\n"
        " |\t/|\\\t |\n"
        " 4  5  2  9   7\n"
        " | /   |   \\  |\n"
        "  __3__|__8___\n"
        "\n"
        " 1  4\t8   12\t16\n"
        " |  |\t|\t|\t|\t\t\n"
        " 0000 0000 0000 0000\n"
        "\n"
        " e.g. M = 0001 0010 0001 1011 (binary) = 4635 (dec) = 0x121B (hex) \n"
        "*/\n"
        "\n"
        "float m(vec4 d) { return max(max(d.x,d.y),max(d.z,d.w)); }\n"
        "\n"
        "float fs(vec2 p, float st, float sl, vec4 s14, float s5, bool sf, float da)\n"
        "{\n"
        "\tconst vec2 h = vec2(1,-1);\n"
        "\tda *= 0.017453;\n"
        "\t\n"
        "\tsl *= 0.1;\n"
        "\tst *= 0.5;\n"
        "\tsl = clamp(sl, 0.0, 1.0);\n"
        "\n"
        "\tp = 2.0 * (p - 0.5);\n"
        "\tvec2 p1 = p;\n"
        "\tvec2 p2 = p;\n"
        "\tvec2 _p = p;\n"
        "\t\n"
        "\tp = abs(p) - vec2(0.25,0.4);\n"
        "\t\n"
        "\tfloat f = -max(p.x, p.y);\n"
        "\tfloat ism = f - st - (sl*1.625);\n"
        "\tfloat isg = min(ism, st-abs(dot(normalize(vec2(sin(da),cos(da))),_p*vec2(sf ? 1.0:-1.0 ,1.0))));\n"
        "\t\n"
        "\tfloat d = min(st - abs(f), min(-dot(p, normalize(h.xx)), abs(dot(p, normalize(h)))) - sl);\n"
        "\n"
        "\tp1.x = abs(p1.x); p2.y = abs(p2.y);\n"
        "\tp1 += vec2(0.15, 0.0); p2 -= vec2(0.0, 0.15);\n"
        "\n"
        "\tfloat q1 = -dot(p1,h.xx);\n"
        "\tfloat q2 = min(p2.x, -dot(p2,h.yx));\n"
        "\tfloat q3 = dot(p1, h.yx);\n"
        "\tfloat q4 = min(-p2.x, -dot(p2,h.xx));\n"
        "\t\n"
        "\tvec4 qv4 = vec4(q1,q2,q3,q4);\n"
        "\tqv4 = min(qv4,s14);\n"
        "\t\n"
        "\treturn max(m(min(vec4(d),qv4)), min(isg,s5));\n"
        "}\n"
        "\n"
        "float i(float n, int b) { b = 16 - b; return float(mod(floor(n / exp2(floor(float(b)))), 2.0) != 0.0); }\n"
        "\n"
        "float xvisd(vec2 uv, float st, float sl, float bevel, float a, float dps, vec2 dpo, float da, bool is_ascii, bool dp)\n"
        "{\n"
        "\tfloat d;\n"
        "\tconst vec2 b = vec2(1,0);\n"
        "\n"
        "\tint n = int(clamp(a, 31.0, 125.0) - 31.0);\n"
        "\n"
        "\tfloat ch = is_ascii ? CHARS[n] : a;\n"
        "\tfloat dpt = is_ascii ? (( n == 0 || n == 15 || n == 32 ) ? 1.0 : 0.0) : float(dp);\n"
        "\t\n"
        "\tst = clamp(st, 0.0, 1.0) * 0.5;\n"
        "\n"
        "\tfloat d1 = fs(uv+vec2(0.125, -0.2), st, sl, vec4(i(ch,1), i(ch,2), i(ch,3), i(ch,4)), i(ch,5) ,true, da );\n"
        "\tfloat d2 = fs(uv-vec2(0.125,  0.2), st, sl, vec4(i(ch,6), i(ch,7), i(ch,8), 0), i(ch,9) ,false, da);\n"
        "\tfloat d3 = fs(uv+vec2(0.125,  0.2), st, sl, vec4(i(ch,10), i(ch,11),0, i(ch,12)), i(ch,13) ,false, da);\n"
        "\tfloat d4 = fs(uv-vec2(0.125, -0.2), st, sl, vec4(i(ch,14), i(ch,15),0,0), i(ch,16), true, da);\n"
        "\t\n"
        "\td = m(vec4(d1,d2,d3,d4));\n"
        "\td = max(d,(-distance(uv-0.5,dpo)*3.0)+0.1*dps*dpt);\n"
        "\n"
        "\treturn clamp(d/max(bevel, 1e-4), 0.0, 1.0);\n"
        "}\n"
        "\n"
        "float xvisd_custom(vec2 uv, float st, float sl, float bevel, float a, float dps, vec2 dpo, float da, bool dp)\n"
        "{\n"
        "\treturn xvisd(uv, st, sl, bevel, a, dps, dpo, da, CUSTOM_DISPLAY, dp);\n"
        "}\n"
        "\n"
        "float xvisd_ascii(vec2 uv, float st, float sl, float bevel, float a, float dps, vec2 dpo, float da, bool dp)\n"
        "{\n"
        "\treturn xvisd(uv, st, sl, bevel, a, dps, dpo, da, ASCII_DISPLAY, dp);\n"
        "}\n"
        "\n"
        "float all_seg(vec2 uv, float st, float sl, float dps, vec2 dpo, float da)\n"
        "{\n"
        "\treturn xvisd(uv, st, sl, 0, 31.0, dps, dpo, da, ASCII_DISPLAY, false);\n"
        "}";
    add_output(d, Value_type::grayscale, "xvisd_$t($uv, $st, $sl, $b*$bevel_map($uv), $a, $dps, vec2($dpx, $dpy), $da, $dp)"); // Display Output
    add_output(d, Value_type::grayscale, "all_seg($uv, $st, $sl, $dps, vec2($dpx, $dpy), $da)"); // Display Mask
    return d;
}


// Mesh - ported from Material Maker mesh.mmg (MIT).
auto build_mesh() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "mesh";
    d.label    = "Mesh";
    d.category = "Patterns";
    d.includes = {&mm_include_mirror(), &mm_include_scale(), &mm_include_transform2()};
    add_input(d, "in", Value_type::grayscale, "0.0", true);
    add_enum(
        d, "shape", "Shape",
        {
            Enum_value{"Shape 1", "0"},
            Enum_value{"Shape 2", "1"},
            Enum_value{"Input", "2"}
        },
        0
    );
    add_float(d, "tiling", "Tiling", 2.0f, 1.0f, 16.0f, 1.0f);
    add_bool(d, "diagonal", "Diagonal", false);
    d.global =
        "float mesh_capsule(vec2 uv) {\n"
        "\tuv = uvmirror_h(uv, 0.25, 1.0);\n"
        "\treturn sin((1.0 - length(vec2(0.5) - uv) / .25) * 1.57);\n"
        "}\n"
        "\n"
        "float mesh_ridged_bell(vec2 uv) {\n"
        "\tuv = scale(uv, vec2(0.5), vec2(0.9, 0.5));\n"
        "\tuv = transform2_clamp(uv);\n"
        "\tfloat triangle = min(uv.y, 1.0 - uv.y) * 2.0;\n"
        "\ttriangle = 1.0 - sqrt(1.0 - pow(triangle, 2.0));\n"
        "\tfloat sine = 0.5 - 0.5 * cos(uv.x * 3.14159265359 * 2.0);\n"
        "\treturn triangle * sine;\n"
        "}\n"
        "\n"
        "float mesh_screen_blend(float back, float fore) {\n"
        "\treturn 1.0 - (1.0 - back) * (1.0 - fore);\n"
        "}";
    d.instance =
        "vec3 $(name)_mesh_pattern(vec2 uv) {\n"
        "\tuv *= $tiling;\n"
        "\tif ($diagonal) {\n"
        "\t\tuv = transform2(uv, vec2(0.0), 45.0 * 0.01745329251, vec2(1.0 / sqrt(2.0)));\n"
        "\t}\n"
        "\t\n"
        "\tfloat pattern = 0.0;\n"
        "\tfloat mask = 0.0;\n"
        "\t\n"
        "\tif ($shape == 0) {\n"
        "\t\tpattern = max(pattern, mesh_ridged_bell(fract(uv + vec2(0.5, 0.0))));\n"
        "\t\tpattern = max(pattern, mesh_ridged_bell(fract(uv + vec2(0.0, 0.5))));\n"
        "\t\tfloat pattern2 = mesh_ridged_bell(fract(uv.yx));\n"
        "\t\tpattern2 = max(pattern2, mesh_ridged_bell(fract(uv.yx + vec2(0.5, 0.5))));\n"
        "\t\tmask = float(pattern > pattern2);\n"
        "\t\tpattern = mesh_screen_blend(pattern, pattern2);\n"
        "\t} else if($shape == 1) {\n"
        "\t\tpattern = max(pattern, mesh_capsule(fract(uv + vec2(0.5, 0.0))));\n"
        "\t\tpattern = max(pattern, mesh_capsule(fract(uv + vec2(0.0, 0.5))));\n"
        "\t\tfloat pattern2 = mesh_capsule(fract(uv.yx));\n"
        "\t\tpattern2 = max(pattern2, mesh_capsule(fract(uv.yx + vec2(0.5, 0.5))));\n"
        "\t\tmask = float(pattern > pattern2);\n"
        "\t\tpattern = max(pattern, pattern2);\n"
        "\t} else if($shape == 2) {\n"
        "\t\tpattern = max(pattern, $in(fract(uv + vec2(0.5, 0.0))));\n"
        "\t\tpattern = max(pattern, $in(fract(uv + vec2(0.0, 0.5))));\n"
        "\t\tfloat pattern2 = $in(fract(uv.yx));\n"
        "\t\tpattern2 = max(pattern2, $in(fract(uv.yx + vec2(0.5, 0.5))));\n"
        "\t\tmask = float(pattern > pattern2);\n"
        "\t\tpattern = max(pattern, pattern2);\n"
        "\t}\n"
        "\treturn vec3(pattern, mask, 1.0 - mask);\n"
        "}";
    d.code =
        "vec3 $(name_uv)_pattern = $(name)_mesh_pattern($uv);";
    add_output(d, Value_type::grayscale, "$(name_uv)_pattern.x"); // Pattern
    add_output(d, Value_type::grayscale, "$(name_uv)_pattern.y"); // Horizontal Mask
    add_output(d, Value_type::grayscale, "$(name_uv)_pattern.z"); // Vertical Mask
    return d;
}


// Random Weave - ported from Material Maker weave_random.mmg (MIT).
auto build_weave_random() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "weave_random";
    d.label    = "Random Weave";
    d.category = "Patterns";
    add_input(d, "width_map", Value_type::grayscale, "1.0");
    add_float(d, "scale_x", "Size X", 4.0f, 2.0f, 32.0f, 1.0f);
    add_float(d, "scale_y", "Size Y", 4.0f, 2.0f, 32.0f, 1.0f);
    add_float(d, "width_x", "Width X", 0.9f, 0.0f, 1.0f, 0.01f);
    add_float(d, "width_y", "Width Y", 0.9f, 0.0f, 1.0f, 0.01f);
    add_float(d, "stitch", "Stitch", 2.0f, 1.0f, 10.0f, 1.0f);
    add_float(d, "random", "Random", 0.5f, 0.0f, 1.0f, 0.01f);
    d.global =
        "vec3 random_weave(vec2 uv, vec2 size, vec2 width, float stitch, float random, float seed) {\n"
        "\tvec2 seed2 = rand2(vec2(seed, 1.0-seed));\n"
        "\t\n"
        "\tvec2 offset = vec2(0.5, 0.0);\n"
        "\tvec2 xy_offset = floor(uv * size * stitch + offset );\n"
        "\t\n"
        "\tvec2 offset2 = vec2(1.0, -0.5);\n"
        "\tvec2 xy_offset2 = floor(uv * size * stitch + offset2 );\n"
        "\t\n"
        "\tfloat f0 = rand(seed2+mod(xy_offset, size * stitch));\n"
        "\tfloat checker0 = mod(mod(xy_offset.x + xy_offset.y, size.x * stitch), stitch * 2.0) < stitch ? 0.0 : 1.0;\n"
        "\tchecker0 = f0 > random ? checker0 : floor(f0 * 2.0);\n"
        "\t\n"
        "\tfloat f1 = rand(seed2+mod(xy_offset+vec2(1.0, 0.0), size * stitch));\n"
        "\tfloat checker1 = mod(mod(xy_offset.x + 1.0 + xy_offset.y, size.x * stitch), stitch * 2.0) < stitch ? 0.0 : 1.0;\n"
        "\tchecker1 = f1 > random ? checker1 : floor(f1 * 2.0);\n"
        "\t\n"
        "\tfloat f2 = rand(seed2+mod(xy_offset2, size * stitch));\n"
        "\tfloat checker2 = mod(mod(xy_offset2.x + xy_offset2.y, size.x * stitch), stitch * 2.0) < stitch ? 1.0 : 0.0;\n"
        "\tchecker2 = f2 > random ? checker2 : 1.0 - floor(f2 * 2.0);\n"
        "\t\n"
        "\tfloat f3 = rand(seed2+mod(xy_offset2+vec2(0.0, 1.0), size * stitch));\n"
        "\tfloat checker3 = mod(mod(xy_offset2.x + 1.0 + xy_offset2.y, size.x * stitch), stitch * 2.0) < stitch ? 1.0 : 0.0;\n"
        "\tchecker3 = f3 > random ? checker3 : 1.0 - floor(f3 * 2.0);\n"
        "\n"
        "\tfloat mixer = clamp( (fract(uv.x*size.x*stitch+offset.x) -.5) + .5, 0.0, 1.0 );\n"
        "\tfloat mixer2 = clamp( (fract(uv.y*size.y*stitch+offset2.y) -.5) + .5, 0.0, 1.0 );\n"
        "\t\n"
        "\tvec2 bands = fract(uv * size * stitch);\n"
        "\tbands = min(bands, 1.0 - bands) * 2.0;\n"
        "\tbands = step(1.0 - width, bands);\n"
        "\t\n"
        "\tfloat h_bands = mix(checker0, checker1, smoothstep(0.0, 1.0, mixer)) * 0.5 + 0.5;\n"
        "\th_bands = min(h_bands, bands.y);\n"
        "\tfloat v_bands = mix(checker2, checker3, smoothstep(0.0, 1.0, mixer2)) * 0.5 + 0.5;\n"
        "\tv_bands = min(v_bands, bands.x);\n"
        "\t\n"
        "\treturn vec3(max(h_bands, v_bands), 1.0-step(h_bands, v_bands), 1.0-step(v_bands, h_bands));\n"
        "}\n";
    d.code =
        "vec3 $(name_uv) = random_weave($(uv), vec2($(scale_x), $(scale_y)), vec2($width_x, $width_y) * $width_map($uv), $stitch, $random, $(seed));";
    add_output(d, Value_type::grayscale, "$(name_uv).x"); // Output
    add_output(d, Value_type::grayscale, "$(name_uv).y"); // Horizontal Mask
    add_output(d, Value_type::grayscale, "$(name_uv).z"); // Vertical Mask
    return d;
}


// Diagonal Weave - ported from Material Maker diagonal_weave.mmg (MIT).
auto build_diagonal_weave() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "diagonal_weave";
    d.label    = "Diagonal Weave";
    d.category = "Patterns";
    add_float(d, "size", "Size", 4.0f, 2.0f, 64.0f, 1.0f);
    d.global =
        "float diagonal_weave(vec2 uv, float seed)\n"
        "{\n"
        "\treturn 1.0-abs(fract(dot(vec2((floor(rand(floor(uv)-seed)*2.0-0.5)),1.0),uv))-0.5);\n"
        "}";
    add_output(d, Value_type::grayscale, "diagonal_weave($uv*$size,$seed)"); // Output
    return d;
}


// Translate - ported from Material Maker translate.mmg (MIT).
auto build_translate() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "translate";
    d.label    = "Translate";
    d.category = "Transform";
    add_input(d, "i1", Value_type::rgba, "vec4($uv, 0.0, 1.0)");
    add_float(d, "translate_x", "Translate X", 0.0f, -1.0f, 1.0f, 0.005f);
    add_float(d, "translate_y", "Translate Y", 0.0f, -1.0f, 1.0f, 0.005f);
    add_output(d, Value_type::rgba, "$i1($uv-vec2($translate_x, $translate_y))"); // Output#
    return d;
}


// Circle Map - ported from Material Maker circle_map.mmg (MIT).
auto build_circle_map() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "circle_map";
    d.label    = "Circle Map";
    d.category = "Transform";
    add_input(d, "in1", Value_type::rgba, "vec4($uv, 0.0, 1.0)");
    add_float(d, "radius", "Radius", 1.0f, 0.0f, 1.5f, 0.01f);
    add_float(d, "repeat", "Repeat", 1.0f, 0.0f, 16.0f, 1.0f);
    add_output(d, Value_type::rgba, "$in1(vec2(fract($repeat*atan($uv.y-0.5, $uv.x-0.5)*0.15915494309), min(0.99999, 2.0/$radius*length($uv-vec2(0.5)))))"); // Output
    return d;
}


// Inverse Circle Map - ported from Material Maker inverse_circle_map.mmg (MIT).
auto build_inverse_circle_map() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "inverse_circle_map";
    d.label    = "Inverse Circle Map";
    d.category = "Transform";
    add_input(d, "in1", Value_type::rgba, "vec4($uv, 0.0, 1.0)");
    d.code =
        "float $(name_uv)_a = 6.28318530718*$uv.x;";
    add_output(d, Value_type::rgba, "$in1((vec2(0.5)+0.5*fract($uv.y)*vec2(cos($(name_uv)_a), sin($(name_uv)_a))))"); // Output#
    return d;
}


// Tile 2x2 - ported from Material Maker tile2x2.mmg (MIT).
auto build_tile2x2() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "tile2x2";
    d.label    = "Tile 2x2";
    d.category = "Transform";
    add_input(d, "in1", Value_type::rgba, "vec4(0.0)");
    add_input(d, "in2", Value_type::rgba, "vec4(0.0)");
    add_input(d, "in3", Value_type::rgba, "vec4(0.0)");
    add_input(d, "in4", Value_type::rgba, "vec4(0.0)");
    add_output(d, Value_type::rgba, "($uv.y < 0.5) ? (($uv.x < 0.5) ? ($in1(2.0*$uv)) : ($in2(2.0*$uv-vec2(1.0, 0.0)))) : (($uv.x < 0.5) ? ($in3(2.0*$uv-vec2(0.0, 1.0))) : ($in4(2.0*$uv-vec2(1.0, 1.0))))"); // Output
    return d;
}


// Trimsheet - ported from Material Maker trimsheet.mmg (MIT).
auto build_trimsheet() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "trimsheet";
    d.label    = "Trimsheet";
    d.category = "Transform";
    add_input(d, "in1", Value_type::rgba, "vec4($uv, 0.0, 1.0)");
    add_float(d, "size1", "Size", 0.5f, 0.0f, 1.0f, 0.001f);
    add_enum(
        d, "d", "Direction",
        {
            Enum_value{"Horizontal", "x"},
            Enum_value{"Vertical", "y"}
        },
        1
    );
    d.global =
        "vec2 rotate(vec2 uv, float rotate) {\n"
        " \tvec2 rv;\n"
        "\trv.x = cos(rotate)*uv.x + sin(rotate)*uv.y;\n"
        "\trv.y = -sin(rotate)*uv.x + cos(rotate)*uv.y;\n"
        "\treturn rv;\t\n"
        "}";
    d.code =
        "vec4 $(name_uv)_c = vec4(0.0, 0.0, 0.0, 1.0);\n"
        "bool $(name_uv)_f = false;\n"
        "float $(name_uv)_$d = 0.0;\n"
        "\n"
        "$(name_uv)_$d += $size1;\n"
        "if (! $(name_uv)_f && $(name_uv)_$d > uv.$d) {\n"
        "\t$(name_uv)_c = $in1($uv);\n"
        "\t$(name_uv)_f = true;\n"
        "}\n";
    add_output(d, Value_type::rgba, "$(name_uv)_c"); // Output
    return d;
}

} // anonymous namespace

void register_texture_nodes_patterns_more(Texture_node_registry& registry)
{
    registry.add(build_sixteen_segment(), Palette_visibility::visible, "patterns_more");
    registry.add(build_mesh(), Palette_visibility::visible, "patterns_more");
    registry.add(build_weave_random(), Palette_visibility::visible, "patterns_more");
    registry.add(build_diagonal_weave(), Palette_visibility::visible, "patterns_more");
    registry.add(build_translate(), Palette_visibility::visible, "patterns_more");
    registry.add(build_circle_map(), Palette_visibility::visible, "patterns_more");
    registry.add(build_inverse_circle_map(), Palette_visibility::visible, "patterns_more");
    registry.add(build_tile2x2(), Palette_visibility::visible, "patterns_more");
    registry.add(build_trimsheet(), Palette_visibility::visible, "patterns_more");
}

} // namespace editor
