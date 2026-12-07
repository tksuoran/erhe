#pragma once

#include "erhe_texgen/value_type.hpp"

#include <optional>
#include <span>
#include <string_view>

namespace editor {

// The conversion a link from source to sink needs once Ungroup drops the interface nodes it crossed
// (doc/editor/texture_graph.md "Groups", Ungroup): the narrowest crossed type when it is narrower than both
// ends, since each interface node composed as the identity of its type; none when the direct link reads the same value.
[[nodiscard]] auto texture_ungroup_conversion(
    erhe::texgen::Value_type                         source,
    std::span<const erhe::texgen::Value_type>        crossed,
    erhe::texgen::Value_type                         sink
) -> std::optional<erhe::texgen::Value_type>;

// The node type that passes a value through as the identity of its type: the typed switch, at its first input.
[[nodiscard]] auto texture_ungroup_conversion_type_name(erhe::texgen::Value_type type) -> std::string_view;

} // namespace editor
