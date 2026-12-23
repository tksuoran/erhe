#pragma once

// SDF (signed distance field) geometry graph nodes over erhe::voxel::Grid
// (OpenVDB narrow-band level sets). Only compiled when
// ERHE_VOXEL_LIBRARY=openvdb; see the SDF nodes in doc/editor/geometry_nodes.md.
//
// Grids flowing through "sdf" pins are immutable by convention (like
// geometries): operation nodes deep-copy before modifying. Grids are not
// serialized - they are re-evaluated from node parameters.

#include "geometry_graph/geometry_graph_node.hpp"

#include "erhe_property/dependency_property.hpp"

#include <glm/glm.hpp>

namespace erhe::voxel { class Grid_create_info; }

namespace editor {

// Shared voxel resolution parameter + imgui/serialization helpers for the
// nodes that create grids (sphere, capsule, voxelize). Downstream operation
// nodes inherit the resolution of their input grids.
class Sdf_create_parameters
{
public:
    // Draws the voxel size widget; returns true when edited.
    [[nodiscard]] auto imgui() -> bool;
    void write(nlohmann::json& out) const;
    void read (const nlohmann::json& in);
    [[nodiscard]] auto get_create_info() const -> erhe::voxel::Grid_create_info; // voxel size clamped to the widget range

    float voxel_size{0.05f};
};

[[nodiscard]] auto sdf_voxel_size_ui() -> erhe::property::Property_ui;

// The voxel size lives inside the shared Sdf_create_parameters member, so
// the property bridge reaches through it instead of a plain member pointer.
template <typename NodeT>
[[nodiscard]] auto make_sdf_voxel_size_bridge(Sdf_create_parameters NodeT::* member) -> erhe::property::Property_bridge
{
    return erhe::property::Property_bridge{
        .get = [member](const erhe::property::Dependency_object& object) -> erhe::property::Property_value {
            return (static_cast<const NodeT&>(object).*member).voxel_size;
        },
        .set = [member](erhe::property::Dependency_object& object, const erhe::property::Property_value& value) {
            NodeT& node = static_cast<NodeT&>(object);
            const float voxel_size = std::get<float>(value);
            if ((node.*member).voxel_size == voxel_size) {
                return;
            }
            (node.*member).voxel_size = voxel_size;
            node.mark_dirty_by_property_write();
        }
    };
}

class Sdf_sphere_node : public Geometry_graph_node
{
public:
    Sdf_sphere_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    // Parameter properties bridged over the members below (D18 / D27);
    // Mesh_torus_node is the recipe. voxel_size bridges into the nested
    // Sdf_create_parameters with hand-written get / set.
    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<float>     voxel_size_property;
    static const erhe::property::Property<float>     radius_property;
    static const erhe::property::Property<glm::vec3> center_property;

private:
    [[nodiscard]] auto get_radius() const -> float;

    Sdf_create_parameters m_create_parameters{};
    float                 m_radius{1.0f};
    glm::vec3             m_center{0.0f};
};

class Sdf_capsule_node : public Geometry_graph_node
{
public:
    Sdf_capsule_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<float>     voxel_size_property;
    static const erhe::property::Property<glm::vec3> p0_property;
    static const erhe::property::Property<glm::vec3> p1_property;
    static const erhe::property::Property<float>     radius0_property;
    static const erhe::property::Property<float>     radius1_property;

private:
    [[nodiscard]] auto get_radius0() const -> float;
    [[nodiscard]] auto get_radius1() const -> float;

    Sdf_create_parameters m_create_parameters{};
    glm::vec3             m_p0     {0.0f, -1.0f, 0.0f};
    glm::vec3             m_p1     {0.0f,  1.0f, 0.0f};
    float                 m_radius0{0.5f};
    float                 m_radius1{0.5f};
};

// Voxelize: closed mesh geometry -> SDF grid
class Sdf_from_geometry_node : public Geometry_graph_node
{
public:
    Sdf_from_geometry_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<float> voxel_size_property;

private:
    Sdf_create_parameters m_create_parameters{};
};

// Mesh: SDF grid -> quad-dominant mesh geometry
class Sdf_to_geometry_node : public Geometry_graph_node
{
public:
    Sdf_to_geometry_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<float> adaptivity_property;

private:
    [[nodiscard]] auto get_adaptivity() const -> float;

    float m_adaptivity{0.0f};
};

class Sdf_boolean_node : public Geometry_graph_node
{
public:
    enum class Boolean_operation : int {
        union_operation = 0,
        intersection    = 1,
        difference      = 2
    };

    Sdf_boolean_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<Boolean_operation> operation_property;

private:
    Boolean_operation m_operation{Boolean_operation::union_operation};
};

class Sdf_offset_node : public Geometry_graph_node
{
public:
    Sdf_offset_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<float> distance_property;

private:
    [[nodiscard]] auto get_distance() const -> float; // as far as the grid of the last evaluation takes it

    float m_distance{0.1f};
};

class Sdf_smooth_node : public Geometry_graph_node
{
public:
    Sdf_smooth_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<int> iterations_property;

private:
    static constexpr int c_max_iterations = 20;

    [[nodiscard]] auto get_iterations() const -> int;

    int m_iterations{1};
};

}
