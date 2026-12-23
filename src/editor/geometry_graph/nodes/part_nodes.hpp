#pragma once

#include "geometry_graph/geometry_graph_node.hpp"
#include "level/kit_blocks.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_blocks.hpp"

#include "erhe_property/dependency_property.hpp"

#include <glm/glm.hpp>

namespace editor {

// The box building block of the level kit as a part: Kit_mesh_builder::add_box() with a frame and a Kit_box_map.
class Box_part_node : public Geometry_graph_node
{
public:
    Box_part_node();

    [[nodiscard]] auto get_map_mode() const -> Kit_box_map_mode { return m_map_mode; }

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    [[nodiscard]] auto get_warnings() const -> std::vector<std::string> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<glm::vec3>        lo_property;
    static const erhe::property::Property<glm::vec3>        hi_property;
    static const erhe::property::Property<Kit_box_map_mode> map_mode_property;
    static const erhe::property::Property<Kit_axis>         map_axis_property;
    static const erhe::property::Property<Kit_map_space>    map_space_property;
    static const erhe::property::Property<float>            longest_ratio_property;
    static const erhe::property::Property<glm::vec2>        offset_property;
    static const erhe::property::Property<int>              quarter_turns_property;
    static const erhe::property::Property<int>              slot_property;

private:
    [[nodiscard]] auto get_corner(std::size_t first_slot, const glm::vec3& corner) const -> glm::vec3;
    // Takes all or, with the refusal, nothing.
    [[nodiscard]] auto read_fields(const nlohmann::json& in) -> std::string;
    // Empty when the inputs make a box.
    [[nodiscard]] auto get_refusal() const -> std::string;

    glm::vec3        m_lo           {-0.5f, 0.0f, -0.5f};
    glm::vec3        m_hi           { 0.5f, 1.0f,  0.5f};
    Kit_box_map_mode m_map_mode     {Kit_box_map_mode::upright};
    Kit_axis         m_map_axis     {Kit_axis::x};
    Kit_map_space    m_map_space    {Kit_map_space::part};
    float            m_longest_ratio{4.0f};
    glm::vec2        m_offset       {0.0f};
    int              m_quarter_turns{0};
    int              m_slot         {0};
};

// The prism building block of the level kit as a part: add_prism(), a cylinder of flat sides around the y of its frame.
class Prism_part_node : public Geometry_graph_node
{
public:
    Prism_part_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    [[nodiscard]] auto get_warnings() const -> std::vector<std::string> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<int>             segments_property;
    static const erhe::property::Property<float>           radius_property;
    static const erhe::property::Property<float>           low_y_property;
    static const erhe::property::Property<float>           high_y_property;
    static const erhe::property::Property<Kit_lathe_phase> phase_property;
    static const erhe::property::Property<int>             slot_property;

private:
    // Takes all or, with the refusal, nothing.
    [[nodiscard]] auto read_fields(const nlohmann::json& in) -> std::string;
    // Empty when the inputs make a prism.
    [[nodiscard]] auto get_refusal() const -> std::string;

    int             m_segments{16};
    float           m_radius  {0.5f};
    float           m_low_y   {0.0f};
    float           m_high_y  {1.0f};
    Kit_lathe_phase m_phase   {Kit_lathe_phase::point};
    int             m_slot    {0};
};

// Runs the linked part lists on one mesh builder: a geometry for the other nodes.
class Part_to_geometry_node : public Geometry_graph_node
{
public:
    Part_to_geometry_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_warnings() const -> std::vector<std::string> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<float> hard_edge_angle_property;

private:
    float m_hard_edge_angle{c_kit_default_hard_edge_degrees};
};

}
