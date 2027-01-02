#pragma once

#include "erhe_geometry/operation/bevel_edges.hpp"
#include "erhe_geometry/operation/inset_faces.hpp"

namespace editor {

// Whether the keys of a running gesture are beside the options (doc/editor/mesh_modeling.md "Settings panel").
enum class Option_keys : unsigned int
{
    hidden = 0,
    shown  = 1
};

// True when an option changed. limit is the largest amount, infinite: none.
[[nodiscard]] auto bevel_options_imgui(erhe::geometry::operation::Bevel_edges_options&  options, float limit, Option_keys keys) -> bool;
[[nodiscard]] auto inset_options_imgui(erhe::geometry::operation::Inset_faces_options& options, float limit, Option_keys keys) -> bool;

// A row of a gesture that has no options class.
void option_key_imgui(Option_keys keys, const char* key);

} // namespace editor
