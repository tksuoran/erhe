#include "texture_graph/nodes/texture_node_builder.hpp"

#include "erhe_texgen/node_descriptor.hpp"

namespace editor {

namespace {

// Old Material Maker versions of nodes erhe has as a newer version
// (doc/editor/texture_graph.md "Legacy nodes").

// Beehive - ported from Material Maker beehive.mmg (MIT).
auto build_beehive_legacy() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "beehive_legacy";
    d.label    = "Beehive (beehive.mmg)";
    d.category = "Legacy";
    add_float(d, "sx", "Size X", 4.0f, 1.0f, 64.0f, 1.0f);
    add_float(d, "sy", "Size Y", 4.0f, 1.0f, 64.0f, 1.0f);
    d.global =
        "float beehive_dist(vec2 p){\n"
        "\tvec2 s = vec2(1.0, 1.73205080757);\n"
        "\tp = abs(p);\n"
        "\treturn max(dot(p, s*.5), p.x);\n"
        "}\n"
        "\n"
        "vec4 beehive_center(vec2 p) {\n"
        "\tvec2 s = vec2(1.0, 1.73205080757);\n"
        "\tvec4 hC = floor(vec4(p, p - vec2(.5, 1))/vec4(s,s)) + .5;\n"
        "\tvec4 h = vec4(p - hC.xy*s, p - (hC.zw + .5)*s);\n"
        "\treturn dot(h.xy, h.xy)<dot(h.zw, h.zw) ? vec4(h.xy, hC.xy) : vec4(h.zw, hC.zw + 9.73);\n"
        "}\n";
    d.code =
        "vec2 $(name_uv)_uv = $uv*vec2($sx, $sy*1.73205080757);\n"
        "vec4 $(name_uv)_center = beehive_center($(name_uv)_uv);";
    add_output(d, Value_type::grayscale, "1.0-2.0*beehive_dist($(name_uv)_center.xy)"); // Output
    add_output(d, Value_type::rgb, "rand3(fract($(name_uv)_center.zw/vec2($sx, $sy))+vec2(float($seed)))"); // Random color
    add_output(d, Value_type::rgb, "vec3(vec2(0.5)+$(name_uv)_center.xy, rand(fract($(name_uv)_center.zw/vec2($sx, $sy))+vec2(float($seed))))"); // UV map
    return d;
}

// Bricks - ported from Material Maker bricks.mmg (MIT).
auto build_bricks_legacy() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "bricks_legacy";
    d.label    = "Bricks (bricks.mmg)";
    d.category = "Legacy";
    d.includes = {&mm_include_bricks()};
    add_input(d, "mortar_map", Value_type::grayscale, "1.0");
    add_input(d, "bevel_map", Value_type::grayscale, "1.0");
    add_input(d, "round_map", Value_type::grayscale, "1.0");
    add_enum(
        d, "pattern", "Pattern",
        {
            Enum_value{"Running Bond", "rb"},
            Enum_value{"Running Bond 2", "rb2"},
            Enum_value{"Herringbone", "hb"},
            Enum_value{"Basket Weave", "bw"},
            Enum_value{"Spanish Bond", "sb"}
        },
        0
    );
    add_float(d, "repeat", "Repeat", 1.0f, 1.0f, 8.0f, 1.0f);
    add_float(d, "rows", "Rows", 6.0f, 1.0f, 64.0f, 1.0f);
    add_float(d, "columns", "Columns", 3.0f, 1.0f, 64.0f, 1.0f);
    add_float(d, "row_offset", "Offset", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "mortar", "Mortar", 0.1f, 0.0f, 0.5f, 0.01f);
    add_float(d, "bevel", "Bevel", 0.1f, 0.0f, 0.5f, 0.01f);
    add_float(d, "round", "Round", 0.0f, 0.0f, 0.5f, 0.01f);
    add_float(d, "corner", "Corner", 0.3f, 0.0f, 0.5f, 0.01f);
    d.code =
        "vec4 $(name_uv)_rect = oldbricks_$pattern($uv, vec2($columns, $rows), $repeat, $row_offset);\n"
        "vec4 $(name_uv) = oldbrick($uv, $(name_uv)_rect.xy, $(name_uv)_rect.zw, $mortar*$mortar_map($uv), $round*$round_map($uv), max(0.001, $bevel*$bevel_map($uv)));\n";
    add_output(d, Value_type::grayscale, "$(name_uv).x"); // Bricks pattern
    add_output(d, Value_type::rgb, "oldbrick_random_color($(name_uv)_rect.xy, $(name_uv)_rect.zw, float($seed))"); // Random color
    add_output(d, Value_type::grayscale, "$(name_uv).y"); // Position.x
    add_output(d, Value_type::grayscale, "$(name_uv).z"); // Position.y
    add_output(d, Value_type::rgb, "oldbrick_uv($uv, $(name_uv)_rect.xy, $(name_uv)_rect.zw, float($seed))"); // Brick UV
    add_output(d, Value_type::rgb, "oldbrick_corner_uv($uv, $(name_uv)_rect.xy, $(name_uv)_rect.zw, $mortar*$mortar_map($uv), $corner, float($seed))"); // Corner UV
    add_output(d, Value_type::grayscale, "0.5*(sign($(name_uv)_rect.z-$(name_uv)_rect.x-$(name_uv)_rect.w+$(name_uv)_rect.y)+1.0)"); // Direction
    return d;
}

// Uneven Bricks - ported from Material Maker bricks_uneven.mmg (MIT).
auto build_bricks_uneven() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "bricks_uneven";
    d.label    = "Uneven Bricks (bricks_uneven.mmg)";
    d.category = "Legacy";
    d.includes = {&mm_include_bricks()};
    add_input(d, "mortar_map", Value_type::grayscale, "1.0");
    add_input(d, "bevel_map", Value_type::grayscale, "1.0");
    add_input(d, "round_map", Value_type::grayscale, "1.0");
    add_float(d, "iterations", "Iterations", 8.0f, 1.0f, 16.0f, 1.0f);
    add_float(d, "min_size", "Min size", 0.3f, 0.0f, 0.5f, 0.01f);
    add_float(d, "randomness", "Randomness", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "mortar", "Mortar", 0.01f, 0.0f, 0.5f, 0.001f);
    add_float(d, "bevel", "Bevel", 0.01f, 0.0f, 0.5f, 0.001f);
    add_float(d, "round", "Round", 0.0f, 0.0f, 0.5f, 0.01f);
    add_float(d, "corner", "Corner", 0.0f, 0.0f, 0.5f, 0.01f);
    d.global =
        "vec4 oldbrick2(vec2 uv, vec2 bmin, vec2 bmax, float mortar, float round_radius, float bevel) {\n"
        "\tfloat color;\n"
        "\tvec2 size = bmax - bmin;\n"
        "\tvec2 center = 0.5*(bmin+bmax);\n"
        "\tvec2 d = abs(uv-center)-0.5*(size)+vec2(round_radius+mortar);\n"
        "\tcolor = length(max(d,vec2(0))) + min(max(d.x,d.y),0.0)-round_radius;\n"
        "\tcolor = clamp(-color/bevel, 0.0, 1.0);\n"
        "\tvec2 tiled_brick_pos = mod(bmin, vec2(1.0, 1.0));\n"
        "\treturn vec4(color, center, tiled_brick_pos.x+7.0*tiled_brick_pos.y);\n"
        "}\n"
        "\n"
        "vec4 oldbricks_uneven(vec2 uv, int iterations, float min_size, float randomness, float seed) {\n"
        "\tvec2 a = vec2(0.0);\n"
        "\tvec2 b = vec2(1.0);\n"
        "\t\n"
        "\tfor (int i = 0; i < iterations; ++i) {\n"
        "\t\tvec2 size = b-a;\n"
        "\t\tif (max(size.x, size.y) < min_size) {\n"
        "\t\tbreak;\n"
        "\t\t}\n"
        "\t\tfloat x = rand(rand2(vec2(rand(a+b), seed)))*randomness+(1.0-randomness)*0.5;\n"
        "\t\tif (size.x > size.y) {\n"
        "\t\t\tx *= size.x;\n"
        "\t\t\tif (uv.x > a.x+x) {\n"
        "\t\t\t\ta.x += x;\n"
        "\t\t\t} else {\n"
        "\t\t\t\tb.x = a.x + x;\n"
        "\t\t\t}\n"
        "\t\t} else {\n"
        "\t\t\tx *= size.y;\n"
        "\t\t\tif (uv.y > a.y+x) {\n"
        "\t\t\t\ta.y += x;\n"
        "\t\t\t} else {\n"
        "\t\t\t\tb.y = a.y + x;\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn vec4(a, b);\n"
        "}\n";
    d.code =
        "vec4 $(name_uv)_rect = oldbricks_uneven($uv, int($iterations), $min_size, $randomness, float($seed));\n"
        "vec4 $(name_uv) = oldbrick2($uv, $(name_uv)_rect.xy, $(name_uv)_rect.zw, $mortar*$mortar_map($uv), $round*$round_map($uv), max(0.00001, $bevel*$bevel_map($uv)));\n";
    add_output(d, Value_type::grayscale, "$(name_uv).x"); // Bricks pattern
    add_output(d, Value_type::rgb, "rand3(fract($(name_uv)_rect.xy)+rand2(vec2(float($seed))))"); // Random color
    add_output(d, Value_type::grayscale, "$(name_uv).y"); // Position.x
    add_output(d, Value_type::grayscale, "$(name_uv).z"); // Position.y
    add_output(d, Value_type::rgb, "oldbrick_uv($uv, $(name_uv)_rect.xy, $(name_uv)_rect.zw, float($seed))"); // Brick UV
    add_output(d, Value_type::rgb, "oldbrick_corner_uv($uv, $(name_uv)_rect.xy, $(name_uv)_rect.zw, $mortar*$mortar_map($uv), $corner, float($seed))"); // Corner UV
    add_output(d, Value_type::grayscale, "0.5*(sign($(name_uv)_rect.z-$(name_uv)_rect.x-$(name_uv)_rect.w+$(name_uv)_rect.y)+1.0)"); // Direction
    return d;
}

// FBM - ported from Material Maker fbm.mmg (MIT).
auto build_fbm_legacy() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "fbm_legacy";
    d.label    = "FBM (fbm.mmg)";
    d.category = "Legacy";
    add_enum(
        d, "noise", "Noise",
        {
            Enum_value{"Value", "value"},
            Enum_value{"Perlin", "perlin"},
            Enum_value{"Cellular", "cellular"},
            Enum_value{"Cellular 2", "cellular2"},
            Enum_value{"Cellular 3", "cellular3"},
            Enum_value{"Cellular 4", "cellular4"},
            Enum_value{"Cellular 5", "cellular5"},
            Enum_value{"Cellular 6", "cellular6"}
        },
        0
    );
    add_float(d, "scale_x", "Scale X", 2.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "scale_y", "Scale Y", 2.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "folds", "Folds", 0.0f, 0.0f, 5.0f, 1.0f);
    add_float(d, "iterations", "Iterations", 5.0f, 1.0f, 10.0f, 1.0f);
    add_float(d, "persistence", "Persistence", 0.5f, 0.0f, 1.0f, 0.01f);
    d.global =
        "float oldfbm_value(vec2 coord, vec2 size, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat p00 = rand(mod(o, size));\n"
        "\tfloat p01 = rand(mod(o + vec2(0.0, 1.0), size));\n"
        "\tfloat p10 = rand(mod(o + vec2(1.0, 0.0), size));\n"
        "\tfloat p11 = rand(mod(o + vec2(1.0, 1.0), size));\n"
        "\tvec2 t = f * f * (3.0 - 2.0 * f);\n"
        "\treturn mix(mix(p00, p10, t.x), mix(p01, p11, t.x), t.y);\n"
        "}\n"
        "\n"
        "float oldfbm_perlin(vec2 coord, vec2 size, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat a00 = rand(mod(o, size)) * 6.28318530718;\n"
        "\tfloat a01 = rand(mod(o + vec2(0.0, 1.0), size)) * 6.28318530718;\n"
        "\tfloat a10 = rand(mod(o + vec2(1.0, 0.0), size)) * 6.28318530718;\n"
        "\tfloat a11 = rand(mod(o + vec2(1.0, 1.0), size)) * 6.28318530718;\n"
        "\tvec2 v00 = vec2(cos(a00), sin(a00));\n"
        "\tvec2 v01 = vec2(cos(a01), sin(a01));\n"
        "\tvec2 v10 = vec2(cos(a10), sin(a10));\n"
        "\tvec2 v11 = vec2(cos(a11), sin(a11));\n"
        "\tfloat p00 = dot(v00, f);\n"
        "\tfloat p01 = dot(v01, f - vec2(0.0, 1.0));\n"
        "\tfloat p10 = dot(v10, f - vec2(1.0, 0.0));\n"
        "\tfloat p11 = dot(v11, f - vec2(1.0, 1.0));\n"
        "\tvec2 t = f * f * (3.0 - 2.0 * f);\n"
        "\treturn 0.5 + mix(mix(p00, p10, t.x), mix(p01, p11, t.x), t.y);\n"
        "}\n"
        "\n"
        "float oldfbm_perlinabs(vec2 coord, vec2 size, float seed) {\n"
        "\treturn abs(2.0*oldfbm_perlin(coord, size, seed)-1.0);\n"
        "}\n"
        "\n"
        "float oldfbm_cellular(vec2 coord, vec2 size, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size)) + vec2(x, y);\n"
        "\t\t\tfloat dist = sqrt((f - node).x * (f - node).x + (f - node).y * (f - node).y);\n"
        "\t\t\tmin_dist = min(min_dist, dist);\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist;\n"
        "}\n"
        "\n"
        "float oldfbm_cellular2(vec2 coord, vec2 size, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist1 = 2.0;\n"
        "\tfloat min_dist2 = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size)) + vec2(x, y);\n"
        "\t\t\tfloat dist = sqrt((f - node).x * (f - node).x + (f - node).y * (f - node).y);\n"
        "\t\t\tif (min_dist1 > dist) {\n"
        "\t\t\t\tmin_dist2 = min_dist1;\n"
        "\t\t\t\tmin_dist1 = dist;\n"
        "\t\t\t} else if (min_dist2 > dist) {\n"
        "\t\t\t\tmin_dist2 = dist;\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist2-min_dist1;\n"
        "}\n"
        "\n"
        "float oldfbm_cellular3(vec2 coord, vec2 size, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size))*0.5 + vec2(x, y);\n"
        "\t\t\tfloat dist = abs((f - node).x) + abs((f - node).y);\n"
        "\t\t\tmin_dist = min(min_dist, dist);\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist;\n"
        "}\n"
        "\n"
        "float oldfbm_cellular4(vec2 coord, vec2 size, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist1 = 2.0;\n"
        "\tfloat min_dist2 = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size))*0.5 + vec2(x, y);\n"
        "\t\t\tfloat dist = abs((f - node).x) + abs((f - node).y);\n"
        "\t\t\tif (min_dist1 > dist) {\n"
        "\t\t\t\tmin_dist2 = min_dist1;\n"
        "\t\t\t\tmin_dist1 = dist;\n"
        "\t\t\t} else if (min_dist2 > dist) {\n"
        "\t\t\t\tmin_dist2 = dist;\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist2-min_dist1;\n"
        "}\n"
        "\n"
        "float oldfbm_cellular5(vec2 coord, vec2 size, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size)) + vec2(x, y);\n"
        "\t\t\tfloat dist = max(abs((f - node).x), abs((f - node).y));\n"
        "\t\t\tmin_dist = min(min_dist, dist);\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist;\n"
        "}\n"
        "\n"
        "float oldfbm_cellular6(vec2 coord, vec2 size, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist1 = 2.0;\n"
        "\tfloat min_dist2 = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size)) + vec2(x, y);\n"
        "\t\t\tfloat dist = max(abs((f - node).x), abs((f - node).y));\n"
        "\t\t\tif (min_dist1 > dist) {\n"
        "\t\t\t\tmin_dist2 = min_dist1;\n"
        "\t\t\t\tmin_dist1 = dist;\n"
        "\t\t\t} else if (min_dist2 > dist) {\n"
        "\t\t\t\tmin_dist2 = dist;\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist2-min_dist1;\n"
        "}\n";
    d.instance =
        "float $(name)_fbm(vec2 coord, vec2 size, int folds, int octaves, float persistence, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = oldfbm_$noise(coord*size, size, seed);\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= 2.0;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n";
    add_output(d, Value_type::grayscale, "$(name)_fbm($(uv), vec2($(scale_x), $(scale_y)), int($(folds)), int($(iterations)), $(persistence), float($(seed)))"); // Output
    return d;
}

