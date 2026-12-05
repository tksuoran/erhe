#include "texture_graph/nodes/texture_node_builder.hpp"

#include "texture_graph/nodes/texture_node_includes.hpp"

#include "erhe_texgen/node_descriptor.hpp"

namespace editor {

namespace {

// Variations - ported from Material Maker variations_greyscale.mmg (MIT).
auto build_variations_greyscale() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "variations_greyscale";
    d.label    = "Variations";
    d.category = "Variations";
    add_input(d, "in", Value_type::grayscale, "1.0", true);
    add_float(d, "v1", "Seed modifier", 0.0f, 0.0f, 1.0f, 0.01f);
    add_output(d, Value_type::grayscale, "$in.variation($uv, $seed+$v1)"); // Output1
    return d;
}


// Variations - ported from Material Maker variations_color.mmg (MIT).
auto build_variations_color() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "variations_color";
    d.label    = "Variations";
    d.category = "Variations";
    add_input(d, "in", Value_type::rgb, "vec3(0.0)", true);
    add_float(d, "v1", "Seed modifier", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "v2", "Seed modifier", 0.1f, 0.0f, 1.0f, 0.01f);
    add_float(d, "v3", "Seed modifier", 0.2f, 0.0f, 1.0f, 0.01f);
    add_float(d, "v4", "Seed modifier", 0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "v5", "Seed modifier", 0.4f, 0.0f, 1.0f, 0.01f);
    add_output(d, Value_type::rgb, "$in.variation($uv, $seed+$v1)"); // Output1
    add_output(d, Value_type::rgb, "$in.variation($uv, $seed+$v2)"); // Output2
    add_output(d, Value_type::rgb, "$in.variation($uv, $seed+$v3)"); // Output3
    add_output(d, Value_type::rgb, "$in.variation($uv, $seed+$v4)"); // Output4
    add_output(d, Value_type::rgb, "$in.variation($uv, $seed+$v5)"); // Output5
    return d;
}


// Variations - ported from Material Maker variations_rgba.mmg (MIT).
auto build_variations_rgba() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "variations_rgba";
    d.label    = "Variations";
    d.category = "Variations";
    add_input(d, "in", Value_type::rgba, "vec4(0.0, 0.0, 0.0, 1.0)", true);
    add_float(d, "v1", "Seed modifier", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "v2", "Seed modifier", 0.1f, 0.0f, 1.0f, 0.01f);
    add_float(d, "v3", "Seed modifier", 0.2f, 0.0f, 1.0f, 0.01f);
    add_float(d, "v4", "Seed modifier", 0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "v5", "Seed modifier", 0.4f, 0.0f, 1.0f, 0.01f);
    add_output(d, Value_type::rgba, "$in.variation($uv, $seed+$v1)"); // Output1
    add_output(d, Value_type::rgba, "$in.variation($uv, $seed+$v2)"); // Output2
    add_output(d, Value_type::rgba, "$in.variation($uv, $seed+$v3)"); // Output3
    add_output(d, Value_type::rgba, "$in.variation($uv, $seed+$v4)"); // Output4
    add_output(d, Value_type::rgba, "$in.variation($uv, $seed+$v5)"); // Output5
    return d;
}


// Variations - ported from Material Maker variations_sdf2d.mmg (MIT).
auto build_variations_sdf2d() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "variations_sdf2d";
    d.label    = "Variations";
    d.category = "Variations";
    add_input(d, "in", Value_type::sdf2d, "1.0", true);
    add_float(d, "v1", "Seed modifier", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "v2", "Seed modifier", 0.1f, 0.0f, 1.0f, 0.01f);
    add_float(d, "v3", "Seed modifier", 0.2f, 0.0f, 1.0f, 0.01f);
    add_float(d, "v4", "Seed modifier", 0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "v5", "Seed modifier", 0.4f, 0.0f, 1.0f, 0.01f);
    add_output(d, Value_type::sdf2d, "$in.variation($uv, $seed+$v1)"); // Output1
    add_output(d, Value_type::sdf2d, "$in.variation($uv, $seed+$v2)"); // Output2
    add_output(d, Value_type::sdf2d, "$in.variation($uv, $seed+$v3)"); // Output3
    add_output(d, Value_type::sdf2d, "$in.variation($uv, $seed+$v4)"); // Output4
    add_output(d, Value_type::sdf2d, "$in.variation($uv, $seed+$v5)"); // Output5
    return d;
}


// Repeat - ported from Material Maker sdrepeat.mmg (MIT).
auto build_sdrepeat() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdrepeat";
    d.label    = "Repeat";
    d.category = "SDF";
    add_input(d, "in", Value_type::sdf2d, "0.0", true);
    add_float(d, "rx", "X", 3.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "ry", "Y", 3.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "r", "R", 0.5f, 0.0f, 1.0f, 0.01f);
    add_bool(d, "variations", "Variations", false);
    d.global =
        "vec2 repeat_2d(vec2 p, vec2 r, float seed, float randomness) {\n"
        "\tp -= vec2(0.5);\n"
        "\tfloat a = (rand(floor(mod((p.xy+0.5*r.xy)/r.xy, 1.0/r.xy))+vec2(seed))-0.5)*6.28*randomness;\n"
        "\tp = mod(p+0.5*r,r)-0.5*r;\n"
        "\tvec2 rv;\n"
        "\tfloat c = cos(a);\n"
        "\tfloat s = sin(a);\n"
        "\trv.x = p.x*c+p.y*s;\n"
        "\trv.y = -p.x*s+p.y*c;\n"
        "\treturn rv+vec2(0.5);\n"
        "}\n";
    d.code =
        "vec2 $(name_uv)_offset = vec2(mod($rx, 2.0) == 0.0 ? 0.5 : 0.0, mod($ry, 2.0) == 0.0 ? 0.5 : 0.0);\n"
        "float $(name_uv)_seed = $variations ? rand(floor($uv * vec2($rx, $ry) + $(name_uv)_offset)) + $seed : 0.0;\n"
        "float $(name_uv)_in = $in.variation(repeat_2d($uv, vec2(1.0/$rx, 1.0/$ry), float($seed), $r), $(name_uv)_seed);";
    add_output(d, Value_type::sdf2d, "$(name_uv)_in"); // Output
    return d;
}


