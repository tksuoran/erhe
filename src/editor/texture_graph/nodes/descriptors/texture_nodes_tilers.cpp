#include "texture_graph/nodes/texture_node_builder.hpp"

#include "texture_graph/nodes/texture_node_includes.hpp"

#include "erhe_texgen/node_descriptor.hpp"

namespace editor {

namespace {

// Tiler - ported from Material Maker tiler.mmg (MIT).
auto build_tiler() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "tiler";
    d.label    = "Tiler";
    d.category = "Transform";
    d.includes = {&mm_include_custom_uv()};
    add_input(d, "in", Value_type::grayscale, "0.0", true);
    add_input(d, "mask", Value_type::grayscale, "1.0", true);
    add_float(d, "tx", "Tile X", 4.0f, 1.0f, 64.0f, 1.0f);
    add_float(d, "ty", "Tile Y", 4.0f, 1.0f, 64.0f, 1.0f);
    add_float(d, "overlap", "Overlap", 2.0f, 0.0f, 5.0f, 1.0f);
    add_enum(
        d, "inputs", "Inputs",
        {
            Enum_value{"1", " 1.0"},
            Enum_value{"4", "2.0"},
            Enum_value{"16", "4.0"}
        },
        0
    );
    add_float(d, "scale_x", "Scale X", 0.5f, 0.0f, 2.0f, 0.01f);
    add_float(d, "scale_y", "Scale Y", 0.5f, 0.0f, 2.0f, 0.01f);
    add_float(d, "fixed_offset", "Fixed Offset", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "offset", "Rnd Offset", 0.25f, 0.0f, 1.0f, 0.01f);
    add_float(d, "rotate", "Rnd Rotate", 45.0f, 0.0f, 180.0f, 0.1f);
    add_float(d, "scale", "Rnd Scale", 0.2f, 0.0f, 1.0f, 0.01f);
    add_float(d, "value", "Rnd Value", 1.0f, 0.0f, 1.0f, 0.01f);
    add_bool(d, "variations", "Variations", false);
    d.instance =
        "vec4 tiler_$(name)(vec2 uv, vec2 tile, int overlap, inout vec3 instance_uv, inout vec2 center_uv, vec2 _seed) {\n"
        "\tfloat c = 0.0;\n"
        "\tvec3 rc = vec3(0.0);\n"
        "\tvec3 rc1;\n"
        "\tfor (int dx = -overlap; dx <= overlap; ++dx) {\n"
        "\t\tfor (int dy = -overlap; dy <= overlap; ++dy) {\n"
        "\t\t\tvec2 pos = uv*tile+vec2(float(dx), float(dy)); pos = fract((floor(mod(pos, tile))+vec2(0.5))/tile)-vec2(0.5);\n"
        "\t\t\tvec2 seed = rand2(pos+_seed);\n"
        "\t\t\trc1 = rand3(seed);\n"
        "\t\t\tvec2 tile_index = floor(uv * tile) + vec2(float(dx), float(dy));\n"
        "\t\t\tpos += vec2(($fixed_offset/tile.x)*mod(mod(tile_index.y, tile.y), 2.0), 0.0)+$offset*seed/tile;\n"
        "\t\t\tfloat mask = $mask(fract(pos+vec2(0.5)));\n"
        "\t\t\tif (mask > 0.01) {\n"
        "\t\t\t\tvec2 pv = fract(uv - pos)-vec2(0.5);\n"
        "\t\t\t\tseed = rand2(seed);\n"
        "\t\t\t\tfloat angle = (seed.x * 2.0 - 1.0) * $rotate * 0.01745329251;\n"
        "\t\t\t\tfloat ca = cos(angle);\n"
        "\t\t\t\tfloat sa = sin(angle);\n"
        "\t\t\t\tpv = vec2(ca*pv.x+sa*pv.y, -sa*pv.x+ca*pv.y);\n"
        "\t\t\t\tpv *= (seed.y-0.5)*2.0*$scale+1.0;\n"
        "\t\t\t\tpv /= vec2($scale_x, $scale_y);\n"
        "\t\t\t\tpv += vec2(0.5);\n"
        "\t\t\t\tseed = rand2(seed);\n"
        "\t\t\t\tvec2 clamped_pv = clamp(pv, vec2(0.0), vec2(1.0));\n"
        "\t\t\t\tif (pv.x != clamped_pv.x || pv.y != clamped_pv.y) {\n"
        "\t\t\t\t\tcontinue;\n"
        "\t\t\t\t}\n"
        "\t\t\t\tvec2 full_uv = pv;\n"
        "\t\t\t\tpv = get_from_tileset($inputs, seed.x, pv);\n"
        "\t\t\t\tfloat c1 = $in.variation(pv, $variations ? seed.x : 0.0)*mask*(1.0-$value*seed.x);\n"
        "\t\t\t\trc = mix(rc, rc1, step(c, c1));\n"
        "\t\t\t\tinstance_uv = mix(instance_uv, vec3(full_uv, seed.x), step(c, c1));\n"
        "\t\t\t\tcenter_uv = mix(center_uv, pos+vec2(0.5), step(c, c1));\n"
        "\t\t\t\tc = max(c, c1);\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn vec4(rc, c);\n"
        "}";
    d.code =
        "vec3 $(name_uv)_instance_uv = vec3(0.0);\n"
        "vec2 $(name_uv)_center_uv = vec2(0.0);\n"
        "vec4 $(name_uv)_rch = tiler_$(name)($uv, vec2($tx, $ty), int($overlap), $(name_uv)_instance_uv, $(name_uv)_center_uv, vec2(float($seed)));";
    add_output(d, Value_type::grayscale, "$(name_uv)_rch.a"); // Output
    add_output(d, Value_type::rgb, "$(name_uv)_rch.rgb"); // Instance map
    add_output(d, Value_type::rgb, "$(name_uv)_instance_uv"); // Instance UV
    add_output(d, Value_type::rgb, "vec3($(name_uv)_center_uv, 0.0)"); // Instance center
    return d;
}


// Color Tiler - ported from Material Maker tiler_color.mmg (MIT).
auto build_tiler_color() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "tiler_color";
    d.label    = "Color Tiler";
    d.category = "Transform";
    add_input(d, "in", Value_type::rgba, "vec4(0.0)", true);
    add_input(d, "mask", Value_type::grayscale, "1.0", true);
    add_float(d, "tx", "Tile X", 4.0f, 1.0f, 64.0f, 1.0f);
    add_float(d, "ty", "Tile Y", 4.0f, 1.0f, 64.0f, 1.0f);
    add_float(d, "overlap", "Overlap", 1.0f, 0.0f, 5.0f, 1.0f);
    add_enum(
        d, "select_inputs", "Inputs",
        {
            Enum_value{"1", " "},
            Enum_value{"4", "pv = clamp(0.5*(pv+floor(rand2(seed)*2.0)), vec2(0.0), vec2(1.0));"},
            Enum_value{"16", "pv = clamp(0.25*(pv+floor(rand2(seed)*4.0)), vec2(0.0), vec2(1.0));"}
        },
        0
    );
    add_float(d, "scale_x", "Scale X", 1.0f, 0.0f, 2.0f, 0.01f);
    add_float(d, "scale_y", "Scale Y", 1.0f, 0.0f, 2.0f, 0.01f);
    add_float(d, "fixed_offset", "Fixed Offset", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "offset", "Rnd Offset", 0.25f, 0.0f, 1.0f, 0.01f);
    add_float(d, "rotate", "Rnd Rotate", 45.0f, 0.0f, 180.0f, 0.1f);
    add_float(d, "scale", "Rnd Scale", 0.2f, 0.0f, 1.0f, 0.01f);
    add_float(d, "opacity", "Rnd Opacity", 0.0f, 0.0f, 1.0f, 0.01f);
    add_bool(d, "variations", "Variations", false);
    d.instance =
        "vec4 tiler_$(name)(vec2 uv, vec2 tile, int overlap, vec2 _seed, out vec3 random_color) {\n"
        "\tvec4 c = vec4(0.0);\n"
        "\tvec3 rc = vec3(0.0);\n"
        "\tvec3 rc1;\n"
        "\tfor (int dx = -overlap; dx <= overlap; ++dx) {\n"
        "\t\tfor (int dy = -overlap; dy <= overlap; ++dy) {\n"
        "\t\t\tvec2 pos = uv*tile+vec2(float(dx), float(dy)); pos = fract((floor(mod(pos, tile))+vec2(0.5))/tile)-vec2(0.5);\n"
        "\t\t\tvec2 seed = rand2(pos+_seed);\n"
        "\t\t\trc1 = rand3(seed);\n"
        "\t\t\tpos = fract(pos+vec2($fixed_offset/tile.x, 0.0)*floor(mod(pos.y*tile.y, 2.0))+$offset*seed/tile);\n"
        "\t\t\tfloat mask = $mask(fract(pos+vec2(0.5)));\n"
        "\t\t\tif (mask > 0.01) {\n"
        "\t\t\t\tvec2 pv = fract(uv - pos)-vec2(0.5);\n"
        "\t\t\t\tseed = rand2(seed);\n"
        "\t\t\t\tfloat angle = (seed.x * 2.0 - 1.0) * $rotate * 0.01745329251;\n"
        "\t\t\t\tfloat ca = cos(angle);\n"
        "\t\t\t\tfloat sa = sin(angle);\n"
        "\t\t\t\tpv = vec2(ca*pv.x+sa*pv.y, -sa*pv.x+ca*pv.y);\n"
        "\t\t\t\tpv *= (seed.y-0.5)*2.0*$scale+1.0;\n"
        "\t\t\t\tpv /= vec2($scale_x, $scale_y);\n"
        "\t\t\t\tpv += vec2(0.5);\n"
        "\t\t\t\tpv = clamp(pv, vec2(0.0), vec2(1.0));\n"
        "\t\t\t\t$select_inputs\n"
        "\t\t\t\tvec4 n = $in.variation(pv, $variations ? seed.x : 0.0);\n"
        "\t\t\t\tseed = rand2(seed);\n"
        "\t\t\t\tfloat na = n.a*mask*(1.0-$opacity*seed.x);\n"
        "\t\t\t\tfloat a = (1.0-c.a)*(1.0*na);\n"
        "\t\t\t\tc = mix(c, n, na);\n"
        "\t\t\t\trc = mix(rc, rc1, n.a);\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\trandom_color = rc;\n"
        "\treturn c;\n"
        "}\n";
    d.code =
        "vec3 $(name_uv)_random_color;\n"
        "vec4 $(name_uv)_tiled_output = tiler_$(name)($uv, vec2($tx, $ty), int($overlap), vec2(float($seed)), $(name_uv)_random_color);";
    add_output(d, Value_type::rgba, "$(name_uv)_tiled_output"); // Output
    add_output(d, Value_type::rgb, "$(name_uv)_random_color"); // Instance Map
    return d;
}


