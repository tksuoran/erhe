#pragma once

#include "geometry_graph/geometry_graph_node.hpp"

#include "erhe_property/dependency_property.hpp"

namespace editor {

// Scatters points on the surface of the input geometry: facets are fan
// triangulated, triangles are picked with probability proportional to
// their area, and points are sampled uniformly within the triangle.
// The sampling is deterministic for a given (geometry, count, seed).
// Each point carries the normal of its source facet.
class Distribute_points_node : public Geometry_graph_node
{
public:
    Distribute_points_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    // Parameter properties bridged over the members below (D18 / D27);
    // Mesh_torus_node is the recipe.
    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<int> count_property;
    static const erhe::property::Property<int> seed_property;

private:
    static constexpr int c_max_point_count = 100000;

    [[nodiscard]] auto get_point_count() const -> int;

    int m_count{100};
    int m_seed {0};
};

// Places one instance of the input geometry at every input point,
// producing an instance set (geometry reference + per-point transforms).
// Optionally aligns the instance +Y axis with the point normal.
class Instance_on_points_node : public Geometry_graph_node
{
public:
    Instance_on_points_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<float> scale_property;
    static const erhe::property::Property<bool>  align_to_normal_property;

private:
    float m_scale          {1.0f};
    bool  m_align_to_normal{true};
};

// Flattens an instance set into real geometry by merging every
// referenced geometry once per instance transform.
class Realize_instances_node : public Geometry_graph_node
{
public:
    Realize_instances_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
};

// Instances of the input geometry, or the input parts repeated; instance i under the step applied i times, from 0.
class Repeat_node : public Geometry_graph_node
{
public:
    static constexpr int c_max_count = 100000; // a higher count gives this many and a warning

    explicit Repeat_node(std::size_t pin_key = Geometry_pin_key::geometry); // or Geometry_pin_key::part

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    [[nodiscard]] auto get_warnings() const -> std::vector<std::string> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<int> count_property;

private:
    [[nodiscard]] auto get_count() const -> int;

    std::size_t m_pin_key;
    int         m_count{1};
};

}
