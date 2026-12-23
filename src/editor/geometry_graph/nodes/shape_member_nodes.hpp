#pragma once

#include "geometry_graph/geometry_graph_node.hpp"
#include "level/kit_shape_member.hpp"

namespace editor {

// The members of a level kit shape besides its shape_output (doc/plans/level_kit_graph_shapes.md D3, D7). They have no
// output pins and do nothing in a group that is used as a group.

class Connector_node : public Geometry_graph_node
{
public:
    static constexpr std::size_t c_position_slot = 0;
    static constexpr std::size_t c_first_component_slot = 1; // x, y, z: each over the position's
    static constexpr std::size_t c_outward_slot  = 4;
    static constexpr std::size_t c_up_slot       = 5;

    Connector_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void properties_widgets() override;
    [[nodiscard]] auto get_warnings     () const -> std::vector<std::string> override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] auto get_fields() const -> const Kit_connector_fields&;
    // From the inputs of the last evaluation; name as make_kit_connector(). Returns why there is none, else empty.
    [[nodiscard]] auto make_connector(const char* name, Kit_connector& out_connector) const -> std::string;

private:
    Kit_connector_fields m_fields;
};

// It has no pins at all: a handle follows from the values and the bounds of the mesh.
class Handle_node : public Geometry_graph_node
{
public:
    Handle_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void properties_widgets() override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

private:
    Kit_handle_fields m_fields;
};

class Supply_node : public Geometry_graph_node
{
public:
    Supply_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void properties_widgets() override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] auto get_fields() const -> const Kit_supply_fields&;
    [[nodiscard]] auto get_length() const -> float; // from the input of the last evaluation

private:
    Kit_supply_fields m_fields;
};

}