// Advanced Tiler - ported from Material Maker tiler_advanced.mmg (MIT).
auto build_tiler_advanced() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "tiler_advanced";
    d.label    = "Advanced Tiler";
    d.category = "Transform";
    d.includes = {&mm_include_custom_uv()};
    add_input(d, "in", Value_type::grayscale, "0.0", true);
    add_input(d, "mask", Value_type::grayscale, "1.0", true);
    add_input(d, "color1", Value_type::rgba, "vec4(rand2($uv+vec2(float($seed))), rand2($uv-vec2(float($seed))))");
    add_input(d, "color2", Value_type::rgba, "vec4(rand2(-$uv+vec2(float($seed))), rand2(-$uv-vec2(float($seed))))");
    add_input(d, "tr_x", Value_type::grayscale, "1.0", true);
    add_input(d, "tr_y", Value_type::grayscale, "1.0", true);
    add_input(d, "r", Value_type::grayscale, "1.0", true);
    add_input(d, "sc_x", Value_type::grayscale, "1.0", true);
    add_input(d, "sc_y", Value_type::grayscale, "1.0", true);
    add_float(d, "tx", "Tile X", 4.0f, 1.0f, 64.0f, 1.0f);
    add_float(d, "ty", "Tile Y", 4.0f, 1.0f, 64.0f, 1.0f);
    add_float(d, "overlap", "Overlap", 1.0f, 0.0f, 5.0f, 1.0f);
    add_enum(
        d, "inputs", "Inputs",
        {
            Enum_value{"1", " 1.0"},
            Enum_value{"4", "2.0"},
            Enum_value{"16", "4.0"}
        },
        0
    );
    add_float(d, "translate_x", "Translate X", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "translate_y", "Translate Y", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "rotate", "Rotate", 0.0f, 0.0f, 180.0f, 0.1f);
    add_float(d, "scale_x", "Scale X", 1.0f, 0.0f, 2.0f, 0.01f);
    add_float(d, "scale_y", "Scale Y", 1.0f, 0.0f, 2.0f, 0.01f);
    add_bool(d, "variations", "Variations", false);
    d.instance =
        "vec4 tiler_$(name)(vec2 uv, vec2 tile, int overlap, inout vec3 instance_uv, float _seed) {\n"
        "\tfloat c = 0.0;\n"
        "\tvec2 map_uv = vec2(0.0);\n"
        "\tfor (int dx = -overlap; dx <= overlap; ++dx) {\n"
        "\t\tfor (int dy = -overlap; dy <= overlap; ++dy) {\n"
        "\t\t\tvec2 pos = uv*tile+vec2(float(dx), float(dy)); pos = fract((floor(mod(pos, tile))+vec2(0.5))/tile)-vec2(0.5);\n"
        "\t\t\tfloat mask = $mask(fract(pos+vec2(0.5)));\n"
        "\t\t\tif (mask > 0.01) {\n"
        "\t\t\t\tvec2 pv = fract(uv - pos)-vec2(0.5);\n"
        "\t\t\t\tpos = fract(pos+vec2(0.5));\n"
        "\t\t\t\tpv -= vec2($translate_x*$tr_x(pos), $translate_y*$tr_y(pos))/tile;\n"
        "\t\t\t\tfloat angle = $r(pos) * $rotate * 0.01745329251;\n"
        "\t\t\t\tfloat ca = cos(angle);\n"
        "\t\t\t\tfloat sa = sin(angle);\n"
        "\t\t\t\tpv = vec2(ca*pv.x+sa*pv.y, -sa*pv.x+ca*pv.y);\n"
        "\t\t\t\tpv /= vec2($scale_x*$sc_x(pos), $scale_y*$sc_y(pos));\n"
        "\t\t\t\tpv += vec2(0.5);\n"
        "\t\t\t\tvec2 clamped_pv = clamp(pv, vec2(0.0), vec2(1.0));\n"
        "\t\t\t\tif (pv.x != clamped_pv.x || pv.y != clamped_pv.y) {\n"
        "\t\t\t\t\tcontinue;\n"
        "\t\t\t\t}\n"
        "\t\t\t\tvec2 seed = rand2(vec2(_seed)+pos);\n"
        "\t\t\t\tvec2 full_uv = pv;\n"
        "\t\t\t\tpv = get_from_tileset($inputs, seed.x, pv);\n"
        "\t\t\t\tfloat c1 = $in.variation(pv, $variations ? seed.x : 0.0)*mask;\n"
        "\t\t\t\tc = max(c, c1);\n"
        "\t\t\t\tmap_uv = mix(map_uv, pos, step(c, c1));\n"
        "\t\t\t\tinstance_uv = mix(instance_uv, vec3(full_uv, seed.x), step(c, c1));\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn vec4(map_uv, 0.0, c);\n"
        "}";
    d.code =
        "vec3 $(name_uv)_instance_uv = vec3(0.0);\n"
        "vec4 $(name_uv)_rch = tiler_$(name)($uv, vec2($tx, $ty), int($overlap), $(name_uv)_instance_uv, float($seed));";
    add_output(d, Value_type::grayscale, "$(name_uv)_rch.a"); // Output
    add_output(d, Value_type::rgba, "$color1($(name_uv)_rch.rg)"); // Instance map 1
    add_output(d, Value_type::rgba, "$color2($(name_uv)_rch.rg)"); // Instance map 2
    add_output(d, Value_type::rgb, "$(name_uv)_instance_uv"); // Instance UV
    return d;
}


