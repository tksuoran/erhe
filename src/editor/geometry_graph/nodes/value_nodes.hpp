#pragma once

#include "geometry_graph/geometry_graph_node.hpp"

#include "erhe_property/dependency_property.hpp"

#include <glm/glm.hpp>

namespace editor {

class Float_value_node : public Geometry_graph_node
{
public:
    Float_value_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    // Parameter property bridged over the member below (D18 / D27);
    // Mesh_torus_node is the recipe.
    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<float> value_property;

private:
    float m_value{0.0f};
};

// A constant, or the linked float rounded to the nearest integer.
class Integer_value_node : public Geometry_graph_node
{
public:
    Integer_value_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    [[nodiscard]] auto get_warnings          () const -> std::vector<std::string> override;
    [[nodiscard]] auto get_evaluation_problem() const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<int> value_property;

private:
    [[nodiscard]] auto is_input_integer() const -> bool;

    int m_value{0};
};

// Three constants, each replaced by the float linked to it.
class Vector_value_node : public Geometry_graph_node
{
public:
    Vector_value_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<glm::vec3> value_property;

private:
    glm::vec3 m_value{0.0f, 0.0f, 0.0f};
};

// The x, y and z of a vector.
class Components_node : public Geometry_graph_node
{
public:
    Components_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<glm::vec3> value_property;

private:
    glm::vec3 m_value{0.0f, 0.0f, 0.0f}; // without a link
};

class Bool_value_node : public Geometry_graph_node
{
public:
    Bool_value_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<bool> value_property;

private:
    bool m_value{false};
};

}
