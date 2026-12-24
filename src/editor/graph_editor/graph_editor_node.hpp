#pragma once

#include "graph_editor/linked_property_value.hpp"
#include "graph_editor/node_edge.hpp"

#include "erhe_graph/node.hpp"
#include "erhe_property/dependency_property.hpp"

#include <imgui/imgui.h>
#include <nlohmann/json_fwd.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ax::NodeEditor { class EditorContext; }

namespace editor {

class App_context;

// Shared, payload-agnostic base for the graph editor node classes
// (Geometry_graph_node, Texture_graph_node). It owns the ax::NodeEditor
// rendering (node_editor / show_pins), the dirty flag, the factory type name,
// and the parameter (de)serialization + undo-commit plumbing - none of which
// touch the node's payload. Payload storage, input pulling, evaluate() and the
// owning-asset back-link stay in the concrete per-editor node.
//
// Three hooks vary per editor:
//   pin_key_color              - the per-editor pin-key -> color table
//   commit_parameter_operation - build + push the concrete parameter undo op
//   after_node_content         - optional extra content after imgui() (the
//                                texture graph draws its preview thumbnail here)
// The node of a foreign graph a node was imported from (doc/editor/texture_graph.md "Parity export").
class Graph_node_source
{
public:
    std::string      node;  // the foreign node's flattened path; empty: not imported
    std::string      type;  // the foreign node's type
    std::vector<int> ports; // the foreign output port of each output slot, -1 for none
};

// Graph_editor_node::capture_pin_state()
class Graph_pin_state
{
public:
    virtual ~Graph_pin_state() noexcept = default;
};

class Graph_pin_filter;

class Graph_editor_node : public erhe::graph::Node
{
public:
    explicit Graph_editor_node(const char* label);

    // The node edges the renderer lays pins out on (the Node_edge values it implements).
    enum class Pin_edge : int {
        left  = Node_edge::left,
        right = Node_edge::right
    };

    // Canvas layout, bridged to the accessors below; the graph JSON is the serializer.
    static const erhe::property::Property<glm::vec2> canvas_position_property;
    static const erhe::property::Property<glm::vec2> node_size_property;
    static const erhe::property::Property<float>     pin_label_width_property;
    static const erhe::property::Property<Pin_edge>  input_pin_edge_property;
    static const erhe::property::Property<Pin_edge>  output_pin_edge_property;

    // ax::NodeEditor rendering of the whole node (header row, pins, content,
    // and the parameter-edit gesture -> undo commit). header_color fills the
    // title row (IM_COL32; 0 = no fill).
    void node_editor(App_context& context, ax::NodeEditor::EditorContext& node_editor, ImU32 header_color = 0);

    // What a node says to be drawn only while it is in view: a version that changes with whatever changes its size or its
    // pins, and about how many lines of content it has, for its size before it is drawn once.
    class Canvas_content
    {
    public:
        std::uint64_t version   {1}; // not 0
        int           line_count{0};
        bool          needs_pins{false}; // the canvas draws links to pins of the node that are no pins of the graph
    };
    [[nodiscard]] virtual auto get_canvas_content() const -> std::optional<Canvas_content> { return {}; } // none: always drawn
    // Stands for node_editor() while the node is out of view; false: draw it.
    [[nodiscard]] auto keep_out_of_view(ax::NodeEditor::EditorContext& node_editor) -> bool;

    // The pins the canvas that draws the node next does not show; null: none. The canvas takes it back after the draw.
    void set_pin_filter(const Graph_pin_filter* pin_filter);

    [[nodiscard]] auto is_dirty() const -> bool;
    // Storage written outside a property write (a canvas widget, read_parameters): also re-evaluates
    // every expression reading this node, as no single property is named.
    void mark_dirty();
    // How often the node was marked dirty: with each change of its parameters.
    [[nodiscard]] auto get_dirty_mark_count() const -> std::uint64_t;
    // Storage written by a property write (a bridge set): the property system notifies that property's readers.
    void mark_dirty_by_property_write();
    void clear_dirty();
    // The flag alone, which an evaluation that did not get to the node had taken: nobody is told, as nothing changed.
    void restore_dirty();