// Advanced Color Tiler - ported from Material Maker tiler_advanced_color.mmg (MIT).
auto build_tiler_advanced_color() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "tiler_advanced_color";
    d.label    = "Advanced Color Tiler";
    d.category = "Transform";
    add_input(d, "in", Value_type::rgba, "vec4(1.0)", true);
    add_input(d, "mask", Value_type::grayscale, "1.0", true);
    add_input(d, "color1", Value_type::rgba, "vec4(rand2($uv+vec2(float($seed))), rand2($uv-vec2(float($seed))))");
    add_input(d, "color2", Value_type::rgba, "vec4(rand2(-$uv+vec2(float($seed))), rand2(-$uv-vec2(float($seed))))");
    add_input(d, "tr_x", Value_type::grayscale, "1.0", true);
    add_input(d, "tr_y", Value_type::grayscale, "1.0", true);
    add_input(d, "r", Value_type::grayscale, "1.0", true);
    add_input(d, "sc_x", Value_type::grayscale, "1.0", true);
    add_input(d, "sc_y", Value_type::grayscale, "1.0", true);
    add_float(d, "tx", "Tile X", 4.0f, 1.0f, 64.0f, 1.0f);
    add_float(d, "ty", "Tile Y", 4.0f, 1.0f, 64.0f, 1.0f);
    add_float(d, "overlap", "Overlap", 1.0f, 0.0f, 5.0f, 1.0f);
    add_enum(
        d, "select_inputs", "Inputs",
        {
            Enum_value{"1", " "},
            Enum_value{"4", "pv = clamp(0.5*(pv+floor(rand2(seed)*2.0)), vec2(0.0), vec2(1.0));"},
            Enum_value{"16", "pv = clamp(0.25*(pv+floor(rand2(seed)*4.0)), vec2(0.0), vec2(1.0));"}
        },
        0
    );
    add_float(d, "translate_x", "Translate X", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "translate_y", "Translate Y", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "rotate", "Rotate", 0.0f, 0.0f, 180.0f, 0.1f);
    add_float(d, "scale_x", "Scale X", 1.0f, 0.0f, 2.0f, 0.01f);
    add_float(d, "scale_y", "Scale Y", 1.0f, 0.0f, 2.0f, 0.01f);
    add_bool(d, "variations", "Variations", false);
    d.instance =
        "vec4 tiler_$(name)(vec2 uv, vec2 tile, int overlap, float _seed, out vec2 outmapuv) {\n"
        "\t// $seed\n"
        "\tvec4 c = vec4(0.0);\n"
        "\toutmapuv = vec2(0.0);\n"
        "\tfor (int dx = -overlap; dx <= overlap; ++dx) {\n"
        "\t\tfor (int dy = -overlap; dy <= overlap; ++dy) {\n"
        "\t\t\tvec2 pos = uv*tile+vec2(float(dx), float(dy)); pos = fract((floor(mod(pos, tile))+vec2(0.5))/tile)-vec2(0.5);\n"
        "\t\t\tfloat mask = $mask(fract(pos+vec2(0.5)));\n"
        "\t\t\tif (mask > 0.01) {\n"
        "\t\t\t\tvec2 pv = fract(uv - pos)-vec2(0.5);\n"
        "\t\t\t\tpos = fract(pos+vec2(0.5));\n"
        "\t\t\t\tpv -= vec2($translate_x*$tr_x(pos), $translate_y*$tr_y(pos))/tile;\n"
        "\t\t\t\tfloat angle = $r(pos) * $rotate * 0.01745329251;\n"
        "\t\t\t\tfloat ca = cos(angle);\n"
        "\t\t\t\tfloat sa = sin(angle);\n"
        "\t\t\t\tpv = vec2(ca*pv.x+sa*pv.y, -sa*pv.x+ca*pv.y);\n"
        "\t\t\t\tpv /= vec2($scale_x*$sc_x(pos), $scale_y*$sc_y(pos));\n"
        "\t\t\t\tpv += vec2(0.5);\n"
        "\t\t\t\tvec2 clamped_pv = clamp(pv, vec2(0.0), vec2(1.0));\n"
        "\t\t\t\tif (pv.x != clamped_pv.x || pv.y != clamped_pv.y) {\n"
        "\t\t\t\t\tcontinue;\n"
        "\t\t\t\t}\n"
        "\t\t\t\tvec2 seed = rand2(vec2(_seed)+pos);\n"
        "\t\t\t\t$select_inputs\n"
        "\t\t\t\tvec4 n = $in.variation(pv, $variations ? seed.x : 0.0);\n"
        "\t\t\t\tfloat na = n.a*mask;\n"
        "\t\t\t\toutmapuv = mix(outmapuv, pos, step(c.a, na));\n"
        "\t\t\t\tc = mix(c, n, na);\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn c;\n"
        "}\n";
    d.code =
        "vec2 $(name_uv)_mapuv;\n"
        "vec4 $(name_uv)_rch = tiler_$(name)($uv, vec2($tx, $ty), int($overlap), float($seed), $(name_uv)_mapuv);";
    add_output(d, Value_type::rgba, "$(name_uv)_rch"); // Output
    add_output(d, Value_type::rgba, "$color1($(name_uv)_mapuv)"); // Instance map 1
    add_output(d, Value_type::rgba, "$color2($(name_uv)_mapuv)"); // Instance map 2
    return d;
}