// Circle Repeat - ported from Material Maker sdcirclerepeat.mmg (MIT).
auto build_sdcirclerepeat() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdcirclerepeat";
    d.label    = "Circle Repeat";
    d.category = "SDF";
    d.includes = {&mm_include_sdcirclerepeat()};
    add_input(d, "in", Value_type::sdf2d, "0.0", true);
    add_float(d, "c", "Count", 6.0f, 1.0f, 32.0f, 1.0f);
    add_bool(d, "variations", "Variations", false);
    d.code =
        "float $(name_uv)_ids = $variations ? rand(vec2((floor(fract((0.15915494309*atan($uv.x - 0.5, $uv.y - 0.5) - 0.5 / $c)) * $c) / $c))) + $seed : 0.0;\n"
        "float $(name_uv)_in = $in.variation(circle_repeat_transform_2d($uv-vec2(0.5), $c)+vec2(0.5), $(name_uv)_ids);";
    add_output(d, Value_type::sdf2d, "$(name_uv)_in"); // Output
    return d;
}


// Custom UV - ported from Material Maker custom_uv2.mmg (MIT).
auto build_custom_uv2() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "custom_uv2";
    d.label    = "Custom UV";
    d.category = "Transform";
    add_input(d, "in1", Value_type::rgba, "vec4(1.0)", true);
    add_input(d, "map", Value_type::rgb, "vec3(1.0)");
    add_enum(
        d, "inputs", "Inputs",
        {
            Enum_value{"1", "1.0"},
            Enum_value{"4", "2.0"},
            Enum_value{"16", "4.0"}
        },
        0
    );
    add_float(d, "sx", "Scale X", 1.0f, 0.0f, 5.0f, 0.01f);
    add_float(d, "sy", "Scale Y", 1.0f, 0.0f, 5.0f, 0.01f);
    add_float(d, "rotate", "Rnd Rotate", 0.0f, 0.0f, 180.0f, 0.1f);
    add_float(d, "scale", "Rnd Scale", 0.0f, 0.0f, 1.0f, 0.01f);
    add_enum(
        d, "mode", "UV Mode",
        {
            Enum_value{"Clamp", "clamp"},
            Enum_value{"Repeat", "repeat"},
            Enum_value{"Extend", "extend"}
        },
        0
    );
    add_bool(d, "variations", "Variations", false);
    d.global =
        "vec2 get_from_tileset_extend(float count, float seed, vec2 uv) {\n"
        "\treturn (uv+floor(rand2(vec2(seed))*count))/count;\n"
        "}\n"
        "\n"
        "vec2 get_from_tileset_clamp(float count, float seed, vec2 uv) {\n"
        "\treturn clamp((uv+floor(rand2(vec2(seed))*count))/count, vec2(0.0), vec2(1.0));\n"
        "}\n"
        "\n"
        "vec2 get_from_tileset_repeat(float count, float seed, vec2 uv) {\n"
        "\treturn fract(uv+floor(rand2(vec2(seed))*count))/count;\n"
        "}\n"
        "\n"
        "\n"
        "vec2 custom_uv_transform(vec2 uv, vec2 cst_scale, float rnd_rotate, float rnd_scale, vec2 seed) {\n"
        "\tseed = rand2(seed);\n"
        "\tuv -= vec2(0.5);\n"
        "\tfloat angle = (seed.x * 2.0 - 1.0) * rnd_rotate;\n"
        "\tfloat ca = cos(angle);\n"
        "\tfloat sa = sin(angle);\n"
        "\tuv = vec2(ca*uv.x+sa*uv.y, -sa*uv.x+ca*uv.y);\n"
        "\tuv *= (seed.y-0.5)*2.0*rnd_scale+1.0;\n"
        "\tuv /= cst_scale;\n"
        "\tuv += vec2(0.5);\n"
        "\treturn uv;\n"
        "}\n";
    d.code =
        "vec3 $(name_uv)_map = $map($uv);\n"
        "float $(name_uv)_rnd =  float($seed)+$(name_uv)_map.z;\n";
    add_output(d, Value_type::rgba, "$in1.variation(get_from_tileset_$(mode)($inputs, $(name_uv)_rnd, custom_uv_transform($(name_uv)_map.xy, vec2($sx, $sy), $rotate*0.01745329251, $scale, vec2($(name_uv)_map.z, float($seed)))), $variations ? $(name_uv)_rnd : 0.0)"); // Output#
    return d;
}

} // namespace

void register_texture_nodes_variations(Texture_node_registry& registry)
{
    registry.add(build_variations_greyscale(), Palette_visibility::visible, "variations");
    registry.add(build_variations_color(), Palette_visibility::visible, "variations");
    registry.add(build_variations_rgba(), Palette_visibility::visible, "variations");
    registry.add(build_variations_sdf2d(), Palette_visibility::visible, "variations");
    registry.add(build_sdrepeat(), Palette_visibility::visible, "variations");
    registry.add(build_sdcirclerepeat(), Palette_visibility::visible, "variations");
    registry.add(build_custom_uv2(), Palette_visibility::visible, "variations");
}

} // namespace editor
