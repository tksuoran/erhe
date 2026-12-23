#pragma once

#include "geometry_graph/geometry_group_parameter.hpp"

#include "erhe_property/dependency_object.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_property/property_value.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <optional>
#include <string>

namespace editor {

class App_context;
class Geometry_graph_node;
class Geometry_group_pin;
class Geometry_payload;
class Group_node;

// The value one group instance holds for one value-typed input, as a property sub-object of the group node
// (doc/editor/geometry_nodes.md "Instance values"). The node's JSON values are what is saved and evaluated.
class Group_value : public erhe::property::Dependency_object
{
public:
    Group_value(Group_node& node, const std::string& name, std::size_t key);
    Group_value(const Group_value&) = delete;
    void operator=(const Group_value&) = delete;

    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;

    [[nodiscard]] auto get_name  () const -> const std::string&;
    [[nodiscard]] auto get_key   () const -> std::size_t;
    [[nodiscard]] auto is_present() const -> bool; // the group has an input of that name and type
    void set_absent();
    // What the group's input states of its range, unit and labels, for the row in Properties.
    void set_parameter(const Geometry_group_parameter& parameter);
    [[nodiscard]] auto get_object_ui() const -> erhe::property::Property_object_ui;

    // Takes what the node holds, without telling it; value null: the instance has none.
    void take(const nlohmann::json* value, const nlohmann::json& default_value);
    // The local value; nullopt: the default applies.
    [[nodiscard]] auto get_json() const -> std::optional<nlohmann::json>;
    [[nodiscard]] auto get_default() const -> const erhe::property::Property_value&;

protected:
    void on_property_changed(const erhe::property::Property_changed_args& args) override;

private:
    [[nodiscard]] auto get_property() const -> const erhe::property::Dependency_property&;

    Group_node&                    m_node; // owns this
    std::string                    m_name;
    std::size_t                    m_key;
    Geometry_group_parameter       m_parameter;
    erhe::property::Property_value m_default;
    bool                           m_is_present{false};
    bool                           m_is_taking {false};
};

// The widget of a value of that input, in the value column of a row: it runs over the range, with the unit or the labels
// the input states. Returns the new value on a change.
[[nodiscard]] auto group_value_imgui(const App_context& context, const Geometry_graph_node& node, const Geometry_group_pin& pin, const nlohmann::json& value) -> std::optional<nlohmann::json>;

// One line of text that tells what the payload that reaches the input holds.
void group_payload_imgui(const char* prefix, const Geometry_group_pin& pin, const Geometry_payload& payload);

} // namespace editor