// Splatter - ported from Material Maker splatter.mmg (MIT).
auto build_splatter() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "splatter";
    d.label    = "Splatter";
    d.category = "Transform";
    d.includes = {&mm_include_custom_uv()};
    add_input(d, "in", Value_type::grayscale, "0.0", true);
    add_input(d, "mask", Value_type::grayscale, "1.0", true);
    add_float(d, "count", "Count", 25.0f, 1.0f, 100.0f, 1.0f);
    add_enum(
        d, "inputs", "Inputs",
        {
            Enum_value{"1", " 1.0"},
            Enum_value{"4", "2.0"},
            Enum_value{"16", "4.0"}
        },
        0
    );
    add_float(d, "scale_x", "Scale X", 1.0f, 0.0f, 2.0f, 0.01f);
    add_float(d, "scale_y", "Scale Y", 1.0f, 0.0f, 2.0f, 0.01f);
    add_float(d, "rotate", "Rnd Rotate", 0.0f, 0.0f, 180.0f, 0.1f);
    add_float(d, "scale", "Rnd Scale", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "value", "Rnd Value", 0.0f, 0.0f, 1.0f, 0.01f);
    add_bool(d, "variations", "Variations", false);
    d.instance =
        "vec4 splatter_$(name)(vec2 uv, int count, inout vec3 instance_uv, inout vec3 center_uv, vec2 seed) {\n"
        "\tfloat c = 0.0;\n"
        "\tvec3 rc = vec3(0.0);\n"
        "\tvec3 rc1;\n"
        "\tfor (int i = 0; i < count; ++i) {\n"
        "\t\tseed = rand2(seed);\n"
        "\t\trc1 = rand3(seed);\n"
        "\t\tvec2 pos = fract(seed+vec2(0.5));\n"
        "\t\tfloat mask = $mask(pos);\n"
        "\t\tif (mask > 0.01) {\n"
        "\t\t\tvec2 pv = fract(uv - seed)-vec2(0.5);\n"
        "\t\t\tseed = rand2(seed);\n"
        "\t\t\tfloat angle = (seed.x * 2.0 - 1.0) * $rotate * 0.01745329251;\n"
        "\t\t\tfloat ca = cos(angle);\n"
        "\t\t\tfloat sa = sin(angle);\n"
        "\t\t\tpv = vec2(ca*pv.x+sa*pv.y, -sa*pv.x+ca*pv.y);\n"
        "\t\t\tpv *= (seed.y-0.5)*2.0*$scale+1.0;\n"
        "\t\t\tpv /= vec2($scale_x, $scale_y);\n"
        "\t\t\tpv += vec2(0.5);\n"
        "\t\t\tseed = rand2(seed);\n"
        "\t\t\tvec2 clamped_pv = clamp(pv, vec2(0.0), vec2(1.0));\n"
        "\t\t\tif (pv.x != clamped_pv.x || pv.y != clamped_pv.y) {\n"
        "\t\t\t\tcontinue;\n"
        "\t\t\t}\n"
        "\t\t\tvec2 full_uv = pv;\n"
        "\t\t\tpv = get_from_tileset($inputs, seed.x, pv);\n"
        "\t\t\tfloat c1 = $in.variation(pv, $variations ? seed.x : 0.0)*mask*(1.0-$value*seed.x);\n"
        "\t\t\tc = max(c, c1);\n"
        "\t\t\trc = mix(rc, rc1, step(c, c1));\n"
        "\t\t\tinstance_uv = mix(instance_uv, vec3(full_uv, seed.x), step(c, c1));\n"
        "\t\t\tcenter_uv = mix(center_uv, vec3(pos, seed.x), step(c, c1));\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn vec4(rc, c);\n"
        "}\n";
    d.code =
        "vec3 $(name_uv)_instance_uv = vec3(0.0);\n"
        "vec3 $(name_uv)_center_uv = vec3(0.0);\n"
        "vec4 $(name_uv)_rch = splatter_$(name)($uv, int($count), $(name_uv)_instance_uv, $(name_uv)_center_uv, vec2(float($seed)));";
    add_output(d, Value_type::grayscale, "$(name_uv)_rch.a"); // Output
    add_output(d, Value_type::rgb, "$(name_uv)_rch.rgb"); // Instance map
    add_output(d, Value_type::rgb, "$(name_uv)_instance_uv"); // Instance UV
    add_output(d, Value_type::rgb, "$(name_uv)_center_uv"); // Instance center
    return d;
}


