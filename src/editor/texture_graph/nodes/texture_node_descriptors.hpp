#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace erhe::texgen {
    class Node_descriptor;
}

namespace editor {

// Texture node descriptors; see doc/editor/texture_graph.md "Node descriptor sources".

enum class Palette_visibility : unsigned int
{
    visible,
    hidden
};

// A registered descriptor with the stem file that registers it.
class Texture_node_type
{
public:
    const erhe::texgen::Node_descriptor* descriptor{nullptr};
    std::string_view                     stem      {};
    Palette_visibility                   visibility{Palette_visibility::visible};
};

// Descriptor for a factory type name, or nullptr for an unknown name (the
// output, material_output and buffer nodes have no descriptor).
[[nodiscard]] auto get_texture_node_descriptor(std::string_view type_name) -> const erhe::texgen::Node_descriptor*;

// Every registered descriptor, in registration order.
[[nodiscard]] auto all_texture_node_descriptors() -> const std::vector<const erhe::texgen::Node_descriptor*>&;

// Every registered descriptor with its stem and palette visibility, in registration order.
[[nodiscard]] auto all_texture_node_types() -> const std::vector<Texture_node_type>&;

// The descriptors the palette lists (Palette_visibility::visible), in registration order.
[[nodiscard]] auto palette_texture_node_descriptors() -> const std::vector<const erhe::texgen::Node_descriptor*>&;

// Composes every descriptor standalone and returns a message for each output
// that fails to compose, and for each function name two different globals
// define. An empty result means the descriptors are consistent. Run once at
// Texture_graph_window construction.
[[nodiscard]] auto check_texture_node_descriptors() -> std::vector<std::string>;

} // namespace editor