    // The text of the header row.
    [[nodiscard]] virtual auto get_title() const -> const std::string& { return get_name(); }

    // True while this node is the ax::NodeEditor hovered node (updated as
    // the node draws; at most one node per canvas is hovered per frame).
    [[nodiscard]] auto is_hovered_in_editor() const -> bool { return m_is_hovered; }

    // Node content widgets. Concrete nodes override; the base is empty.
    virtual void imgui();
    // The widgets of the "Parameters" row of Node Properties.
    virtual void properties_widgets() { imgui(); }

    // Node Properties window content for the parameters that are NOT
    // registered properties (Asset_reference combos, stats text) on a node
    // whose registered parameters draw as generic rows (property-system
    // D12). Nodes with no registered properties keep drawing everything
    // through imgui(); the base is empty and reports none.
    [[nodiscard]] virtual auto has_unregistered_parameters() const -> bool;
    virtual void unregistered_parameters_imgui(App_context& context);

    // The value links give in place of the property, as the evaluation uses it, for its row in Node Properties; none: no link does.
    [[nodiscard]] virtual auto get_linked_property_value(const erhe::property::Dependency_property&) const -> std::optional<Linked_property_value> { return {}; }

    // Draws the node's parameter widgets (imgui()) outside the canvas - the
    // Node Properties window - with the same edit-gesture -> undoable
    // parameter operation commit node_editor() applies on the canvas.
    // Content-scale-neutral: widgets render at scale 1 regardless of the
    // canvas zoom / node size.
    void properties_imgui(App_context& context);
    // The same for the rows of unregistered_parameters_imgui().
    void extra_properties_imgui(App_context& context);

    // Node size: requested node extent in canvas units; <= 0 = automatic
    // (content-derived). Content is NOT scaled - a wider node stretches the
    // center column, a taller node pads with empty space below the content,
    // and content larger than the request wins. Edited as
    // node_size_property or by a resize on the canvas; persisted in the graph JSON next to the
    // node's parameters.
    [[nodiscard]] auto get_ui_width () const -> float;
    [[nodiscard]] auto get_ui_height() const -> float;
    void set_ui_size(float width, float height);

    // Canvas position in canvas units, stored ON THE NODE so every graph
    // editor window shows the same layout and it persists with the graph
    // (each window's ax::NodeEditor context is synced against this model by
    // Graph_editor_window_base::sync_canvas_positions_with_model()). A node
    // that has never been placed reports has_canvas_position() false and
    // adopts the first window's spawn/default position.
    [[nodiscard]] auto has_canvas_position() const -> bool;
    [[nodiscard]] auto get_canvas_x() const -> float;
    [[nodiscard]] auto get_canvas_y() const -> float;
    void set_canvas_position(float x, float y);

    // The layout above and below or the wire of a link changed (every setter calls it), and: the canvas gave the node
    // a position no user chose. The base ignores both.
    virtual void note_layout_changed();
    virtual void note_layout_built  ();

    // Pin label column width in canvas units: the space reserved on each pin
    // edge for the pin labels (labels wider than this clip). 0 hides the
    // labels and shows those of a whole edge while one of its pins is hovered.
    // Persisted in the graph JSON next to the node size.
    static constexpr float default_pin_label_width = 0.0f;
    static constexpr float min_pin_label_width     = 20.0f;
    static constexpr float max_pin_label_width     = 400.0f;
    [[nodiscard]] auto get_pin_label_width() const -> float;
    void set_pin_label_width(float width);

    // Pin layout: which node edge the input / output pins are laid out on
    // (Node_edge::left / right; the renderer implements only those two, so
    // the setters clamp anything else back to the default edge). Persisted in the graph JSON next to the node's parameters.
    [[nodiscard]] auto get_input_pin_edge () const -> int;
    [[nodiscard]] auto get_output_pin_edge() const -> int;
    void set_input_pin_edge (int edge);
    void set_output_pin_edge(int edge);