// Color Splatter - ported from Material Maker splatter_color.mmg (MIT).
auto build_splatter_color() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "splatter_color";
    d.label    = "Color Splatter";
    d.category = "Transform";
    add_input(d, "in", Value_type::rgba, "vec4(0.0, 0.0, 0.0, 0.0)", true);
    add_input(d, "mask", Value_type::grayscale, "1.0", true);
    add_float(d, "count", "Count", 25.0f, 1.0f, 100.0f, 1.0f);
    add_enum(
        d, "select_inputs", "Inputs",
        {
            Enum_value{"1", " "},
            Enum_value{"4", "pv = clamp(0.5*(pv+floor(rand2(seed)*2.0)), vec2(0.0), vec2(1.0));"},
            Enum_value{"16", "pv = clamp(0.25*(pv+floor(rand2(seed)*4.0)), vec2(0.0), vec2(1.0));"}
        },
        0
    );
    add_float(d, "scale_x", "Scale X", 1.0f, 0.0f, 2.0f, 0.01f);
    add_float(d, "scale_y", "Scale Y", 1.0f, 0.0f, 2.0f, 0.01f);
    add_float(d, "rotate", "Rnd Rotate", 0.0f, 0.0f, 180.0f, 0.1f);
    add_float(d, "scale", "Rnd Scale", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "opacity", "Rnd Opacity", 0.0f, 0.0f, 1.0f, 0.01f);
    add_bool(d, "variations", "Variations", false);
    d.instance =
        "vec4 splatter_$(name)(vec2 uv, int count, vec2 seed) {\n"
        "\tvec4 c = vec4(0.0);\n"
        "\tfor (int i = 0; i < count; ++i) {\n"
        "\t\tseed = rand2(seed);\n"
        "\t\tfloat mask = $mask(fract(seed+vec2(0.5)));\n"
        "\t\tif (mask > 0.01) {\n"
        "\t\t\tvec2 pv = fract(uv - seed)-vec2(0.5);\n"
        "\t\t\tseed = rand2(seed);\n"
        "\t\t\tfloat angle = (seed.x * 2.0 - 1.0) * $rotate * 0.01745329251;\n"
        "\t\t\tfloat ca = cos(angle);\n"
        "\t\t\tfloat sa = sin(angle);\n"
        "\t\t\tpv = vec2(ca*pv.x+sa*pv.y, -sa*pv.x+ca*pv.y);\n"
        "\t\t\tpv *= (seed.y-0.5)*2.0*$scale+1.0;\n"
        "\t\t\tpv /= vec2($scale_x, $scale_y);\n"
        "\t\t\tpv += vec2(0.5);\n"
        "\t\t\tseed = rand2(seed);\n"
        "\t\t\tif (pv != clamp(pv, vec2(0.0), vec2(1.0))) {\n"
        "\t\t\t\tcontinue;\n"
        "\t\t\t}\n"
        "\t\t\t$select_inputs\n"
        "\t\t\tvec4 n = $in.variation(pv, $variations ? seed.x : 0.0);\n"
        "\t\t\tfloat na = n.a*mask*(1.0-$opacity*seed.x);\n"
        "\t\t\tfloat a = (1.0-c.a)*(1.0*na);\n"
        "\t\t\tc = mix(c, n, na);\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn c;\n"
        "}\n";
    add_output(d, Value_type::rgba, "splatter_$(name)($uv, int($count), vec2(float($seed)))"); // Output
    return d;
}


