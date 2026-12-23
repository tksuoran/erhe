#pragma once

#include "editor_log.hpp"
#include "graph_editor/graph_editor_node.hpp"
#include "operations/operation.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/node.hpp"
#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>

namespace editor {

class App_context;

// Payload-agnostic undo / redo operations shared by the graph editors, plus the
// link-endpoint record they capture. Parameterized on a Traits class exposing:
//   using Window; using Asset; using Node;           (the concrete editor types)
//   static constexpr const char* label;              ("Geometry graph" / ...)
// The Window must expose insert_node / erase_node / connect_pins /
// disconnect_pins / get_node_position / set_node_position taking (Asset&, ...)
// (see doc/editor/graph_editor.md C5). An optional
//   static void on_parameters_edited(Node&);
// runs after each parameter execute, undo and redo, and an optional
//   static void sync(Window&);
// before a node or link operation resolves its pins, where the graph follows something else lazily. The per-editor headers instantiate
// these under the original concrete operation names via using-aliases, so
// distinct Traits give distinct instantiations - the templates sidestep the ODR
// clash that would otherwise force the identically-shaped classes apart.

// One end of a recorded link: the pin by its node, slot, key and name, since a node may
// rebuild its pins while the record sits in the undo / redo stacks (a group's asset reload).
class Graph_pin_record
{
public:
    std::size_t slot{0};
    std::size_t key {0};
    std::string name{};
};

[[nodiscard]] inline auto make_graph_pin_record(const erhe::graph::Pin& pin) -> Graph_pin_record
{
    return Graph_pin_record{.slot = pin.get_slot(), .key = pin.get_key(), .name = std::string{pin.get_name()}};
}

// The node's pin the record names, or null when the node no longer has that pin. A pin that moved to
// another slot is found by its name and key when no other pin has both.
[[nodiscard]] inline auto resolve_graph_pin_record(
    etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins,
    const Graph_pin_record&                                     record
) -> erhe::graph::Pin*
{
    const auto is_recorded = [&record](const erhe::graph::Pin& pin) { return (pin.get_key() == record.key) && (pin.get_name() == record.name); };
    if ((record.slot < pins.size()) && is_recorded(pins[record.slot])) {
        return &pins[record.slot];
    }
    erhe::graph::Pin* found = nullptr;
    for (erhe::graph::Pin& pin : pins) {
        if (is_recorded(pin)) {
            if (found != nullptr) {
                return nullptr;
            }
            found = &pin;
        }
    }
    return found;
}

// The shape of a link's wire, saved with the graph.
class Graph_link_routing
{
public:
    std::vector<erhe::graph::Link_mid_point> mid_points;
    erhe::graph::Link_curve_params           curve_params;

    [[nodiscard]] auto operator==(const Graph_link_routing& other) const -> bool
    {
        return (mid_points == other.mid_points) && (curve_params == other.curve_params);
    }
};

[[nodiscard]] inline auto find_graph_link(const erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) -> erhe::graph::Link*
{
    for (erhe::graph::Link* const link : sink_pin->get_links()) {
        if (link->get_source() == source_pin) {
            return link;
        }
    }
    return nullptr;
}

[[nodiscard]] inline auto get_graph_link_routing(const erhe::graph::Link& link) -> Graph_link_routing
{
    return Graph_link_routing{.mid_points = link.get_mid_points(), .curve_params = link.get_curve_params()};
}

// No-op when the pins are not linked.
inline void set_graph_link_routing(const erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin, const Graph_link_routing& routing)
{
    erhe::graph::Link* const link = find_graph_link(source_pin, sink_pin);
    if (link != nullptr) {
        link->set_mid_points  (routing.mid_points);
        link->set_curve_params(routing.curve_params);
    }
}

// A link endpoint pair, with owning-node shared pointers, and the link's routing when the record was made.
template <typename NodeT>
class Graph_link_record
{
public:
    std::shared_ptr<NodeT> source_node;
    std::shared_ptr<NodeT> sink_node;
    Graph_pin_record       source_pin;
    Graph_pin_record       sink_pin;
    Graph_link_routing     routing;
    std::optional<std::size_t> sink_index; // among the links of the sink pin; none: the link was not there
    std::shared_ptr<const Graph_pin_state> source_state; // null: the pins of the node do not depend on its links
    std::shared_ptr<const Graph_pin_state> sink_state;

