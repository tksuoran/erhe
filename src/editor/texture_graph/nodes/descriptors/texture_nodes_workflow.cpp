#include "texture_graph/nodes/texture_node_builder.hpp"

#include "erhe_texgen/node_descriptor.hpp"

namespace editor {

namespace {

// Create Map - ported from Material Maker mwf_create_map.mmg (MIT).
auto build_mwf_create_map() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "mwf_create_map";
    d.label    = "Create Map";
    d.category = "Workflow";
    add_input(d, "h", Value_type::grayscale, "1.0");
    add_input(d, "o", Value_type::grayscale, "0.0");
    add_float(d, "height", "Height", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "angle", "Angle", 0.0f, -180.0f, 180.0f, 0.1f);
    add_output(d, Value_type::rgb, "vec3($height*$h($uv), $angle*0.00277777777+0.5, rand(vec2(float($seed)+$o($uv))))"); // Output
    return d;
}


// Apply Map - ported from Material Maker mwf_map.mmg (MIT).
auto build_mwf_map() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "mwf_map";
    d.label    = "Apply Map";
    d.category = "Workflow";
    add_input(d, "map", Value_type::rgb, "vec3(1.0, 0.5, 0.0)");
    add_input(d, "mat1", Value_type::rgb, "vec3(0.0)");
    add_input(d, "mat2", Value_type::rgb, "vec3(0.0)");
    add_input(d, "mat3", Value_type::rgb, "vec3(0.0)");
    add_input(d, "mat4", Value_type::rgb, "vec3(0.5, 0.5, 1.0)");
    d.global =
        "vec2 matmap_uv(vec2 uv, float angle, float seed) {\n"
        "\tuv -= vec2(0.5);\n"
        "\tvec2 rv;\n"
        "\trv.x = uv.x*cos(angle)+uv.y*sin(angle);\n"
        "\trv.y = -uv.x*sin(angle)+uv.y*cos(angle);\n"
        "\treturn fract(rv + rand2(vec2(seed)));\n"
        "}\n"
        "\n"
        "vec3 matmap_rotate_nm(vec3 input_nm, float angle) {\n"
        "\tvec2 uv = input_nm.xy - vec2(0.5);\n"
        "\tvec2 rv;\n"
        "\trv.x = uv.x*cos(angle)+uv.y*sin(angle);\n"
        "\trv.y = -uv.x*sin(angle)+uv.y*cos(angle);\n"
        "\treturn vec3(rv + vec2(0.5), input_nm.z);\n"
        "}\n";
    d.code =
        "float $(name_uv)_angle = 6.28318530718*($map($uv).y-0.5);\n"
        "vec2 $(name_uv)_uv = matmap_uv($uv, $(name_uv)_angle, $map($uv).z);\n";
    add_output(d, Value_type::grayscale, "$map($uv).x"); // Height
    add_output(d, Value_type::rgb, "$mat1($(name_uv)_uv)"); // Albedo
    add_output(d, Value_type::rgb, "$mat2($(name_uv)_uv)"); // ORM
    add_output(d, Value_type::rgb, "$mat3($(name_uv)_uv)"); // Emission
    add_output(d, Value_type::rgb, "matmap_rotate_nm($mat4($(name_uv)_uv), -$(name_uv)_angle)"); // Normal
    return d;
}


