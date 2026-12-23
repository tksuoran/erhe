#pragma once

#include "geometry_graph/geometry_graph_node.hpp"
#include "graph_editor/graph_layout_operation.hpp"
#include "level/kit_shape.hpp"
#include "schematic/schematic_connections.hpp"
#include "schematic/schematic_connector_rows.hpp"

#include <imgui/imgui.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

class Schematic_piece_node;

// The widgets of one piece node, made when it is drawn first.
class ISchematic_piece_rows
{
public:
    virtual ~ISchematic_piece_rows() noexcept = default;

    // The piece's record, or the values a preview shows on it, changed.
    virtual void mark_dirty() = 0;
    virtual void imgui(const Schematic_piece_node& node) = 0;
};

class IParameter_preview;

// What a schematic asks of the level kits.
class ISchematic_piece_services
{
public:
    virtual ~ISchematic_piece_services() noexcept = default;

    [[nodiscard]] virtual auto find_shape(std::string_view shape_id) const -> const Kit_shape_definition* = 0;
    // The values the piece shows: a live preview step's, else its record's. Returns the problem, empty when none.
    [[nodiscard]] virtual auto read_shown_values(const erhe::scene::Node& node, Kit_parameter_values& out_values) const -> std::string = 0;
    // Derives the values that follow the seed; returns why the piece cannot have these values, empty when it can.
    [[nodiscard]] virtual auto settle_values(const erhe::scene::Node& node, Kit_parameter_values& io_values) const -> std::string = 0;
    // The node's connection records, resolved with find, which names the nodes of a uid; out is cleared first.
    virtual void read_connections(const erhe::scene::Node& node, const Kit_uid_finder& find, std::vector<Schematic_connection>& out) const = 0;
    // The connectors of a kit piece at the values it shows, or of a floor layout; none for another node.
    virtual void read_connectors(const erhe::scene::Node& node, std::vector<Schematic_connector>& out) const = 0;
    [[nodiscard]] virtual auto make_rows() -> std::unique_ptr<ISchematic_piece_rows> = 0;
    // Of a drag of a value node; null: the pieces follow the drag's entry alone.
    [[nodiscard]] virtual auto get_value_preview() -> IParameter_preview* = 0;
};

enum class Schematic_piece_state : unsigned int {
    active = 0,
    absent,   // its scene node is not in the scene
    ambiguous // its uid names more than one node
};

// Schematic.shown of the scene node: a hidden piece node is in the graph while it has a link, and is not drawn.
enum class Schematic_visibility : unsigned int {
    shown = 0,
    hidden
};

inline constexpr ImU32 c_refused_color = IM_COL32(235, 60, 50, 255); // a link whose value the piece does not take, and its pin

[[nodiscard]] auto c_str(Schematic_piece_state state) -> const char*;

[[nodiscard]] auto get_schematic_pin_key(const Kit_parameter& parameter) -> std::size_t;

// A link from the pin gives its sink a value: not from a dormant piece, nor from an output that was evaluated to none.
[[nodiscard]] auto is_schematic_source_active(const erhe::graph::Pin& source_pin) -> bool;
// "<node>.<pin>"
void write_schematic_pin_name(const erhe::graph::Pin& pin, std::string& out);

// The graph node of a shown scene node (doc/editor/schematic_view.md "Piece nodes"): for a kit piece an input and an
// output pin per shape parameter. Scene_schematic makes it and gives it its values; no palette offers it.
class Schematic_piece_node : public Geometry_graph_node
{
public:
    explicit Schematic_piece_node(ISchematic_piece_services& services);
    ~Schematic_piece_node() noexcept override;

    // Implements Geometry_graph_node. The outputs hold the piece's values with those of its links; none while it is dormant.
    void evaluate(Geometry_graph& graph) override;
    void imgui() override;
    // {"node": uid of the scene node, "shape": shape id}; read at a load, before there is a scene node.
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    [[nodiscard]] auto get_referenced_scene_node() const -> std::shared_ptr<erhe::scene::Node> override;
    [[nodiscard]] auto get_title() const -> const std::string& override;
    void note_layout_built  () override;
    void note_layout_changed() override;
    [[nodiscard]] auto get_canvas_content() const -> std::optional<Canvas_content> override;
    [[nodiscard]] auto get_pin_color(const erhe::graph::Pin& pin) const -> ImU32 override; // red for a refused value

    void set_scene_node(const std::shared_ptr<erhe::scene::Node>& node);
    [[nodiscard]] auto get_shown_scene_node() const -> std::shared_ptr<erhe::scene::Node>; // in the scene and not hidden; else null
    [[nodiscard]] auto is_scene_node_gone() const -> bool; // destroyed: no undo can bring it back
    [[nodiscard]] auto get_uid           () const -> const std::string&;

