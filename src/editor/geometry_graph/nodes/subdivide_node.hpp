#pragma once

#include "geometry_graph/geometry_graph_node.hpp"

#include "erhe_property/dependency_property.hpp"

namespace editor {

class Subdivide_node : public Geometry_graph_node
{
public:
    enum class Mode : int {
        catmull_clark = 0,
        sqrt3         = 1
    };

    Subdivide_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    // Parameter properties bridged over the members below (D18 / D27);
    // Mesh_torus_node is the recipe.
    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<Mode> mode_property;
    static const erhe::property::Property<int>  iterations_property;

private:
    static constexpr int c_max_iterations = 6; // each multiplies the facet count

    [[nodiscard]] auto get_iterations() const -> int;

    Mode m_mode      {Mode::catmull_clark};
    int  m_iterations{1};
};

}