// Circle Splatter - ported from Material Maker circle_splatter.mmg (MIT).
auto build_circle_splatter() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "circle_splatter";
    d.label    = "Circle Splatter";
    d.category = "Transform";
    d.includes = {&mm_include_custom_uv()};
    add_input(d, "in", Value_type::grayscale, "0.0", true);
    add_input(d, "mask", Value_type::grayscale, "1.0", true);
    add_float(d, "count", "Count", 20.0f, 1.0f, 256.0f, 1.0f);
    add_float(d, "rings", "Rings", 2.0f, 1.0f, 16.0f, 1.0f);
    add_enum(
        d, "inputs", "Inputs",
        {
            Enum_value{"1", " 1.0"},
            Enum_value{"4", "2.0"},
            Enum_value{"16", "4.0"}
        },
        0
    );
    add_float(d, "scale_x", "Scale X", 1.0f, 0.0f, 2.0f, 0.01f);
    add_float(d, "scale_y", "Scale Y", 1.0f, 0.0f, 2.0f, 0.01f);
    add_float(d, "radius", "Radius", 0.4f, 0.0f, 0.5f, 0.01f);
    add_float(d, "spiral", "Spiral", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "i_rotate", "Inc Rotate", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "i_scale", "Inc Scale", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "rotate", "Rnd Rotate", 0.0f, 0.0f, 180.0f, 0.1f);
    add_float(d, "scale", "Rnd Scale", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "value", "Rnd Value", 0.0f, 0.0f, 1.0f, 0.01f);
    add_bool(d, "variations", "Variations", false);
    d.instance =
        "vec4 splatter_$(name)(vec2 uv, int count, int rings, inout vec3 instance_uv, vec2 seed) {\n"
        "\tfloat c = 0.0;\n"
        "\tvec3 rc = vec3(0.0);\n"
        "\tvec3 rc1;\n"
        "\tseed = rand2(seed);\n"
        "\tfor (int i = 0; i < count; ++i) {\n"
        "\t\tfloat a = -1.57079632679+6.28318530718*float(i)*$rings/float(count);\n"
        "\t\tfloat rings_distance = ceil(float(i+1)*float(rings)/float(count))/float(rings);\n"
        "\t\tfloat spiral_distance = float(i+1)/float(count);\n"
        "\t\tvec2 pos = $radius*mix(rings_distance, spiral_distance, $spiral)*vec2(cos(a), sin(a));\n"
        "\t\tfloat mask = $mask(fract(pos-vec2(0.5)));\n"
        "\t\tif (mask > 0.01) {\n"
        "\t\t\tvec2 pv = uv-0.5-pos;\n"
        "\t\t\trc1 = rand3(seed);\n"
        "\t\t\tseed = rand2(seed);\n"
        "\t\t\tfloat angle = (seed.x * 2.0 - 1.0) * $rotate * 0.01745329251 + (a+1.57079632679) * $i_rotate;\n"
        "\t\t\tfloat ca = cos(angle);\n"
        "\t\t\tfloat sa = sin(angle);\n"
        "\t\t\tpv = vec2(ca*pv.x+sa*pv.y, -sa*pv.x+ca*pv.y);\n"
        "\t\t\tpv /= mix(1.0, float(i+1)/float(count+1), $i_scale);\n"
        "\t\t\tpv /= vec2($scale_x, $scale_y);\n"
        "\t\t\tpv *= (seed.y-0.5)*2.0*$scale+1.0;\n"
        "\t\t\tpv += vec2(0.5);\n"
        "\t\t\tseed = rand2(seed);\n"
        "\t\t\tvec2 test_value = clamp(pv, vec2(0.0), vec2(1.0));\n"
        "\t\t\tif (pv.x != test_value.x || pv.y != test_value.y) {\n"
        "\t\t\t\tcontinue;\n"
        "\t\t\t}\n"
        "\t\t\tvec2 full_uv = pv;\n"
        "\t\t\tpv = get_from_tileset($inputs, seed.x, pv);\n"
        "\t\t\tfloat c1 = $in.variation(pv, $variations ? seed.x : 0.0)*mask*(1.0-$value*seed.x);\n"
        "\t\t\tc = max(c, c1);\n"
        "\t\t\trc = mix(rc, rc1, step(c, c1));\n"
        "\t\t\tinstance_uv = mix(instance_uv, vec3(full_uv, seed.x), step(c, c1));\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn vec4(rc, c);\n"
        "}\n";
    d.code =
        "vec3 $(name_uv)_instance_uv = vec3(0.0);\n"
        "vec4 $(name_uv)_rch = splatter_$(name)($uv, int($count), int($rings), $(name_uv)_instance_uv, vec2(float($seed)));";
    add_output(d, Value_type::grayscale, "$(name_uv)_rch.a"); // Output
    add_output(d, Value_type::rgb, "$(name_uv)_rch.rgb"); // Instance map
    add_output(d, Value_type::rgb, "$(name_uv)_instance_uv"); // Instance UV
    return d;
}