// FBM Noise - ported from Material Maker fbm2.mmg (MIT).
auto build_fbm2() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "fbm2";
    d.label    = "FBM Noise (fbm2.mmg)";
    d.category = "Legacy";
    add_input(d, "offset_in", Value_type::grayscale, "$offset");
    add_enum(
        d, "noise", "Noise",
        {
            Enum_value{"Value", "value"},
            Enum_value{"Perlin", "perlin"},
            Enum_value{"Simplex", "simplex"},
            Enum_value{"Cellular", "cellular"},
            Enum_value{"Cellular 2", "cellular2"},
            Enum_value{"Cellular 3", "cellular3"},
            Enum_value{"Cellular 4", "cellular4"},
            Enum_value{"Cellular 5", "cellular5"},
            Enum_value{"Cellular 6", "cellular6"},
            Enum_value{"Voronoise", "voronoise"}
        },
        9
    );
    add_float(d, "scale_x", "Scale X", 2.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "scale_y", "Scale Y", 2.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "folds", "Folds", 0.0f, 0.0f, 5.0f, 1.0f);
    add_float(d, "iterations", "Iterations", 5.0f, 1.0f, 10.0f, 1.0f);
    add_float(d, "persistence", "Persistence", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "offset", "Offset", 0.0f, 0.0f, 1.0f, 0.01f);
    d.global =
        "float old_value_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat p00 = rand(mod(o, size));\n"
        "\tfloat p01 = rand(mod(o + vec2(0.0, 1.0), size));\n"
        "\tfloat p10 = rand(mod(o + vec2(1.0, 0.0), size));\n"
        "\tfloat p11 = rand(mod(o + vec2(1.0, 1.0), size));\n"
        "\tp00 = sin(p00 * 6.28318530718 + offset * 6.28318530718) / 2.0 + 0.5;\n"
        "\tp01 = sin(p01 * 6.28318530718 + offset * 6.28318530718) / 2.0 + 0.5;\n"
        "\tp10 = sin(p10 * 6.28318530718 + offset * 6.28318530718) / 2.0 + 0.5;\n"
        "\tp11 = sin(p11 * 6.28318530718 + offset * 6.28318530718) / 2.0 + 0.5;\n"
        "\tvec2 t =  f * f * f * (f * (f * 6.0 - 15.0) + 10.0);\n"
        "\treturn mix(mix(p00, p10, t.x), mix(p01, p11, t.x), t.y);\n"
        "}\n"
        "\n"
        "float old_fbm_2d_value(vec2 coord, vec2 size, int folds, int octaves, float persistence, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = old_value_noise_2d(coord*size, size, offset, seed);\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= 2.0;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float old_perlin_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat a00 = rand(mod(o, size)) * 6.28318530718 + offset * 6.28318530718;\n"
        "\tfloat a01 = rand(mod(o + vec2(0.0, 1.0), size)) * 6.28318530718 + offset * 6.28318530718;\n"
        "\tfloat a10 = rand(mod(o + vec2(1.0, 0.0), size)) * 6.28318530718 + offset * 6.28318530718;\n"
        "\tfloat a11 = rand(mod(o + vec2(1.0, 1.0), size)) * 6.28318530718 + offset * 6.28318530718;\n"
        "\tvec2 v00 = vec2(cos(a00), sin(a00));\n"
        "\tvec2 v01 = vec2(cos(a01), sin(a01));\n"
        "\tvec2 v10 = vec2(cos(a10), sin(a10));\n"
        "\tvec2 v11 = vec2(cos(a11), sin(a11));\n"
        "\tfloat p00 = dot(v00, f);\n"
        "\tfloat p01 = dot(v01, f - vec2(0.0, 1.0));\n"
        "\tfloat p10 = dot(v10, f - vec2(1.0, 0.0));\n"
        "\tfloat p11 = dot(v11, f - vec2(1.0, 1.0));\n"
        "\tvec2 t =  f * f * f * (f * (f * 6.0 - 15.0) + 10.0);\n"
        "\treturn 0.5 + mix(mix(p00, p10, t.x), mix(p01, p11, t.x), t.y);\n"
        "}\n"
        "\n"
        "float old_fbm_2d_perlin(vec2 coord, vec2 size, int folds, int octaves, float persistence, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = old_perlin_noise_2d(coord*size, size, offset, seed);\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= 2.0;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float old_perlinabs_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\treturn abs(2.0*old_perlin_noise_2d(coord, size, offset, seed)-1.0);\n"
        "}\n"
        "\n"
        "float old_fbm_2d_perlinabs(vec2 coord, vec2 size, int folds, int octaves, float persistence, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = old_perlinabs_noise_2d(coord*size, size, offset, seed);\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= 2.0;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float old_fbm_2d_mod289(float x) {\n"
        "\treturn x - floor(x * (1.0 / 289.0)) * 289.0;\n"
        "}\n"
        "\n"
        "float old_fbm_2d_permute(float x) {\n"
        "\treturn old_fbm_2d_mod289(((x * 34.0) + 1.0) * x);\n"
        "}\n"
        "\n"
        "vec2 old_fbm_2d_rgrad2(vec2 p, float rot, float seed) {\n"
        "\tfloat u = old_fbm_2d_permute(old_fbm_2d_permute(p.x) + p.y) * 0.0243902439 + rot; // Rotate by shift\n"
        "\tu = fract(u) * 6.28318530718; // 2*pi\n"
        "\treturn vec2(cos(u), sin(u));\n"
        "}\n"
        "\n"
        "float old_simplex_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tcoord *= 2.0; // needed for it to tile\n"
        "\tcoord += rand2(vec2(seed, 1.0-seed)) + size;\n"
        "\tsize *= 2.0; // needed for it to tile\n"
        "\tcoord.y += 0.001;\n"
        "\tvec2 uv = vec2(coord.x + coord.y*0.5, coord.y);\n"
        "\tvec2 i0 = floor(uv);\n"
        "\tvec2 f0 = fract(uv);\n"
        "\tvec2 i1 = (f0.x > f0.y) ? vec2(1.0, 0.0) : vec2(0.0, 1.0);\n"
        "\tvec2 p0 = vec2(i0.x - i0.y * 0.5, i0.y);\n"
        "\tvec2 p1 = vec2(p0.x + i1.x - i1.y * 0.5, p0.y + i1.y);\n"
        "\tvec2 p2 = vec2(p0.x + 0.5, p0.y + 1.0);\n"
        "\ti1 = i0 + i1;\n"
        "\tvec2 i2 = i0 + vec2(1.0, 1.0);\n"
        "\tvec2 d0 = coord - p0;\n"
        "\tvec2 d1 = coord - p1;\n"
        "\tvec2 d2 = coord - p2;\n"
        "\tvec3 xw = mod(vec3(p0.x, p1.x, p2.x), size.x);\n"
        "\tvec3 yw = mod(vec3(p0.y, p1.y, p2.y), size.y);\n"
        "\tvec3 iuw = xw + 0.5 * yw;\n"
        "\tvec3 ivw = yw;\n"
        "\tvec2 g0 = old_fbm_2d_rgrad2(vec2(iuw.x, ivw.x), offset, seed);\n"
        "\tvec2 g1 = old_fbm_2d_rgrad2(vec2(iuw.y, ivw.y), offset, seed);\n"
        "\tvec2 g2 = old_fbm_2d_rgrad2(vec2(iuw.z, ivw.z), offset, seed);\n"
        "\tvec3 w = vec3(dot(g0, d0), dot(g1, d1), dot(g2, d2));\n"
        "\tvec3 t = 0.8 - vec3(dot(d0, d0), dot(d1, d1), dot(d2, d2));\n"
        "\tt = max(t, vec3(0.0));\n"
        "\tvec3 t2 = t * t;\n"
        "\tvec3 t4 = t2 * t2;\n"
        "\tfloat n = dot(t4, w);\n"
        "\treturn 0.5 + 5.5 * n;\n"
        "}\n"
        "\n"
        "float old_fbm_2d_simplex(vec2 coord, vec2 size, int folds, int octaves, float persistence, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = old_simplex_noise_2d(coord*size, size, offset, seed);\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= 2.0;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float old_cellular_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 neighbor = vec2(float(x),float(y));\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size)) + vec2(x, y);\n"
        "\t\t\tnode =  0.5 + 0.25 * sin(offset * 6.28318530718 + 6.28318530718 * node);\n"
        "\t\t\tvec2 diff = neighbor + node - f;\n"
        "\t\t\tfloat dist = length(diff);\n"
        "\t\t\tmin_dist = min(min_dist, dist);\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist;\n"
        "}\n"
        "\n"
        "float old_fbm_2d_cellular(vec2 coord, vec2 size, int folds, int octaves, float persistence, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = old_cellular_noise_2d(coord*size, size, offset, seed);\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= 2.0;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float old_cellular2_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist1 = 2.0;\n"
        "\tfloat min_dist2 = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 neighbor = vec2(float(x),float(y));\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size)) + vec2(x, y);\n"
        "\t\t\tnode = 0.5 + 0.25 * sin(offset * 6.28318530718 + 6.28318530718*node);\n"
        "\t\t\tvec2 diff = neighbor + node - f;\n"
        "\t\t\tfloat dist = length(diff);\n"
        "\t\t\tif (min_dist1 > dist) {\n"
        "\t\t\t\tmin_dist2 = min_dist1;\n"
        "\t\t\t\tmin_dist1 = dist;\n"
        "\t\t\t} else if (min_dist2 > dist) {\n"
        "\t\t\t\tmin_dist2 = dist;\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist2-min_dist1;\n"
        "}\n"
        "\n"
        "float old_fbm_2d_cellular2(vec2 coord, vec2 size, int folds, int octaves, float persistence, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = old_cellular2_noise_2d(coord*size, size, offset, seed);\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= 2.0;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float old_cellular3_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 neighbor = vec2(float(x),float(y));\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size)) + vec2(x, y);\n"
        "\t\t\tnode = 0.5 + 0.25 * sin(offset * 6.28318530718 + 6.28318530718*node);\n"
        "\t\t\tvec2 diff = neighbor + node - f;\n"
        "\t\t\tfloat dist = abs((diff).x) + abs((diff).y);\n"
        "\t\t\tmin_dist = min(min_dist, dist);\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist;\n"
        "}\n"
        "\n"
        "float old_fbm_2d_cellular3(vec2 coord, vec2 size, int folds, int octaves, float persistence, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = old_cellular3_noise_2d(coord*size, size, offset, seed);\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= 2.0;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float old_cellular4_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist1 = 2.0;\n"
        "\tfloat min_dist2 = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 neighbor = vec2(float(x),float(y));\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size)) + vec2(x, y);\n"
        "\t\t\tnode = 0.5 + 0.25 * sin(offset * 6.28318530718 + 6.28318530718*node);\n"
        "\t\t\tvec2 diff = neighbor + node - f;\n"
        "\t\t\tfloat dist = abs((diff).x) + abs((diff).y);\n"
        "\t\t\tif (min_dist1 > dist) {\n"
        "\t\t\t\tmin_dist2 = min_dist1;\n"
        "\t\t\t\tmin_dist1 = dist;\n"
        "\t\t\t} else if (min_dist2 > dist) {\n"
        "\t\t\t\tmin_dist2 = dist;\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist2-min_dist1;\n"
        "}\n"
        "\n"
        "float old_fbm_2d_cellular4(vec2 coord, vec2 size, int folds, int octaves, float persistence, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = old_cellular4_noise_2d(coord*size, size, offset, seed);\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= 2.0;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float old_cellular5_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 neighbor = vec2(float(x),float(y));\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size)) + vec2(x, y);\n"
        "\t\t\tnode = 0.5 + 0.5 * sin(offset * 6.28318530718 + 6.28318530718*node);\n"
        "\t\t\tvec2 diff = neighbor + node - f;\n"
        "\t\t\tfloat dist = max(abs((diff).x), abs((diff).y));\n"
        "\t\t\tmin_dist = min(min_dist, dist);\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist;\n"
        "}\n"
        "\n"
        "float old_fbm_2d_cellular5(vec2 coord, vec2 size, int folds, int octaves, float persistence, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = old_cellular5_noise_2d(coord*size, size, offset, seed);\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= 2.0;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float old_cellular6_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist1 = 2.0;\n"
        "\tfloat min_dist2 = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 neighbor = vec2(float(x),float(y));\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size)) + vec2(x, y);\n"
        "\t\t\tnode = 0.5 + 0.25 * sin(offset * 6.28318530718 + 6.28318530718*node);\n"
        "\t\t\tvec2 diff = neighbor + node - f;\n"
        "\t\t\tfloat dist = max(abs((diff).x), abs((diff).y));\n"
        "\t\t\tif (min_dist1 > dist) {\n"
        "\t\t\t\tmin_dist2 = min_dist1;\n"
        "\t\t\t\tmin_dist1 = dist;\n"
        "\t\t\t} else if (min_dist2 > dist) {\n"
        "\t\t\t\tmin_dist2 = dist;\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist2-min_dist1;\n"
        "}\n"
        "\n"
        "float old_fbm_2d_cellular6(vec2 coord, vec2 size, int folds, int octaves, float persistence, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = old_cellular6_noise_2d(coord*size, size, offset, seed);\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= 2.0;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "// MIT License Inigo Quilez - https://www.shadertoy.com/view/Xd23Dh\n"
        "float old_voronoise_noise_2d( vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 i = floor(coord) + rand2(vec2(seed, 1.0-seed)) + size;\n"
        "\tvec2 f = fract(coord);\n"
        "\t\n"
        "\tvec2 a = vec2(0.0);\n"
        "\t\n"
        "\t// At offset 0 a point stays in its cell: of the outer cells one side alone is in reach.\n" // Material Maker visits all 5 x 5
        "\tbool in_cell = (offset == 0.0);\n"
        "\tint count = in_cell ? 4 : 5;\n"
        "\tvec2 first = vec2((in_cell && (f.x >= 0.5)) ? -1.0 : -2.0, (in_cell && (f.y >= 0.5)) ? -1.0 : -2.0);\n"
        "\tfor( int y=0; y<count; y++ ) {\n"
        "\t\tfor( int x=0; x<count; x++ ) {\n"
        "\t\t\tvec2  g = first + vec2( float(x), float(y) );\n"
        "\t\t\tvec3  o = rand3( mod(i + g, size) + vec2(seed) );\n"
        "\t\t\to.xy += 0.25 * sin(offset * 6.28318530718 + 6.28318530718*o.xy);\n"
        "\t\t\tvec2  d = g - f + o.xy;\n"
        "\t\t\tfloat w = 1.0-smoothstep(0.0, 1.414, length(d));\n"
        "\t\t\ta += vec2(o.z*w,w);\n"
        "\t\t}\n"
        "\t}\n"
        "\t\n"
        "\treturn a.x/a.y;\n"
        "}\n"
        "\n"
        "float old_fbm_2d_voronoise(vec2 coord, vec2 size, int folds, int octaves, float persistence, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = old_voronoise_noise_2d(coord*size, size, offset, seed);\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= 2.0;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n";
    add_output(d, Value_type::grayscale, "old_fbm_2d_$noise($(uv), vec2($(scale_x), $(scale_y)), int($(folds)), int($(iterations)), $(persistence), $offset_in($uv), $(seed))"); // Output
    return d;
}

