#pragma once

#include "app_message.hpp"
#include "graph_editor/graph_editor_window_base.hpp"
#include "operations/live_edit.hpp"

#include "erhe_message_bus/message_bus.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace editor {

class App_context;
class App_message_bus;
class Geometry_graph_node;
class Kit_parameter;
class Scene_root;
class Scene_schematic;
class Schematic_connection;
class Schematic_piece_node;

// The canvas of the active scene's schematic (doc/editor/schematic_view.md "The window").
class Schematic_window : public Graph_editor_window_base
{
public:
    Schematic_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        App_context&                 app_context,
        App_message_bus&             app_message_bus
    );

    // Implements Imgui_window
    void imgui() override;

    // Implements Graph_editor_window_base
    auto connect   (erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) -> bool override;
    void disconnect(erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) override;
    void controls_imgui() override;
    [[nodiscard]] auto get_current_graph() -> erhe::graph::Graph* override;
    void collect_selected_nodes(std::vector<std::shared_ptr<Graph_editor_node>>& out) override;
    [[nodiscard]] auto find_graph_editor_node(std::size_t node_id) -> std::shared_ptr<Graph_editor_node> override;

    // Makes the scene the active one, which the window shows, and brings the window to the front.
    void open(const std::shared_ptr<Scene_root>& scene_root);
    // open(), with the node selected and in view; one that does not show gets Schematic.shown, an undo entry.
    void show_node(const std::shared_ptr<erhe::scene::Node>& node);

    // Shows the node whose link drives the piece's parameter: as show_node(), a value node selected and in view alone.
    void show_driver(const std::shared_ptr<erhe::scene::Node>& piece, const Kit_parameter& parameter);

    // For MCP: the canvas selection, taken as a click takes it, and the canvas clipboard.
    void select_nodes           (const std::vector<std::size_t>& node_ids);
    void copy_nodes_to_clipboard(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes);
    auto paste_clipboard_nodes  (const ImVec2& position) -> std::vector<std::size_t>;
    // The schematic of the last drawn canvas; null while there is none.
    [[nodiscard]] auto get_schematic() const -> std::shared_ptr<Scene_schematic>;
    // For MCP: what the tooltip of a connector drag over another pin says; empty without one.
    [[nodiscard]] auto get_connect_tip() const -> const std::string&;