// Color Circle Splatter - ported from Material Maker circle_splatter_color.mmg (MIT).
auto build_circle_splatter_color() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "circle_splatter_color";
    d.label    = "Color Circle Splatter";
    d.category = "Transform";
    add_input(d, "in", Value_type::rgba, "vec4(0.0, 0.0, 0.0, 1.0)", true);
    add_input(d, "mask", Value_type::grayscale, "1.0", true);
    add_float(d, "count", "Count", 20.0f, 1.0f, 256.0f, 1.0f);
    add_float(d, "rings", "Rings", 2.0f, 1.0f, 16.0f, 1.0f);
    add_enum(
        d, "select_inputs", "Inputs",
        {
            Enum_value{"1", " "},
            Enum_value{"4", "pv = clamp(0.5*(pv+floor(rand2(seed)*2.0)), vec2(0.0), vec2(1.0));"},
            Enum_value{"16", "pv = clamp(0.25*(pv+floor(rand2(seed)*4.0)), vec2(0.0), vec2(1.0));"}
        },
        0
    );
    add_float(d, "scale_x", "Scale X", 1.0f, 0.0f, 2.0f, 0.01f);
    add_float(d, "scale_y", "Scale Y", 1.0f, 0.0f, 2.0f, 0.01f);
    add_float(d, "radius", "Radius", 0.4f, 0.0f, 0.5f, 0.01f);
    add_float(d, "spiral", "Spiral", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "i_rotate", "Inc Rotate", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "i_scale", "Inc Scale", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "rotate", "Rnd Rotate", 0.0f, 0.0f, 180.0f, 0.1f);
    add_float(d, "scale", "Rnd Scale", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "opacity", "Rnd Opacity", 0.0f, 0.0f, 1.0f, 0.01f);
    add_bool(d, "variations", "Variations", false);
    d.instance =
        "vec4 splatter_$(name)(vec2 uv, int count, int rings, vec2 seed) {\n"
        "\tvec4 c = vec4(0.0);\n"
        "\tvec3 rc = vec3(0.0);\n"
        "\tvec3 rc1;\n"
        "\tseed = rand2(seed);\n"
        "\tfor (int i = 0; i < count; ++i) {\n"
        "\t\tfloat a = -1.57079632679+6.28318530718*float(i)*$rings/float(count);\n"
        "\t\tfloat rings_distance = ceil(float(i+1)*float(rings)/float(count))/float(rings);\n"
        "\t\tfloat spiral_distance = float(i+1)/float(count);\n"
        "\t\tvec2 pos = $radius*mix(rings_distance, spiral_distance, $spiral)*vec2(cos(a), sin(a));\n"
        "\t\tfloat mask = $mask(fract(pos-vec2(0.5)));\n"
        "\t\tif (mask > 0.01) {\n"
        "\t\t\tvec2 pv = uv-0.5-pos;\n"
        "\t\t\trc1 = rand3(seed);\n"
        "\t\t\tseed = rand2(seed);\n"
        "\t\t\tfloat angle = (seed.x * 2.0 - 1.0) * $rotate * 0.01745329251 + (a+1.57079632679) * $i_rotate;\n"
        "\t\t\tfloat ca = cos(angle);\n"
        "\t\t\tfloat sa = sin(angle);\n"
        "\t\t\tpv = vec2(ca*pv.x+sa*pv.y, -sa*pv.x+ca*pv.y);\n"
        "\t\t\tpv /= mix(1.0, float(i+1)/float(count+1), $i_scale);\n"
        "\t\t\tpv /= vec2($scale_x, $scale_y);\n"
        "\t\t\tpv *= (seed.y-0.5)*2.0*$scale+1.0;\n"
        "\t\t\tpv += vec2(0.5);\n"
        "\t\t\tseed = rand2(seed);\n"
        "\t\t\tif (pv != clamp(pv, vec2(0.0), vec2(1.0))) {\n"
        "\t\t\t\tcontinue;\n"
        "\t\t\t}\n"
        "\t\t\t$select_inputs\n"
        "\t\t\tvec4 n = $in.variation(pv, $variations ? seed.x : 0.0);\n"
        "\t\t\tfloat na = n.a*mask*(1.0-$opacity*seed.x);\t\t\t\n"
        "\t\t\tc = mix(c, n, na);\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn c;\n"
        "}\n";
    add_output(d, Value_type::rgba, "splatter_$(name)($uv, int($count), int($rings), vec2(float($seed)))"); // Output
    return d;
}


