#pragma once

#include "geometry_graph/geometry_graph_node.hpp"
#include "graph_editor/graph_layout_operation.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace editor {

class Kit_parameter_values;
class Kit_shape_definition;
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

// What a schematic asks of the level kits.
class ISchematic_piece_services
{
public:
    virtual ~ISchematic_piece_services() noexcept = default;

    [[nodiscard]] virtual auto find_shape(std::string_view shape_id) const -> const Kit_shape_definition* = 0;
    // The values the piece shows: a live preview step's, else its record's. Returns the problem, empty when none.
    [[nodiscard]] virtual auto read_shown_values(const erhe::scene::Node& node, Kit_parameter_values& out_values) const -> std::string = 0;
    [[nodiscard]] virtual auto make_rows() -> std::unique_ptr<ISchematic_piece_rows> = 0;
};

enum class Schematic_piece_state : unsigned int {
    active = 0,
    absent,    // its scene node is not in the scene
    ambiguous, // its uid names more than one shown node
    hidden     // Schematic.shown is false: the node is not in the graph
};

[[nodiscard]] auto c_str(Schematic_piece_state state) -> const char*;

// The graph node of a shown scene node (doc/editor/schematic_view.md "Piece nodes"): for a kit piece an input and an
// output pin per shape parameter. Scene_schematic makes it and gives it its values; no palette offers it.
class Schematic_piece_node : public Geometry_graph_node
{
public:
    explicit Schematic_piece_node(ISchematic_piece_services& services);
    ~Schematic_piece_node() noexcept override;

    // Implements Geometry_graph_node. The outputs hold the piece's values: evaluate() only pulls the linked inputs.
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

    void set_scene_node(const std::shared_ptr<erhe::scene::Node>& node);
    [[nodiscard]] auto get_shown_scene_node() const -> std::shared_ptr<erhe::scene::Node>; // active or ambiguous; else null
    [[nodiscard]] auto is_scene_node_gone() const -> bool; // destroyed: no undo can bring it back
    [[nodiscard]] auto get_uid           () const -> const std::string&;

    void set_state(Schematic_piece_state state);
    [[nodiscard]] auto get_state() const -> Schematic_piece_state;
    // Drives nothing and takes nothing, and a save leaves it out.
    [[nodiscard]] auto is_dormant() const -> bool;
    [[nodiscard]] auto has_input_link() const -> bool;

    // The pins of the shape's parameters; null for none. make_pins() needs a node without links.
    [[nodiscard]] auto has_pins_of(const Kit_shape_definition* shape) const -> bool;
    void make_pins(const Kit_shape_definition* shape);
    // The scene node's record as it reads: shape text and problem are empty for a node that is no kit piece.
    void set_record(std::string_view shape_id, std::string_view shape_text, std::string_view problem);
    // To the output pins; the node and what depends on it are evaluated again when one differs.
    void set_values(const Kit_parameter_values& values);
    void mark_rows_dirty();
    [[nodiscard]] auto get_shape_id  () const -> const std::string&;
    [[nodiscard]] auto get_shape_text() const -> const std::string&; // the shape's display name, else the record's id
    [[nodiscard]] auto get_problem   () const -> const std::string&;

    // The layout differs from the one the schematic or the canvas chose.
    [[nodiscard]] auto has_layout_edit() const -> bool;

private:
    ISchematic_piece_services&             m_services;
    std::weak_ptr<erhe::scene::Node>       m_scene_node;
    std::string                            m_uid;
    std::string                            m_shape_id;
    std::string                            m_shape_text;
    std::string                            m_problem;
    Schematic_piece_state                  m_state{Schematic_piece_state::absent};
    std::uint64_t                          m_canvas_version{1};
    Graph_node_layout                      m_built_layout;
    std::unique_ptr<ISchematic_piece_rows> m_rows;
};

} // namespace editor
