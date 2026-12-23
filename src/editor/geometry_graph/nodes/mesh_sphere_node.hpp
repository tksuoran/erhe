#pragma once

#include "geometry_graph/geometry_graph_node.hpp"

#include "erhe_property/dependency_property.hpp"

namespace editor {

class Mesh_sphere_node : public Geometry_graph_node
{
public:
    Mesh_sphere_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    // Parameter properties bridged over the members below (D18 / D27);
    // Mesh_torus_node is the recipe.
    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<float> radius_property;
    static const erhe::property::Property<int>   slices_property;
    static const erhe::property::Property<int>   stacks_property;
    static const erhe::property::Property<float> uv_scale_u_property;
    static const erhe::property::Property<float> uv_scale_v_property;

private:
    [[nodiscard]] auto get_slice_count() const -> int;
    [[nodiscard]] auto get_stack_division() const -> int;

    float m_radius        {1.0f};
    int   m_slice_count   {32};
    int   m_stack_division{16};
    float m_uv_scale_u    {1.0f};
    float m_uv_scale_v    {1.0f};
};

}