    void set_state(Schematic_piece_state state);
    [[nodiscard]] auto get_state() const -> Schematic_piece_state;
    void set_visibility(Schematic_visibility visibility);
    [[nodiscard]] auto is_hidden() const -> bool;
    // Drives nothing and takes nothing, and a save leaves it out.
    [[nodiscard]] auto is_dormant() const -> bool;
    [[nodiscard]] auto has_link() const -> bool;
    [[nodiscard]] auto has_input_link() const -> bool;

    // The pins of the shape's parameters; null for none. make_pins() needs a node without links.
    [[nodiscard]] auto has_pins_of(const Kit_shape_definition* shape) const -> bool;
    void make_pins(const Kit_shape_definition* shape);
    // The scene node's record as it reads: shape text and problem are empty for a node that is no kit piece.
    void set_record(std::string_view shape_id, std::string_view shape_text, std::string_view problem);
    // The values the piece has; the node and what depends on it are evaluated again when one differs.
    void set_values(const Kit_parameter_values& values);
    // set_values() with those of the links, as far as the piece can have them. A linked parameter is no longer derived.
    [[nodiscard]] auto get_linked_values() const -> const Kit_parameter_values&;
    [[nodiscard]] auto is_asked_for_other_values() const -> bool;
    // The piece could not be changed to its linked values: it keeps those it has, until its own values or its links' change.
    void keep_values(std::string_view refusal);
    // Of a live drag, whose every step starts from the values before the drag: a parameter whose link's value is refused
    // keeps the last accepted one. get_linked_values() are accepted until they are forgotten.
    void accept_linked_values();
    void forget_accepted_values();
    // Why the parameter does not have its link's value; empty when it has it or has no link.
    [[nodiscard]] auto get_refusal(std::size_t parameter_index) const -> const std::string&;
    // The source of the link into the parameter's input; null without a link or with one that gives no value.
    [[nodiscard]] auto get_driver(std::size_t parameter_index) const -> const erhe::graph::Pin*;
    [[nodiscard]] auto find_input(const Kit_parameter& parameter) const -> std::optional<std::size_t>; // by name and type
    // The links that find no pin when the piece gets the shape; those not in io_links are added and described.
    void find_links_without_pin(const Kit_shape_definition& shape, std::vector<const erhe::graph::Link*>& io_links, std::vector<std::string>& out_texts) const;
    void mark_rows_dirty();
    [[nodiscard]] auto get_shape_id  () const -> const std::string&;
    [[nodiscard]] auto get_shape_text() const -> const std::string&; // the shape's display name, else the record's id
    [[nodiscard]] auto get_problem   () const -> const std::string&;

    // The ends of the connections of the scene node; the section below the parameters shows them.
    void set_connection_ends(const std::vector<Schematic_connection_end>& ends);
    [[nodiscard]] auto get_connector_rows() const -> const Schematic_connector_rows&;
    void set_connector_drag(const std::optional<Kit_connector_types>& types); // Schematic_connector_rows::set_drag()
    [[nodiscard]] auto get_services() const -> const ISchematic_piece_services&;

    // The layout differs from the one the schematic or the canvas chose.
    [[nodiscard]] auto has_layout_edit() const -> bool;

private:
    void take_linked_values();

    ISchematic_piece_services&             m_services;
    std::weak_ptr<erhe::scene::Node>       m_scene_node;
    std::string                            m_uid;
    std::string                            m_shape_id;
    std::string                            m_shape_text;
    std::string                            m_problem;
    Kit_parameter_values                   m_values;        // of no shape without pins
    Kit_parameter_values                   m_linked_values;
    Kit_parameter_values                   m_accepted_values; // of no shape outside a drag
    std::vector<std::string>               m_refusals;      // per parameter
    Kit_parameter_values                   m_asked_values;  // m_values with all the links' values, valid or not
    Kit_parameter_values                   m_kept_asked;    // m_asked_values when keep_values() was called
    std::string                            m_kept_refusal;  // of keep_values()
    Schematic_piece_state                  m_state{Schematic_piece_state::absent};
    Schematic_visibility                   m_visibility{Schematic_visibility::shown};
    std::uint64_t                          m_canvas_version{1};
    int                                    m_driven_count  {0}; // at the last evaluation: each has a line of its own on the canvas
    Graph_node_layout                      m_built_layout;
    Schematic_connector_rows               m_connector_rows;
    std::unique_ptr<ISchematic_piece_rows> m_rows;
};

} // namespace editor
