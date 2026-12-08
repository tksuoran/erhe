#include "texture_graph/nodes/texture_node_builder.hpp"

#include "erhe_texgen/node_descriptor.hpp"

namespace editor {

namespace {

// The constants of the pin types Material Maker has no node for; the float
// (uniform_greyscale) and RGBA (uniform) constants are its ports.

auto build_uniform_rgb() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "uniform_rgb";
    d.label    = "Color (RGB)";
    d.category = "Values";
    add_color(d, "color", "Color", 0.8f, 0.8f, 0.8f, 1.0f);
    add_output(d, Value_type::rgb, "$color.rgb");
    return d;
}

auto build_uniform_sdf2d() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "uniform_sdf2d";
    d.label    = "SDF Distance";
    d.category = "Values";
    add_float(d, "distance", "Distance", 0.0f, -1.0f, 1.0f, 0.01f);
    add_output(d, Value_type::sdf2d, "$distance");
    return d;
}

// A fill is a region's bounding box: xy its corner, zw its size.
auto build_uniform_fill() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "uniform_fill";
    d.label    = "Fill";
    d.category = "Values";
    add_float(d, "x",      "X",      0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "y",      "Y",      0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "width",  "Width",  1.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "height", "Height", 1.0f, 0.0f, 1.0f, 0.01f);
    add_output(d, Value_type::fill, "vec4($x, $y, $width, $height)");
    return d;
}

} // anonymous namespace

void register_texture_nodes_values(Texture_node_registry& registry)
{
    registry.add(build_uniform_rgb(),   Palette_visibility::visible, "values");
    registry.add(build_uniform_sdf2d(), Palette_visibility::visible, "values");
    registry.add(build_uniform_fill(),  Palette_visibility::visible, "values");
}

} // namespace editor
