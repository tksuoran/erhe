#include "texture_graph/nodes/texture_node_builder.hpp"

#include "erhe_texgen/node_descriptor.hpp"

#include <string>

namespace editor {


namespace {


// Ensure Greyscale - Material Maker's ensure_greyscale.mmg (MIT) is a no-op
// coercion relying on automatic conversion. Here it is the explicit rgb -> f
// bridge that type-strict pins require, for the rgb producers that greyscale
// (rgba) cannot take: color_noise, voronoi's color output, normal_map. The
// expression is the same average erhe::texgen::convert() uses for rgb -> f.
auto build_ensure_greyscale() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "ensure_greyscale";
    d.label    = "RGB To Greyscale";
    d.category = "Channels";
    add_input(d, "in", Value_type::rgb, "vec3($uv.x)");
    add_output(d, Value_type::grayscale, "(dot($in($uv), vec3(1.0))/3.0)");
    return d;
}


// Ensure RGBA - the f -> rgba counterpart of the above (Material Maker's
// ensure_rgba.mmg is likewise a no-op coercion).
auto build_ensure_rgba() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "ensure_rgba";
    d.label    = "To RGBA";
    d.category = "Channels";
    add_input(d, "in", Value_type::grayscale, "$uv.x");
    add_output(d, Value_type::rgba, "vec4(vec3($in($uv)), 1.0)");
    return d;
}


// ---------------------------------------------------------------------------
// Phase 4b channel ops
// ---------------------------------------------------------------------------

// Combine - ported from Material Maker combine.mmg (MIT). Packs four grayscale
// inputs into one RGBA image.
auto build_combine() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "combine";
    d.label    = "Combine";
    d.category = "Channels";
    add_input(d, "r", Value_type::grayscale, "0.0");
    add_input(d, "g", Value_type::grayscale, "0.0");
    add_input(d, "b", Value_type::grayscale, "0.0");
    add_input(d, "a", Value_type::grayscale, "1.0");
    add_output(d, Value_type::rgba, "vec4($r($uv), $g($uv), $b($uv), $a($uv))");
    return d;
}


// Decompose - ported from Material Maker decompose.mmg (MIT). Splits one RGBA
// input into four grayscale outputs (R, G, B, A). This is the editor's first
// multi-output filter node, exercising erhe::texgen's per-output-index
// composition end to end (each output slot selects a distinct expression).
auto build_decompose() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "decompose";
    d.label    = "Decompose";
    d.category = "Channels";
    add_input(d, "i", Value_type::rgba, "vec4(1.0)");
    add_output(d, Value_type::grayscale, "$i($uv).r");
    add_output(d, Value_type::grayscale, "$i($uv).g");
    add_output(d, Value_type::grayscale, "$i($uv).b");
    add_output(d, Value_type::grayscale, "$i($uv).a");
    return d;
}


// Swap channels - ported from Material Maker swap_channels.mmg (MIT). Each of
// the four output channels selects (via an enum code fragment) a source channel
// or a constant.
auto build_swap_channels() -> Node_descriptor
{
    // The 10 selectable sources are identical for each output channel.
    const std::vector<Enum_value> channel_values{
        Enum_value{"0",  "0.0"},
        Enum_value{"1",  "1.0"},
        Enum_value{"R",  "$in($uv).r"},
        Enum_value{"-R", "1.0-$in($uv).r"},
        Enum_value{"G",  "$in($uv).g"},
        Enum_value{"-G", "1.0-$in($uv).g"},
        Enum_value{"B",  "$in($uv).b"},
        Enum_value{"-B", "1.0-$in($uv).b"},
        Enum_value{"A",  "$in($uv).a"},
        Enum_value{"-A", "1.0-$in($uv).a"}
    };
    Node_descriptor d{};
    d.name     = "swap_channels";
    d.label    = "Swap Channels";
    d.category = "Channels";
    add_input(d, "in", Value_type::rgba, "vec4(1.0)");
    add_enum(d, "out_r", "R", channel_values, 2); // R
    add_enum(d, "out_g", "G", channel_values, 4); // G
    add_enum(d, "out_b", "B", channel_values, 6); // B
    add_enum(d, "out_a", "A", channel_values, 8); // A
    add_output(d, Value_type::rgba, "vec4($out_r, $out_g, $out_b, $out_a)");
    return d;
}

} // anonymous namespace

void register_texture_nodes_channels(Texture_node_registry& registry)
{
    registry.add(build_combine(), Palette_visibility::visible, "channels");
    registry.add(build_decompose(), Palette_visibility::visible, "channels");
    registry.add(build_swap_channels(), Palette_visibility::visible, "channels");
    registry.add(build_ensure_greyscale(), Palette_visibility::visible, "channels");
    registry.add(build_ensure_rgba(), Palette_visibility::visible, "channels");
}

} // namespace editor
