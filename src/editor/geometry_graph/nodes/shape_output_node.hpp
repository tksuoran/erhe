#pragma once

#include "geometry_graph/geometry_graph_node.hpp"
#include "level/kit_shape_fields.hpp"
#include "level/kit_shape_products.hpp"

#include <memory>
#include <string>
#include <string_view>

namespace editor {

class Kit_part_list;

inline constexpr std::string_view c_shape_output_type{"shape_output"};

// Makes the group that holds it a level kit shape (doc/plans/level_kit_graph_shapes.md D3). It has no output pin:
// an instance of the group has the mesh as an output (get_mesh_output()).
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

    // The mesh of the parts of the last evaluation for an instance in another graph. evaluate() does not make it, as the kit
    // has no use for it; it is kept until the parts or the crease angle change.
    [[nodiscard]] auto get_mesh_output   () -> Geometry_payload;
    [[nodiscard]] auto is_mesh_made      () const -> bool;
    [[nodiscard]] auto get_crease_degrees() const -> float; // of the shape's own normal style

    void take_evaluation_state(const Geometry_graph_node& from) override;
    void release_intermediates() override;

protected:
    [[nodiscard]] auto make_preview_payload() -> Geometry_payload override;

private:
    // The rows of the foliage radius and the wind; true on a change.
    [[nodiscard]] auto wind_rows() -> bool;
    // get_products() without the "require closed" finding.
    [[nodiscard]] auto make_unchecked_products() const -> Kit_shape_products;
    // The "require closed" finding of the parts of the last evaluation; empty: none.
    [[nodiscard]] auto get_closed_problem() const -> std::string;
    [[nodiscard]] auto make_mesh         () -> std::shared_ptr<erhe::geometry::Geometry>;
    void check_closed();
    void constants_imgui();
    void members_imgui  ();

    Kit_shape_fields m_fields;
    std::shared_ptr<erhe::geometry::Geometry> m_mesh;
    std::shared_ptr<const Kit_part_list>      m_mesh_part;              // what m_mesh was made of
    float                                     m_mesh_crease_degrees{0.0f};
    std::weak_ptr<const Kit_part_list>        m_checked_part;           // what m_closed_problem is of
    std::string                               m_closed_problem;
};

}