    // Resolves both pins; false, with the reason logged, when a node no longer has the recorded pin.
    [[nodiscard]] auto resolve(const char* label, erhe::graph::Pin*& out_source, erhe::graph::Pin*& out_sink) const -> bool
    {
        out_source = resolve_graph_pin_record(source_node->get_output_pins(), source_pin);
        out_sink   = resolve_graph_pin_record(sink_node  ->get_input_pins (), sink_pin);
        if constexpr (std::is_base_of_v<Graph_editor_node, NodeT>) {
            if ((out_source == nullptr) && source_state) {
                source_node->restore_pin_state(*source_state); // the pin went when the link did
                out_source = resolve_graph_pin_record(source_node->get_output_pins(), source_pin);
            }
            if ((out_sink == nullptr) && sink_state) {
                sink_node->restore_pin_state(*sink_state);
                out_sink = resolve_graph_pin_record(sink_node->get_input_pins(), sink_pin);
            }
        }
        if ((out_source != nullptr) && (out_sink != nullptr)) {
            return true;
        }
        log_graph_editor->warn(
            "{}: link '{}' {} -> '{}' {} is not restored: the node's pins changed since it was recorded",
            label, source_node->get_name(), source_pin.name, sink_node->get_name(), sink_pin.name
        );
        return false;
    }
};

template <typename NodeT>
[[nodiscard]] auto make_graph_link_record(erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) -> Graph_link_record<NodeT>
{
    Graph_link_record<NodeT> record;
    record.source_pin  = make_graph_pin_record(*source_pin);
    record.sink_pin    = make_graph_pin_record(*sink_pin);
    record.source_node = std::dynamic_pointer_cast<NodeT>(source_pin->get_owner_node()->node_from_this());
    record.sink_node   = std::dynamic_pointer_cast<NodeT>(sink_pin  ->get_owner_node()->node_from_this());
    if constexpr (std::is_base_of_v<Graph_editor_node, NodeT>) {
        record.source_state = record.source_node ? record.source_node->capture_pin_state() : std::shared_ptr<const Graph_pin_state>{};
        record.sink_state   = record.sink_node   ? record.sink_node  ->capture_pin_state() : std::shared_ptr<const Graph_pin_state>{};
    }
    const erhe::graph::Link* const link = find_graph_link(source_pin, sink_pin);
    if (link != nullptr) {
        record.routing = get_graph_link_routing(*link);
        const std::vector<erhe::graph::Link*>& sink_links = sink_pin->get_links();
        record.sink_index = static_cast<std::size_t>(std::find(sink_links.begin(), sink_links.end(), link) - sink_links.begin());
    }
    return record;
}

template <typename Traits>
void sync_graph(typename Traits::Window& window)
{
    if constexpr (requires { Traits::sync(window); }) {
        Traits::sync(window);
    }
}

// Connects the recorded link with its routing, at its place on the sink pin.
template <typename Traits>
void restore_graph_link(typename Traits::Window& window, typename Traits::Asset& asset, const Graph_link_record<typename Traits::Node>& record)
{
    erhe::graph::Pin* source_pin = nullptr;
    erhe::graph::Pin* sink_pin   = nullptr;
    if (!record.resolve(Traits::label, source_pin, sink_pin)) {
        return;
    }
    window.connect_pins(asset, source_pin, sink_pin);
    set_graph_link_routing(source_pin, sink_pin, record.routing);
    erhe::graph::Link* const link = find_graph_link(source_pin, sink_pin);
    if ((link != nullptr) && record.sink_index.has_value()) {
        asset.graph().set_sink_index(link, record.sink_index.value());
    }
}

// Undoable add / delete of one graph node. Removing a node also removes its
// links; they are recorded and restored on undo, together with the node's
// position on the editor canvas.
template <typename Traits>
class Graph_node_insert_remove_operation : public Operation
{
public:
    using Window = typename Traits::Window;
    using Asset  = typename Traits::Asset;
    using Node   = typename Traits::Node;