// Fill to Random Color         - ported from Material Maker fill_to_random_color.mmg (MIT).
auto build_fill_to_random_color() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "fill_to_random_color";
    d.label    = "Fill to Random Color (fill_to_random_color.mmg)";
    d.category = "Legacy";
    add_input(d, "in", Value_type::rgba, "vec4(0.0)");
    add_color(d, "edgecolor", "Edge Color", 1.0f, 1.0f, 1.0f, 1.0f);
    d.code =
        "vec4 $(name_uv)_bb = $in($uv);";
    add_output(d, Value_type::rgb, "mix($edgecolor.rgb, rand3(vec2(float($seed), rand(vec2(rand($(name_uv)_bb.xy), rand($(name_uv)_bb.zw))))), step(0.0000001, dot($(name_uv)_bb.zw, vec2(1.0))))"); // Output
    return d;
}

// Fill to Random Color         - ported from Material Maker fill_to_random_color2.mmg (MIT).
auto build_fill_to_random_color2() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "fill_to_random_color2";
    d.label    = "Fill to Random Color (fill_to_random_color2.mmg)";
    d.category = "Legacy";
    add_input(d, "in", Value_type::fill, "vec4(0.0)");
    add_color(d, "edgecolor", "Edge Color", 1.0f, 1.0f, 1.0f, 1.0f);
    d.code =
        "vec4 $(name_uv)_bb = $in($uv);";
    add_output(d, Value_type::rgb, "mix($edgecolor.rgb, rand3(vec2(float($seed), rand(vec2(rand($(name_uv)_bb.xy), rand($(name_uv)_bb.zw))))), step(0.0000001, dot($(name_uv)_bb.zw, vec2(1.0))))"); // Output
    return d;
}

