#pragma once

#include "level/kit_connector.hpp"
#include "level/kit_light.hpp"
#include "level/kit_parameter_handle.hpp"
#include "level/kit_shape.hpp"
#include "level/kit_standard_property.hpp"

#include <glm/glm.hpp>
#include <nlohmann/json_fwd.hpp>

#include <array>
#include <cstddef>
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
inline constexpr std::string_view c_check_node_type        {"check"};
inline constexpr std::string_view c_light_frame_node_type  {"light_frame"};
// The nodes a shape_output takes on a pin of their own.
[[nodiscard]] auto is_kit_shape_member_node_type(std::string_view type_name) -> bool;
inline constexpr std::string_view c_agent_node_type {"agent"};
inline constexpr std::string_view c_detail_node_type{"detail"};
// The nodes that give what a run of a shape has beside its inputs.
[[nodiscard]] auto is_kit_shape_run_node_type(std::string_view type_name) -> bool;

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

// When a message of a shape shows.
enum class Kit_check_kind : unsigned int {
    combination = 0, // the values give no shape: Kit_shape_definition::check_combination
    walkability      // an agent cannot walk on it: check_walkability
};
[[nodiscard]] auto c_str(Kit_check_kind kind) -> const char*;

// What of A and B makes a check fail.
enum class Kit_check_failure : unsigned int {
    less = 0, // A is less than B
    greater   // A is greater than B
};
[[nodiscard]] auto c_str(Kit_check_failure failure) -> const char*;

// The checks of a shape have distinct orders; the message of the first that fails shows.
class Kit_check_fields
{
public:
    int                  order  {0};
    Kit_check_kind       kind   {Kit_check_kind::combination};
    Kit_check_failure    failure{Kit_check_failure::less};
    std::array<float, 4> values {}; // of the unlinked inputs a, b, c, d
    std::string          message;   // {a} to {d} stand for the values
};

// Several frames may have one name when no values show two of them.
class Kit_light_frame_fields
{
public:
    int             order{0};
    std::string     name{"light"};
    glm::vec3       position {0.0f}; // of the unlinked inputs, as the direction
    glm::vec3       direction{0.0f, -1.0f, 0.0f};
    Kit_light_start start{};
};

// Change the fields in has. Return the refusal, which leaves out_fields as they were, else empty.
[[nodiscard]] auto read_kit_connector_fields (const nlohmann::json& in, Kit_connector_fields& out_fields) -> std::string;
[[nodiscard]] auto read_kit_handle_fields    (const nlohmann::json& in, Kit_handle_fields& out_fields) -> std::string;
[[nodiscard]] auto read_kit_supply_fields    (const nlohmann::json& in, Kit_supply_fields& out_fields) -> std::string;
[[nodiscard]] auto read_kit_map_property_fields(const nlohmann::json& in, Kit_map_property_fields& out_fields) -> std::string;
[[nodiscard]] auto read_kit_detail_count_fields(const nlohmann::json& in, Kit_detail_count& out_fields) -> std::string; // but the parameter
void               write_kit_map_property_fields(const Kit_map_property_fields& fields, nlohmann::json& out);
void               write_kit_detail_count_fields(const Kit_detail_count& fields, nlohmann::json& out);
[[nodiscard]] auto read_kit_check_fields       (const nlohmann::json& in, Kit_check_fields& out_fields) -> std::string;
[[nodiscard]] auto read_kit_light_frame_fields (const nlohmann::json& in, Kit_light_frame_fields& out_fields) -> std::string;
void               write_kit_check_fields      (const Kit_check_fields& fields, nlohmann::json& out);
void               write_kit_light_frame_fields(const Kit_light_frame_fields& fields, nlohmann::json& out);
void               write_kit_connector_fields(const Kit_connector_fields& fields, nlohmann::json& out);
void               write_kit_handle_fields   (const Kit_handle_fields& fields, nlohmann::json& out);
void               write_kit_supply_fields   (const Kit_supply_fields& fields, nlohmann::json& out);

// Why the lists, sorted by order, are not those of the shape, of which the parameters and slots are there; empty: they are.
[[nodiscard]] auto check_kit_connector_fields(const std::vector<Kit_connector_fields>& connectors) -> std::string;
[[nodiscard]] auto check_kit_handle_fields   (const Kit_shape_definition& shape, const std::vector<Kit_handle_fields>& handles) -> std::string;
[[nodiscard]] auto check_kit_supply_fields   (const Kit_shape_definition& shape, const std::vector<Kit_supply_fields>& supplies) -> std::string;

[[nodiscard]] auto check_kit_check_fields      (const std::vector<Kit_check_fields>& checks) -> std::string;
[[nodiscard]] auto check_kit_light_frame_fields(const std::vector<Kit_light_frame_fields>& frames) -> std::string;

// Whether the message shows the value, 0 to 3 for {a} to {d}.
[[nodiscard]] auto has_kit_check_value(const Kit_check_fields& fields, std::size_t index) -> bool;
// The message with the values; empty when the check holds.
[[nodiscard]] auto get_kit_check_failure(const Kit_check_fields& fields, const std::array<float, 4>& values) -> std::string;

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
[[nodiscard]] auto get_static_kit_name(std::string_view name) -> const char*;

} // namespace editor