    enum class Mode : unsigned int {
        insert = 0,
        remove
    };

    Graph_node_insert_remove_operation(
        Window&                            window,
        const std::shared_ptr<Asset>&      asset,
        const std::shared_ptr<Node>&       node,
        const Mode                         mode
    )
        : m_window{window}
        , m_asset {asset}
        , m_node  {node}
        , m_mode  {mode}
    {
        set_description(
            fmt::format(
                "{} {} node '{}'",
                Traits::label,
                (mode == Mode::insert) ? "add" : "remove",
                node->get_name()
            )
        );
    }

    // Implements Operation
    void execute(App_context&) override { sync_graph<Traits>(m_window); if (m_mode == Mode::insert) { insert(); } else { remove(); } }
    void undo   (App_context&) override { sync_graph<Traits>(m_window); if (m_mode == Mode::insert) { remove(); } else { insert(); } }
    [[nodiscard]] auto drop_edits(const Edit_filter& filter) -> Dropped_edits override { return filter(*m_node) ? Dropped_edits::all : Dropped_edits::none; }

private:
    void insert()
    {
        m_window.insert_node(*m_asset, m_node);
        if (m_has_position) {
            m_window.set_node_position(*m_node.get(), m_position);
        }
        for (const Graph_link_record<Node>& record : m_links) {
            restore_graph_link<Traits>(m_window, *m_asset, record);
        }
        m_links.clear();
    }

    void remove()
    {
        // Capture current links and canvas position so a later insert()
        // (undo of remove, or redo of add after undo) restores them.
        m_links.clear();
        for (erhe::graph::Pin& pin : m_node->get_input_pins()) {
            for (erhe::graph::Link* link : pin.get_links()) {
                m_links.push_back(make_graph_link_record<Node>(link->get_source(), link->get_sink()));
            }
        }
        for (erhe::graph::Pin& pin : m_node->get_output_pins()) {
            for (erhe::graph::Link* link : pin.get_links()) {
                m_links.push_back(make_graph_link_record<Node>(link->get_source(), link->get_sink()));
            }
        }
        // A place counts the links before it, so those come back first.
        std::stable_sort(m_links.begin(), m_links.end(), [](const Graph_link_record<Node>& lhs, const Graph_link_record<Node>& rhs) { return lhs.sink_index < rhs.sink_index; });
        m_position     = m_window.get_node_position(*m_node.get());
        m_has_position = true;
        m_window.erase_node(*m_asset, m_node);
    }

    Window&                              m_window;
    std::shared_ptr<Asset>              m_asset;
    std::shared_ptr<Node>              m_node;
    Mode                               m_mode;
    std::vector<Graph_link_record<Node>> m_links;
    ImVec2                             m_position    {0.0f, 0.0f};
    bool                               m_has_position{false};
};

// Undoable change of one node's parameters. Holds before / after parameter
// state as write_parameters() JSON dumps, applied through read_parameters().
// The new values are already live when the operation is pushed (widget edit
// gestures commit on completion, and the window's set_node_parameters() applies
// before pushing), so the first execute() skips the apply; redo applies
// normally.
template <typename Traits>
class Graph_parameter_operation : public Operation
{
public:
    using Node = typename Traits::Node;

    Graph_parameter_operation(
        const std::shared_ptr<Node>&       node,
        std::string&&                      before_parameters,
        std::string&&                      after_parameters
    )
        : m_node             {node}
        , m_before_parameters{std::move(before_parameters)}
        , m_after_parameters {std::move(after_parameters)}
    {
        set_description(fmt::format("{} edit parameters of '{}'", Traits::label, node->get_name()));
    }

