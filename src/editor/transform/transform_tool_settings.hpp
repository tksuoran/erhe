#pragma once

#include "transform/ik_drag.hpp"

namespace editor {

enum class Scale_gizmo_mode : unsigned int {
    basic        = 0,
    bounding_box = 1
};

static constexpr const char* c_scale_gizmo_mode_strings[] = {
    "Basic",
    "Bounding Box"
};

// Orientation reference frame for the transform gizmo.
//   global    - world axes (identity basis)
//   local     - the selection's own orientation
//   reference - the orientation of an arbitrary user-chosen reference node
//   selection - a frame derived from the active mesh component selection
//               (face centroid/normal/tangent, edge midpoint/direction/normal,
//               or vertex position/normal/tangent)
//   bbox      - world axes at the world bounding box center of a selected
//               mesh (a non-mesh node: its origin); rotate and scale pivot there
enum class Transform_reference_mode : unsigned int {
    global    = 0,
    local     = 1,
    reference = 2,
    selection = 3,
    bbox      = 4
};

static constexpr const char* c_transform_reference_mode_strings[] = {
    "Global",
    "Local",
    "Reference",
    "Selection",
    "BBox"
};

// The handle families the gizmo shows now (Transform_tool::get_shown_handle_tools()).
class Shown_handle_tools
{
public:
    bool translate{false};
    bool rotate   {false};
    bool scale    {false};
};

// Who begins a component edit: a pointer drag of a gizmo handle, or a value edit (numeric field, MCP).
enum class Component_edit_origin : unsigned int
{
    pointer_drag = 0,
    value
};

class Transform_tool_settings
{
public:
    bool                     show_translate       {true};
    bool                     show_rotate          {false};
    bool                     show_scale           {false};
    bool                     hide_inactive        {true};
    Transform_reference_mode reference_mode       {Transform_reference_mode::global};
    // [0,1] normalized-lerp weight between the two faces sharing a selected edge,
    // used to orient the temp frame's normal in Selection mode.
    float                    edge_normal_blend    {0.5f};
    bool                     translate_snap_enable{false};
    float                    translate_snap       {0.1f};
    // Move transform mode of mesh components: the drag snaps the anchor to
    // the nearest vertex or edge of the facet under the pointer
    // (doc/editor/transform.md "Snap to vertices / edges"). Session state.
    bool                     snap_to_components   {false};
    // Translate-dragging a bone with a valid ancestor chain solves the chain
    // with FABRIK IK instead of translating the bone (see
    // doc/plans/rigging/fabrik_ik.md). Off = plain FK translation.
    bool                     translate_ik_enable  {true};
    // The IK drag's options - effector orientation, mid-chain drag, solve
    // from, pole alignment (doc/plans/rigging/ik_drag_options.md R7, R29).
    // Session state, like translate_ik_enable: drag-behavior choices owned by
    // the running tool, not persisted preferences of Transform_tool_config.
    Ik_drag_options          ik_drag_options      {};
    bool                     rotate_snap_enable   {false};
    float                    rotate_snap          {15.0f};
    Scale_gizmo_mode         scale_gizmo_mode     {Scale_gizmo_mode::basic};

    // A frame rotation in the headset, which has no gizmo for each normal: the axes are those of the selection's frame
    // whatever reference_mode says. Kept by Transform_tool::update_for_view().
    bool                     uses_selection_frame {false};

    [[nodiscard]] auto get_reference_mode() const -> Transform_reference_mode
    {
        return uses_selection_frame ? Transform_reference_mode::selection : reference_mode;
    }

    // The gizmo uses the anchor's stored orientation in every mode except Global
    // and BBox, which strip it back to world axes (identity basis).
    [[nodiscard]] auto use_anchor_orientation() const -> bool
    {
        return (get_reference_mode() != Transform_reference_mode::global) && (get_reference_mode() != Transform_reference_mode::bbox);
    }
    [[nodiscard]] auto is_bbox() const -> bool
    {
        return get_reference_mode() == Transform_reference_mode::bbox;
    }
    [[nodiscard]] auto is_local() const -> bool
    {
        return get_reference_mode() == Transform_reference_mode::local;
    }
};

}
