#pragma once

#include "tools/mesh_component_selection.hpp" // Mesh_component_mode

#include "erhe_geometry/corner_frame.hpp"

#include <cstddef>
#include <memory>
#include <string>

// doc/editor/operations.md "Weld and unweld"

namespace editor {

class App_context;
class Operation;

enum class Normal_weld_status : unsigned int {
    queued    = 0,
    unchanged = 1, // the selection is in that state already
    refused   = 2
};

class Normal_weld_result
{
public:
    [[nodiscard]] auto is_queued() const -> bool { return status == Normal_weld_status::queued; }

    Normal_weld_status         status         {Normal_weld_status::refused};
    std::shared_ptr<Operation> operation      {}; // one entry for all edited meshes
    std::size_t                changed_corners{0};
    std::size_t                changed_meshes {0}; // mesh primitives, those of one shared Geometry once
    std::string                message        {}; // why nothing is queued
};

[[nodiscard]] auto c_str(erhe::geometry::Weld_action action) -> const char*; // the undo entry's name

// What the action does to the selection of `mode`.
[[nodiscard]] auto get_normal_weld_tooltip(erhe::geometry::Weld_action action, Mesh_component_mode mode) -> const char*;

// A live selection in a mesh component mode and no held component edit: what weld and the normal commands need.
[[nodiscard]] auto can_edit_selected_normals(const App_context& context) -> bool;

// Welds or unwelds the corners of the component selection, following the geometry edit mode for a shared Geometry.
[[nodiscard]] auto make_normal_weld_operation(App_context& context, erhe::geometry::Weld_action action) -> Normal_weld_result;

} // namespace editor
