#pragma once

#include "erhe_texgen/node_descriptor.hpp"

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace editor {

class Bake_refusal_cache;
class Bake_mip_settings;
class Target_size;
enum class Bake_filter_class : unsigned int;

// One line per bake slot compression refused for bake_serial, under the node's rows
// (doc/editor/graph_texture.md "Compressed bakes").
void imgui_bake_refusals(const Bake_refusal_cache& refusals, std::uint64_t bake_serial);

// The resolution rows of a buffer or an iteration zone: the mode, then the scale with the resolved size
// beside it, or the absolute size. True when a choice changed.
[[nodiscard]] auto imgui_target_size_rows(Target_size& target_size, float scale) -> bool;

// The mip filter rows of the classes (doc/editor/graph_texture.md). True at the edit that changes
// the settings: a combo pick, or the end of a slider drag.
[[nodiscard]] auto imgui_bake_mip_rows(Bake_mip_settings& settings, std::span<const Bake_filter_class> classes, float scale) -> bool;

// "mip_filter": {"color": {...}, "normal": {...}, "data": {...}}.
void write_bake_mip_settings(nlohmann::json& out, const Bake_mip_settings& settings);

// Takes each key that is present, clamped and rounded. True when the settings changed.
[[nodiscard]] auto read_bake_mip_settings(const nlohmann::json& in, Bake_mip_settings& settings) -> bool;

// The "Normal to roughness" row and its parameter "normal_variance_roughness", 0 (off) to 2. The row and
// the read return as the mip filter ones do.
[[nodiscard]] auto imgui_normal_variance_row(float& strength) -> bool;
void write_normal_variance(nlohmann::json& out, float strength);
[[nodiscard]] auto read_normal_variance(const nlohmann::json& in, float& strength) -> bool;

// Canvas-safe control-point editors for gradient and curve parameters. Both are
// drawn with the ImGui draw list plus InvisibleButtons (no popups, so they are
// legal inside the ax::NodeEditor canvas) and return true when the control-point
// data changed this frame.
//
// Every mutating interaction goes through an ImGui item that registers as the
// active item (InvisibleButton drag, DragFloat4, SmallButton), so the node's
// existing parameter-undo gesture capture (Texture_graph_node::node_editor)
// commits exactly one undo operation per completed gesture: it flips the node
// dirty when data changes and pushes the undo entry once no item is active again.
//
// Selection / in-progress-drag state is kept in the host window's ImGuiStorage
// keyed by the pushed id, so the editors need no per-node members.
//
// Both take a `scale` multiplying every fixed pixel constant - extents, line
// thicknesses, handle sizes and the screen-space hit thresholds. Callers on the
// node canvas pass Graph_editor_node::content_scale() (the view zoom); the
// properties panel passes 1. Without it these widgets keep their unzoomed size
// while the node around them grows, and their hit areas drift off their
// handles. Note the hit thresholds must scale with the drawing: they are
// compared against distances in the same scaled screen space.

// Gradient bar editor: draws the ramp, drag stops horizontally, double-click the
// bar to add a stop, select a stop to recolor (DragFloat4 + swatch) or delete
// it, pick the interpolation with a stepper.
[[nodiscard]] auto texture_gradient_editor(
    const char*                                id,
    std::vector<erhe::texgen::Gradient_stop>&  stops,
    erhe::texgen::Gradient_interpolation&      interpolation,
    float                                      scale = 1.0f
) -> bool;

// Curve box editor: draws the curve, drag points (endpoints keep their x),
// double-click empty space to add a point, double-click a point to remove it.
// Tangent slopes are recomputed (Catmull-Rom finite differences) on every edit,
// so the curve stays smooth without separate tangent-handle UI.
[[nodiscard]] auto texture_curve_editor(
    const char*                             id,
    std::vector<erhe::texgen::Curve_point>& points,
    float                                   scale = 1.0f
) -> bool;

enum class Polygon_shape : unsigned int {
    closed = 0,
    open   = 1
};

// Point-list editors (doc/editor/texture_graph.md "Point-list parameters"): a
// square of uv space, y down as in the image. Drag a point to move it.

// Double-click empty space inserts a point at the nearest edge, double-click a
// point removes it (three points stay).
[[nodiscard]] auto texture_polygon_editor(
    const char*                           id,
    std::vector<erhe::texgen::Point_2d>&  points,
    Polygon_shape                         shape,
    float                                 scale = 1.0f
) -> bool;

// Double-click empty space adds a straight bezier, double-click a point removes
// its bezier; the selected point's width and offset are edited below the box.
[[nodiscard]] auto texture_splines_editor(
    const char*                               id,
    std::vector<erhe::texgen::Spline_point>&  points,
    float                                     scale = 1.0f
) -> bool;

// Material Maker's lattice editor offers sizes 1 - texture_lattice_max_size per axis.
constexpr int texture_lattice_max_size = 8;

// Grid points move; a size change resamples the grid as Material Maker's lattice resize().
[[nodiscard]] auto texture_lattice_editor(
    const char*                           id,
    int&                                  size_x,
    int&                                  size_y,
    std::vector<erhe::texgen::Point_2d>&  points,
    float                                 scale = 1.0f
) -> bool;

} // namespace editor