// Tile 2x2 Variations - ported from Material Maker tile2x2_variations.mmg (MIT).
auto build_tile2x2_variations() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "tile2x2_variations";
    d.label    = "Tile 2x2 Variations";
    d.category = "Transform";
    add_input(d, "in", Value_type::rgba, "vec4(0.0)", true);
    add_output(d, Value_type::rgba, "($uv.y < 0.5) ? (($uv.x < 0.5) ? ($in.variation(2.0*$uv, $seed)) : ($in.variation(2.0*$uv-vec2(1.0, 0.0), $seed+0.1))) : (($uv.x < 0.5) ? ($in.variation(2.0*$uv-vec2(0.0, 1.0), $seed+0.2)) : ($in.variation(2.0*$uv-vec2(1.0, 1.0), $seed+0.3)))"); // Output
    return d;
}

} // namespace

void register_texture_nodes_tilers(Texture_node_registry& registry)
{
    registry.add(build_tiler(), Palette_visibility::visible, "tilers");
    registry.add(build_tiler_color(), Palette_visibility::visible, "tilers");
    registry.add(build_tiler_advanced(), Palette_visibility::visible, "tilers");
    registry.add(build_tiler_advanced_color(), Palette_visibility::visible, "tilers");
    registry.add(build_splatter(), Palette_visibility::visible, "tilers");
    registry.add(build_splatter_color(), Palette_visibility::visible, "tilers");
    registry.add(build_circle_splatter(), Palette_visibility::visible, "tilers");
    registry.add(build_circle_splatter_color(), Palette_visibility::visible, "tilers");
    registry.add(build_tile2x2_variations(), Palette_visibility::visible, "tilers");
}

} // namespace editor