// Japanese Glyphs - ported from Material Maker japanese_glyphs.mmg (MIT).
auto build_japanese_glyphs_legacy() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "japanese_glyphs_legacy";
    d.label    = "Japanese Glyphs (japanese_glyphs.mmg)";
    d.category = "Legacy";
    d.includes = {&mm_include_curve(), &mm_include_sdline2(), &mm_include_sdbox()};
    add_input(d, "bevel_map", Value_type::grayscale, "1.0");
    add_enum(
        d, "sys", "System",
        {
            Enum_value{"Hiragana", "h"},
            Enum_value{"Katakana", "k"}
        },
        0
    );
    add_float(d, "char", "Character", 1.0f, 1.0f, 46.0f, 1.0f);
    add_float(d, "scale", "Scale", 1.0f, 0.0f, 1.0f, 0.001f);
    add_float(d, "rad", "Radius", 0.025f, 0.0f, 1.0f, 0.001f);
    add_float(d, "gs", "Grid Size", 1.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "bevel", "Bevel", 0.01f, 0.0f, 1.0f, 0.001f);
    d.global =
        "float s(vec2 uv, vec2 A, vec2 B, vec2 C) { return abs(sdBezier(uv, A, B, C).y); }\n"
        "float l(vec2 uv, vec2 A, vec2 B) { return sdLine(uv, A, B).x; }\n"
        "float box(vec2 p, float r) { p = abs(p) - r; return step(max(p.x,p.y),0.0); }\n"
        "\n"
        "vec3 grid(vec2 p, int gs) {\n"
        "\tfloat g = float(gs);\n"
        "\tp += 0.5;\n"
        "\tvec2 a = floor(p*g)/vec2(g);\n"
        "\tp = fract(p*g) - 0.5;\n"
        "\tfloat c = g*(a.x+floor(1.0/g)) + a.y*g*g;\n"
        "\treturn vec3(p,c);\n"
        "}\n"
        "\n"
        "// Katakana\n"
        "\n"
        "float k1(vec2 uv) { // a\n"
        "\tfloat d = s(uv, vec2(0.084, -0.004), vec2(0.399, -0.195),vec2(0.26, -0.28));\n"
        "\td = min(d, s(uv, vec2(-0.278, 0.318), vec2(-0.009, 0.227),vec2(-0.021, -0.133)));\n"
        "\treturn min(d, l(uv, vec2(-0.31, -0.28), vec2(0.26, -0.28)));\n"
        "}\n"
        "\n"
        "float k2(vec2 uv) { // i\n"
        "\tfloat d = s(uv, vec2(0.264, -0.319), vec2(0, -0.051),vec2(-0.309, 0.045));\n"
        "\treturn min(d, l(uv, vec2(0.0385, 0.3155), vec2(0.0385, -0.126)));\n"
        "}\n"
        "\n"
        "float k3(vec2 uv) { // u\n"
        "\tfloat d = s(uv, vec2(0.289, -0.21), vec2(0.297, 0.234),vec2(-0.117, 0.324));\n"
        "\td = min(d, l(uv, vec2(0, -0.21), vec2(0, -0.3281)));\n"
        "\td = min(d, l(uv, vec2(-0.28, -0.21), vec2(0.289, -0.21)));\n"
        "\treturn min(d, l(uv, vec2(-0.28, 0), vec2(-0.28, -0.21)));\n"
        "}\n"
        "\n"
        "float k4(vec2 uv) { // e\n"
        "\tfloat d = l(uv, vec2(0.28, -0.25), vec2(-0.28, -0.25));\n"
        "\td = min(d, l(uv, vec2(0, -0.25), vec2(0, 0.25)));\n"
        "\treturn min(d, l(uv, vec2(0.34, 0.25), vec2(-0.34, 0.25)));\n"
        "}\n"
        "\n"
        "float k5(vec2 uv) { // o\n"
        "\tfloat d = s(uv, vec2(0.09, -0.19), vec2(-0.013, 0.065),vec2(-0.325, 0.228));\n"
        "\td = min(d, l(uv, vec2(0.12, -0.33), vec2(0.12, 0.33)));\n"
        "\treturn min(d, l(uv, vec2(-0.31, -0.19), vec2(0.31, -0.19)));\n"
        "}\n"
        "\n"
        "float k6(vec2 uv) { // ka\n"
        "\tfloat d = s(uv, vec2(-0.039, -0.334136), vec2(0.006, 0.105),vec2(-0.319, 0.302));\n"
        "\td = min(d, l(uv, vec2(-0.29, -0.19), vec2(0.28, -0.19)));\n"
        "\td = min(d, s(uv, vec2(0.246, 0.217), vec2(0.231, 0.325),vec2(0.054, 0.28)));\n"
        "\treturn min(d, l(uv, vec2(0.2469, 0.2153), vec2(0.28, -0.19)));\n"
        "}\n"
        "\n"
        "float k7(vec2 uv) { // ki\n"
        "\tfloat d = l(uv, vec2(0.07, 0.33), vec2(-0.07, -0.33));\n"
        "\td = min(d, l(uv, vec2(0.25, -0.23), vec2(-0.31, -0.14)));\n"
        "\treturn min(d, l(uv, vec2(0.31, 0), vec2(-0.33, 0.1)));\n"
        "}\n"
        "\n"
        "float k8(vec2 uv) { // ku\n"
        "\tfloat d = s(uv, vec2(-0.212, 0.319), vec2(0.281, 0.158),vec2(0.259, -0.22));\n"
        "\td = min(d, s(uv, vec2(-0.053, -0.328), vec2(-0.141, -0.11),vec2(-0.295, -0.023)));\n"
        "\treturn min(d, l(uv, vec2(0.2566, -0.22), vec2(-0.105, -0.2193)));\n"
        "}\n"
        "\n"
        "float k9(vec2 uv) { // ke\n"
        "\tfloat d = s(uv, vec2(-0.192, 0.319), vec2(0.136, 0.167),vec2(0.128, -0.189));\n"
        "\td = min(d, s(uv, vec2(-0.124, -0.332), vec2(-0.198, -0.131),vec2(-0.336, -0.01)));\n"
        "\treturn min(d, l(uv, vec2(0.3279, -0.19), vec2(-0.19, -0.19)));\n"
        "}\n"
        "\n"
        "float k10(vec2 uv) { // ko\n"
        "\tfloat d = l(uv, vec2(0.25, -0.24), vec2(-0.27, -0.24));\n"
        "\td = min(d, l(uv, vec2(0.25, -0.24), vec2(0.25, 0.25)));\n"
        "\treturn min(d, l(uv, vec2(-0.28, 0.25), vec2(0.25, 0.25)));\n"
        "}\n"
        "\n"
        "float k11(vec2 uv) { // sa\n"
        "\tfloat d = l(uv, vec2(-0.342, -0.1604), vec2(0.34, -0.16));\n"
        "\td = min(d, l(uv, vec2(-0.17, -0.33), vec2(-0.17, 0.0844)));\n"
        "\td = min(d, s(uv, vec2(0.17, -0.068), vec2(0.176, 0.287),vec2(-0.11, 0.315)));\n"
        "\treturn min(d, l(uv, vec2(0.17, -0.33), vec2(0.17, -0.03)));\n"
        "}\n"
        "\n"
        "float k12(vec2 uv) { // shi\n"
        "\tfloat d = s(uv, vec2(-0.22, -0.306), vec2(-0.117, -0.267),vec2(-0.03, -0.204));\n"
        "\td = min(d, s(uv, vec2(0.313, -0.153), vec2(0.177, 0.267),vec2(-0.273, 0.299)));\n"
        "\treturn min(d, s(uv, vec2(-0.289, -0.098), vec2(-0.154, -0.05),vec2(-0.087, 0.013)));\n"
        "}\n"
        "\n"
        "float k13(vec2 uv) { // su\n"
        "\tfloat d = s(uv, vec2(0.057, 0.044), vec2(0.195, 0.126),vec2(0.314, 0.286));\n"
        "\td = min(d, s(uv, vec2(0.221, -0.269), vec2(0.1, 0.14),vec2(-0.316, 0.288)));\n"
        "\treturn min(d, l(uv, vec2(-0.27, -0.27), vec2(0.22, -0.27)));\n"
        "}\n"
        "\n"
        "float k14(vec2 uv) { // se\n"
        "\tfloat d = s(uv, vec2(0.252, -0.182), vec2(0.41, -0.176),vec2(0.119, 0.078));\n"
        "\td = min(d, s(uv, vec2(-0.137, 0.15), vec2(-0.142, 0.352),vec2(0.278, 0.269)));\n"
        "\td = min(d, l(uv, vec2(-0.1353, -0.3247), vec2(-0.1373, 0.1509)));\n"
        "\treturn min(d, l(uv, vec2(-0.3301, -0.0978), vec2(0.2521, -0.1818)));\n"
        "}\n"
        "\n"
        "float k15(vec2 uv) { // so\n"
        "\tfloat d = s(uv, vec2(0.265, -0.28), vec2(0.257, 0.135),vec2(-0.194, 0.309));\n"
        "\treturn min(d, s(uv, vec2(-0.276, -0.285), vec2(-0.199, -0.188),vec2(-0.148, -0.033)));\n"
        "}\n"
        "\n"
        "float k16(vec2 uv) { // ta\n"
        "\tfloat d = s(uv, vec2(-0.212, 0.319), vec2(0.281, 0.158),vec2(0.259, -0.22));\n"
        "\td = min(d, s(uv, vec2(-0.053, -0.328), vec2(-0.141, -0.11),vec2(-0.295, -0.023)));\n"
        "\td = min(d, l(uv, vec2(0.2575, -0.22), vec2(-0.1038, -0.2193)));\n"
        "\treturn min(d, s(uv, vec2(-0.102, -0.058), vec2(0.028, 0.025),vec2(0.126, 0.132)));\n"
        "}\n"
        "\n"
        "float k17(vec2 uv) { // chi\n"
        "\tfloat d = s(uv, vec2(-0.269, -0.23), vec2(0.044, -0.237),vec2(0.265, -0.316));\n"
        "\td = min(d, l(uv, vec2(0.338, -0.04), vec2(-0.3238, -0.04)));\n"
        "\td = min(d, s(uv, vec2(-0.213, 0.324), vec2(0.044, 0.229),vec2(0.04, -0.038)));\n"
        "\treturn min(d, l(uv, vec2(0.04, -0.258), vec2(0.04, -0.0363)));\n"
        "}\n"
        "\n"
        "float k18(vec2 uv) { // tsu\n"
        "\tfloat d = s(uv, vec2(-0.175, 0.296), vec2(0.228, 0.222),vec2(0.292, -0.271));\t\n"
        "\td = min(d, s(uv, vec2(-0.071, -0.297), vec2(0, -0.144),vec2(0.013, -0.068)));\n"
        "\treturn min(d, s(uv, vec2(-0.29, -0.253), vec2(-0.222, -0.11),vec2(-0.204, -0.032)));\n"
        "}\n"
        "\n"
        "float k19(vec2 uv) { // te\n"
        "\tfloat d = l(uv, vec2(-0.25, -0.29), vec2(0.25, -0.29));\n"
        "\td = min(d, l(uv, vec2(-0.33, -0.0704), vec2(0.33, -0.07)));\n"
        "\treturn min(d, s(uv, vec2(-0.225, 0.32), vec2(0.029, 0.261),vec2(0.03, -0.068)));\n"
        "}\n"
        "\n"
        "float k20(vec2 uv) { // to\n"
        "\tfloat d = s (uv, vec2(-0.159, -0.093), vec2(0.104, -0.02),vec2(0.294, 0.08));\n"
        "\treturn min(d, l(uv, vec2(-0.16, -0.3254), vec2(-0.16, 0.32)));\n"
        "}\n"
        "\n"
        "float k21(vec2 uv) { // na\n"
        "\tfloat d = s(uv, vec2(-0.252, 0.32), vec2(0.045, 0.253),vec2(0.039, -0.118));\n"
        "\td = min(d, l(uv, vec2(0.039, -0.1141), vec2(0.0393, -0.33)));\n"
        "\td = min(d, l(uv, vec2(-0.32, -0.12), vec2(0.33, -0.12)));\n"
        "\treturn d;\n"
        "}\n"
        "\n"
        "float k22(vec2 uv) { // ni\n"
        "\tfloat d = l(uv, vec2(-0.24, -0.23), vec2(0.25, -0.23));\n"
        "\td = min(d, l(uv, vec2(-0.33, 0.24), vec2(0.33, 0.24)));\n"
        "\treturn d;\n"
        "}\n"
        "\n"
        "float k23(vec2 uv) { // nu\n"
        "\tfloat d = s(uv, vec2(-0.268, 0.311), vec2(0.178, 0.145),vec2(0.266, -0.28));\n"
        "\td = min(d, s(uv, vec2(-0.143, -0.092), vec2(0.125, 0.079),vec2(0.253, 0.23)));\n"
        "\treturn min(d, l(uv, vec2(-0.2553, -0.28), vec2(0.2661, -0.28)));\n"
        "}\n"
        "\n"
        "float k24(vec2 uv) { // ne\n"
        "\tfloat d = l(uv, vec2(0, -0.2201), vec2(0, -0.35));\n"
        "\td = min(d, l(uv, vec2(0, 0.0031), vec2(0, 0.34)));\n"
        "\td = min(d, s(uv, vec2(-0.327, 0.144), vec2(0.134, -0.013),vec2(0.25, -0.219)));\n"
        "\td = min(d, s(uv, vec2(0.333, 0.161), vec2(0.125, 0.041),vec2(0, 0.005)));\n"
        "\treturn min(d, l(uv, vec2(-0.27, -0.22), vec2(0.25, -0.22)));\n"
        "}\n"
        "\n"
        "float k25(vec2 uv) { // no\n"
        "\treturn s(uv, vec2(-0.284, 0.284), vec2(0.19, 0.094),vec2(0.24, -0.294));\n"
        "}\n"
        "\n"
        "float k26(vec2 uv) { // ha\n"
        "\tuv.x = -abs(uv.x);\n"
        "\treturn s(uv, vec2(-0.329, 0.271), vec2(-0.178, 0.12946),vec2(-0.148, -0.283));\n"
        "}\n"
        "\n"
        "float k27(vec2 uv) { // hi\n"
        "\tfloat d = s(uv, vec2(0.269, 0.262), vec2(-0.208, 0.326),vec2(-0.21, 0.18));\n"
        "\td = min(d, s(uv, vec2(-0.212, -0.049), vec2(0.057, -0.09),vec2(0.235, -0.186)));\n"
        "\treturn min(d, l(uv, vec2(-0.2159, -0.3062), vec2(-0.21, 0.18)));\n"
        "}\n"
        "\n"
        "float k28(vec2 uv) { // fu\n"
        "\tfloat d = s(uv, vec2(-0.193, 0.302), vec2(0.298, 0.141),vec2(0.28, -0.27));\n"
        "\treturn min(d, l(uv, vec2(-0.28, -0.27), vec2(0.28, -0.27)));\n"
        "}\n"
        "\n"
        "float k29(vec2 uv) { // he\n"
        "\tfloat d = l(uv, vec2(-0.0793, -0.222), vec2(0.3384, 0.2195));\n"
        "\treturn min(d, l(uv, vec2(-0.0793, -0.222), vec2(-0.3366, 0.0766)));\n"
        "}\n"
        "\n"
        "float k30(vec2 uv) { // ho\n"
        "\tfloat d = l(uv, vec2(0, -0.33), vec2(0, 0.32));\n"
        "\td = min(d, l(uv, vec2(-0.33, -0.21), vec2(0.33, -0.21)));\n"
        "\tuv.x = -abs(uv.x);\n"
        "\treturn min(d, s(uv, vec2(-0.328, 0.249), vec2(-0.215, 0.059),vec2(-0.208, -0.047)));\n"
        "}\n"
        "\n"
        "float k31(vec2 uv) { // ma\n"
        "\tfloat d = s(uv, vec2(0.31, -0.25), vec2(0.311, -0.135),vec2(-0.024, 0.136));\n"
        "\td = min(d, s(uv, vec2(0.115, 0.314), vec2(-0.009, 0.136),vec2(-0.208, -0.047)));\n"
        "\treturn min(d, l(uv, vec2(-0.32, -0.25), vec2(0.31, -0.25)));\n"
        "}\n"
        "\n"
        "float k32(vec2 uv) { // mi\n"
        "\tfloat d = s(uv, vec2(-0.211, -0.303), vec2(0.055, -0.276),vec2(0.249, -0.215));\n"
        "\td = min(d, s(uv, vec2(0.219, 0.019), vec2(-0.017, -0.05),vec2(-0.228, -0.072)));\n"
        "\treturn min(d, s(uv, vec2(0.27, 0.309), vec2(-0.017, 0.211),vec2(-0.288, 0.174)));\n"
        "}\n"
        "\n"
        "float k33(vec2 uv) { // mu\n"
        "\tfloat d = s(uv, vec2(-0.335, 0.265), vec2(0.068, 0.262),vec2(0.287, 0.198));\n"
        "\td = min(d, s(uv, vec2(-0.244, 0.264), vec2(-0.139, 0.064),vec2(-0.021, -0.331)));\n"
        "\treturn min(d, s(uv, vec2(0.33, 0.304), vec2(0.253, 0.09),vec2(0.128, -0.094)));\n"
        "}\n"
        "\n"
        "float k34(vec2 uv) { // me\n"
        "\tfloat d = s(uv, vec2(-0.283, 0.293), vec2(0.069, 0.165),vec2(0.219, -0.315));\n"
        "\treturn min(d, s(uv, vec2(-0.19, -0.191), vec2(0.076, -0.021),vec2(0.258, 0.211)));\n"
        "}\n"
        "\n"
        "float k35(vec2 uv) { // mo\n"
        "\tfloat d = l(uv, vec2(-0.28, -0.28), vec2(0.28, -0.28));\n"
        "\td = min(d, s(uv, vec2(-0.07, 0.171), vec2(-0.077, 0.351),vec2(0.32, 0.267)));\n"
        "\td = min(d, l(uv, vec2(-0.07, -0.28), vec2(-0.07, 0.17)));\n"
        "\treturn min(d, l(uv, vec2(-0.32, -0.04), vec2(0.33, -0.04)));\n"
        "}\n"
        "\n"
        "float k36(vec2 uv) { // ya\n"
        "\tfloat d = l(uv, vec2(-0.1546, -0.3368), vec2(-0.0156, 0.3389));\n"
        "\td = min(d, s(uv, vec2(0.107, 0.07), vec2(0.41, -0.144),vec2(0.265, -0.222)));\n"
        "\treturn min(d,l(uv, vec2(-0.325, -0.1285), vec2(0.2631, -0.2219)));\n"
        "}\n"
        "\n"
        "float k37(vec2 uv) { // yu\n"
        "\tfloat d = s(uv, vec2(0.103, 0.239), vec2(0.216, -0.251),vec2(0.143, -0.248));\n"
        "\td = min(d, l(uv, vec2(-0.26, -0.25), vec2(0.1425, -0.248)));\n"
        "\treturn min(d, l(uv, vec2(-0.33, 0.24), vec2(0.34, 0.24)));\n"
        "}\n"
        "\n"
        "float k38(vec2 p) { // yo\n"
        "\tconst vec2 a = vec2(0);\n"
        "\tconst float b = 0.25;\n"
        "\tfloat c = abs(p.y)-0.25;\n"
        "\n"
        "\tfloat d = length(max(vec2(abs(c),p.x-b),a));\n"
        "\tfloat d1 = min(d, length(max(vec2(abs(p.y),p.x-b),a)));\n"
        "\td = min(d, length(max(vec2(abs(p.x-b),c),a)));\n"
        "\td = length(max(vec2(d,-p.x-0.25),a));\n"
        "\treturn min(d,length(max(vec2(d1,-p.x-0.22),a)));\n"
        "}\n"
        "\n"
        "float k39(vec2 uv) { // ra\n"
        "\tfloat d = s(uv, vec2(0.27, -0.1), vec2(0.264, 0.221),vec2(-0.159, 0.319));\n"
        "\td = min(d, l(uv, vec2(-0.3, -0.1), vec2(0.27, -0.1)));\n"
        "\treturn min(d, l(uv, vec2(-0.23, -0.3), vec2(0.23, -0.3)));\n"
        "}\n"
        "\n"
        "float k40(vec2 uv) { // ri\n"
        "\tfloat d = l(uv, vec2(-0.21, -0.31), vec2(-0.21, 0.06));\n"
        "\td = min(d, s(uv, vec2(0.21, -0.07), vec2(0.218, 0.254),vec2(-0.148, 0.317)));\n"
        "\treturn min(d, l(uv, vec2(0.21, -0.31), vec2(0.21, -0.07)));\n"
        "}\n"
        "\n"
        "float k41(vec2 uv) { // ru\n"
        "\tfloat d = s(uv, vec2(0.05, 0.237), vec2(0.109, 0.416),vec2(0.354, 0.052));\n"
        "\td = min(d, s(uv, vec2(-0.169, -0.301), vec2(-0.144, 0.2),vec2(-0.322, 0.317)));\n"
        "\treturn min(d, l(uv, vec2(0.05, -0.31), vec2(0.05, 0.2371)));\n"
        "}\n"
        "\n"
        "float k42(vec2 uv) { // re\n"
        "\tfloat d = s(uv, vec2(-0.21, 0.237), vec2(-0.216, 0.348),vec2(0.003, 0.26));\n"
        "\td = min(d, s(uv, vec2(0, 0.261), vec2(0.171, 0.192),vec2(0.322, -0.021)));\n"
        "\treturn min(d, l(uv, vec2(-0.21, -0.31), vec2(-0.21, 0.2371)));\n"
        "}\n"
        "\n"
        "float k43(vec2 uv) { // ro\n"
        "\treturn abs(sd_box(uv ,vec2(0.25,0.25)));\n"
        "}\n"
        "\n"
        "float k44(vec2 uv) { // wa\n"
        "\tfloat d = l(uv, vec2(-0.271, -0.28), vec2(-0.271, -0.04));\n"
        "\td = min(d, s(uv, vec2(0.28, -0.28), vec2(0.303, 0.193),vec2(-0.115, 0.313)));\n"
        "\treturn min(d, l(uv, vec2(-0.271, -0.28), vec2(0.28, -0.28)));\n"
        "}\n"
        "\n"
        "float k45(vec2 uv) { // wo\n"
        "\treturn min(l(uv, vec2(-0.255, -0.058), vec2(0.25, -0.058)),k28(uv));\n"
        "}\n"
        "\n"
        "float k46(vec2 uv) { // n\n"
        "\tfloat d = s(uv, vec2(0.313, -0.196), vec2(0.221, 0.217),vec2(-0.267, 0.279));\n"
        "\treturn min(d, s(uv, vec2(-0.078, -0.099), vec2(-0.14, -0.181),vec2(-0.273, -0.268)));\n"
        "}\n"
        "\n"
        "// Hiragana\n"
        "\n"
        "float h1(vec2 uv) { // a\n"
        "\tfloat d = s(uv, vec2(-0.175, 0.287), vec2(-0.318, 0.318),vec2(-0.306, 0.19));\n"
        "\td = min(d, s(uv, vec2(-0.306, 0.189), vec2(-0.266, -0.062),vec2(0.044, -0.082)));\n"
        "\td = min(d, s(uv, vec2(0.044, -0.082), vec2(0.264, -0.083),vec2(0.297, 0.071)));\n"
        "\td = min(d, s(uv, vec2(-0.175, 0.287), vec2(0.013, 0.225),vec2(0.105, -0.135)));\n"
        "\td = min(d, s(uv, vec2(-0.292, -0.237), vec2(0.022, -0.228),vec2(0.243, -0.266)));\n"
        "\td = min(d, s(uv, vec2(-0.097, -0.348), vec2(-0.131, 0.113),vec2(-0.035, 0.28)));\n"
        "\treturn min(d, s(uv, vec2(0.033, 0.333), vec2(0.333, 0.299),vec2(0.297, 0.071)));\n"
        "}\n"
        "\n"
        "float h2(vec2 uv) { // i\n"
        "\tfloat d = s(uv, vec2(-0.121, 0.271), vec2(-0.309, 0.317),vec2(-0.292, -0.274));\n"
        "\td = min(d, s(uv, vec2(0.319, 0.198), vec2(0.304, -0.062),vec2(0.175, -0.231)));\n"
        "\treturn min(d, s(uv, vec2(-0.121, 0.271), vec2(-0.037, 0.246),vec2(-0.028, 0.084)));\n"
        "}\n"
        "\n"
        "float h3(vec2 uv) { // u\n"
        "\tfloat d = s(uv, vec2(0.217, 0.143), vec2(0.12, 0.291),vec2(-0.129, 0.314));\n"
        "\td = min(d, s(uv, vec2(0.198, -0.084), vec2(0.306, -0.01),vec2(0.218, 0.141)));\n"
        "\td = min(d, s(uv, vec2(-0.195, -0.327), vec2(-0.037, -0.298),vec2(0.175, -0.283)));\n"
        "\treturn min(d, s(uv, vec2(0.197, -0.085), vec2(0.072, -0.162),vec2(-0.274, -0.065)));\n"
        "}\n"
        "\n"
        "float h4(vec2 uv) { // e\n"
        "\tfloat d = s(uv, vec2(0.093, 0.171), vec2(0.101, 0.386),vec2(0.345, 0.277));\n"
        "\td = min(d, s(uv, vec2(0.093, 0.17), vec2(0.081, -0.032),vec2(-0.311, 0.298)));\n"
        "\td = min(d, s(uv, vec2(-0.173, -0.337), vec2(-0.037, -0.298),vec2(0.175, -0.283)));\n"
        "\td = min(d, s(uv, vec2(0.165, -0.151), vec2(0.065, -0.14),vec2(-0.253, -0.119)));\n"
        "\treturn min(d, l(uv, vec2(0.1651, -0.1503), vec2(-0.3101, 0.2973)));\n"
        "}\n"
        "\n"
        "float h5(vec2 uv) { // o\n"
        "\tfloat d = s(uv, vec2(-0.103, 0.022), vec2(0.111, -0.047),vec2(0.23, 0.027));\n"
        "\td = min(d, s(uv, vec2(0.23, 0.027), vec2(0.357, 0.119),vec2(0.263, 0.249)));\n"
        "\td = min(d, s(uv, vec2(-0.286, 0.265), vec2(-0.414, 0.155),vec2(-0.104, 0.022)));\n"
        "\td = min(d, s(uv, vec2(-0.12, 0.192), vec2(-0.121, 0.383),vec2(-0.286, 0.265)));\n"
        "\td = min(d, s(uv, vec2(0.262, 0.25), vec2(0.158, 0.376),vec2(0.033, 0.244)));\n"
        "\td = min(d,s(uv, vec2(-0.305, -0.181), vec2(-0.074, -0.182),vec2(0.073, -0.214)));\n"
        "\td = min(d, s(uv, vec2(0.337, -0.131), vec2(0.27, -0.219),vec2(0.169, -0.277)));\n"
        "\treturn min(d, l(uv, vec2(-0.12, -0.3504), vec2(-0.12, 0.19)));\n"
        "}\n"
        "\n"
        "float h6(vec2 uv) { // ka\n"
        "\tfloat d = s(uv, vec2(-0.342, -0.13), vec2(-0.206, -0.147),vec2(-0.112, -0.156));\n"
        "\td = min(d, s(uv, vec2(0.094, -0.046), vec2(0.082, -0.181),vec2(-0.11, -0.156)));\n"
        "\td = min(d, s(uv, vec2(0.06, 0.239), vec2(0.107, 0.114),vec2(0.094, -0.045)));\n"
        "\td = min(d, s(uv, vec2(0.06, 0.239), vec2(0.02, 0.345),vec2(-0.145, 0.271)));\n"
        "\td = min(d, s(uv, vec2(0.34, 0.083), vec2(0.274, -0.103),vec2(0.176, -0.235)));\n"
        "\treturn min(d, s(uv, vec2(-0.104, -0.341), vec2(-0.184, 0.092),vec2(-0.326, 0.304)));\n"
        "}\n"
        "\n"
        "float h7(vec2 uv) { // ki\n"
        "\tfloat d = s(uv, vec2(-0.048, -0.349), vec2(0.091, -0.023),vec2(0.239, 0.124));\n"
        "\td = min(d, s(uv, vec2(-0.149, 0.087), vec2(0.033, 0.036),vec2(0.239, 0.124)));\n"
        "\td = min(d, s(uv, vec2(-0.241, 0.176), vec2(-0.237, 0.116),vec2(-0.149, 0.087)));\n"
        "\td = min(d, s(uv, vec2(-0.291, -0.051), vec2(-0.031, -0.05),vec2(0.294, -0.127)));\n"
        "\td = min(d, s(uv, vec2(-0.29, -0.209), vec2(0.027, -0.217),vec2(0.239, -0.278)));\n"
        "\treturn min(d, s(uv, vec2(0.201, 0.288), vec2(-0.252, 0.38),vec2(-0.241, 0.176)));\n"
        "}\n"
        "\n"
        "float h8(vec2 uv) { // ku\n"
        "\tfloat d = s(uv, vec2(0.147, -0.329), vec2(0.018, -0.207),vec2(-0.186, -0.07));\n"
        "\td = min(d, s(uv, vec2(-0.186, -0.07), vec2(-0.254, -0.02),vec2(-0.191, 0.025)));\n"
        "\treturn min(d, s(uv, vec2(-0.19, 0.026), vec2(0.028947, 0.168335),vec2(0.183612, 0.325139)));\n"
        "}\n"
        "\n"
        "float h9(vec2 uv) { // ke\n"
        "\tfloat d = s(uv, vec2(0.183, -0.332), vec2(0.265, 0.268),vec2(-0.009, 0.328));\n"
        "\td = min(d, s(uv, vec2(-0.099, -0.136), vec2(0.076, -0.12),vec2(0.332, -0.158)));\n"
        "\treturn min(d, s(uv, vec2(-0.229, -0.323), vec2(-0.309, 0.089),vec2(-0.235, 0.298)));\n"
        "}\n"
        "\n"
        "float h10(vec2 uv) { // ko\n"
        "\tfloat d = s(uv, vec2(-0.225, -0.272), vec2(0.00429, -0.252796),vec2(0.208268, -0.268477));\n"
        "\td = min(d, s(uv, vec2(-0.002435, -0.145273), vec2(0.093951, -0.205755),vec2(0.208268, -0.266237)));\n"
        "\treturn min(d, s(uv, vec2(0.266548, 0.255698), vec2(-0.452981, 0.36098),vec2(-0.195206, 0.009291)));\n"
        "}\n"
        "\n"
        "float h11(vec2 uv) { // sa\n"
        "\tfloat d = s(uv, vec2(-0.048, -0.349), vec2(0.091, -0.023),vec2(0.239, 0.124));\n"
        "\td = min(d, s(uv, vec2(-0.149, 0.087), vec2(0.033, 0.036),vec2(0.239, 0.124)));\n"
        "\td = min(d, s(uv, vec2(-0.241, 0.176), vec2(-0.237, 0.116),vec2(-0.149, 0.087)));\n"
        "\td = min(d,s(uv, vec2(-0.300558, -0.165434), vec2(-0.011401, -0.149753),vec2(0.275514, -0.234876)));\n"
        "\treturn min(d, s(uv, vec2(0.201, 0.288), vec2(-0.252, 0.38),vec2(-0.241, 0.176)));\n"
        "}\n"
        "\n"
        "float h12(vec2 uv) { // shi\n"
        "\tfloat d = s(uv, vec2(-0.068, 0.306), vec2(-0.201, 0.289),vec2(-0.2, 0.072));\n"
        "\td = min(d, s(uv, vec2(-0.065, 0.306), vec2(0.201, 0.343),vec2(0.306895, 0.038412)));\n"
        "\treturn min(d, l(uv, vec2(-0.2, 0.07), vec2(-0.19, -0.33)));\n"
        "}\n"
        "\n"
        "float h13(vec2 uv) { // su\n"
        "\tfloat d = s(uv, vec2(0.08, -0.056), vec2(0.076019, 0.125774),vec2(-0.051748, 0.136974));\n"
        "\td = min(d, s(uv, vec2(-0.053, 0.137), vec2(-0.191, 0.142),vec2(-0.18, 0.004)));\n"
        "\td = min(d, s(uv, vec2(-0.18, 0.004), vec2(-0.172, -0.057),vec2(-0.126, -0.082)));\n"
        "\td = min(d, s(uv, vec2(0.044, -0.048), vec2(-0.038, -0.126),vec2(-0.124, -0.083)));\n"
        "\td = min(d, s(uv, vec2(0.04, -0.052), vec2(0.124, 0.039),vec2(0.088, 0.146)));\n"
        "\td = min(d, s(uv, vec2(0.087226, 0.148175), vec2(0.046, 0.276),vec2(-0.149, 0.316)));\n"
        "\td = min(d,s(uv, vec2(0.336035, -0.230396), vec2(-0.002435, -0.234876),vec2(-0.340905, -0.214715)));\n"
        "\treturn min(d, l(uv, vec2(0.08, -0.0559), vec2(0.08, -0.35)));\n"
        "}\n"
        "\n"
        "float h14(vec2 uv) { // se\n"
        "\tfloat d = s(uv, vec2(0.353967, -0.147513), vec2(0.015497, -0.136313),vec2(-0.352113, -0.113912));\n"
        "\td = min(d, s(uv, vec2(-0.18, 0.163), vec2(-0.179515, 0.3565),vec2(0.282239, 0.264658)));\n"
        "\td = min(d, s(uv, vec2(0.146, 0.08), vec2(0.188095, 0.027211),vec2(0.179129, -0.328958)));\n"
        "\td = min(d, s(uv, vec2(0.146, 0.08), vec2(0.097, 0.135),vec2(-0.018126, 0.072013)));\n"
        "\treturn min(d, l(uv, vec2(-0.18, -0.31), vec2(-0.18, 0.16)));\n"
        "}\n"
        "\n"
        "float h15(vec2 uv) { // so\n"
        "\tfloat d = s(uv, vec2(0.174646, -0.31), vec2(-0.015884, -0.291),vec2(-0.215, -0.299));\n"
        "\td = min(d, s(uv, vec2(0.174646, -0.31), vec2(-0.097, -0.062),vec2(-0.332, -0.006)));\n"
        "\td = min(d, s(uv, vec2(0.33, -0.062), vec2(0.042, -0.057),vec2(-0.332, -0.006)));\n"
        "\td = min(d, s(uv, vec2(0.209, 0.309459), vec2(-0.077, 0.313),vec2(-0.068, 0.163)));\n"
        "\treturn min(d, s(uv, vec2(-0.068, 0.162), vec2(-0.056231, 0.013771),vec2(0.33, -0.062)));\n"
        "}\n"
        "\n"
        "float h16(vec2 uv) { // ta\n"
        "\tfloat d = s(uv, vec2(0.067052, -0.223675), vec2(-0.139168, -0.190074),vec2(-0.331939, -0.194555));\n"
        "\td = min(d, s(uv, vec2(-0.309524, 0.296019), vec2(-0.192964, 0.058572),vec2(-0.114511, -0.353599)));\n"
        "\td = min(d, s(uv, vec2(0.291205, -0.104952), vec2(0.129815, -0.111672),vec2(0.008773, -0.087032)));\n"
        "\treturn min(d, s(uv, vec2(-0.015884, 0.103373), vec2(-0.177274, 0.36098),vec2(0.322586, 0.289298)));\n"
        "}\n"
        "\n"
        "float h17(vec2 uv) { // chi\n"
        "\tfloat d = s(uv, vec2(-0.237155, 0.111585), vec2(-0.124465, -0.108956),vec2(-0.054034, -0.343574));\n"
        "\td = min(d, s(uv, vec2(-0.305239, -0.205149), vec2(-0.082206, -0.193419),vec2(0.255865, -0.226265)));\n"
        "\td = min(d, s(uv, vec2(0.241779, 0.048238), vec2(0.061, -0.086),vec2(-0.236, 0.111)));\n"
        "\td = min(d,s(uv, vec2(0.243, 0.23), vec2(0.139, 0.362),vec2(-0.194, 0.278164)));\n"
        "\treturn min(d, s(uv, vec2(0.243, 0.23), vec2(0.323, 0.113),vec2(0.243, 0.049)));\n"
        "}\n"
        "\n"
        "float h18(vec2 uv) { // tsu\n"
        "\tfloat d = s(uv, vec2(0.3, -0.072), vec2(0.237, -0.307),vec2(-0.324021, -0.165264));\n"
        "\td = min(d, s(uv, vec2(0.188, 0.182), vec2(0.324, 0.099),vec2(0.300471, -0.066725)));\n"
        "\treturn min(d, s(uv, vec2(-0.145594, 0.251), vec2(0.047, 0.253),vec2(0.186, 0.183)));\n"
        "}\n"
        "\n"
        "float h19(vec2 uv) { // te\n"
        "\tfloat d = s(uv, vec2(0.326296, -0.275535), vec2(0.190129, -0.280227),vec2(-0.316978, -0.233304));\n"
        "\td = min(d, s(uv, vec2(0.324, -0.274), vec2(-0.063424, -0.179),vec2(-0.071, 0.045)));\n"
        "\treturn min(d, s(uv, vec2(-0.071, 0.048), vec2(-0.077, 0.259),vec2(0.227692, 0.292241)));\n"
        "}\n"
        "\n"
        "float h20(vec2 uv) { // to\n"
        "\tfloat d = s(uv, vec2(-0.256, 0.164), vec2(-0.26298, -0.045609),vec2(0.234735, -0.160572));\n"
        "\td = min(d, s(uv, vec2(0.255, 0.274), vec2(-0.235, 0.353242),vec2(-0.256, 0.166)));\n"
        "\treturn min(d, s(uv, vec2(-0.132, -0.336536), vec2(-0.099, -0.158226),vec2(-0.062, -0.066)));\n"
        "}\n"
        "\n"
        "float h21(vec2 uv) { // na\n"
        "\tfloat d = s(uv, vec2(-0.333, -0.191072), vec2(-0.183158, -0.193419),vec2(0.011702, -0.212188));\n"
        "\td = min(d, s(uv, vec2(-0.325, 0.195), vec2(-0.205, 0.013),vec2(-0.118, -0.355)));\n"
        "\td = min(d, s(uv, vec2(0.131436, -0.233304), vec2(0.248822, -0.188726),vec2(0.323949, -0.132418)));\n"
        "\td = min(d, s(uv, vec2(-0.028209, 0.315703), vec2(0.161956, 0.357934),vec2(0.161956, 0.20074)));\n"
        "\td = min(d,s(uv, vec2(-0.032, 0.315), vec2(-0.162, 0.274),vec2(-0.098, 0.164)));\n"
        "\td = min(d, s(uv, vec2(0.333, 0.259395), vec2(0.251, 0.171),vec2(0.128, 0.129)));\n"
        "\td = min(d, s(uv, vec2(-0.096292, 0.160855), vec2(-0.041, 0.079),vec2(0.128, 0.129)));\n"
        "\treturn min(d, l(uv, vec2(0.161956, 0.198394), vec2(0.143175, -0.083148)));\n"
        "}\n"
        "\n"
        "float h22(vec2 uv) { // ni\n"
        "\tfloat d = s(uv, vec2(-0.251242, 0.322742), vec2(-0.312282, 0.02243),vec2(-0.23246, -0.327151));\n"
        "\td = min(d, s(uv, vec2(0.288733, -0.230957), vec2(0.086829, -0.207496),vec2(-0.063424, -0.219227)));\n"
        "\treturn min(d, s(uv, vec2(0.324, 0.24), vec2(-0.25, 0.329),vec2(-0.032, 0.024)));\n"
        "}\n"
        "\n"
        "float h23(vec2 uv) { // nu\n"
        "\tfloat d = s(uv, vec2(-0.071, 0.214817), vec2(-0.214, -0.052648),vec2(-0.230112, -0.294304));\n"
        "\td = min(d, s(uv, vec2(0.070395, -0.33419), vec2(0.025789, 0.010699),vec2(-0.151, 0.224)));\n"
        "\td = min(d, s(uv, vec2(-0.284, 0.239), vec2(-0.212, 0.285),vec2(-0.152, 0.225)));\n"
        "\td = min(d,s(uv, vec2(-0.04, -0.194), vec2(-0.171, -0.165264),vec2(-0.241, -0.081)));\n"
        "\td = min(d, s(uv, vec2(0.284037, -0.073763), vec2(0.187781, -0.233304),vec2(-0.04, -0.194)));\n"
        "\td = min(d, s(uv, vec2(0.268, 0.214), vec2(0.354, 0.082),vec2(0.285, -0.072)));\n"
        "\td = min(d, s(uv, vec2(0.268, 0.214), vec2(0.163, 0.35),vec2(0.058, 0.261)));\n"
        "\td = min(d, s(uv, vec2(0.056, 0.144), vec2(0.004, 0.199),vec2(0.058, 0.261)));\n"
        "\td = min(d, s(uv, vec2(0.057, 0.143), vec2(0.173, 0.043),vec2(0.367, 0.271)));\n"
        "\treturn min(d, s(uv, vec2(-0.284, 0.239), vec2(-0.415, 0.138),vec2(-0.242, -0.08)));\n"
        "}\n"
        "\n"
        "float h24(vec2 uv) { // ne\n"
        "\tfloat d = s(uv, vec2(-0.183158, -0.34592), vec2(-0.20194, 0.076392),vec2(-0.194896, 0.334473));\n"
        "\td = min(d, s(uv, vec2(0.183, -0.196), vec2(0.011, -0.27),vec2(-0.354, 0.189)));\n"
        "\td = min(d, s(uv, vec2(0.028137, 0.287549), vec2(0.24, 0.369),vec2(0.283, 0.132)));\n"
        "\td = min(d,s(uv, vec2(-0.006, 0.173), vec2(-0.043, 0.25),vec2(0.027, 0.287)));\n"
        "\td = min(d, s(uv, vec2(0.153, 0.123), vec2(0.032, 0.099),vec2(-0.006, 0.173)));\n"
        "\td = min(d, s(uv, vec2(0.183, -0.196), vec2(0.32, -0.135),vec2(0.283, 0.132)));\n"
        "\td = min(d, s(uv, vec2(0.376, 0.28), vec2(0.301, 0.16),vec2(0.153, 0.123)));\n"
        "\td = min(d, l(uv, vec2(-0.157333, -0.193419), vec2(-0.1908, -0.1535)));\n"
        "\treturn min(d, l(uv, vec2(-0.157333, -0.193419), vec2(-0.340455, -0.174649)));\n"
        "}\n"
        "\n"
        "float h25(vec2 uv) { // no\n"
        "\tfloat d = s(uv, vec2(0.008, -0.284), vec2(-0.042536, 0.308529),vec2(-0.225215, 0.238869));\n"
        "\td = min(d, s(uv, vec2(-0.31, -0.036), vec2(-0.361, 0.174012),vec2(-0.225215, 0.238869)));\n"
        "\td = min(d, s(uv, vec2(0.008, -0.284), vec2(-0.226, -0.28),vec2(-0.31, -0.036)));\n"
        "\td = min(d, s(uv, vec2(0.313, -0.032), vec2(0.338, 0.241),vec2(0.021, 0.298)));\n"
        "\treturn min(d, s(uv, vec2(0.008, -0.284), vec2(0.289169, -0.275179),vec2(0.313, -0.032)));\n"
        "}\n"
        "\n"
        "float h26(vec2 uv) { // ha\n"
        "\tfloat d = s(uv, vec2(-0.256402, 0.326023), vec2(-0.338065, 0.035291),vec2(-0.239389, -0.335351));\n"
        "\td = min(d, s(uv, vec2(-0.113493, -0.165332), vec2(0.196145, -0.167032),vec2(0.328846, -0.184034)));\n"
        "\td = min(d, s(uv, vec2(-0.042, 0.125), vec2(0.105975, 0.042091),vec2(0.350963, 0.247815)));\n"
        "\td = min(d, s(uv, vec2(-0.066, 0.27), vec2(-0.128, 0.18),vec2(-0.042, 0.125)));\n"
        "\td = min(d, s(uv, vec2(-0.066, 0.27), vec2(0, 0.336),vec2(0.097, 0.298)));\n"
        "\td = min(d, s(uv, vec2(0.179132, 0.174706), vec2(0.180833, 0.264817),vec2(0.097, 0.298)));\n"
        "\treturn min(d, l(uv, vec2(0.16, -0.338752), vec2(0.179132, 0.174706)));\n"
        "}\n"
        "\n"
        "float h27(vec2 uv) { // hi\n"
        "\tfloat d = s(uv, vec2(-0.322753, -0.262243), vec2(-0.20196, -0.255442),vec2(-0.050544, -0.297947));\n"
        "\td = min(d, s(uv, vec2(-0.050544, -0.297947), vec2(-0.397, 0.085),vec2(-0.215571, 0.261416)));\n"
        "\td = min(d, s(uv, vec2(-0.215571, 0.261416), vec2(-0.142, 0.334),vec2(0.002, 0.299)));\n"
        "\td = min(d, s(uv, vec2(0.128, -0.295), vec2(0.253989, -0.031017),vec2(0.354366, 0.013188)));\n"
        "\treturn min(d, s(uv, vec2(0.002, 0.299), vec2(0.274404, 0.222),vec2(0.128, -0.295)));\n"
        "}\n"
        "\n"
        "float h28(vec2 uv) { // fu\n"
        "\tfloat d = s(uv, vec2(-0.336363, 0.275018), vec2(-0.252999, 0.076095),vec2(-0.244493, -0.010615));\n"
        "\td = min(d, s(uv, vec2(0.167222, -0.255442), vec2(-0.026726, -0.255442),vec2(-0.198558, -0.314949)));\n"
        "\td = min(d, s(uv, vec2(0.167222, -0.255442), vec2(-0.166233, -0.14323),vec2(-0.009713, 0.009788)));\n"
        "\td = min(d, s(uv, vec2(-0.009713, 0.009788), vec2(0.235274, 0.241014),vec2(0, 0.310722)));\n"
        "\td = min(d, s(uv, vec2(0, 0.310722), vec2(-0.125402, 0.334524),vec2(-0.181545, 0.237613)));\n"
        "\treturn min(d, s(uv, vec2(0.342457, 0.261416), vec2(0.311833, 0.106699),vec2(0.219963, -0.017415)));\n"
        "}\n"
        "\n"
        "float h29(vec2 uv) { // he\n"
        "\tfloat d = s(uv, vec2(-0.030129, -0.173833), vec2(-0.101583, -0.267344),vec2(-0.171337, -0.163632));\n"
        "\td = min(d, s(uv, vec2(-0.030129, -0.173833), vec2(0.175729, 0.084596),vec2(0.35947, 0.225712)));\n"
        "\treturn min(d, l(uv, vec2(-0.351675, 0.081196), vec2(-0.171337, -0.163632)));\n"
        "}\n"
        "\n"
        "float h30(vec2 uv) { // ho\n"
        "\tfloat d = s(uv, vec2(-0.256402, 0.326023), vec2(-0.338065, 0.035291),vec2(-0.239389, -0.335351));\n"
        "\td = min(d, s(uv, vec2(-0.042, 0.125), vec2(0.105975, 0.042091),vec2(0.350963, 0.247815)));\n"
        "\td = min(d, s(uv, vec2(-0.066, 0.27), vec2(-0.128, 0.18),vec2(-0.042, 0.125)));\n"
        "\td = min(d, s(uv, vec2(-0.066, 0.27), vec2(0, 0.336),vec2(0.097, 0.298)));\n"
        "\td = min(d, s(uv, vec2(0.179132, 0.174706), vec2(0.180833, 0.264817),vec2(0.097, 0.298)));\n"
        "\td = min(d, s(uv, vec2(0.310132, -0.301347), vec2(0.078755, -0.272444),vec2(-0.087973, -0.284346)));\n"
        "\td = min(d, s(uv, vec2(-0.093077, -0.085423), vec2(0.100872, -0.073522),vec2(0.318638, -0.102425)));\n"
        "\treturn min(d, l(uv, vec2(0.16, -0.285), vec2(0.179132, 0.174706)));\n"
        "}\n"
        "\n"
        "float h31(vec2 uv) { // ma\n"
        "\tfloat d = s(uv, vec2(-0.289987, -0.236059), vec2(0.088339, -0.219379),vec2(0.290021, -0.254129));\n"
        "\td = min(d, s(uv, vec2(-0.281642, -0.066479), vec2(0.022967, -0.055359),vec2(0.291412, -0.088719)));\n"
        "\td = min(d, s(uv, vec2(0.301148, 0.27685), vec2(0.032703, 0.053061),vec2(-0.200969, 0.121171)));\n"
        "\td = min(d, s(uv, vec2(-0.200969, 0.121171), vec2(-0.288596, 0.15592),vec2(-0.26356, 0.23237)));\n"
        "\td = min(d, s(uv, vec2(-0.26356, 0.23237), vec2(-0.214757, 0.327384),vec2(-0.076284, 0.311293)));\n"
        "\td = min(d, s(uv, vec2(-0.076284, 0.311293), vec2(0.039647, 0.283938),vec2(0.027139, 0.16426)));\n"
        "\treturn min(d, l(uv, vec2(0.01184, -0.348649), vec2(0.027139, 0.16426)));\n"
        "}\n"
        "\n"
        "float h32(vec2 uv) { // mi\n"
        "\tfloat d = s(uv, vec2(-0.05, -0.31), vec2(0.010664, -0.313037),vec2(-0.008658, -0.232582));\n"
        "\td = min(d, s(uv, vec2(-0.008658, -0.232582), vec2(-0.079504, 0.081192),vec2(-0.16, 0.19061)));\n"
        "\td = min(d, s(uv, vec2(-0.16, 0.19061), vec2(-0.27, 0.309),vec2(-0.321026, 0.176129)));\n"
        "\td = min(d, s(uv, vec2(-0.321026, 0.176129), vec2(-0.36, 0.07),vec2(-0.25179, -0.005699)));\n"
        "\td = min(d, s(uv, vec2(-0.25179, -0.005699), vec2(-0.005438, -0.1473),vec2(0.353625, 0.143947)));\n"
        "\td = min(d, s(uv, vec2(0.239305, -0.190745), vec2(0.242525, 0.235665),vec2(0.012274, 0.322556)));\n"
        "\treturn min(d, l(uv, vec2(-0.27, -0.3), vec2(-0.05, -0.31)));\n"
        "}\n"
        "\n"
        "float h33(vec2 uv) { // mu\n"
        "\tfloat d = s(uv, vec2(-0.303541, -0.22891), vec2(-0.141159, -0.225933),vec2(0.062935, -0.243798));\n"
        "\td = min(d, s(uv, vec2(0.189563, -0.267618), vec2(0.261071, -0.212534),vec2(0.334068, -0.10832)));\n"
        "\td = min(d, s(uv, vec2(0.140402, 0.302581), vec2(0.337048, 0.251962),vec2(0.222338, 0.048001)));\n"
        "\td = min(d, s(uv, vec2(0.140402, 0.302581), vec2(0.003346, 0.32789),vec2(-0.13818, 0.305558)));\n"
        "\td = min(d, s(uv, vec2(-0.13818, 0.305558), vec2(-0.240972, 0.26685),vec2(-0.157547, 0.131372)));\n"
        "\td = min(d, s(uv, vec2(-0.157547, 0.131372), vec2(-0.036, -0.081522),vec2(-0.211177, -0.0845)));\n"
        "\td = min(d, s(uv, vec2(-0.211177, -0.0845), vec2(-0.332589, -0.069282),vec2(-0.316597, 0.06841)));\n"
        "\td = min(d, s(uv, vec2(-0.316597, 0.06841), vec2(-0.301834, 0.175368),vec2(-0.209569, 0.147092)));\n"
        "\td = min(d, s(uv, vec2(-0.209569, 0.147092), vec2(-0.154, 0.129),vec2(-0.126, 0.06841)));\n"
        "\treturn min(d, l(uv, vec2(-0.133711, -0.066), vec2(-0.130731, -0.343545)));\n"
        "}\n"
        "\n"
        "float h34(vec2 uv) { // me\n"
        "\tfloat d = s(uv, vec2(-0.031688, 0.203557), vec2(-0.129642, 0.119877),vec2(-0.205478, -0.312734));\n"
        "\td = min(d, s(uv, vec2(0.101024, -0.341154), vec2(0.00465, 0.197241),vec2(-0.197578, 0.247765)));\n"
        "\td = min(d, s(uv, vec2(-0.197578, 0.247765), vec2(-0.32397, 0.261975),vec2(-0.319231, 0.108824)));\n"
        "\td = min(d, s(uv, vec2(-0.319231, 0.108824), vec2(-0.317651, -0.056957),vec2(-0.15966, -0.15169)));\n"
        "\td = min(d, s(uv, vec2(-0.15966, -0.15169), vec2(0.097864, -0.27642),vec2(0.262174, -0.121691)));\n"
        "\td = min(d, s(uv, vec2(0.262174, -0.121691), vec2(0.377507, 0.006198),vec2(0.279553, 0.160927)));\n"
        "\treturn min(d, s(uv, vec2(0.279553, 0.160927), vec2(0.198978, 0.280922),vec2(0.00623, 0.307762)));\n"
        "}\n"
        "\n"
        "float h35(vec2 uv) { // mo\n"
        "\tfloat d = s(uv, vec2(-0.284473, -0.214844), vec2(-0.071186, -0.183267),vec2(0.131042, -0.202213));\n"
        "\td = min(d, s(uv, vec2(-0.311331, -0.008012), vec2(-0.112263, 0.026723),vec2(0.115243, 0.012513)));\n"
        "\td = min(d, l(uv, vec2(-0.072766, -0.341154), vec2(-0.143861, 0.081984)));\n"
        "\td = min(d, s(uv, vec2(-0.143861, 0.081984), vec2(-0.1723, 0.329867),vec2(0.037828, 0.320393)));\n"
        "\treturn min(d, s(uv, vec2(0.037828, 0.320393), vec2(0.402785, 0.315657),vec2(0.230576, -0.017485)));\n"
        "\n"
        "}\n"
        "\n"
        "float h36(vec2 uv) { // ya\n"
        "\tfloat d = s(uv, vec2(-0.230756, -0.317471), vec2(-0.082245, 0.113561),vec2(-0.044327, 0.340919));\n"
        "\td = min(d, s(uv, vec2(-0.33187, -0.069588), vec2(-0.012729, -0.227475),vec2(0.184, -0.211687)));\n"
        "\td = min(d, s(uv, vec2(0.32063, -0.058536), vec2(0.344329, -0.188004),vec2(0.184, -0.211687)));\n"
        "\td = min(d, s(uv, vec2(0.32063, -0.058536), vec2(0.279553, 0.148296),vec2(0.028348, 0.066195)));\n"
        "\treturn min(d, l(uv, vec2(0.061526, -0.352206), vec2(0.069426, -0.210108)));\n"
        "}\n"
        "\n"
        "float h37(vec2 uv) { // yu\n"
        "\tfloat d = s(uv, vec2(-0.287633, 0.19882), vec2(-0.320811, 0.020408),vec2(-0.270254, -0.295367));\n"
        "\td = min(d, s(uv, vec2(-0.287633, 0.19882), vec2(-0.200738, -0.257474),vec2(0.131, -0.229)));\n"
        "\td = min(d, s(uv, vec2(0.131, -0.229), vec2(0.344329, -0.199056),vec2(0.319051, 0.00304)));\n"
        "\td = min(d, s(uv, vec2(0.319051, 0.00304), vec2(0.300092, 0.151454),vec2(0.132, 0.203)));\n"
        "\td = min(d, s(uv, vec2(0.132, 0.203), vec2(-0.044327, 0.24145),vec2(-0.134382, 0.067774)));\n"
        "\td = min(d, s(uv, vec2(-0.104364, 0.342498), vec2(0.151581, 0.238292),vec2(0.052047, -0.353785)));\n"
        "\treturn d;\n"
        "}\n"
        "\n"
        "float h38(vec2 uv) { // yo\n"
        "\tfloat d = s(uv, vec2(0.035258, 0.165025), vec2(0.004476, -0.077452),vec2(0.000854, -0.343454));\n"
        "\td = min(d, s(uv, vec2(0.035258, 0.165025), vec2(0.046122, 0.284454),vec2(-0.037171, 0.298931)));\n"
        "\td = min(d, s(uv, vec2(-0.037171, 0.298931), vec2(-0.22, 0.34),vec2(-0.274375, 0.253692)));\n"
        "\td = min(d, s(uv, vec2(-0.274375, 0.253692), vec2(-0.344, 0.121),vec2(-0.13676, 0.090834)));\n"
        "\td = min(d, s(uv, vec2(-0.13676, 0.090834), vec2(0.125, 0.06),vec2(0.286947, 0.273597)));\n"
        "\treturn min(d, s(uv, vec2(0.288758, -0.187834), vec2(0.142, -0.155),vec2(0.00666, -0.163)));\n"
        "}\n"
        "\n"
        "float h39(vec2 uv) { // ra\n"
        "\tfloat d = s(uv, vec2(-0.154067, -0.319705), vec2(0.029707, -0.278893),vec2(0.181924, -0.256632));\n"
        "\td = min(d, s(uv, vec2(-0.256163, 0.099545), vec2(-0.241313, -0.063703),vec2(-0.209756, -0.165733)));\n"
        "\td = min(d, s(uv, vec2(-0.256163, 0.099545), vec2(-0.085383, -0.048862),vec2(0.096534, -0.028456)));\n"
        "\td = min(d, s(uv, vec2(0.096534, -0.028456), vec2(0.328, -0.001),vec2(0.263601, 0.181169)));\n"
        "\treturn min(d, s(uv, vec2(0.263601, 0.181169), vec2(0.196, 0.344837),vec2(-0.196054, 0.288222)));\n"
        "}\n"
        "\n"
        "float h40(vec2 uv) { // ri\n"
        "\tfloat d = s(uv, vec2(-0.208931, 0.109127), vec2(-0.260077, -0.097026),vec2(-0.171424, -0.345772));\n"
        "\td = min(d, s(uv, vec2(-0.208931, 0.109127), vec2(-0.127098, -0.28103),vec2(0.041683, -0.279326)));\n"
        "\td = min(d, s(uv, vec2(0.041683, -0.279326), vec2(0.166137, -0.279326),vec2(0.207054, -0.153249)));\n"
        "\td = min(d, s(uv, vec2(0.207054, -0.153249), vec2(0.259904, 0.046088),vec2(0.174661, 0.175573)));\n"
        "\treturn min(d, s(uv, vec2(0.174661, 0.175573), vec2(0.099648, 0.303353),vec2(-0.120278, 0.330613)));\n"
        "}\n"
        "\n"
        "float h41(vec2 uv) { // ru\n"
        "\tfloat d = s(uv, vec2(0.179776, -0.309994), vec2(-0.014578, -0.291252),vec2(-0.21916, -0.298067));\n"
        "\td = min(d, s(uv, vec2(0.179776, -0.309994), vec2(0.033158, -0.141323),vec2(-0.309517, 0.081867)));\n"
        "\td = min(d, s(uv, vec2(-0.309517, 0.081867), vec2(0.123516, -0.132804),vec2(0.25479, 0.022236)));\n"
        "\td = min(d, s(uv, vec2(0.25479, 0.022236), vec2(0.331508, 0.109127),vec2(0.249675, 0.221574)));\n"
        "\td= min(d, s(uv, vec2(0.249675, 0.221574), vec2(0.150793, 0.330613),vec2(-0.038445, 0.31528)));\n"
        "\td = min(d, s(uv, vec2(-0.038445, 0.31528), vec2(-0.209385, 0.293077),vec2(-0.168507, 0.176974)));\n"
        "\td = min(d, s(uv, vec2(-0.168507, 0.176974), vec2(-0.134084, 0.121072),vec2(-0.041571, 0.136123)));\n"
        "\td = min(d, s(uv, vec2(0.25479, 0.022236), vec2(0.331508, 0.109127),vec2(0.249675, 0.221574)));\n"
        "\treturn min(d, s(uv, vec2(-0.041571, 0.136123), vec2(0.088, 0.169),vec2(0.074607, 0.312)));\n"
        "}\n"
        "\n"
        "float h42(vec2 uv) { // re\n"
        "\tfloat d = s(uv, vec2(-0.183158, -0.34592), vec2(-0.20194, 0.076392),vec2(-0.194896, 0.334473));\n"
        "\td = min(d,  s(uv, vec2(0.152, -0.219), vec2(0.011, -0.27),vec2(-0.354, 0.189)));\n"
        "\td = min(d, s(uv, vec2(0.152, -0.219), vec2(0.247138, -0.197006),vec2(0.203037, -0.049533)));\n"
        "\td = min(d, s(uv, vec2(0.203037, -0.049533), vec2(0.158936, 0.121671),vec2(0.177594, 0.243718)));\n"
        "\td = min(d, s(uv, vec2(0.177594, 0.243718), vec2(0.201, 0.318),vec2(0.267493, 0.279315)));\n"
        "\td = min(d, l(uv, vec2(-0.157333, -0.193419), vec2(-0.1908, -0.1535)));\n"
        "\treturn min(d, l(uv, vec2(-0.157333, -0.193419), vec2(-0.340455, -0.174649)));\n"
        "}\n"
        "\n"
        "float h43(vec2 uv) { // ro\n"
        "\tfloat d = s(uv, vec2(0.17433, -0.296286), vec2(-0.09899, -0.280485),vec2(-0.214191, -0.287257));\n"
        "\td = min(d, s(uv, vec2(0.17433, -0.296286), vec2(-0.026707, -0.086351),vec2(-0.306803, 0.098753)));\n"
        "\td = min(d, s(uv, vec2(-0.306803, 0.098753), vec2(-0.159979, 0.008458),vec2(0.036541, -0.027659)));\n"
        "\td = min(d, s(uv, vec2(0.036541, -0.027659), vec2(0.251131, -0.057005),vec2(0.29179, 0.085209)));\n"
        "\treturn min(d, s(uv, vec2(0.29179, 0.085209), vec2(0.321155, 0.36738),vec2(-0.184826, 0.286115)));\n"
        "}\n"
        "\n"
        "float h44(vec2 uv) { // wa\n"
        "\tfloat d = s(uv, vec2(0.041058, -0.163101), vec2(-0.159979, -0.097638),vec2(-0.345204, 0.180018));\n"
        "\td = min(d, s(uv, vec2(0.041058, -0.163101), vec2(0.287272, -0.228565),vec2(0.318896, 0.012973)));\n"
        "\td = min(d, s(uv, vec2(0.318896, 0.012973), vec2(0.343743, 0.23871),vec2(0.034282, 0.279343)));\n"
        "\td = min(d, l(uv, vec2(-0.19, 0.34), vec2(-0.18, -0.35)));\n"
        "\td = min(d, l(uv, vec2(-0.342945, -0.176646), vec2(-0.144167, -0.196962)));\n"
        "\treturn min(d, l(uv, vec2(-0.1833, -0.12), vec2(-0.144167, -0.196962)));\n"
        "}\n"
        "\n"
        "float h45(vec2 uv) { // wo\n"
        "\tfloat d = s(uv, vec2(0.236574, -0.261088), vec2(-0.012916, -0.21905),vec2(-0.305921, -0.234996));\n"
        "\td = min(d, s(uv, vec2(-0.034674, -0.348063), vec2(-0.095596, -0.169765),vec2(-0.317526, 0.073764)));\n"
        "\td = min(d, s(uv, vec2(-0.317526, 0.073764), vec2(0.136488, -0.303126),vec2(0.075566, 0.175234)));\n"
        "\td = min(d, s(uv, vec2(-0.098497, 0.296999), vec2(-0.326229, 0.127398),vec2(0.330858, -0.059597)));\n"
        "\treturn min(d, s(uv, vec2(-0.098497, 0.296999), vec2(0.009, 0.362),vec2(0.288793, 0.305696)));\n"
        "}\n"
        "\n"
        "float h46(vec2 uv) { // n\n"
        "\tfloat d = s(uv, vec2(-0.32093, 0.31), vec2(-0.171901, -0.1093),vec2(-0.083194, -0.33));\n"
        "\td = min(d, s(uv, vec2(-0.32093, 0.31), vec2(-0.145289, -0.068),vec2(-0.002, -0.027)));\n"
        "\td = min(d, s(uv, vec2(-0.002, -0.027), vec2(0.066, -0.011),vec2(0.060512, 0.18679)));\n"
        "\td = min(d, s(uv, vec2(0.146704, 0.305019), vec2(0.300997, 0.314903),vec2(0.332647, 0.081638)));\n"
        "\treturn min(d, s(uv, vec2(0.060512, 0.18679), vec2(0.0605, 0.303042),vec2(0.146704, 0.305019)));\n"
        "}\n"
        "\n"
        "float hiragana(vec2 p, int c, float scale, int gs, float bevel, float rad)\n"
        "{\n"
        "\tc = int(fract(float(gs > 1 ? c: c - 1)/46.0)*47.0)+1;\n"
        "\t\t\n"
        "\tfloat s = 1.0/scale;\n"
        "\tp *= s;\n"
        "\t\n"
        "\tfloat d = 1.0;\n"
        "\t\n"
        "\tif (c == 1) d = h1(p);\n"
        "\tif (c == 2) d = h2(p);\n"
        "\tif (c == 3) d = h3(p);\n"
        "\tif (c == 4) d = h4(p);\n"
        "\tif (c == 5) d = h5(p);\n"
        "\tif (c == 6) d = h6(p);\n"
        "\tif (c == 7) d = h7(p);\n"
        "\tif (c == 8) d = h8(p);\n"
        "\tif (c == 9) d = h9(p);\n"
        "\tif (c == 10) d = h10(p);\n"
        "\tif (c == 11) d = h11(p);\n"
        "\tif (c == 12) d = h12(p);\n"
        "\tif (c == 13) d = h13(p);\n"
        "\tif (c == 14) d = h14(p);\n"
        "\tif (c == 15) d = h15(p);\n"
        "\tif (c == 16) d = h16(p);\n"
        "\tif (c == 17) d = h17(p);\n"
        "\tif (c == 18) d = h18(p);\n"
        "\tif (c == 19) d = h19(p);\n"
        "\tif (c == 20) d = h20(p);\n"
        "\tif (c == 21) d = h21(p);\n"
        "\tif (c == 22) d = h22(p);\n"
        "\tif (c == 23) d = h23(p);\n"
        "\tif (c == 24) d = h24(p);\n"
        "\tif (c == 25) d = h25(p);\n"
        "\tif (c == 26) d = h26(p);\n"
        "\tif (c == 27) d = h27(p);\n"
        "\tif (c == 28) d = h28(p);\n"
        "\tif (c == 29) d = h29(p);\n"
        "\tif (c == 30) d = h30(p);\n"
        "\tif (c == 31) d = h31(p);\n"
        "\tif (c == 32) d = h32(p);\n"
        "\tif (c == 33) d = h33(p);\n"
        "\tif (c == 34) d = h34(p);\n"
        "\tif (c == 35) d = h35(p);\n"
        "\tif (c == 36) d = h36(p);\n"
        "\tif (c == 37) d = h37(p);\n"
        "\tif (c == 38) d = h38(p);\n"
        "\tif (c == 39) d = h39(p);\n"
        "\tif (c == 40) d = h40(p);\n"
        "\tif (c == 41) d = h41(p);\n"
        "\tif (c == 42) d = h42(p);\n"
        "\tif (c == 43) d = h43(p);\n"
        "\tif (c == 44) d = h44(p);\n"
        "\tif (c == 45) d = h45(p);\n"
        "\tif (c == 46) d = h46(p);\n"
        "\n"
        "\treturn 1.0-clamp(0.0-(d-rad)/max(bevel, 0.00001), 0.0, 1.0);\n"
        "}\n"
        "\n"
        "float c_h(vec2 p, int c, float scale, int gs, float bevel, float rad) {\n"
        "\tif(gs > 1) {\n"
        "\t\tif(box(p,0.5) > 0.0) {\n"
        "\t\t\tvec3 gr = grid(p,gs);\n"
        "\t\t\treturn hiragana(gr.xy,int(gr.z),scale,gs,bevel,rad);\n"
        "\t\t}\n"
        "\t\treturn 1.0;\n"
        "\t}\n"
        "\tif (box(p,0.5*scale) > 0.0)\n"
        "\t\treturn hiragana(p,c,scale,gs,bevel,rad);\n"
        "\treturn 1.0;\n"
        "}\n"
        "\n"
        "float katakana(vec2 p, int c, float scale, int gs, float bevel, float rad)\n"
        "{\n"
        "\tc = int(fract(float(gs > 1 ? c: c - 1)/46.0)*47.0)+1;\n"
        "\t\t\n"
        "\tfloat s = 1.0/scale;\n"
        "\tp *= s;\n"
        "\t\n"
        "\tfloat d = 1.0;\n"
        "\t\n"
        "\tif (c == 1) d = k1(p);\n"
        "\tif (c == 2) d = k2(p);\n"
        "\tif (c == 3) d = k3(p);\n"
        "\tif (c == 4) d = k4(p);\n"
        "\tif (c == 5) d = k5(p);\n"
        "\tif (c == 6) d = k6(p);\n"
        "\tif (c == 7) d = k7(p);\n"
        "\tif (c == 8) d = k8(p);\n"
        "\tif (c == 9) d = k9(p);\n"
        "\tif (c == 10) d = k10(p);\n"
        "\tif (c == 11) d = k11(p);\n"
        "\tif (c == 12) d = k12(p);\n"
        "\tif (c == 13) d = k13(p);\n"
        "\tif (c == 14) d = k14(p);\n"
        "\tif (c == 15) d = k15(p);\n"
        "\tif (c == 16) d = k16(p);\n"
        "\tif (c == 17) d = k17(p);\n"
        "\tif (c == 18) d = k18(p);\n"
        "\tif (c == 19) d = k19(p);\n"
        "\tif (c == 20) d = k20(p);\n"
        "\tif (c == 21) d = k21(p);\n"
        "\tif (c == 22) d = k22(p);\n"
        "\tif (c == 23) d = k23(p);\n"
        "\tif (c == 24) d = k24(p);\n"
        "\tif (c == 25) d = k25(p);\n"
        "\tif (c == 26) d = k26(p);\n"
        "\tif (c == 27) d = k27(p);\n"
        "\tif (c == 28) d = k28(p);\n"
        "\tif (c == 29) d = k29(p);\n"
        "\tif (c == 30) d = k30(p);\n"
        "\tif (c == 31) d = k31(p);\n"
        "\tif (c == 32) d = k32(p);\n"
        "\tif (c == 33) d = k33(p);\n"
        "\tif (c == 34) d = k34(p);\n"
        "\tif (c == 35) d = k35(p);\n"
        "\tif (c == 36) d = k36(p);\n"
        "\tif (c == 37) d = k37(p);\n"
        "\tif (c == 38) d = k38(p);\n"
        "\tif (c == 39) d = k39(p);\n"
        "\tif (c == 40) d = k40(p);\n"
        "\tif (c == 41) d = k41(p);\n"
        "\tif (c == 42) d = k42(p);\n"
        "\tif (c == 43) d = k43(p);\n"
        "\tif (c == 44) d = k44(p);\n"
        "\tif (c == 45) d = k45(p);\n"
        "\tif (c == 46) d = k46(p);\n"
        "\n"
        "\treturn 1.0-clamp(0.0-(d-rad)/max(bevel, 0.00001), 0.0, 1.0);\n"
        "}\n"
        "\n"
        "float c_k(vec2 p, int c, float scale, int gs, float bevel, float rad) {\n"
        "\tif(gs > 1) {\n"
        "\t\tif(box(p,0.5) > 0.0) {\n"
        "\t\t\tvec3 gr = grid(p,gs);\n"
        "\t\t\treturn katakana(gr.xy,int(gr.z),scale,gs,bevel,rad);\n"
        "\t\t}\n"
        "\t\treturn 1.0;\n"
        "\t}\n"
        "\tif (box(p,0.5*scale) > 0.0)\n"
        "\t\treturn katakana(p,c,scale,gs,bevel,rad);\n"
        "\treturn 1.0;\n"
        "}";
    add_output(d, Value_type::grayscale, "1.0 - c_$sys($uv-0.5, int($char), $scale, int($gs), $bevel*$bevel_map($uv), $rad)"); // Output
    return d;
}

