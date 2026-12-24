#pragma once

#include "geometry_graph/geometry_graph_node.hpp"

#include "erhe_property/dependency_property.hpp"
#include "erhe_property/formula.hpp"

#include <array>
#include <memory>
#include <string>

namespace editor {

// One formula over the float inputs a - h, in the language of property expressions (doc/editor/geometry_nodes.md "Expression").
class Expression_node : public Geometry_graph_node
{
public:
    static constexpr std::size_t c_input_count = 8;

    Expression_node();

    void evaluate(Geometry_graph&) override;
    [[nodiscard]] auto makes_draws() const -> bool override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    [[nodiscard]] auto get_warnings          () const -> std::vector<std::string> override;
    [[nodiscard]] auto get_evaluation_problem() const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<std::string>                          formula_property;
    static const std::array<erhe::property::Property<float>, c_input_count>     input_properties;

private:
    // The inputs the formula reads and the next one.
    [[nodiscard]] auto uses_pin(const erhe::graph::Pin& pin) const -> bool override;
    // Takes all or, with the refusal, nothing.
    [[nodiscard]] auto read_fields(const nlohmann::json& in) -> std::string;
    void compile();
    // The formula with the inputs of now; with the problem, no result.
    [[nodiscard]] auto compute(float& out) const -> std::string;

    std::string                               m_formula{"a"};
    std::array<float, c_input_count>          m_inputs {};
    std::unique_ptr<erhe::property::Formula>  m_compiled; // of m_formula, always
    std::string                               m_edit;     // the text field
    std::string                               m_refusal;  // of a text that was not taken; the node goes on with m_formula
};

}