    // Graph serialization: the factory type name is set by the node factory and
    // recreates the node on load; parameters are the node's editable values.
    // (Named to avoid clashing with erhe::Item::get_type_name().)
    [[nodiscard]] auto get_factory_type_name() const -> const std::string&;
    void set_factory_type_name(const std::string& type_name);
    virtual void write_parameters(nlohmann::json& out) const;
    [[nodiscard]] auto get_source() const -> const Graph_node_source& { return m_source; }
    void set_source(const Graph_node_source& source) { m_source = source; }
    virtual void read_parameters (const nlohmann::json& in);

    // For the undo of a removed link when a node's pins depend on its links (an outdated group instance); null: they do not.
    [[nodiscard]] virtual auto capture_pin_state() const -> std::shared_ptr<const Graph_pin_state> { return {}; }
    virtual void restore_pin_state(const Graph_pin_state&) {}

    // Parameter undo support. The committed state is the write_parameters() JSON
    // dump the next parameter operation uses as its "before" side; node_editor()
    // captures widget edit gestures against it (one operation per completed
    // gesture, pushed on widget deactivation).
    [[nodiscard]] auto dump_parameters() const -> std::string;
    [[nodiscard]] auto get_committed_parameters() const -> const std::string&;

    // A gesture on the parameters that is no widget of the node (doc/editor/graph_editor.md): begin before the first change,
    // step after each, then one of commit, release (the caller records the change) and cancel.
    void begin_parameter_gesture  ();
    void step_parameter_gesture   (App_context& context);
    void commit_parameter_gesture (App_context& context);
    void release_parameter_gesture(App_context& context);
    void cancel_parameter_gesture (App_context& context);
    [[nodiscard]] auto is_parameter_gesture_live() const -> bool;
    // What a gesture's preview calls when something else ends it: the parameters from before are back and the widget lets go.
    void take_back_parameters();
    // Whether the widget that has the gesture was not drawn since the last call: ImGui reports no end of its edit.
    [[nodiscard]] auto take_lost_widget() -> bool;
    void set_committed_parameters(const std::string& parameters);

    // The view zoom while drawing on the canvas, 1 in the properties panel;
    // canvas-unit pixel constants in node content are multiplied by it.
    [[nodiscard]] auto content_scale() const -> float { return m_content_scale; }

protected:
    // Both mark_dirty variants end here; the texture graph also invalidates its preview cache.
    virtual void on_dirty();
    // The funnel of mark_dirty(): re-evaluates every expression reading any property of this node.
    void invalidate_expression_readers() const;


    enum class Pin_label_display : unsigned int { hidden, column, overlay };

    // Node frame layout in canvas units, relative to the node position.
    class Node_layout
    {
    public:
        [[nodiscard]] auto to_screen(ax::NodeEditor::EditorContext& node_editor, ImVec2 offset) const -> ImVec2;

        ImVec2 position        {0.0f, 0.0f}; // node top-left on the canvas
        float  zoom            {1.0f};
        float  width           {0.0f};
        float  padding_left    {0.0f};
        float  padding_right   {0.0f};
        float  pin_column_width{0.0f};
        float  pin_font_size   {0.0f};
        float  pin_pitch       {0.0f};
        float  body_top        {0.0f}; // top of the content area and of the first pin row
    };

    // Pin center heights in canvas units from the node top, by pin slot.
    using Pin_heights = std::array<float, erhe::graph::max_pin_count>;
    class Pin_layout
    {
    public:
        Pin_heights input {};
        Pin_heights output{};
        float       bottom{0.0f}; // of the pin rows
    };
    [[nodiscard]] auto get_center_width(float fixed_width) const -> float; // of the content column beside what the node needs, canvas units
    // Reads the lines imgui() put pins beside, so it runs before graph_content_end().
    [[nodiscard]] auto layout_pins(const Node_layout& layout) const -> Pin_layout;

