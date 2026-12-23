#pragma once

#include "level/kit_connector.hpp"
#include "level/kit_parameter_handle.hpp"
#include "level/kit_shape.hpp"
#include "level/kit_standard_property.hpp"

#include <glm/glm.hpp>
#include <nlohmann/json_fwd.hpp>

#include <string>
#include <string_view>
#include <vector>

// What the member nodes of a graph shape state (doc/editor/level_kit_graph_shapes.md "The graph of a shape"). The names of
// inputs and connectors in them come from the links of the nodes and are in no field that is saved.

namespace editor {

inline constexpr std::string_view c_connector_node_type{"connector"};
inline constexpr std::string_view c_handle_node_type   {"handle"};
inline constexpr std::string_view c_supply_node_type   {"supply"};
inline constexpr std::string_view c_map_property_node_type{"map_property"};
inline constexpr std::string_view c_detail_count_node_type{"detail_count"};
// The nodes a shape_output takes on a pin of their own.
[[nodiscard]] auto is_kit_shape_member_node_type(std::string_view type_name) -> bool;

// The orders of a shape's connectors, and those of its handles, are distinct: they alone give the place in its list.
class Kit_connector_fields
{
public:
    int                 order{0};
    std::string         name;
    Kit_connector_types types{};
    glm::vec3           position{0.0f}; // of the unlinked inputs, as the axes
    glm::vec3           outward {0.0f, 0.0f, 1.0f};
    glm::vec3           up      {0.0f, 1.0f, 0.0f};
};

class Kit_handle_fields
{
public:
    int                  order{0};
    Kit_parameter_handle handle; // its parameters: by links
};

// One value a piece supplies over one connector.
class Kit_supply_fields
{
public:
    std::string           connector; // by a link
    Kit_standard_property property{Kit_standard_property::room_height};
    int                   priority{c_wall_supply_priority};
    float                 length  {0.0f}; // of the unlinked input
    std::string           slot;           // of a material
};

// A standard property the shape takes: a length onto an input, a material onto a slot.
class Kit_map_property_fields
{
public:
    Kit_standard_property property{Kit_standard_property::room_height};
    std::string           slot; // of a material
};

// Change the fields in has. Return the refusal, which leaves out_fields as they were, else empty.
[[nodiscard]] auto read_kit_connector_fields (const nlohmann::json& in, Kit_connector_fields& out_fields) -> std::string;
[[nodiscard]] auto read_kit_handle_fields    (const nlohmann::json& in, Kit_handle_fields& out_fields) -> std::string;
[[nodiscard]] auto read_kit_supply_fields    (const nlohmann::json& in, Kit_supply_fields& out_fields) -> std::string;
[[nodiscard]] auto read_kit_map_property_fields(const nlohmann::json& in, Kit_map_property_fields& out_fields) -> std::string;
[[nodiscard]] auto read_kit_detail_count_fields(const nlohmann::json& in, Kit_detail_count& out_fields) -> std::string; // but the parameter
void               write_kit_map_property_fields(const Kit_map_property_fields& fields, nlohmann::json& out);
void               write_kit_detail_count_fields(const Kit_detail_count& fields, nlohmann::json& out);
void               write_kit_connector_fields(const Kit_connector_fields& fields, nlohmann::json& out);
void               write_kit_handle_fields   (const Kit_handle_fields& fields, nlohmann::json& out);
void               write_kit_supply_fields   (const Kit_supply_fields& fields, nlohmann::json& out);

// Why the lists, sorted by order, are not those of the shape, of which the parameters and slots are there; empty: they are.
[[nodiscard]] auto check_kit_connector_fields(const std::vector<Kit_connector_fields>& connectors) -> std::string;
[[nodiscard]] auto check_kit_handle_fields   (const Kit_shape_definition& shape, const std::vector<Kit_handle_fields>& handles) -> std::string;
[[nodiscard]] auto check_kit_supply_fields   (
    const Kit_shape_definition&              shape,
    const std::vector<Kit_connector_fields>& connectors,
    const std::vector<Kit_supply_fields>&    supplies
) -> std::string;

// The connector at the values: unit axes, up made normal to outward. Returns why they make no frame, else empty.
[[nodiscard]] auto make_kit_connector(
    const char*                name, // static storage (Kit_connector::name)
    const Kit_connector_types& types,
    const glm::vec3&           position,
    const glm::vec3&           outward,
    const glm::vec3&           up,
    Kit_connector&             out_connector
) -> std::string;

// The name with static storage: one copy per distinct text, kept until the process ends. Any thread.
[[nodiscard]] auto get_static_connector_name(std::string_view name) -> const char*;

} // namespace editor
