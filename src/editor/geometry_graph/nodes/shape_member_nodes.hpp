#pragma once

#include "geometry_graph/geometry_graph_node.hpp"
#include "level/kit_shape_member.hpp"

namespace editor {

// The members of a level kit shape, each by a link to its shape_output (doc/editor/level_kit_graph_shapes.md "The graph of
// a shape"). No value flows over that link, and they do nothing in a group that is used as a group.

// What the one link of an input that takes a parameter names. Returns why it names none, else empty.
[[nodiscard]] auto get_linked_parameter(const Geometry_graph_node& node, std::size_t slot, std::string& out_name) -> std::string;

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

// It takes parameters and not their values: a handle follows from those of a piece and the bounds of its mesh.
class Handle_node : public Geometry_graph_node
{
public:
    static constexpr std::size_t c_parameter_slot = 0;
    static constexpr std::size_t c_start_slot     = 1;
    static constexpr std::size_t c_first_at_slot  = 2; // x, y, z
    static constexpr std::size_t c_condition_slot = 5;

    Handle_node();

    // The fields with the parameters of the links. Returns why a link names none, else empty.
    [[nodiscard]] auto make_fields(Kit_handle_fields& out_fields) const -> std::string;
    [[nodiscard]] auto get_warnings() const -> std::vector<std::string> override;

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void properties_widgets() override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

private:
    [[nodiscard]] auto uses_pin(const erhe::graph::Pin& pin) const -> bool override;

    Kit_handle_fields m_fields;
};

class Supply_node : public Geometry_graph_node
{
public:
    static constexpr std::size_t c_connector_slot = 0;
    static constexpr std::size_t c_length_slot    = 1;

    Supply_node();

    // The fields with the connector of the link. Returns why there is none, else empty.
    [[nodiscard]] auto make_fields(Kit_supply_fields& out_fields) const -> std::string;
    [[nodiscard]] auto get_warnings() const -> std::vector<std::string> override;

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void properties_widgets() override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] auto get_fields() const -> const Kit_supply_fields&;
    [[nodiscard]] auto get_length() const -> float; // from the input of the last evaluation

private:
    [[nodiscard]] auto uses_pin(const erhe::graph::Pin& pin) const -> bool override;

    Kit_supply_fields m_fields;
};

// A standard property that a piece of the shape takes from its scene, layout or neighbour.
class Map_property_node : public Geometry_graph_node
{
public:
    Map_property_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void properties_widgets() override;
    [[nodiscard]] auto get_warnings     () const -> std::vector<std::string> override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    // Returns why there is none, else empty.
    [[nodiscard]] auto make_mapping(Kit_property_mapping& out_mapping) const -> std::string;

private:
    [[nodiscard]] auto uses_pin(const erhe::graph::Pin& pin) const -> bool override;

    Kit_map_property_fields m_fields;
};

// A count of the shape that the level of detail scales.
class Detail_count_node : public Geometry_graph_node
{
public:
    Detail_count_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void properties_widgets() override;
    [[nodiscard]] auto get_warnings     () const -> std::vector<std::string> override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    // Returns why there is none, else empty.
    [[nodiscard]] auto make_detail_count(Kit_detail_count& out_count) const -> std::string;

private:
    Kit_detail_count m_fields; // but the parameter
};

}
