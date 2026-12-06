#include "texture_graph/nodes/texture_node_builder.hpp"

namespace editor {

namespace {

// Sphere - ported from Material Maker sphere.mmg (MIT).
auto build_sphere() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sphere";
    d.label    = "Sphere";
    d.category = "Generators";
    add_float(d, "cx", "Center X", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cy", "Center Y", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "r", "Radius", 0.5f, 0.0f, 1.0f, 0.01f);
    add_bool(d, "normalized", "Normalized", false);
    d.global =
        "float sphere(vec2 uv, vec2 c, float r) {\n"
        "\tuv -= c;\n"
        "\tuv /= r;\n"
        "\treturn 2.0*r*sqrt(max(0.0, 1.0-dot(uv, uv)));\n"
        "}\n";
    add_output(d, Value_type::grayscale, "sphere($uv, vec2($cx, $cy), $r) / ($normalized ? ($r * 2.0) : 1.0)"); // Output
    return d;
}

// Box - ported from Material Maker box.mmg (MIT).
auto build_box() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "box";
    d.label    = "Box";
    d.category = "Generators";
    add_float(d, "cx", "Center X", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cy", "Center Y", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cz", "Center Z", 0.5f, -0.5f, 0.5f, 0.01f);
    add_float(d, "sx", "Size X", 0.25f, 0.0f, 1.0f, 0.01f);
    add_float(d, "sy", "Size Y", 0.25f, 0.0f, 1.0f, 0.01f);
    add_float(d, "sz", "Size Z", 0.25f, 0.0f, 1.0f, 0.01f);
    add_float(d, "rx", "Rot X", 0.0f, -180.0f, 180.0f, 0.1f);
    add_float(d, "ry", "Rot Y", 0.0f, -180.0f, 180.0f, 0.1f);
    add_float(d, "rz", "Rot Z", 0.0f, -180.0f, 180.0f, 0.1f);
    d.global =
        "float mm_box_3d(vec2 uv, vec3 center, vec3 rad, vec3 rot) {\n"
        "\tvec3 ro = vec3(uv, 1.0)-center;\n"
        "\tvec3 rd = vec3(0.0000001, 0.0000001, -1.0);\n"
        "\tmat3 r = mat3(vec3(1, 0, 0), vec3(0, cos(rot.x), -sin(rot.x)), vec3(0, sin(rot.x), cos(rot.x)));\n"
        "\tr *= mat3(vec3(cos(rot.y), 0, -sin(rot.y)), vec3(0, 1, 0), vec3(sin(rot.y), 0, cos(rot.y)));\n"
        "\tr *= mat3(vec3(cos(rot.z), -sin(rot.z), 0), vec3(sin(rot.z), cos(rot.z), 0), vec3(0, 0, 1));\n"
        "\tro = r * ro;\n"
        "\trd = r * rd;\n"
        "\tvec3 m = 1.0/rd;\n"
        "\tvec3 n = m*ro;\n"
        "\tvec3 k = abs(m)*rad;\n"
        "\tvec3 t1 = -n - k;\n"
        "\tvec3 t2 = -n + k;\n"
        "\n"
        "\tfloat tN = max(max(t1.x, t1.y), t1.z);\n"
        "\tfloat tF = min(min(t2.x, t2.y), t2.z);\n"
        "\tif(tN>tF || tF<0.0) return 1.0;\n"
        "\treturn tN;\n"
        "}";
    add_output(d, Value_type::grayscale, "1.0-mm_box_3d($uv, vec3($cx, $cy, $cz), vec3($sx, $sy, $sz), 0.01745329251*vec3($rx, $ry, $rz))"); // Output
    return d;
}

} // anonymous namespace

void register_texture_nodes_shapes_3d(Texture_node_registry& registry)
{
    registry.add(build_sphere(), Palette_visibility::visible, "shapes_3d");
    registry.add(build_box(), Palette_visibility::visible, "shapes_3d");
}

} // namespace editor
