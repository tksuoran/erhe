#pragma once

#include "geometry_graph/nodes/shown_text_node.hpp"
#include "level/kit_shape_member.hpp"

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace editor {

class Shape_output_node;

// The members of a level kit shape, each by a link to its shape_output (doc/editor/level_kit_graph_shapes.md "The graph of
// a shape"). No value flows over that link, and they do nothing in a group that is used as a group.

// What the one link of an input that takes a parameter names. Returns why it names none, else empty.
[[nodiscard]] auto get_linked_parameter(const Geometry_graph_node& node, std::size_t slot, std::string& out_name) -> std::string;

class Connector_node : public Shown_text_node
{
public:
    static constexpr std::size_t c_position_slot = 0;
    static constexpr std::size_t c_first_component_slot = 1; // x, y, z: each over the position's
    static constexpr std::size_t c_outward_slot  = 4;
    static constexpr std::size_t c_up_slot       = 5;
    static constexpr std::size_t c_only_if_slot  = 6;

    Connector_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void properties_widgets() override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] auto get_fields() const -> const Kit_connector_fields&;
    // Adds the connector at the inputs of the last evaluation, or none where the values have none; name as make_kit_connector().
    // Returns why there is no frame, else empty.
    [[nodiscard]] auto add_connector(const char* name, std::vector<Kit_connector>& io_connectors) const -> std::string;

private:
    [[nodiscard]] auto inputs_imgui() -> bool; // the rows of the input pins; true on a change
    void make_shown(Shown& out) const override;

    Kit_connector_fields m_fields;
};

// It takes parameters and not their values: a handle follows from those of a piece and the bounds of its mesh.
class Handle_node : public Shown_text_node
{
public:
    static constexpr std::size_t c_parameter_slot = 0;
    static constexpr std::size_t c_start_slot     = 1;
    static constexpr std::size_t c_first_at_slot  = 2; // x, y, z
    static constexpr std::size_t c_condition_slot = 5;

    Handle_node();

    [[nodiscard]] auto get_fields() const -> const Kit_handle_fields&; // without the parameters
    // The fields with the parameters of the links. Returns why a link names none, else empty.
    [[nodiscard]] auto make_fields(Kit_handle_fields& out_fields) const -> std::string;

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void properties_widgets() override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

private:
    [[nodiscard]] auto uses_pin(const erhe::graph::Pin& pin) const -> bool override;
    void make_shown(Shown& out) const override;

    Kit_handle_fields m_fields;
};

class Supply_node : public Shown_text_node
{
public:
    static constexpr std::size_t c_connector_slot = 0;
    static constexpr std::size_t c_length_slot    = 1;

    Supply_node();

    // The node the link of the connector comes from. Returns why there is none, else empty.
    [[nodiscard]] auto find_connector(const Connector_node*& out_connector) const -> std::string;
    // The fields with the connector of the link. Returns why there is none, else empty.
    [[nodiscard]] auto make_fields(Kit_supply_fields& out_fields) const -> std::string;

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
    void make_shown(Shown& out) const override;

    Kit_supply_fields m_fields;
};

// A standard property that a piece of the shape takes from its scene, layout or neighbour.
class Map_property_node : public Shown_text_node
{
public:
    Map_property_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void properties_widgets() override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    // Returns why there is none, else empty.
    [[nodiscard]] auto make_mapping(Kit_property_mapping& out_mapping) const -> std::string;

private:
    [[nodiscard]] auto uses_pin(const erhe::graph::Pin& pin) const -> bool override;
    void make_shown(Shown& out) const override;

    Kit_map_property_fields m_fields;
};

// A count of the shape that the level of detail scales.
class Detail_count_node : public Shown_text_node
{
public:
    Detail_count_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void properties_widgets() override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    // Returns why there is none, else empty.
    [[nodiscard]] auto make_detail_count(Kit_detail_count& out_count) const -> std::string;

private:
    void make_shown(Shown& out) const override;

    Kit_detail_count m_fields; // but the parameter
};

// A message that shows when A is less, or greater, than B.
class Check_node : public Shown_text_node
{
public:
    static constexpr std::size_t c_value_count  = 4; // a, b, c, d
    static constexpr std::size_t c_only_if_slot = c_value_count;

    Check_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void properties_widgets() override;
    [[nodiscard]] auto get_evaluation_problem() const -> std::string override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] auto get_fields () const -> const Kit_check_fields&;
    // The message at the inputs of the last evaluation; empty when the check holds or is not asked.
    [[nodiscard]] auto get_failure() const -> std::string;

private:
    [[nodiscard]] auto uses_pin(const erhe::graph::Pin& pin) const -> bool override;
    [[nodiscard]] auto get_values() const -> std::array<float, c_value_count>;
    [[nodiscard]] auto is_asked  () const -> bool;
    void make_shown(Shown& out) const override;

    Kit_check_fields m_fields;
    std::string      m_edit;    // the text field of the message
    std::string      m_refusal; // of a message that was not taken
};

// Where a piece has a light node, and the values that one starts with.
class Light_frame_node : public Shown_text_node
{
public:
    static constexpr std::size_t c_position_slot        = 0;
    static constexpr std::size_t c_first_component_slot = 1; // x, y, z: each over the position's
    static constexpr std::size_t c_direction_slot       = 4;
    static constexpr std::size_t c_only_if_slot         = 5;

    Light_frame_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void properties_widgets() override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] auto get_fields() const -> const Kit_light_frame_fields&;
    // Adds the frame at the inputs of the last evaluation, or none where the values have none; name as Kit_light_frame::name.
    // Returns why the frames are no longer those of a shape, else empty.
    [[nodiscard]] auto add_frame(const char* name, std::vector<Kit_light_frame>& io_frames) const -> std::string;

private:
    [[nodiscard]] auto inputs_imgui() -> bool; // the rows of the input pins; true on a change
    [[nodiscard]] auto get_position() const -> glm::vec3;
    void make_shown(Shown& out) const override;

    Kit_light_frame_fields m_fields;
};

// The nodes linked to the pins of a shape_output, which are the members of the shape: the definition and each instance have
// them from here. Connectors, handles, checks and light frames are by their order, supplies by connector and property, the others as they are linked.
class Shape_member_nodes
{
public:
    std::vector<const Connector_node*>    connectors;
    std::vector<const Handle_node*>       handles;
    std::vector<const Supply_node*>       supplies;
    std::vector<const Map_property_node*> property_mappings;
    std::vector<const Detail_count_node*> detail_counts;
    std::vector<const Check_node*>        checks;
    std::vector<const Light_frame_node*>  light_frames;
};

// Returns why a link gives no member, and the node of which that is, else empty.
[[nodiscard]] auto find_shape_members(const Shape_output_node& output, Shape_member_nodes& out, const erhe::graph::Node*& out_problem_node) -> std::string;

}