private:
    // Implements Graph_editor_window_base
    void draw_node(App_context& context, Graph_editor_node& node) override;
    void draw_links(erhe::graph::Graph& graph) override; // and the connections, which are no links of the graph
    void apply_canvas_selection() override;
    void extra_context_menus() override;
    [[nodiscard]] auto is_connection_hidden(const Schematic_connection& connection) const -> bool;
    [[nodiscard]] auto takes_node(const erhe::graph::Node& node) const -> bool override;
    [[nodiscard]] auto get_link_color(const erhe::graph::Link& link) const -> ImVec4 override; // red for a refused value
    [[nodiscard]] auto can_copy(const Graph_editor_node& node) const -> bool override;
    [[nodiscard]] auto lays_out_stacked_nodes() const -> bool override;
    [[nodiscard]] auto get_lone_node_columns(std::size_t lone_node_count) const -> std::size_t override;
    [[nodiscard]] auto is_link_allowed(const ax::NodeEditor::PinId& lhs, const ax::NodeEditor::PinId& rhs) -> bool override;
    [[nodiscard]] auto get_referenced_scene_node(const Graph_editor_node& node) const -> std::shared_ptr<erhe::scene::Node> override;
    [[nodiscard]] auto clipboard_kind() const -> const char* override;
    [[nodiscard]] auto get_pin_kind_name (std::size_t key) const -> std::string override;
    [[nodiscard]] auto get_pin_kind_color(std::size_t key) const -> ImU32 override;
    [[nodiscard]] auto can_hide_with_pins(const erhe::graph::Node& node) const -> bool override; // a kit piece is what the canvas is of
    void collect_canvas_pin_kinds(std::vector<Pin_kind>& out) const override;
    auto paste_nodes(const nlohmann::json& clipboard, const ImVec2& position) -> std::vector<std::size_t> override;
    void remove_items(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes, std::span<erhe::graph::Link* const> links) override;
    void build_palette() override;
    void add_node_from_palette(const std::string& type_name, const ImVec2* spawn_position) override;
    [[nodiscard]] auto find_free_place(const Scene_schematic& schematic) -> ImVec2; // canvas, in view, for a node of the palette
    void background_context_menu_extra_items() override;
    [[nodiscard]] auto describe_graph_location() -> std::string override;

    // Turns the canvas to the scene; null for none.
    void show_scene(const std::shared_ptr<Scene_root>& scene_root);
    void toolbar_imgui();
    void show_all_kit_pieces();
    // Piece nodes are selected as their scene nodes are; value nodes keep their selection.
    void select_from_scene();
    // After a user's change of the canvas selection.
    enum class Unshown_items : unsigned int { deselect = 0, keep_selected }; // selected scene items without a piece node
    void select_in_scene      (Unshown_items unshown_items);
    void write_scene_selection(Unshown_items unshown_items);
    void reveal_node();
    void refusal_tooltip(); // of the link or pin under the pointer
    void draw_connection(const Schematic_piece_node& owner, const Schematic_piece_node& target, const Schematic_connection& connection);
    void connector_menu(); // of the connector pin it was opened on
    [[nodiscard]] auto get_new_link_style(New_link new_link) const -> New_link_style override;
    void collect_selected_canvas_links(std::vector<std::uintptr_t>& out) override;
    void remove_from_canvas(
        const std::vector<std::shared_ptr<Graph_editor_node>>& nodes,
        std::span<erhe::graph::Link* const>                    links,
        std::span<const std::uintptr_t>                        canvas_links
    ) override;
    void create_link(const ax::NodeEditor::PinId& lhs, const ax::NodeEditor::PinId& rhs) override;

    // A connector pin of the canvas; no piece when the pin has gone or is of something else.
    class Connector_pin
    {
    public:
        const Schematic_piece_node* piece{nullptr};
        std::string_view            connector; // as get_pin_name()
    };
    [[nodiscard]] auto find_connector_pin(std::uintptr_t pin_id) const -> Connector_pin;
    // What dropping a link from the start on the end does. Scene searched, so made when the pins under the drag change.
    class Connector_join
    {
    public:
        std::uintptr_t                   start_pin_id{0};
        std::uintptr_t                   end_pin_id  {0};
        std::weak_ptr<erhe::scene::Node> moved;
        std::weak_ptr<erhe::scene::Node> target;
        std::string                      connector; // of the moved piece
        std::string                      target_connector;
        std::string                      refusal;   // empty: the join can be made
    };
    void make_connector_join(std::uintptr_t start_pin_id, std::uintptr_t end_pin_id);
    [[nodiscard]] auto refuse_connector_join() -> std::string; // fills the rest of m_connector_join
    void update_connector_drag(); // before the canvas is drawn
    // As one undo entry, in the next frame's prepare phase: what goes may be what this frame draws.
    void queue_removal(
        const std::vector<std::shared_ptr<Graph_editor_node>>& nodes,
        std::span<erhe::graph::Link* const>                    links,
        std::span<const std::uintptr_t>                        connection_link_ids
    );

    class Canvas_view
    {
    public:
        float scroll_x{0.0f};
        float scroll_y{0.0f};
        float zoom    {1.0f};
    };

    App_context&                         m_app_context;
    std::weak_ptr<Scene_root>            m_scene_root;
    std::weak_ptr<Scene_schematic>       m_schematic;
    std::unordered_map<int, Canvas_view> m_views; // of the scenes shown before, by graph id
    std::weak_ptr<erhe::scene::Node>     m_revealed_node;       // to bring into view once it is on the canvas
    std::weak_ptr<Geometry_graph_node>   m_revealed_value_node; // as m_revealed_node
    Play_hold                            m_play_hold{};
    int                                  m_spawn_count{0};
    std::uintptr_t                       m_menu_pin_id{0};
    std::uintptr_t                       m_dragged_pin_id{0}; // a connector's
    Connector_join                       m_connector_join;
    std::string                          m_connect_tip;       // of the pins under the drag at the last draw
    bool                                 m_scene_selection_changed{true};
    bool                                 m_is_empty{false}; // at the last draw
    erhe::message_bus::Subscription<Selection_message>   m_selection_subscription;
    erhe::message_bus::Subscription<Close_scene_message> m_close_scene_subscription;
};

} // namespace editor
