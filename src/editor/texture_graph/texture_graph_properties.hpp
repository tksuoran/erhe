#pragma once

#include "erhe_property/owner_type.hpp"

#include "erhe_texgen/node_descriptor.hpp"

namespace editor {

// Registers the texture graph node parameters as dependency properties
// (property-system D27 / section 6 texture-graph item): one owner subtype
// per node descriptor and one property per float / color / enum / bool /
// size parameter (plus the seed of a seeded descriptor), bridged into the
// Texture_descriptor_node's Parameter_value storage by parameter index.
// Gradient, curve and point-list parameters have no Property_value form;
// the node draws their widgets (texture_parameter_has_property()).
//
// The descriptors are function-local statics built on first use, so this
// cannot ride C++ static initialization: call once from run_editor(),
// before any thread other than main exists (the registry's writes must end
// with single-threaded early startup, D3 / R12). Idempotent.
void register_texture_graph_properties();

// Whether register_texture_graph_properties() registers a parameter of this kind.
[[nodiscard]] auto texture_parameter_has_property(erhe::texgen::Parameter_kind kind) -> bool;

// The owner type id of a descriptor's node kind; the Texture_descriptor_node
// class id for a descriptor without registered properties.
[[nodiscard]] auto texture_descriptor_owner_type(const erhe::texgen::Node_descriptor* descriptor) -> erhe::property::Owner_type;

} // namespace editor
