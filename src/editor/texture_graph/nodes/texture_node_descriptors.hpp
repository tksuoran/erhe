#pragma once

#include "erhe_texgen/node_descriptor.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>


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
// output, material_output and buffer nodes have no descriptor). A generic
// descriptor is given at arity 1.
[[nodiscard]] auto get_texture_node_descriptor(std::string_view type_name) -> const erhe::texgen::Node_descriptor*;

// What a node of a registered generic type needs to change its arity (doc/editor/texture_graph.md "Ports that grow").
class Texture_node_generic_info
{
public:
    erhe::texgen::Generic_layout               layout;        // the repeated runs of the template
    std::vector<erhe::texgen::Node_descriptor> above_arity_1; // the expansion at arity a is [a - 2]

    [[nodiscard]] auto get_max_arity() const -> std::size_t { return 1 + above_arity_1.size(); }
};

// The generic info of a registered type, or nullptr for a type that is not generic or not registered.
[[nodiscard]] auto get_texture_node_generic_info(std::string_view type_name) -> const Texture_node_generic_info*;

// The largest arity of a node of a generic template: max_generic_arity, or less where the
// expanded pins would exceed erhe::graph::max_pin_count; 1 for a descriptor that is not generic.
[[nodiscard]] auto texture_node_max_arity(const erhe::texgen::Node_descriptor& generic_template) -> std::size_t;

// The registered generic descriptors at every arity above 1, for the property registration.
[[nodiscard]] auto all_texture_node_descriptors_above_arity_1() -> const std::vector<const erhe::texgen::Node_descriptor*>&;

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
