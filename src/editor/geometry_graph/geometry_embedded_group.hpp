#pragma once

#include "geometry_graph/geometry_group_parameter.hpp"
#include "geometry_graph/geometry_payload.hpp"
#include "graph_editor/embedded_group.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

// What the shared group table asks of a geometry graph: it has no descriptors.
class Geometry_group_lookup final : public Embedded_group_lookup
{
public:
    // Implements Embedded_group_lookup
    [[nodiscard]] auto get_graph_kind       () const -> std::string_view override;
    [[nodiscard]] auto get_group_name_prefix() const -> std::string_view override;
    [[nodiscard]] auto refuse_group_name    (std::string_view name) const -> std::string override;
    [[nodiscard]] auto refuse_node_type     (std::string_view type_name) const -> std::string override;
};

[[nodiscard]] auto get_geometry_group_lookup() -> const Geometry_group_lookup&;

// Whether nodes of that type publish to the Graph Mesh that owns their graph; a group holds none.
[[nodiscard]] auto is_publishing_geometry_node_type(std::string_view type_name) -> bool;

enum class Geometry_group_direction : unsigned int
{
    input  = 0,
    output = 1
};

// One pin of a group: what one group_input / group_output node of its asset states, or the mesh of its shape_output.
class Geometry_group_pin
{
public:
    std::string    name;
    std::size_t    key  {Geometry_pin_key::geometry};
    int            order{0};
    nlohmann::json default_value; // null: not a value-typed input, or read from a saved interface
    Geometry_group_parameter parameter; // of an input
};

// The output a shape_output gives its group (doc/editor/level_kit_graph_shapes.md "The mesh of a shape in other graphs").
inline constexpr std::string_view c_shape_mesh_output{"mesh"};

// The pins of a group, sorted by order (doc/editor/geometry_nodes.md "Groups").
class Geometry_group_interface
{
public:
    std::vector<Geometry_group_pin> inputs;
    std::vector<Geometry_group_pin> outputs;
};

using Geometry_group_materials = std::map<std::string, std::shared_ptr<erhe::primitive::Material>, std::less<>>;

// The type names of Geometry_pin_key values in graph JSON, in key order.
[[nodiscard]] auto get_geometry_pin_type_names() -> const std::vector<std::string>&;
[[nodiscard]] auto geometry_pin_type_name(std::size_t key) -> const std::string&;
// Those that a pin of a group can have, the first of the names above: a member of a kit shape and a seed go through no group.
[[nodiscard]] auto get_geometry_group_pin_type_names() -> const std::vector<std::string>&;
[[nodiscard]] auto is_geometry_group_pin_type(std::size_t key) -> bool;
[[nodiscard]] auto geometry_group_pin_key_from_type_name(std::string_view name) -> std::optional<std::size_t>;

// Whether an unlinked group input of that type holds a value.
[[nodiscard]] auto is_geometry_group_value_type(std::size_t key) -> bool;
[[nodiscard]] auto is_geometry_group_value     (std::size_t key, const nlohmann::json& value) -> bool;
// Pre: is_geometry_group_value(). A material name that materials does not hold gives an empty payload.
[[nodiscard]] auto make_geometry_group_payload (std::size_t key, const nlohmann::json& value, const Geometry_group_materials& materials) -> Geometry_payload;

// The parameters of an interface node; returns the refusal, else empty.
[[nodiscard]] auto read_geometry_group_pin (const nlohmann::json& parameters, Geometry_group_direction direction, Geometry_group_pin& out_pin) -> std::string;
void               write_geometry_group_pin(const Geometry_group_pin& pin, nlohmann::json& out_parameters);

// Stable by order, which is how a group's pins relate to its interface nodes.
void sort_geometry_group_pins(std::vector<Geometry_group_pin>& pins);

// The interface a group asset states, read from its JSON without building its nodes; returns the refusal, else empty.
[[nodiscard]] auto read_geometry_group_interface(const nlohmann::json& asset, Geometry_group_interface& out_interface) -> std::string;

// The "interface" a group node saves: the names and types of its pins.
[[nodiscard]] auto geometry_group_interface_json      (const Geometry_group_interface& group_pins) -> nlohmann::json;
[[nodiscard]] auto read_saved_geometry_group_interface(const nlohmann::json& saved, Geometry_group_interface& out_interface) -> bool;
[[nodiscard]] auto has_same_pins                      (const Geometry_group_interface& lhs, const Geometry_group_interface& rhs) -> bool;

// Whether saved node parameters are those of an instance of a table entry.
[[nodiscard]] auto is_saved_geometry_group_entry(const nlohmann::json& parameters) -> bool;

// Adds the names of the materials the graph's nodes, group instances and material inputs hold, its "groups" included.
void collect_geometry_group_material_names(const nlohmann::json& graph, std::set<std::string>& out_names);

} // namespace editor
