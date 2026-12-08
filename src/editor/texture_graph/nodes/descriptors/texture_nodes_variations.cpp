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
    d.label    = "Variations (Grayscale)";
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
    d.label    = "Variations (RGB)";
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
    d.label    = "Variations (RGBA)";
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
    d.label    = "Variations (SDF)";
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

// Controlled Variations - ported from Material Maker controlled_variations.mmg (MIT).
auto build_controlled_variations() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "controlled_variations";
    d.label    = "Controlled Variations";
    d.category = "Variations";
    add_input(d, "in", Value_type::grayscale, "1.0", true);
    add_float(d, "v1", "Value", 0.5f, 0.0f, 1.0f, 0.01f);
    add_enum(
        d, "variable", "Variable",
        {
            Enum_value{"$?1", "x"},
            Enum_value{"$?2", "y"},
            Enum_value{"$?3", "z"},
            Enum_value{"$?4", "w"}
        },
        0
    );
    d.code =
        "\n"
        "vec4 $(name_uv)_cv_1 = _controlled_variation_;\n"
        "$(name_uv)_cv_1.$variable = $v1;\n";
    add_output(d, Value_type::grayscale, "$in.variation($uv, _seed_variation_, $(name_uv)_cv_1)"); // Output1
    return d;
}


// Iterate Variations - ported from Material Maker iterate_variations.mmg (MIT).
auto build_iterate_variations() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "iterate_variations";
    d.label    = "Iterate Variations";
    d.category = "Variations";
    add_input(d, "in", Value_type::grayscale, "1.0", true);
    add_enum(
        d, "variable", "Variable",
        {
            Enum_value{"$?1", "x"},
            Enum_value{"$?2", "y"},
            Enum_value{"$?3", "z"},
            Enum_value{"$?4", "w"}
        },
        0
    );
    add_float(d, "v1", "From", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "v2", "To", 1.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "step", "Step", 0.1f, 0.0f, 1.0f, 0.001f);
    add_enum(
        d, "combine", "Combine",
        {
            Enum_value{"Add", "v+input_v"},
            Enum_value{"Max", "max(v, input_v)"},
            Enum_value{"Min", "min(v, input_v)"},
            Enum_value{"Average", "v+input_v/count"}
        },
        1
    );
    add_bool(d, "randomize", "Randomize", false);
    d.instance =
        "float iterate_variations_$(name)(vec2 uv, float v1, float v2, float step) {\n"
        "\tfloat v = 0.0;\n"
        "\tif (sign(step) == sign(v2-v1)) {\n"
        "\t\tfloat count = 1.0+floor((v2-v1)/step);\n"
        "\t\tfloat seedvar = _seed_variation_;\n"
        "\t\tvec4 var = _controlled_variation_;\n"
        "\t\tvar.$variable = v1;\n"
        "\t\tfloat input_v = $in.variation(uv, _seed_variation_, var);\n"
        "\t\tv = $combine;\n"
        "\t\tfor (float x = v1+step; x < v2; x += step) {\n"
        "\t\t\tvar.$variable = x;\n"
        "\t\t\tinput_v = $in.variation(uv, seedvar, var);\n"
        "\t\t\tv = $combine;\n"
        "\t\t\tif ($randomize) {\n"
        "\t\t\t\tseedvar = rand(vec2(seedvar,x));\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn v;\n"
        "}";
    add_output(d, Value_type::grayscale, "iterate_variations_$(name)($uv, $v1, $v2, $step)"); // Output
    return d;
}