// Mix - ported from Material Maker mwf_mix.mmg (MIT).
auto build_mwf_mix() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "mwf_mix";
    d.label    = "Mix";
    d.category = "Workflow";
    add_input(d, "h#", Value_type::grayscale, "0.0");
    add_input(d, "c#", Value_type::rgb, "vec3(0.0)", true);
    add_input(d, "orm#", Value_type::rgb, "vec3(0.0)", true);
    add_input(d, "em#", Value_type::rgb, "vec3(0.0)", true);
    add_input(d, "nm#", Value_type::rgb, "vec3(0.5, 0.5, 1.0)", true);
    d.instance =
        "vec3 mix_c_$name(vec2 uv, int i) {\n"
        "#for\n"
        "\tif (i == #) {\n"
        "\t\treturn $c#(uv);\n"
        "\t} else\n"
        "#end\n"
        "\t{\n"
        "\t\treturn vec3(0.0);\n"
        "\t}\n"
        "}\n"
        "\n"
        "vec3 mix_orm_$name(vec2 uv, int i) {\n"
        "#for\n"
        "\tif (i == #) {\n"
        "\t\treturn $orm#(uv);\n"
        "\t} else\n"
        "#end\n"
        "\t{\n"
        "\t\treturn vec3(0.0);\n"
        "\t}\n"
        "}\n"
        "\n"
        "vec3 mix_em_$name(vec2 uv, int i) {\n"
        "#for\n"
        "\tif (i == #) {\n"
        "\t\treturn $em#(uv);\n"
        "\t} else\n"
        "#end\n"
        "\t{\n"
        "\t\treturn vec3(0.0);\n"
        "\t}\n"
        "}\n"
        "\n"
        "vec3 mix_nm_$name(vec2 uv, int i) {\n"
        "#for\n"
        "\tif (i == #) {\n"
        "\t\treturn $nm#(uv);\n"
        "\t} else\n"
        "#end\n"
        "\t{\n"
        "\t\treturn vec3(0.5, 0.5, 1.0);\n"
        "\t}\n"
        "}\n"
        "\n"
        "\n";
    d.code =
        "float $(name_uv)_h = 0.0;\n"
        "int $(name_uv)_i = 0;\n"
        "#for\n"
        "float $(name_uv)_h# = $h#($uv);\n"
        "if ($(name_uv)_h# > $(name_uv)_h) {\n"
        "\t$(name_uv)_h = $(name_uv)_h#;\n"
        "\t$(name_uv)_i = #;\n"
        "}\n"
        "#end";
    add_output(d, Value_type::grayscale, "$(name_uv)_h"); // Height
    add_output(d, Value_type::rgb, "mix_c_$name($uv, $(name_uv)_i)"); // Albedo
    add_output(d, Value_type::rgb, "mix_orm_$name($uv, $(name_uv)_i)"); // ORM
    add_output(d, Value_type::rgb, "mix_em_$name($uv, $(name_uv)_i)"); // Emission
    add_output(d, Value_type::rgb, "mix_nm_$name($uv, $(name_uv)_i)"); // Normal
    return d;
}


// Smooth Mix - ported from Material Maker mwf_mix_smooth.mmg (MIT).
auto build_mwf_mix_smooth() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "mwf_mix_smooth";
    d.label    = "Smooth Mix";
    d.category = "Workflow";
    add_input(d, "h1", Value_type::grayscale, "0.0");
    add_input(d, "c1", Value_type::rgb, "vec3(0.0)");
    add_input(d, "orm1", Value_type::rgb, "vec3(0.0)");
    add_input(d, "em1", Value_type::rgb, "vec3(0.0)");
    add_input(d, "nm1", Value_type::rgb, "vec3(0.5, 0.5, 1.0)");
    add_input(d, "h2", Value_type::grayscale, "0.0");
    add_input(d, "c2", Value_type::rgb, "vec3(0.0)");
    add_input(d, "orm2", Value_type::rgb, "vec3(0.0)");
    add_input(d, "em2", Value_type::rgb, "vec3(0.0)");
    add_input(d, "nm2", Value_type::rgb, "vec3(0.5, 0.5, 1.0)");
    add_float(d, "width", "Width", 0.05f, 0.0f, 0.2f, 0.001f);
    d.code =
        "float $(name_uv)_a1 = smoothstep(0.0, 1.0, ($h2($uv)-$h1($uv))/max($width, 0.0001));";
    add_output(d, Value_type::grayscale, "max($h1($uv), $h2($uv))"); // Height
    add_output(d, Value_type::rgb, "mix($c1($uv), $c2($uv), $(name_uv)_a1)"); // Albedo
    add_output(d, Value_type::rgb, "mix($orm1($uv), $orm2($uv), $(name_uv)_a1)"); // ORM
    add_output(d, Value_type::rgb, "mix($em1($uv), $em2($uv), $(name_uv)_a1)"); // Emission
    add_output(d, Value_type::rgb, "mix($nm1($uv), $nm2($uv), $(name_uv)_a1)"); // Normal
    return d;
}


// Mix Maps - ported from Material Maker mwf_mix_maps.mmg (MIT).
auto build_mwf_mix_maps() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "mwf_mix_maps";
    d.label    = "Mix Maps";
    d.category = "Workflow";
    add_input(d, "in#", Value_type::rgb, "vec3(0.0)");
    d.code =
        "vec3 $(name_uv)_out = vec3(-1.0);\n"
        "#for\n"
        "vec3 $(name_uv)_in# = $in#($uv);\n"
        "if ($(name_uv)_in#.x > $(name_uv)_out.x) {\n"
        "\t$(name_uv)_out = $(name_uv)_in#;\n"
        "}\n"
        "#end";
    add_output(d, Value_type::rgb, "$(name_uv)_out"); // Output
    return d;
}

} // anonymous namespace

void register_texture_nodes_workflow(Texture_node_registry& registry)
{
    registry.add(build_mwf_create_map(), Palette_visibility::visible, "workflow");
    registry.add(build_mwf_map(), Palette_visibility::visible, "workflow");
    registry.add(build_mwf_mix(), Palette_visibility::visible, "workflow");
    registry.add(build_mwf_mix_smooth(), Palette_visibility::visible, "workflow");
    registry.add(build_mwf_mix_maps(), Palette_visibility::visible, "workflow");
}

} // namespace editor
