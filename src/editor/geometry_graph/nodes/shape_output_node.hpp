#pragma once

#include "geometry_graph/geometry_graph_node.hpp"
#include "level/kit_shape_fields.hpp"
#include "level/kit_shape_products.hpp"

#include <string_view>

namespace editor {

inline constexpr std::string_view c_shape_output_type{"shape_output"};

// Makes the group that holds it a level kit shape (doc/plans/level_kit_graph_shapes.md D3). It has no output pin.
class Shape_output_node : public Geometry_graph_node
{
public:
    static constexpr std::size_t c_mesh_slot          = 0;
    static constexpr std::size_t c_collision_slot     = 1;
    static constexpr std::size_t c_ceiling_scale_slot = 2;
    static constexpr std::size_t c_first_side_slot    = 3; // by Kit_side
    // The members, each input for any count of links from nodes of one type.
    static constexpr std::size_t c_connectors_slot    = 9;
    static constexpr std::size_t c_handles_slot       = 10;
    static constexpr std::size_t c_supplies_slot      = 11;
    static constexpr std::size_t c_properties_slot    = 12;
    static constexpr std::size_t c_detail_counts_slot = 13;
    static constexpr std::size_t c_checks_slot        = 14;
    static constexpr std::size_t c_light_frames_slot  = 15;

    Shape_output_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void properties_widgets() override;
    [[nodiscard]] auto needs_repeatable_meshes() const -> bool override { return true; } // the canvas, the instances and each run agree
    [[nodiscard]] auto get_warnings     () const -> std::vector<std::string> override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] auto get_fields  () const -> const Kit_shape_fields&;
    // From the inputs of the last evaluation.
    [[nodiscard]] auto get_products() const -> Kit_shape_products;

private:
    void constants_imgui();
    void members_imgui  ();

    Kit_shape_fields m_fields;
};

}