// Kaleidoscope - ported from Material Maker kaleidoscope.mmg (MIT).
auto build_kaleidoscope_legacy() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "kaleidoscope_legacy";
    d.label    = "Kaleidoscope (kaleidoscope.mmg)";
    d.category = "Legacy";
    add_input(d, "i#", Value_type::rgba, "vec4($uv, 0, 1)", true);
    add_float(d, "count", "Count", 5.0f, 2.0f, 10.0f, 1.0f);
    add_float(d, "offset", "Offset", 0.0f, -180.0f, 180.0f, 0.1f);
    add_bool(d, "variations", "Variations", false);
    d.global =
        "vec3 old_kal_rotate(vec2 uv, float count, float offset, float seed) {\n"
        "\tfloat pi = 3.14159265359;\n"
        "\toffset *= pi/180.0;\n"
        "\toffset += pi*(1.0/count+0.5);\n"
        "\tuv -= vec2(0.5);\n"
        "\tfloat l = length(uv);\n"
        "\tfloat angle = atan(uv.y, uv.x)+offset;\n"
        "\tangle += (1.0-sign(angle))*pi;\n"
        "\tfloat a = mod(angle, 2.0*pi/count)-offset;\n"
        "\treturn vec3(vec2(0.5)+l*vec2(cos(a), sin(a)), rand(vec2(seed))+floor(0.5*angle*count/pi));\n"
        "}";
    d.code =
        "vec3 $(name_uv)_kal = old_kal_rotate($uv, $count, $offset, $seed);";
    add_output(d, Value_type::rgba, "$i#.variation($(name_uv)_kal.xy, $variations ? $(name_uv)_kal.z : 0.0)"); // Output
    return d;
}

