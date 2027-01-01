#pragma once

#include "geometry_graph/geometry_graph_node.hpp"

#include "erhe_property/dependency_property.hpp"

#include <array>

namespace editor {

// Outputs one of its options by index. One node type per value type ("switch_float" ... "switch_selection").
class Switch_node : public Geometry_graph_node
{
public:
    class Type_info
    {
    public:
        std::size_t pin_key;
        const char* type_name;
        const char* label;
    };
    static constexpr std::array<Type_info, 8> c_type_infos{
        Type_info{Geometry_pin_key::float_value, "switch_float",    "Switch Float"},
        Type_info{Geometry_pin_key::int_value,   "switch_int",      "Switch Integer"},
        Type_info{Geometry_pin_key::vec3_value,  "switch_vec3",     "Switch Vector"},
        Type_info{Geometry_pin_key::geometry,    "switch_geometry", "Switch Geometry"},
        Type_info{Geometry_pin_key::part,        "switch_part",     "Switch Part"},
        Type_info{Geometry_pin_key::profile,     "switch_profile",  "Switch Profile"},
        Type_info{Geometry_pin_key::region,      "switch_region",   "Switch Region"},
        Type_info{Geometry_pin_key::selection,   "switch_selection", "Switch Selection"}
    };
    static constexpr int c_option_count = 6;

    explicit Switch_node(const Type_info& type_info);

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<int> index_property;

private:
    // The index input clamped to the last linked option; option 0 when none is linked.
    [[nodiscard]] auto get_selected_option() const -> int;

    std::size_t m_pin_key;
    int         m_index{0};
};

}