    void show_pins(
        ax::NodeEditor::EditorContext&                                  node_editor,
        ImDrawList&                                                     draw_list,
        const Node_layout&                                              layout,
        const etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins,
        const Pin_heights&                                              heights,
        int                                                             edge,
        Pin_label_display                                               label_display
    );

    static void show_canvas_pins(ax::NodeEditor::EditorContext& node_editor, ImDrawList& draw_list, const Node_layout& layout);

    [[nodiscard]] auto get_shown_content_version(const Canvas_content& content) const -> std::uint64_t;
    // Whether the node shows the pin: not one of a kind its canvas hides, nor one that says nothing now.
    [[nodiscard]] auto is_pin_shown(const erhe::graph::Pin& pin) const -> bool;
    // False for a pin without a link that the node's parameters give no meaning; the base has none.
    [[nodiscard]] virtual auto uses_pin(const erhe::graph::Pin& pin) const -> bool;

    // Per-editor hooks.
    [[nodiscard]] virtual auto pin_key_color(std::size_t key) const -> ImU32 = 0;
    [[nodiscard]] virtual auto get_pin_color(const erhe::graph::Pin& pin) const -> ImU32; // pin_key_color() of its key
    virtual void commit_parameter_operation(App_context& context, std::string&& before_parameters, std::string&& after_parameters) = 0;
    virtual void after_node_content(App_context& context);

    // Shared tail of the parameter-edit gesture: once the widget deactivates,
    // dump the parameters and push one undoable operation against the
    // committed baseline. Called by node_editor() and properties_imgui().
    void commit_parameter_edit(App_context& context);
    void note_widget_change();
    void edit_in_properties(App_context& context, const std::function<void()>& widgets); // one gesture on the node
    void release_widget(); // before the widgets are drawn
    virtual void on_parameter_step       (App_context& context); // of a gesture; the node has the new values
    virtual void on_parameter_gesture_end(App_context& context); // without an entry of the node's own

    // A parameter property changed outside a canvas gesture (generic row,
    // MCP set_item_property, Property_set_operation undo / redo, an
    // expression delivery): refresh the committed baseline so the next
    // canvas gesture's "before" side does not silently absorb the change.
    void on_property_changed(const erhe::property::Property_changed_args& args) override;

    // A graph's text, which undo and the files hold, has no number that is not finite.
    [[nodiscard]] auto check_property_value(const erhe::property::Dependency_property& property, const erhe::property::Property_value& value) const -> std::string override;
    [[nodiscard]] auto has_finite_parameters() const -> bool;

    std::string m_type_name;
    std::string m_committed_parameters;
    Graph_node_source m_source;
    float       m_content_scale{1.0f};
    float       m_ui_width {0.0f}; // canvas units; <= 0 = automatic
    float       m_ui_height{0.0f}; // canvas units; <= 0 = automatic
    float       m_canvas_x{0.0f};  // canvas units; valid when m_has_canvas_position
    float       m_canvas_y{0.0f};
    bool        m_has_canvas_position{false};
    float       m_pin_label_width{default_pin_label_width}; // canvas units
    int         m_input_pin_edge {Node_edge::left};
    int         m_output_pin_edge{Node_edge::right};
    bool          m_dirty{true};
    std::uint64_t m_dirty_mark_count{0};
    enum class Gesture_source : unsigned int { widget, caller };
    bool           m_parameter_edit_in_progress{false};
    Gesture_source m_gesture_source   {Gesture_source::widget};
    bool           m_has_widget_step  {false}; // a widget changed a parameter since the last on_parameter_step()
    bool           m_is_gesture_drawn {false};
    bool           m_releases_widget  {false};
    // Whether the pointer hovers this node on the canvas (from the node
    // editor's hover state of the previous frame; set at the top of
    // node_editor()). The geometry graph uses it to spin the hovered
    // node's mesh preview.
    bool        m_is_hovered{false};
    std::uint64_t m_drawn_content_version{0}; // of get_canvas_content()
    const Graph_pin_filter* m_pin_filter{nullptr}; // during a draw
    bool        m_is_drawn{false}; // in the last frame of its canvas, not kept out of view
};

} // namespace editor