    // Implements Operation
    void execute(App_context&) override
    {
        if (m_first_execute) {
            // The new values are already live; just record the committed state.
            m_first_execute = false;
            m_node->set_committed_parameters(m_after_parameters);
            notify_edited();
        } else {
            apply(m_after_parameters);
        }
    }

    void undo(App_context&) override { apply(m_before_parameters); }
    [[nodiscard]] auto drop_edits(const Edit_filter& filter) -> Dropped_edits override { return filter(*m_node) ? Dropped_edits::all : Dropped_edits::none; }

private:
    void apply(const std::string& parameters)
    {
        // The strings are write_parameters() dumps, always valid JSON.
        const nlohmann::json in = nlohmann::json::parse(parameters);
        m_node->read_parameters(in); // marks the node dirty
        m_node->set_committed_parameters(parameters);
        notify_edited();
    }

    void notify_edited()
    {
        if constexpr (requires(Node& node) { Traits::on_parameters_edited(node); }) {
            Traits::on_parameters_edited(*m_node);
        }
    }

    std::shared_ptr<Node> m_node;
    std::string           m_before_parameters;
    std::string           m_after_parameters;
    bool                  m_first_execute{true};
};

// Undoable connect / disconnect of one graph link.
template <typename Traits>
class Graph_link_insert_remove_operation : public Operation
{
public:
    using Window = typename Traits::Window;
    using Asset  = typename Traits::Asset;
    using Node   = typename Traits::Node;

    enum class Mode : unsigned int {
        insert = 0,
        remove
    };

    Graph_link_insert_remove_operation(
        Window&                            window,
        const std::shared_ptr<Asset>&      asset,
        erhe::graph::Pin*                  source_pin,
        erhe::graph::Pin*                  sink_pin,
        const Mode                         mode,
        Graph_link_routing&&               routing = {} // of a link to insert
    )
        : m_window{window}
        , m_asset {asset}
        , m_link  {make_graph_link_record<Node>(source_pin, sink_pin)}
        , m_mode  {mode}
    {
        if (mode == Mode::insert) {
            m_link.routing = std::move(routing);
        }
        set_description(
            fmt::format(
                "{} {} link '{}' -> '{}'",
                Traits::label,
                (mode == Mode::insert) ? "connect" : "disconnect",
                m_link.source_node ? m_link.source_node->get_name() : "?",
                m_link.sink_node   ? m_link.sink_node  ->get_name() : "?"
            )
        );
    }

    // Implements Operation
    void execute(App_context&) override { sync_graph<Traits>(m_window); if (m_mode == Mode::insert) { insert(); } else { remove(); } }
    void undo   (App_context&) override { sync_graph<Traits>(m_window); if (m_mode == Mode::insert) { remove(); } else { insert(); } }
    [[nodiscard]] auto drop_edits(const Edit_filter& filter) -> Dropped_edits override { return filter(*m_link.sink_node) ? Dropped_edits::all : Dropped_edits::none; } // both ends are in one graph

private:
    void insert()
    {
        restore_graph_link<Traits>(m_window, *m_asset, m_link);
    }

    void remove()
    {
        erhe::graph::Pin* source_pin = nullptr;
        erhe::graph::Pin* sink_pin   = nullptr;
        if (m_link.resolve(Traits::label, source_pin, sink_pin)) {
            if (find_graph_link(source_pin, sink_pin) != nullptr) {
                m_link = make_graph_link_record<Node>(source_pin, sink_pin); // its routing and nodes may have changed since
            }
            m_window.disconnect_pins(*m_asset, source_pin, sink_pin);
        }
    }

    Window&                 m_window;
    std::shared_ptr<Asset>  m_asset;
    Graph_link_record<Node> m_link;
    Mode                    m_mode;
};

} // namespace editor