// Noise - ported from Material Maker noise.mmg (MIT).
auto build_noise_legacy() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "noise_legacy";
    d.label    = "Noise (noise.mmg)";
    d.category = "Legacy";
    add_input(d, "density_in", Value_type::grayscale, "$density");
    add_size(d, "size", "Grid Size", 2, 12, 4);
    add_float(d, "density", "Density", 0.5f, 0.0f, 1.0f, 0.01f);
    d.code =
        "vec2 $(name_uv)_uv = floor($uv*$size)/$size;";
    add_output(d, Value_type::grayscale, "step(rand($(name_uv)_uv+vec2($seed)), $density_in($(name_uv)_uv))"); // Output
    return d;
}

// Roman Numerals - ported from Material Maker roman_numerals.mmg (MIT).
auto build_roman_numerals_legacy() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "roman_numerals_legacy";
    d.label    = "Roman Numerals (roman_numerals.mmg)";
    d.category = "Legacy";
    d.includes = {&mm_include_sdline2()};
    add_input(d, "bevel_map", Value_type::grayscale, "1.0");
    add_float(d, "w", "Width", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "h", "Height", 0.75f, 0.0f, 1.0f, 0.01f);
    add_float(d, "r", "Thickness", 0.4f, 0.0f, 1.0f, 0.01f);
    add_float(d, "n", "Number", 5.0f, 1.0f, 40.0f, 1.0f);
    add_float(d, "bevel", "Bevel", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "s", "Spacing", 0.5f, 0.0f, 1.0f, 0.01f);
    d.global =
        "float line(vec2 p, vec4 l) { return sdLine(p,l.xy,l.zw).x; }\n"
        "\n"
        "float ri(vec2 p, float w, float h)\n"
        "{\n"
        "\tfloat d = line(abs(p), vec4(w*1.7,h,0,h));\n"
        "\treturn min(d,line(vec2(p.x,abs(p.y)), vec4(0,h,0,0)));\n"
        "}\n"
        "\n"
        "float rv(vec2 p, float w, float h)\n"
        "{\n"
        "\tp.x = abs(p.x);\n"
        "\tfloat d = line(p,vec4(0,h,w,-h));\n"
        "\treturn min(d,line(vec2(abs(p.x-w),p.y+h), vec4(w*0.8,0,0,0)));\n"
        "}\n"
        "\n"
        "float rx(vec2 p, float w, float h)\n"
        "{\n"
        "\tp = abs(p);\n"
        "\tfloat d = line(p,vec4(w,h,0,0));\n"
        "\treturn min(d, line(abs(p-vec2(w,h)),vec4(w*0.8,0,0,0)));\n"
        "}\n"
        "\n"
        "float rl(vec2 p, float w, float h)\n"
        "{\n"
        "\tfloat w2 = w*1.5;\n"
        "\tfloat d = line(p,vec4(-w2,h,-w2,-h));\n"
        "\treturn min(d, line(p,vec4(-w2,h,w2,h)));\n"
        "}\n"
        "\n"
        "float rnum(vec2 p,float w, float h, float s, int n)\n"
        "{\n"
        "\tvec2 s0 = vec2(s,0);\n"
        "\tfloat rn[6] = float[] (\n"
        "\t\t\tmin(rx(p,w,h),rl(p-s0,w,h)),\n"
        "\t\t\trx(p,w,h),\n"
        "\t\t\tmin(ri(p,w,h),rx(p-s0,w,h)),\n"
        "\t\t\trv(p,w,h),\n"
        "\t\t\tmin(ri(p,w,h),rv(p-s0,w,h)),\n"
        "\t\t\tri(p,w,h) );\n"
        "\treturn rn[n];\n"
        "}\n"
        "\n"
        "float roman(vec2 p, float w, float h, int n, float bevel, float r, float s)\n"
        "{\n"
        "\tp -= 0.5;\n"
        "\th *= 0.5;\n"
        "\tw *= 0.25;\n"
        "\tconst int val[] = {40,10,9,5,4,1};\n"
        "\tfloat res = 1.0; n = clamp(n,0,40);\n"
        "\t\n"
        "\tfor (int i = 0; i < 6; ++i) {\n"
        "\t\twhile(n - val[i] >= 0) {\n"
        "\t\t\tfloat no = rnum(p,w,h,s,i);\n"
        "\t\t\tres = min(res,no);\n"
        "\t\t\tp -= vec2(s,0);\n"
        "\t\t\tn -= val[i]; \n"
        "\t\t}}\n"
        "\treturn clamp(0.0-(res-r*0.03)/max(bevel, 1e-4), 0, 1);\n"
        "}";
    add_output(d, Value_type::grayscale, "roman($uv, $w, $h, int($n), $bevel*$bevel_map($uv), $r, $s)"); // Output
    return d;
}

