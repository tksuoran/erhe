#pragma once

#include "geometry_graph/geometry_graph_node.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_shape.hpp"

#include "erhe_property/dependency_property.hpp"

#include <string>
#include <vector>

namespace editor {

// How Kit_map_node lays a texture on a geometry.
enum class Kit_geometry_map : unsigned int {
    planar = 0, // each flat face in its own plane
    projected   // from the six sides of the frame
};
[[nodiscard]] auto c_str(Kit_geometry_map map) -> const char*;

// A geometry as a part of a kit shape: a copy of its polygons, once they pass the checks of a kit mesh.
class Geometry_part_node : public Geometry_graph_node
{
public:
    Geometry_part_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_warnings          () const -> std::vector<std::string> override;
    [[nodiscard]] auto get_evaluation_problem() const -> std::string override;
    void take_evaluation_state(const Geometry_graph_node& from) override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<Kit_mesh_edges> edges_property;
    static const erhe::property::Property<Kit_mesh_slots> slots_property;
    static const erhe::property::Property<int>            slot_property;
    static const erhe::property::Property<Kit_mesh_kind>  mesh_kind_property;

private:
    // Takes all or, with the refusal, nothing.
    [[nodiscard]] auto read_fields(const nlohmann::json& in) -> std::string;
    // Empty when the inputs make a part.
    [[nodiscard]] auto check_inputs() const -> std::string;
    // Empty when the polygons are a kit mesh.
    [[nodiscard]] auto check_mesh(const Kit_mesh_copy& copy) const -> std::string;

    Kit_mesh_edges m_edges    {Kit_mesh_edges::by_angle};
    Kit_mesh_slots m_slots    {Kit_mesh_slots::of_part};
    int            m_slot     {0};
    Kit_mesh_kind  m_mesh_kind{Kit_mesh_kind::solid};
    std::string    m_problem;               // of the last evaluation
    bool           m_has_texcoords{true};   // as above: every corner has a texture coordinate
};

// Gives a geometry the metric texture coordinates of the level kit; the rest of it stays.
class Kit_map_node : public Geometry_graph_node
{
public:
    Kit_map_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_warnings() const -> std::vector<std::string> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<Kit_geometry_map> map_property;

private:
    [[nodiscard]] auto read_fields(const nlohmann::json& in) -> std::string;
    [[nodiscard]] auto get_refusal() const -> std::string;

    Kit_geometry_map m_map{Kit_geometry_map::planar};
};

}
