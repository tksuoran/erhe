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

// Which of them a frame changed: the amount (of an inset the thickness and the depth) moves vertices, an option needs the operation.
class Option_changes
{
public:
    bool amount {false};
    bool options{false};
};

// limit is the largest amount, infinite: none.
[[nodiscard]] auto bevel_options_imgui(erhe::geometry::operation::Bevel_edges_options&  options, float limit, Option_keys keys) -> Option_changes;
[[nodiscard]] auto inset_options_imgui(erhe::geometry::operation::Inset_faces_options& options, float limit, Option_keys keys) -> Option_changes;

// A row of a gesture that has no options class.
void option_key_imgui(Option_keys keys, const char* key);

} // namespace editor