// Scratches - ported from Material Maker scratches.mmg (MIT).
auto build_scratches_legacy() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "scratches_legacy";
    d.label    = "Scratches (scratches.mmg)";
    d.category = "Legacy";
    add_float(d, "length", "Length", 0.25f, 0.1f, 1.0f, 0.01f);
    add_float(d, "width", "Width", 0.4f, 0.1f, 1.0f, 0.01f);
    add_float(d, "layers", "Layers", 5.0f, 1.0f, 10.0f, 1.0f);
    add_float(d, "waviness", "Waviness", 0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "angle", "Angle", 0.0f, -180.0f, 180.0f, 1.0f);
    add_float(d, "randomness", "Randomness", 0.3f, 0.0f, 1.0f, 0.01f);
    d.global =
        "float old_scratch(vec2 uv, vec2 size, float waviness, float angle, float randomness, vec2 seed) {\n"
        "\tfloat subdivide = floor(1.0/size.x);\n"
        "\tfloat cut = size.x*subdivide;\n"
        "\tuv *= subdivide;\n"
        "\tvec2 r1 = rand2(floor(uv)+seed);\n"
        "\tvec2 r2 = rand2(r1);\n"
        "\tuv = fract(uv);\n"
        "\tvec2 border = 10.0*min(fract(uv), 1.0-fract(uv));\n"
        "\tuv = 2.0*uv-vec2(1.0);\n"
        "\tfloat a = 6.28318530718*(angle+(r1.x-0.5)*randomness);\n"
        "\tfloat c = cos(a);\n"
        "\tfloat s = sin(a);\n"
        "\tuv = vec2(c*uv.x+s*uv.y, s*uv.x-c*uv.y);\n"
        "\tuv.y += 2.0*r1.y-1.0;\n"
        "\tuv.y += 0.5*waviness*cos(2.0*uv.x+6.28318530718*r2.y);\n"
        "\tuv.x /= cut;\n"
        "\tuv.y /= subdivide*size.y;\n"
        "\treturn min(border.x, border.y)*(1.0-uv.x*uv.x)*max(0.0, 1.0-1000.0*uv.y*uv.y);\n"
        "}\n"
        "\n"
        "float old_scratches(vec2 uv, int layers, vec2 size, float waviness, float angle, float randomness, vec2 seed) {\n"
        "\tfloat v = 0.0;\n"
        "\tfor (int i = 0; i < layers; ++i) {\n"
        "\t\tseed = rand2(seed);\n"
        "\t\tv = max(v, old_scratch(fract(uv+seed), size, waviness, angle/360.0, randomness, seed));\n"
        "\t}\n"
        "\treturn v;\n"
        "}\n";
    add_output(d, Value_type::grayscale, "old_scratches($uv, int($layers), vec2($length, $width), $waviness, $angle, $randomness, vec2(float($seed), 0.0))"); // Output
    return d;
}

