#pragma once

#include "level/kit_connector.hpp"
#include "level/kit_piece.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace erhe { class Item_host; }
namespace erhe::scene { class Xformable; using Node = Xformable; }

namespace editor {

enum class Schematic_connection_kind : unsigned int {
    connector = 0, // a Kit_attachment record
    surface        // a Kit_surface_attachment record: the owner rests on the target
};

enum class Schematic_connection_state : unsigned int {
    active = 0,
    dormant // kept, not followed
};

// One record of a node, resolved.
class Schematic_connection
{
public:
    Schematic_connection_kind        kind {Schematic_connection_kind::connector};
    Schematic_connection_state       state{Schematic_connection_state::active};
    std::string                      connector;        // of the owner; a surface record has none
    std::string                      target_uid;
    std::string                      target_connector;
    std::weak_ptr<erhe::scene::Node> target;
    std::size_t                      target_id{0};     // 0: not in the scene, or its uid names several nodes
    std::string                      reason;           // why it is dormant, or what is wrong with it
    // What the canvas knows them by, made by Schematic_connections; pins by Schematic_side.
    std::uintptr_t                   link_id{0};
    std::array<std::uintptr_t, 2>    owner_pin_ids {};
    std::array<std::uintptr_t, 2>    target_pin_ids{};
};

enum class Schematic_side : unsigned int { left = 0, right };

// A pin of a connector is no pin of the graph: the canvas knows it by the scene node, the connector and the side. The id is
// odd, and that of a graph's pin, its address, is even; so are those of links.
[[nodiscard]] auto make_connector_pin_id (std::size_t scene_node_id, std::string_view connector, Schematic_side side) -> std::uintptr_t;
[[nodiscard]] auto make_connector_link_id(std::size_t owner_id, std::string_view connector) -> std::uintptr_t;
[[nodiscard]] auto is_connector_id       (std::uintptr_t id) -> bool;
[[nodiscard]] auto get_connector_scene_node_id(std::uintptr_t id) -> std::size_t;

enum class Schematic_connection_role : unsigned int {
    owner = 0, // the node has the record
    target
};

// A connection as one of its nodes shows it.
class Schematic_connection_end
{
public:
    Schematic_connection_kind        kind {Schematic_connection_kind::connector};
    Schematic_connection_state       state{Schematic_connection_state::active};
    Schematic_connection_role        role {Schematic_connection_role::owner};
    std::string                      connector;       // of the node
    std::string                      other_connector;
    std::weak_ptr<erhe::scene::Node> other;           // its name is read when it is drawn
    std::size_t                      other_id{0};
    std::string                      reason;
};

// The connector text of the ids for a surface attachment, on the piece and on what it rests on.
[[nodiscard]] auto get_surface_pin_name(Schematic_connection_role role) -> std::string_view;
[[nodiscard]] auto get_pin_name(const Schematic_connection_end& end) -> std::string_view;

[[nodiscard]] auto operator==(const Schematic_connection_end& lhs, const Schematic_connection_end& rhs) -> bool;

// A connector a node offers.
class Schematic_connector
{
public:
    std::string         name;
    Kit_connector_types types{};
    Kit_connector_state state{Kit_connector_state::enabled};
};

// A node that entered or left the scene, or whose record, connectors or place in the hierarchy changed.
class Schematic_connection_change
{
public:
    std::size_t                      node_id{0};
    std::weak_ptr<erhe::scene::Node> node;
};

class ISchematic_piece_services;

// The connection records of a scene by owner and by target uid (doc/editor/schematic_view.md "Connections"). A change costs
// the records of the changed nodes and those that name them.
class Schematic_connections
{
public:
    // out_node_ids: the nodes whose ends or connectors may differ; it is cleared first.
    void apply(
        const ISchematic_piece_services&             services,
        const erhe::Item_host&                       host,
        std::span<const Schematic_connection_change> changes,
        std::vector<std::size_t>&                    out_node_ids
    );
    // Sorted by kind, role and connector; out is cleared first.
    void get_ends(std::size_t node_id, std::vector<Schematic_connection_end>& out) const;

    class Owner
    {
    public:
        std::weak_ptr<erhe::scene::Node>  node;
        std::string                       uid;
        std::vector<Schematic_connection> records;
    };
    [[nodiscard]] auto get_owners() const -> const std::unordered_map<std::size_t, Owner>&; // those with a record
    [[nodiscard]] auto find_owner(std::size_t node_id) const -> const Owner*;

private:
    class Scene_node
    {
    public:
        std::weak_ptr<erhe::scene::Node> node;
        std::string                      uid;
    };
    [[nodiscard]] auto find_uid(std::string_view uid) const -> Kit_uid_lookup;
    void drop_records(std::size_t owner_id, std::vector<std::size_t>& out_node_ids);

    std::unordered_map<std::size_t, Scene_node>       m_nodes; // of the scene, by id
    std::unordered_multimap<std::string, std::size_t> m_ids_by_uid;
    std::unordered_map<std::size_t, Owner>            m_owners;
    std::unordered_multimap<std::string, std::size_t> m_owners_by_target; // one entry per record, by target uid
    std::vector<std::string>                          m_changed_uids;     // scratch of apply()
    std::vector<std::size_t>                          m_read_ids;         // scratch of apply()
};

} // namespace editor
