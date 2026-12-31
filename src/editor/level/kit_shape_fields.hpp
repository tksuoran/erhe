#pragma once

#include "level/kit_shape.hpp"

#include <nlohmann/json_fwd.hpp>

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace editor {

inline constexpr std::size_t c_kit_side_count = 6;

// What the shape_output node of a graph shape states itself (doc/plans/level_kit_graph_shapes.md D3).
class Kit_shape_fields
{
public:
    std::string                       id;
    std::string                       kit;
    std::string                       display_name;
    std::string                       description;
    std::vector<std::string>          tags;
    std::vector<std::string>          material_slots;
    Kit_normal_style                  normal_style           {Kit_normal_style::smooth_with_hard_edges};
    float                             hard_edge_angle_degrees{c_kit_default_hard_edge_degrees};
    Kit_shading                       default_shading        {Kit_shading::faceted};
    Kit_mesh_kind                     mesh_kind              {Kit_mesh_kind::solid};
    Kit_origin_rule                   origin_rule            {Kit_origin_rule::base_center};
    std::vector<Kit_mirror_plane>     mirror_planes;
    std::optional<float>              foliage_radius;
    std::optional<Kit_wind>           wind;
    // The values of the node's unlinked inputs.
    Kit_collision                      collision    {Kit_collision::convex_hull};
    float                              ceiling_scale{1.0f};
    std::array<bool, c_kit_side_count> seam_sides   {}; // by Kit_side
    // An open or non-manifold mesh is refused (doc/editor/geometry_nodes.md "Mesh report").
    bool                               require_closed{false};
};

// Changes the fields in has. Returns the refusal, which leaves out_fields as they were, else empty.
[[nodiscard]] auto read_kit_shape_fields (const nlohmann::json& in, Kit_shape_fields& out_fields) -> std::string;
// Writes every field.
void               write_kit_shape_fields(const Kit_shape_fields& fields, nlohmann::json& out);

// What keeps the fields from being those of a shape by themselves; empty: nothing.
[[nodiscard]] auto check_kit_shape_fields(const Kit_shape_fields& fields) -> std::string;

} // namespace editor