// sdLine - ported from Material Maker sdline.mmg (MIT).
auto build_sdline() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdline";
    d.label    = "sdLine (sdline.mmg)";
    d.category = "Legacy";
    d.includes = {&mm_include_sdline2()};
    add_float(d, "ax", "A X", -0.3f, -1.0f, 1.0f, 0.01f);
    add_float(d, "ay", "A Y", -0.3f, -1.0f, 1.0f, 0.01f);
    add_float(d, "bx", "B X", 0.3f, -1.0f, 1.0f, 0.01f);
    add_float(d, "by", "B Y", 0.3f, -1.0f, 1.0f, 0.01f);
    add_float(d, "r", "Width", 0.1f, 0.0f, 1.0f, 0.01f);
    add_curve(
        d, "profile", "Profile",
        {
            Curve_point{.x = 0.0f, .y = 1.0f, .left_slope = 0.0f, .right_slope = 0.0f},
            Curve_point{.x = 1.0f, .y = 1.0f, .left_slope = 0.0f, .right_slope = 0.0f}
        }
    );
    d.code =
        "vec2 $(name_uv)_sdl = sdLine($uv, vec2($ax+0.5, $ay+0.5), vec2($bx+0.5, $by+0.5));";
    add_output(d, Value_type::sdf2d, "$(name_uv)_sdl.x-$r*$profile($(name_uv)_sdl.y)"); // Output
    return d;
}

// Voronoi - ported from Material Maker voronoi.mmg (MIT).
auto build_voronoi_legacy() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "voronoi_legacy";
    d.label    = "Voronoi (voronoi.mmg)";
    d.category = "Legacy";
    add_float(d, "scale_x", "Scale X", 4.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "scale_y", "Scale Y", 4.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "stretch_x", "Stretch X", 1.0f, 0.01f, 1.0f, 0.01f);
    add_float(d, "stretch_y", "Stretch Y", 1.0f, 0.01f, 1.0f, 0.01f);
    add_float(d, "intensity", "Intensity", 1.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "randomness", "Randomness", 0.85f, 0.0f, 1.0f, 0.01f);
    d.global =
        "// Based on https://www.shadertoy.com/view/ldl3W8\n"
        "// The MIT License\n"
        "// Copyright \xC2\xA9 2013 Inigo Quilez\n"
        "vec3 iq_voronoi(vec2 x, vec2 size, vec2 stretch, float randomness, vec2 seed) {\n"
        "\tvec2 n = floor(x);\n"
        "\tvec2 f = fract(x);\n"
        "\n"
        "\tvec2 mg, mr, mc;\n"
        "\tfloat md = 8.0;\n"
        "\tfor (int j=-1; j<=1; j++)\n"
        "\tfor (int i=-1; i<=1; i++) {\n"
        "\t\tvec2 g = vec2(float(i),float(j));\n"
        "\t\tvec2 o = randomness*rand2(seed + mod(n + g + size, size));\n"
        "\t\tvec2 c = g + o;\n"
        "\t\tvec2 r = c - f;\n"
        "\t\tvec2 rr = r*stretch;\n"
        "\t\tfloat d = dot(rr,rr);\n"
        "\n"
        "\t\tif (d<md) {\n"
        "\t\t\tmc = c;\n"
        "\t\t\tmd = d;\n"
        "\t\t\tmr = r;\n"
        "\t\t\tmg = g;\n"
        "\t\t}\n"
        "\t}\n"
        "\n"
        "\tmd = 8.0;\n"
        "\tfor (int j=-2; j<=2; j++)\n"
        "\tfor (int i=-2; i<=2; i++) {\n"
        "\t\tvec2 g = mg + vec2(float(i),float(j));\n"
        "\t\tvec2 o = randomness*rand2(seed + mod(n + g + size, size));\n"
        "\t\tvec2 r = g + o - f;\n"
        "\t\tvec2 rr = (mr-r)*stretch;\n"
        "\t\tif (dot(rr,rr)>0.00001)\n"
        "\t   \t\tmd = min(md, dot(0.5*(mr+r)*stretch, normalize((r-mr)*stretch)));\n"
        "\t}\n"
        "\n"
        "\treturn vec3(md, mc+n);\n"
        "}\n"
        "\n"
        "vec4 voronoi(vec2 uv, vec2 size, vec2 stretch, float intensity, float randomness, float seed) {\n"
        "\tuv *= size;\n"
        "\tvec3 v = iq_voronoi(uv, size, stretch, randomness, rand2(vec2(seed, 1.0-seed)));\n"
        "\treturn vec4(v.yz, intensity*length((uv-v.yz)*stretch), v.x);\n"
        "}\n";
    d.code =
        "vec4 $(name_uv)_xyzw = voronoi($uv, vec2($scale_x, $scale_y), vec2($stretch_y, $stretch_x), $intensity, $randomness, $seed);";
    add_output(d, Value_type::grayscale, "$(name_uv)_xyzw.z"); // Nodes
    add_output(d, Value_type::grayscale, "$(name_uv)_xyzw.w"); // Borders
    add_output(d, Value_type::rgb, "rand3(fract(floor($(name_uv)_xyzw.xy)/vec2($scale_x, $scale_y)))"); // Random color
    add_output(d, Value_type::rgba, "round( vec4(fract(($(name_uv)_xyzw.xy-1.0)/vec2($scale_x, $scale_y)), vec2(2.0)/vec2($scale_x, $scale_y)) * 4096.0 ) / 4096.0"); // Fill
    return d;
}

// wavelet and wavelet_noise are renamed old_*: the newer node defines them differently.
// Wavelet Noise - ported from Material Maker wavelet_noise.mmg (MIT).
auto build_wavelet_noise_legacy() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "wavelet_noise_legacy";
    d.label    = "Wavelet Noise (wavelet_noise.mmg)";
    d.category = "Legacy";
    add_enum(
        d, "type", "Type",
        {
            Enum_value{"Add 1", "1"},
            Enum_value{"Add 2", "2"},
            Enum_value{"Add 3", "3"},
            Enum_value{"Mult 2", "-2"},
            Enum_value{"Mult 3", "-3"}
        },
        0
    );
    add_float(d, "scale_x", "Scale X", 1.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "scale_y", "Scale Y", 1.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "iterations", "Iterations", 3.0f, 1.0f, 10.0f, 1.0f);
    add_float(d, "persistence", "Persistence", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "frequency", "Frequency", 2.0f, 0.0f, 2.0f, 0.01f);
    add_float(d, "offset", "Offset", 0.0f, -1.0f, 1.0f, 0.01f);
    d.global =
        "float old_wavelet(vec2 uv, vec2 size, float s, float frequency, float offset) {\n"
        "\tuv = mod(uv, size);\n"
        "\tvec2 seed = fract(floor(uv)*0.1236754+vec2(s));\n"
        "\tuv = fract(uv);\n"
        "\tvec2 ruv = uv-0.5;\n"
        "\tfloat a = rand(seed)*6.28;\n"
        "\tfloat ca = cos(a);\n"
        "\tfloat sa = sin(a);\n"
        "\truv = vec2(ca*ruv.x + sa*ruv.y, -sa*ruv.x + ca*ruv.y);\n"
        "\treturn (0.5*sin(ruv.x*6.28*frequency+offset)+0.5)*max(0.0, 1.0-2.0*length(uv-vec2(0.5)));\n"
        "}\n"
        "\n"
        "float old_wavelet_noise(vec2 uv, vec2 size, int iterations, float persistence, float seed, float frequency, float offset, float type) {\n"
        "\tfloat rv = 0.0;\n"
        "\tfloat acc = 0.0;\n"
        "\tvec2 seed2 = rand2(vec2(seed));\n"
        "\tvec2 local_uv = uv * size;\n"
        "\tfloat q = 1.0;\n"
        "\tfor (int i = 0; i < iterations; ++i) {\n"
        "\t\trv += q*old_wavelet(local_uv, size, seed, frequency, offset);\n"
        "\t\trv += q*old_wavelet(local_uv+vec2(0.5), size, seed+0.1, frequency, offset);\n"
        "\t\tacc += q;\n"
        "\t\tif (type > 0.0) {\n"
        "\t\t\tlocal_uv += type*uv;\n"
        "\t\t\tsize += vec2(type);\n"
        "\t\t} else {\n"
        "\t\t\tlocal_uv *= -type;\n"
        "\t\t\tsize *= -type;\n"
        "\t\t}\n"
        "\t\tlocal_uv += seed2; \n"
        "\t\tseed2 = rand2(seed2);\n"
        "\t\tq *= persistence;\n"
        "\t\tseed += 0.1;\n"
        "\t}\n"
        "\treturn rv / acc;\n"
        "}";
    add_output(d, Value_type::grayscale, "old_wavelet_noise($(uv), vec2($(scale_x), $(scale_y)), int($(iterations)), $(persistence), $(seed), $frequency, $offset, $type)"); // Output
    return d;
}

// Weave - ported from Material Maker weave.mmg (MIT).
auto build_weave_legacy() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "weave_legacy";
    d.label    = "Weave (weave.mmg)";
    d.category = "Legacy";
    add_input(d, "width_map", Value_type::grayscale, "1.0");
    add_float(d, "columns", "Size X", 4.0f, 2.0f, 32.0f, 1.0f);
    add_float(d, "rows", "Size Y", 4.0f, 2.0f, 32.0f, 1.0f);
    add_float(d, "width", "Width", 0.9f, 0.0f, 1.0f, 0.05f);
    d.global =
        "float oldweave(vec2 uv, vec2 count, float width) {\n"
        "\tuv *= count;\n"
        "\tfloat c = (sin(3.1415926*(uv.x+floor(uv.y)))*0.5+0.5)*step(abs(fract(uv.y)-0.5), width*0.5);\n"
        "\tc = max(c, (sin(3.1415926*(1.0+uv.y+floor(uv.x)))*0.5+0.5)*step(abs(fract(uv.x)-0.5), width*0.5));\n"
        "\treturn c;\n"
        "}";
    add_output(d, Value_type::grayscale, "oldweave($uv, vec2($columns, $rows), $width*$width_map($uv))"); // Output
    return d;
}

} // anonymous namespace

void register_texture_nodes_legacy(Texture_node_registry& registry)
{
    registry.add(build_beehive_legacy(), Palette_visibility::visible, "legacy");
    registry.add(build_bricks_legacy(), Palette_visibility::visible, "legacy");
    registry.add(build_bricks_uneven(), Palette_visibility::visible, "legacy");
    registry.add(build_fbm_legacy(), Palette_visibility::visible, "legacy");
    registry.add(build_fbm2(), Palette_visibility::visible, "legacy");
    registry.add(build_fill_to_random_color(), Palette_visibility::visible, "legacy");
    registry.add(build_fill_to_random_color2(), Palette_visibility::visible, "legacy");
    registry.add(build_japanese_glyphs_legacy(), Palette_visibility::visible, "legacy");
    registry.add(build_kaleidoscope_legacy(), Palette_visibility::visible, "legacy");
    registry.add(build_noise_legacy(), Palette_visibility::visible, "legacy");
    registry.add(build_roman_numerals_legacy(), Palette_visibility::visible, "legacy");
    registry.add(build_scratches_legacy(), Palette_visibility::visible, "legacy");
    registry.add(build_sdline(), Palette_visibility::visible, "legacy");
    registry.add(build_voronoi_legacy(), Palette_visibility::visible, "legacy");
    registry.add(build_wavelet_noise_legacy(), Palette_visibility::visible, "legacy");
    registry.add(build_weave_legacy(), Palette_visibility::visible, "legacy");
}

} // namespace editor
