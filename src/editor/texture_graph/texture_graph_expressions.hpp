#pragma once

#include "erhe_property/dependency_object.hpp"

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <string_view>

namespace editor {

// Parameter expressions (doc/editor/texture_graph.md "Parameter expressions").

// The key of a node's parameters JSON that holds {parameter: expression text}.
inline constexpr std::string_view texture_expressions_key{"expressions"};

// The object path by which an inner node's expression names its enclosing group node.
inline constexpr std::string_view texture_enclosing_group_path{".."};

// One exposed parameter of a group node as an expression source: a computed float `value` the
// group writes at each change of the parameter (set_number()), which re-evaluates the expressions reading it.
class Texture_group_parameter_source : public erhe::property::Dependency_object
{
public:
    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    // Registered on first use; register_texture_graph_properties() makes that use at startup.
    [[nodiscard]] static auto value_property() -> const erhe::property::Dependency_property&;

    explicit Texture_group_parameter_source(std::string name);

    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    [[nodiscard]] auto get_name  () const -> const std::string&;
    [[nodiscard]] auto get_number() const -> float;
    void set_number(float number);

private:
    std::string m_name;
    float       m_number{0.0f};
};

// The number a group parameter value reads as in an expression: a number, a bool as 0 or 1; false for other kinds.
[[nodiscard]] auto texture_group_parameter_number(const nlohmann::json& value, float& out_number) -> bool;

// Replaces each reference {../<name>} in text by the number of values[<name>]; false when a referenced name
// has no number (Ungroup: the enclosing group is gone).
[[nodiscard]] auto replace_enclosing_group_references(std::string_view text, const nlohmann::json& values, std::string& out_text) -> bool;

// Ungroup of a node's parameters JSON: every expression has its group references replaced by the group's
// values; an expression with a reference to a name without a number is dropped, so the parameter keeps its value.
void bake_enclosing_group_references(nlohmann::json& parameters, const nlohmann::json& group_values);

} // namespace editor
