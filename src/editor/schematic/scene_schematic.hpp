#pragma once

#include "app_message.hpp"
#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_owner.hpp"
#include "graph_editor/graph_asset.hpp"
#include "graph_editor/graph_operations.hpp"
#include "level/kit_shape.hpp"
#include "schematic/schematic_connections.hpp"
#include "schematic/schematic_piece_node.hpp"
#include "schematic/schematic_shown_system.hpp"

#include "erhe_message_bus/message_bus.hpp"

#include <nlohmann/json_fwd.hpp>

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace erhe::scene { class Scene; }

namespace editor {

class Kit_rename;

class App_context;
class Geometry_graph_kind;
class Kit_connection_record;
class Schematic_handle_node;

// The node types a schematic offers; the piece node is made by the schematic alone.
[[nodiscard]] auto get_schematic_kind() -> const Geometry_graph_kind&;

// The graph of a scene's shown nodes, value nodes and links (doc/editor/schematic_view.md). Main thread, without the
// scene's item_host_mutex, which update() takes. It is the Window of its own undo operations, so no window is needed.
class Scene_schematic
    : public Graph_asset<Scene_schematic, Geometry_graph, Geometry_graph_node>
    , public IGeometry_graph_owner
{
public:
    Scene_schematic(App_context& context, std::unique_ptr<ISchematic_piece_services> services, Schematic_shown_system& shown_system);
    ~Scene_schematic() noexcept override;

    static constexpr std::string_view static_type_name{"Scene_schematic"};
    [[nodiscard]] static constexpr auto get_static_type() -> uint64_t { return erhe::Typed::get_static_type(); }

    // Implements IGeometry_graph_owner
    [[nodiscard]] auto get_owner_item() const -> const erhe::Item_base& override { return *this; }
    [[nodiscard]] auto make_parameter_operation(
        const std::shared_ptr<Geometry_graph_node>& node,
        std::string&&                               before_parameters,
        std::string&&                               after_parameters
    ) -> std::shared_ptr<Operation> override;
    [[nodiscard]] auto get_parameter_preview() -> IParameter_preview* override { return m_services->get_value_preview(); }

    void note_dirty(Geometry_graph_node& node) override { m_dirty_nodes.push_back(&node); }

    // The scene goes while undo entries may still hold the schematic: it follows nothing any more.
    void detach();

    // Applies what changed in the scene since the last call and evaluates what depends on it; every reader calls it first.
    // True when something had changed.
    auto update() -> bool;

    // The connections of the scene's nodes as the records have them now, for who draws or lists them; after update().
    void update_connections();
    [[nodiscard]] auto get_connections() const -> const Schematic_connections&;
    // The node on the canvas of a scene node: in the graph and not hidden; null for none.
    [[nodiscard]] auto find_canvas_piece(std::size_t scene_node_id) const -> const Schematic_piece_node*;

    // Evaluates the dirty nodes and what depends on them, and visits no other node.
    void evaluate();

    // What Schematic_driver keeps between its calls.
    class Drive_state
    {
    public:
        std::vector       <std::shared_ptr<Schematic_piece_node>> evaluated; // with a link into them, since the driver took them last
        std::unordered_set<std::shared_ptr<Schematic_piece_node>> accepted;  // Schematic_piece_node::accept_linked_values()
    };
    [[nodiscard]] auto get_drive_state() -> Drive_state&;

    class Update_statistics
    {
    public:
        std::size_t change_count{0};   // of the last update() that found changes
        double      apply_ms    {0.0};
        double      evaluate_ms {0.0};
        std::size_t connection_change_count{0};   // of the last update_connections() that found changes
        double      connections_ms         {0.0};
    };
    // False: no value can reach a piece.
    [[nodiscard]] auto has_links() -> bool;
    [[nodiscard]] auto get_handles() const -> const std::vector<std::shared_ptr<Schematic_handle_node>>&; // the handle nodes in the graph
    [[nodiscard]] auto get_update_statistics() const -> const Update_statistics&;

    // The undoable edits, one entry each.
    [[nodiscard]] auto get_nodes() const -> const std::vector<std::shared_ptr<Geometry_graph_node>>&;
    auto add_node_of_type(const std::string& type_name, const ImVec2* position, std::string& out_refusal) -> Geometry_graph_node*;
    void remove_node(const std::shared_ptr<Geometry_graph_node>& node); // no piece node: Schematic.shown hides that
    // One undo entry: the links and value nodes go, and Schematic.shown of the scene nodes of piece nodes becomes false.
    // connections: records of the scene, which go in the same entry.
    void remove_items(
        const std::vector<std::shared_ptr<Graph_editor_node>>& nodes,
        std::span<erhe::graph::Link* const>                    links,
        std::span<const Kit_connection_record>                 connections = {}
    );
    // Value nodes and the links among them, one undo entry; returns the ids of the new nodes.
    auto paste_nodes(const nlohmann::json& clipboard, const ImVec2& position) -> std::vector<std::size_t>;
    // Clears an authored Schematic.shown of false on the scene's kit pieces, one undo entry; returns how many had one.
    auto show_all_kit_pieces() -> std::size_t;
    // The output pin whose link gives the piece's parameter its value; null for none, and while its node is dormant. Right
    // also inside an entry that replaces the piece: a link that waits for the parameter to be back counts.
    [[nodiscard]] auto find_driver(const erhe::scene::Node& node, const Kit_parameter& parameter) const -> const erhe::graph::Pin*;
    // Null for a node that is not in the graph.
    // The shape has another definition: the pieces take its values with the next update().
    void note_shape_changed(std::string_view shape_id);
    // The parameters of a kit shape have other names, before its pieces get their records of them: the links wait under
    // the new names, for update() to make the pins.
    void rename_parameters(std::string_view shape_id, std::span<const Kit_rename> renames);
    [[nodiscard]] auto find_piece_node(const erhe::scene::Node& node) const -> std::shared_ptr<Schematic_piece_node>;
    // find_piece_node(), which also takes in a kit piece that does not show and has no link yet; null for another node.
    auto follow_piece(const std::shared_ptr<erhe::scene::Node>& node) -> std::shared_ptr<Schematic_piece_node>;
    // The links that wait for their parameter to be back, or for another link to go: "<node>.<pin> -> <node>.<pin>".
    [[nodiscard]] auto describe_waiting_links() const -> std::vector<std::string>;
    auto set_node_parameters(const std::shared_ptr<Geometry_graph_node>& node, const nlohmann::json& parameters, std::string& out_refusal) -> Operation_outcome;
    // Why the pins take no link: their types, or the path of the cycle it would close. Empty: they do.
    [[nodiscard]] auto refuse_link(const erhe::graph::Pin& source_pin, const erhe::graph::Pin& sink_pin) const -> std::string;
    auto connect   (erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) -> bool; // notes the refusal of a refused one
    void disconnect(erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin);

    // The Window of Schematic_op_traits: the bare changes of the graph.
    void insert_node(Scene_schematic& schematic, const std::shared_ptr<Geometry_graph_node>& node);
    void erase_node (Scene_schematic& schematic, const std::shared_ptr<Geometry_graph_node>& node);
    auto connect_pins   (Scene_schematic& schematic, erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) -> bool;
    auto disconnect_pins(Scene_schematic& schematic, erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) -> bool;
    [[nodiscard]] auto get_node_position(const Geometry_graph_node& node) const -> ImVec2;
    void set_node_position(Geometry_graph_node& node, const ImVec2& position);

    // Clears out and gives it what a save writes: the value nodes, and the piece nodes with a link or a layout edit that
    // are not dormant. Empty: nothing is written.
    void collect_saved_nodes(std::vector<std::shared_ptr<Geometry_graph_node>>& out);
    [[nodiscard]] auto write_graph() -> nlohmann::json; // null when nothing is written
    // Into a schematic that has not followed its scene yet; its piece nodes find their scene nodes by uid later.
    auto read_graph(const nlohmann::json& graph) -> bool;
    [[nodiscard]] auto make_loaded_node(const std::string& type_name) -> std::shared_ptr<Geometry_graph_node>; // null for an unknown type
    void finish_load(); // after the nodes and links are in the graph

private:
    using Piece      = std::shared_ptr<Schematic_piece_node>;
    using Scene_node = std::shared_ptr<erhe::scene::Node>;

    [[nodiscard]] auto is_in_graph(const Geometry_graph_node& node) const -> bool;
    void apply_change(const Schematic_node_change& change);
    void show_piece  (const Piece& piece, const Scene_node& node);
    void refresh_piece(const Piece& piece, const erhe::scene::Node& node);
    [[nodiscard]] auto make_piece() -> Piece;
    [[nodiscard]] auto take_loaded_piece(const std::string& uid) -> Piece;
    // The uid index holds the pieces that show in the scene; both keep the ambiguous state right.
    void add_to_index     (Schematic_piece_node& piece);
    void remove_from_index(Schematic_piece_node& piece);
    void drop_gone_pieces();
    // Finds the scene nodes of anchors known by uid alone: among the new nodes, or in the whole scene for a new uid, a load, or
    // when a node of a uid that several had is gone.
    void find_anchors();
    // After a load: the hidden scene nodes of the pieces read, which the shown system does not report.
    void find_loaded_pieces(erhe::scene::Scene& scene);
    // False for a node that is neither in the graph nor a hidden piece's, which comes back with its first link.
    auto enter_graph(Geometry_graph_node& node) -> bool;
    // Takes a hidden piece without a link out of the graph.
    void leave_if_unused(erhe::graph::Node& node);
    // A link to a parameter that a Replace removed waits for the pin to be back, and while another link closes a cycle with it.
    void park_links(Geometry_graph_node& node);
    void disconnect_links(Geometry_graph_node& node);
    void restore_parked_links();

    App_context&                                                 m_context;
    std::unique_ptr<ISchematic_piece_services>                   m_services; // outlives the nodes, which m_pieces and undo entries hold
    Schematic_shown_system*                                      m_shown_system;
    std::unordered_map<std::size_t, Piece>                       m_pieces;        // by the id of the scene node
    std::unordered_map<std::string, Piece>                       m_loaded_pieces; // by uid, until the scene node shows
    std::unordered_multimap<std::string, Schematic_piece_node*>  m_index;         // by uid
    std::vector<std::size_t>                                     m_absent;        // the pieces to drop once their scene node is gone
    std::vector<Graph_link_record<Geometry_graph_node>>          m_parked_links;
    std::vector<Geometry_graph_node*>                            m_dirty_nodes;   // in the graph
    std::vector<std::shared_ptr<Schematic_handle_node>>          m_handles;       // in the graph
    std::vector<std::shared_ptr<Schematic_handle_node>>          m_anchorless;    // scratch of find_anchors()
    std::vector<Scene_node>                                      m_new_nodes;     // scratch of find_anchors()
    std::vector<std::string>                                     m_gone_uids;     // scratch of find_anchors()
    Drive_state                                                  m_drive_state;
    std::vector<Geometry_graph_node*>                            m_order;         // scratch of evaluate(), the last to evaluate first
    std::vector<std::pair<Geometry_graph_node*, bool>>           m_visits;        // scratch: the node, whether its sinks are in m_order
    std::unordered_set<const Geometry_graph_node*>               m_visited;       // scratch
    bool                                                         m_has_loaded{false}; // until the first update()
    Update_statistics                                            m_statistics;
    Schematic_connections                                        m_connections;
    bool                                                         m_has_read_connections{false}; // of the whole scene, once
    std::vector<std::size_t>                                     m_new_pieces;       // scene node ids: their ends are not set yet
    std::vector<Schematic_connection_change>                     m_connection_changes; // scratch of update_connections()
    std::vector<std::size_t>                                     m_connection_node_ids; // scratch
    std::vector<Schematic_connection_end>                        m_connection_ends;     // scratch
    std::vector<Schematic_node_change>                           m_changes; // scratch of update()
    Kit_parameter_values                                         m_values;  // scratch of refresh_piece()
    erhe::message_bus::Subscription<Mesh_geometry_changed_message> m_mesh_geometry_changed_subscription;
};

class Schematic_op_traits
{
public:
    using Window = Scene_schematic;
    using Asset  = Scene_schematic;
    using Node   = Geometry_graph_node;
    static constexpr const char* label = "Schematic";
    static void sync(Scene_schematic& schematic) { schematic.update(); } // undos in a row leave no read of the scene between them
};

using Schematic_node_insert_remove_operation = Graph_node_insert_remove_operation<Schematic_op_traits>;
using Schematic_parameter_operation          = Graph_parameter_operation<Schematic_op_traits>;
using Schematic_link_insert_remove_operation = Graph_link_insert_remove_operation<Schematic_op_traits>;

} // namespace editor