// Layer Variations - ported from Material Maker layer_variations.mmg (MIT).
auto build_layer_variations() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "layer_variations";
    d.label    = "Layer Variations (Grayscale)";
    d.category = "Variations";
    add_input(d, "in", Value_type::grayscale, "1.0", true);
    add_input(d, "mask", Value_type::grayscale, "0.0", true);
    add_enum(
        d, "variable", "Variable",
        {
            Enum_value{"$?1", "x"},
            Enum_value{"$?2", "y"},
            Enum_value{"$?3", "z"},
            Enum_value{"$?4", "w"}
        },
        0
    );
    add_float(d, "v1", "From", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "v2", "To", 1.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "step", "Step", 0.1f, 0.0f, 1.0f, 0.001f);
    add_bool(d, "randomize", "Randomize", true);
    d.instance =
        "float layer_variations_$(name)(vec2 uv, float v1, float v2, float step) {\n"
        "\tfloat v = 0.0;\n"
        "\tif (sign(step) == sign(v2-v1)) {\n"
        "\t\tfloat count = 1.0+floor((v2-v1)/step);\n"
        "\t\tfloat seedvar = _seed_variation_;\n"
        "\t\tvec4 var = _controlled_variation_;\n"
        "\t\tvar.$variable = v1;\n"
        "\t\tfloat input_v = $in.variation(uv, seedvar, var);\n"
        "\t\tv = input_v;\n"
        "\t\tfor (float x = v1+step; x < v2; x += step) {\n"
        "\t\t\tvar.$variable = x;\n"
        "\t\t\tinput_v = $in.variation(uv, seedvar, var);\n"
        "\t\t\tfloat mask_v = $mask.variation(uv, seedvar, var);\n"
        "\t\t\tv = mix(v, input_v, mask_v);\n"
        "\t\t\tif ($randomize) {\n"
        "\t\t\t\tseedvar = rand(vec2(seedvar,x));\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn v;\n"
        "}";
    add_output(d, Value_type::grayscale, "layer_variations_$(name)($uv, $v1, $v2, $step)"); // Output1
    return d;
}


// Layer Variations - ported from Material Maker layer_variations_color.mmg (MIT).
auto build_layer_variations_color() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "layer_variations_color";
    d.label    = "Layer Variations (RGBA)";
    d.category = "Variations";
    add_input(d, "in", Value_type::rgba, "vec4(1.0)", true);
    add_enum(
        d, "variable", "Variable",
        {
            Enum_value{"$?1", "x"},
            Enum_value{"$?2", "y"},
            Enum_value{"$?3", "z"},
            Enum_value{"$?4", "w"}
        },
        0
    );
    add_float(d, "v1", "From", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "v2", "To", 1.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "step", "Step", 0.1f, 0.0f, 1.0f, 0.001f);
    add_bool(d, "randomize", "Randomize", false);
    d.instance =
        "vec4 layer_variations_$(name)(vec2 uv, float v1, float v2, float step) {\n"
        "\tvec4 v = vec4(0.0);\n"
        "\tif (sign(step) == sign(v2-v1)) {\n"
        "\t\tfloat count = 1.0+floor((v2-v1)/step);\n"
        "\t\tfloat seedvar = _seed_variation_;\n"
        "\t\tvec4 var = _controlled_variation_;\n"
        "\t\tvar.$variable = v1;\n"
        "\t\tvec4 input_v = $in.variation(uv, seedvar, var);\n"
        "\t\tv = input_v;\n"
        "\t\tfor (float x = v1+step; x < v2; x += step) {\n"
        "\t\t\tvar.$variable = x;\n"
        "\t\t\tinput_v = $in.variation(uv, seedvar, var);\n"
        "\t\t\tv = vec4(mix(v.rgb, input_v.rgb, input_v.a), min(1.0, input_v.a+v.a));\n"
        "\t\t\tif ($randomize) {\n"
        "\t\t\t\tseedvar = rand(vec2(seedvar,x));\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn v;\n"
        "}";
    add_output(d, Value_type::rgba, "layer_variations_$(name)($uv, $v1, $v2, $step)"); // Output1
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
    registry.add(build_controlled_variations(), Palette_visibility::visible, "variations");
    registry.add(build_iterate_variations(), Palette_visibility::visible, "variations");
    registry.add(build_layer_variations(), Palette_visibility::visible, "variations");
    registry.add(build_layer_variations_color(), Palette_visibility::visible, "variations");
}

} // namespace editor
