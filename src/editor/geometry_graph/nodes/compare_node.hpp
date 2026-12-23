#pragma once

#include "geometry_graph/geometry_graph_node.hpp"

#include "erhe_property/dependency_property.hpp"

namespace editor {

// Compares two floats; equal and not_equal are exact.
class Compare_node : public Geometry_graph_node
{
public:
    // Saved by index: append only.
    enum class Compare_operation : int {
        less             = 0,
        less_or_equal    = 1,
        greater          = 2,
        greater_or_equal = 3,
        equal            = 4,
        not_equal        = 5
    };

    Compare_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<Compare_operation> operation_property;
    static const erhe::property::Property<float>             a_property;
    static const erhe::property::Property<float>             b_property;

private:
    Compare_operation m_operation{Compare_operation::less};
    float             m_a{0.0f};
    float             m_b{0.0f};
};

}
