#include "geometry_graph/nodes/group_nodes.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include "app_context.hpp"
#include "content_library/content_library.hpp"
#include "editor_log.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/geometry_graph_snapshot.hpp"
#include "geometry_graph/geometry_graph_window.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/graph_mesh_serialization.hpp"
#include "scene/scene_root.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_verify/verify.hpp"

#include <geogram/mesh/mesh.h>

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cfloat>
#include <set>
#include <span>

namespace editor {

namespace {

// The definitions being built on this thread, outermost first, as texture_group_node.cpp guards its assets.
class Loading_group
{
public:
    std::string name;
    std::string file_key; // empty for an entry of a table, which refuses its own cycles
};

class Loading_state
{
public:
    std::vector<Loading_group> chain;
    std::size_t                node_count{0}; // of every definition built since the outermost began
    std::string                refusal;       // of a nested definition; it refuses the outermost
};

thread_local Loading_state t_loading;

class Loading_scope
{
public:
    explicit Loading_scope(Loading_group&& group)
        : m_count{1}
    {
        t_loading.chain.push_back(std::move(group));
    }

    // A reload inside a live group: the enclosing groups, outermost first, and the nodes they hold besides it.
    Loading_scope(std::vector<Loading_group>&& enclosing, const std::size_t node_count)
        : m_count{enclosing.size()}
    {
        ERHE_VERIFY(t_loading.chain.empty());
        t_loading.chain      = std::move(enclosing);
        t_loading.node_count = node_count;
    }

    ~Loading_scope() noexcept
    {
        t_loading.chain.resize(t_loading.chain.size() - m_count);
        if (t_loading.chain.empty()) {
            t_loading.node_count = 0;
            t_loading.refusal.clear();
        }
    }
    Loading_scope(const Loading_scope&) = delete;
    void operator=(const Loading_scope&) = delete;

private:
    std::size_t m_count;
};

[[nodiscard]] auto refuse_loading(std::string&& refusal) -> std::string
{
    t_loading.refusal = refusal;
    return std::move(refusal);
}

[[nodiscard]] auto loading_chain(const std::string& last) -> std::string
{
    std::string chain;
    for (const Loading_group& group : t_loading.chain) {
        chain += group.name;
        chain += " -> ";
    }
    return chain + last;
}

// Main thread: the materials of those names in the content library of the node's scene.
void resolve_group_materials(const Geometry_graph_node& node, const std::set<std::string>& names, Geometry_group_materials& out_materials)
{
    out_materials.clear();
    if (names.empty()) {
        return;
    }
    const std::shared_ptr<Scene_root> scene_root = node.get_owning_scene_root();
    const std::shared_ptr<Content_library> library = scene_root ? scene_root->get_content_library() : std::shared_ptr<Content_library>{};
    if (!library) {
        return;
    }
    for (const std::shared_ptr<erhe::primitive::Material>& material : library->get_all<erhe::primitive::Material>()) {
        if (material && names.contains(material->get_name())) {
            out_materials.emplace(material->get_name(), material); // the first of that name, as Asset_reference resolves
        }
    }
}

[[nodiscard]] auto describe_pins(const Geometry_group_interface& group_pins) -> std::string
{
    std::string text;
    for (const Geometry_group_pin& pin : group_pins.inputs) {
        text += fmt::format("{}in {} {}", text.empty() ? "" : ", ", geometry_pin_type_name(pin.key), pin.name);
    }
    for (const Geometry_group_pin& pin : group_pins.outputs) {
        text += fmt::format("{}out {} {}", text.empty() ? "" : ", ", geometry_pin_type_name(pin.key), pin.name);
    }
    return text.empty() ? "no pins" : text;
}

[[nodiscard]] auto find_group_pin(const std::vector<Geometry_group_pin>& pins, const std::string_view name, const std::size_t key) -> std::optional<std::size_t>
{
    const std::vector<Geometry_group_pin>::const_iterator i = std::find_if(
        pins.begin(), pins.end(), [name, key](const Geometry_group_pin& pin) { return (pin.name == name) && (pin.key == key); }
    );
    return (i != pins.end()) ? std::optional<std::size_t>{static_cast<std::size_t>(i - pins.begin())} : std::nullopt;
}

[[nodiscard]] auto count_nodes(const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes) -> std::size_t
{
    std::size_t count = 0;
    visit_geometry_graph_nodes(nodes, [&count](const Geometry_graph_node&) { ++count; });
    return count;
}

[[nodiscard]] auto as_group(Geometry_graph_node* const node) -> Group_node*
{
    return dynamic_cast<Group_node*>(node);
}

}

// Group_interface_node

Group_interface_node::Group_interface_node(const Geometry_group_direction direction)
    : Geometry_graph_node{(direction == Geometry_group_direction::input) ? "Group Input" : "Group Output"}
    , m_direction        {direction}
{
    static_cast<void>(read_geometry_group_pin(nlohmann::json::object(), direction, m_pin)); // the defaults
    m_name_edit = m_pin.name;
    rebuild_pin();
}

void Group_interface_node::rebuild_pin()
{
    clear_pins();
    if (m_direction == Geometry_group_direction::input) {
        make_output_pin(m_pin.key, geometry_pin_type_name(m_pin.key));
    } else {
        make_input_pin(m_pin.key, geometry_pin_type_name(m_pin.key));
    }
}

auto Group_interface_node::get_group_pin() const -> const Geometry_group_pin&
{
    return m_pin;
}

void Group_interface_node::imgui()
{
    graph_parameter_row("Name");
    ImGui::InputText("##name", &m_name_edit);
    if (ImGui::IsItemDeactivatedAfterEdit() && (m_name_edit != m_pin.name)) {
        if (m_name_edit.empty()) {
            m_name_edit = m_pin.name;
        } else {
            m_pin.name = m_name_edit;
            mark_dirty();
        }
    }
    if (has_links()) {
        graph_text_line();
        ImGui::Text("Type: %s", geometry_pin_type_name(m_pin.key).c_str());
    } else {
        int type_index = static_cast<int>(m_pin.key) - 1;
        graph_parameter_row("Type");
        if (imgui_enum_combo("type", type_index, get_geometry_pin_type_names(), content_scale())) {
            read_parameters(nlohmann::json{{"type", get_geometry_pin_type_names().at(static_cast<std::size_t>(type_index))}});
        }
    }
    graph_parameter_row("Order");
    if (ImGui::DragInt("##order", &m_pin.order, 0.1f)) {
        mark_dirty();
    }
}

void Group_interface_node::write_parameters(nlohmann::json& out) const
{
    write_geometry_group_pin(m_pin, out);
}

auto Group_interface_node::apply_parameters(const nlohmann::json& in, Geometry_group_pin& out_pin) const -> std::string
{
    nlohmann::json merged = nlohmann::json::object();
    write_parameters(merged);
    if (in.contains("type") && (in["type"] != merged["type"])) {
        merged.erase("default"); // a default of the old type
    }
    merged.update(in);
    if (std::string refusal = read_geometry_group_pin(merged, m_direction, out_pin); !refusal.empty()) {
        return refusal;
    }
    if ((out_pin.key != m_pin.key) && has_links()) {
        return "the type of a linked interface node cannot change; disconnect it first";
    }
    return {};
}

auto Group_interface_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Geometry_group_pin pin;
    return apply_parameters(in, pin);
}

void Group_interface_node::read_parameters(const nlohmann::json& in)
{
    Geometry_group_pin pin;
    if (const std::string refusal = apply_parameters(in, pin); !refusal.empty()) {
        log_graph_editor->warn("{} node: {}; its parameters stay as they were", get_name(), refusal);
        return;
    }
    const bool is_retyped = (pin.key != m_pin.key);
    m_pin       = std::move(pin);
    m_name_edit = m_pin.name;
    if (is_retyped) {
        rebuild_pin();
    }
    mark_dirty();
}

auto Group_interface_node::append_external_bake_inputs(Graph_mesh_bake_inputs&) const -> bool
{
    return get_enclosing_group() != nullptr; // the group's own bake inputs hold the definition
}

// Group_input_node

Group_input_node::Group_input_node(App_context& context)
    : Group_interface_node{Geometry_group_direction::input}
    , m_context           {context}
{
}

void Group_input_node::set_group_value(const Geometry_payload& value)
{
    m_group_value = value;
}

void Group_input_node::prepare_for_evaluation()
{
    const Geometry_group_pin& pin = get_group_pin();
    std::set<std::string> names;
    if (pin.key == Geometry_pin_key::material) {
        names.insert(pin.default_value.get<std::string>());
    }
    resolve_group_materials(*this, names, m_materials);
}

void Group_input_node::capture_evaluation_state(const Geometry_graph_node& live_node)
{
    m_materials = static_cast<const Group_input_node&>(live_node).m_materials;
}

void Group_input_node::on_removed_from_graph()
{
    // The undo stack may keep the node; prepare_for_evaluation() resolves the material again.
    Group_interface_node::on_removed_from_graph();
    m_materials.clear();
    set_output(0, Geometry_payload{});
}

void Group_input_node::evaluate(Geometry_graph&)
{
    if (m_group_value.has_value()) {
        set_output(0, m_group_value.value());
        return;
    }
    const Geometry_group_pin& pin = get_group_pin();
    set_output(0, pin.default_value.is_null() ? Geometry_payload{} : make_geometry_group_payload(pin.key, pin.default_value, m_materials));
}

// Group_output_node

Group_output_node::Group_output_node()
    : Group_interface_node{Geometry_group_direction::output}
{
}

void Group_output_node::evaluate(Geometry_graph&)
{
    pull_inputs();
}

// Geometry_group_subgraph

Geometry_group_subgraph::~Geometry_group_subgraph() noexcept
{
    for (const std::shared_ptr<Geometry_graph_node>& node : nodes) {
        if (node) { // null in a shadow, for a type no factory makes
            node->set_enclosing_group(nullptr);
            graph.unregister_node(node.get());
        }
    }
}

auto Geometry_group_subgraph::is_evaluation_needed() const -> bool
{
    return graph.is_evaluation_needed() || std::any_of(nodes.begin(), nodes.end(), [](const std::shared_ptr<Geometry_graph_node>& node) {
        const Group_node* const group = as_group(node.get());
        return (group != nullptr) && group->is_subgraph_evaluation_needed();
    });
}

void Geometry_group_subgraph::update_derived_state()
{
    updated_nodes.clear();
    nested_error.clear();
    for (const std::shared_ptr<Geometry_graph_node>& node : nodes) {
        if (node->is_updated_live()) {
            updated_nodes.push_back(node.get());
        }
        const Group_node* const group = as_group(node.get());
        if ((group == nullptr) || !nested_error.empty()) {
            continue;
        }
        for (const std::string* const error : {&group->get_definition_error(), &group->get_outdated_reason(), &group->get_nested_error()}) {
            if (!error->empty()) {
                nested_error = *error;
                break;
            }
        }
    }
}

// Group_node

Group_node::Group_node(App_context& context)
    : Geometry_graph_node{"Group"}
    , m_context          {context}
    , m_save_serial      {get_geometry_group_save_serial()}
    , m_subgraph         {std::make_unique<Geometry_group_subgraph>()}
{
    // Until a definition is set: one geometry in, one geometry out.
    m_group_pins.inputs .push_back(Geometry_group_pin{.name = "in"});
    m_group_pins.outputs.push_back(Geometry_group_pin{.name = "out"});
    rebuild_pins();
}

Group_node::~Group_node() noexcept = default;

void Group_node::rebuild_pins()
{
    clear_pins();
    for (const Geometry_group_pin& pin : m_group_pins.inputs) {
        make_input_pin(pin.key, pin.name);
    }
    for (const Geometry_group_pin& pin : m_group_pins.outputs) {
        make_output_pin(pin.key, pin.name);
    }
}

void Group_node::set_embedded_group(const std::shared_ptr<const Embedded_group>& entry)
{
    set_definition(Geometry_group_definition{.path = {}, .entry = entry, .file = {}});
}

auto Group_node::get_definition() const -> Geometry_group_definition
{
    return Geometry_group_definition{.path = m_path, .entry = m_entry, .file = m_file};
}

auto Group_node::is_loaded() const -> bool
{
    return m_subgraph->definition_hash.has_value();
}

void Group_node::set_definition(const Geometry_group_definition& definition)
{
    m_path          = definition.path;
    m_path_edit     = m_path;
    m_entry         = definition.entry;
    m_entry_missing = false;
    set_factory_type_name(m_entry ? m_entry->name : std::string{"group"});
    load_definition(nullptr, Pin_fit::rebind, definition.file);
    if (m_entry && !m_label.empty() && (get_name() == "Group")) {
        set_name(m_label); // unless it was named by hand
    }
    update_committed_parameters();
    if (definition.file && is_geometry_group_file_saved_since(m_path, definition.file->save_serial)) {
        m_reload_pending = true;
    }
}

void Group_node::set_missing_entry(std::string&& error)
{
    m_entry.reset();
    m_entry_missing    = true;
    m_definition_error = std::move(error);
    log_graph_editor->warn("Group node: {}", m_definition_error);
}

void Group_node::set_path(const std::string& path)
{
    if ((path == m_path) && !m_outdated_reason.empty()) {
        static_cast<void>(reload_definition(Lost_link_policy::keep_definition)); // a retry does not lose what works
        return;
    }
    m_path = path;
    load_definition(nullptr, Pin_fit::same); // reads the file also when the path is unchanged
}

void Group_node::load_definition(const nlohmann::json* const saved, const Pin_fit fit, const std::shared_ptr<const Geometry_group_file>& file)
{
    m_subgraph = std::make_unique<Geometry_group_subgraph>();
    m_file.reset();
    m_outdated_reason.clear();
    m_reload_pending = false;
    m_save_serial    = get_geometry_group_save_serial();
    ++m_definition_serial;
    mark_dirty();
    if (m_entry_missing) {
        take_saved_pins(saved);
        return;
    }
    m_definition_error.clear();
    if (!m_entry && m_path.empty()) {
        m_label.clear();
        take_saved_pins(saved);
        return;
    }
    Geometry_group_definition                definition{.path = m_path, .entry = m_entry, .file = file};
    std::unique_ptr<Geometry_group_subgraph> subgraph = std::make_unique<Geometry_group_subgraph>();
    Geometry_group_interface                 pins;
    const std::size_t                        node_count = t_loading.node_count;
    m_definition_error = build_checked_subgraph(definition, *subgraph, pins, m_label);
    const bool is_built = m_definition_error.empty();
    if (is_built) {
        m_definition_error = (fit == Pin_fit::rebind) ? refuse_lost_links(pins) : fit_pins(pins, saved);
    }
    if (m_definition_error.empty()) {
        adopt_definition(std::move(definition), std::move(subgraph), std::move(pins), std::string{m_label});
        return;
    }
    t_loading.node_count = node_count; // of the discarded subgraph
    take_saved_pins(saved);
    // The links of the saved pins come after the parameters; they decide whether the pins can follow the definition.
    Geometry_group_interface saved_pins;
    m_reload_pending =
        is_built && (fit == Pin_fit::same) && (saved != nullptr) &&
        read_saved_geometry_group_interface(*saved, saved_pins) && has_same_pins(saved_pins, m_group_pins);
    if (!m_reload_pending) {
        log_graph_editor->warn("Group node: {}", m_definition_error);
    }
}

void Group_node::adopt_definition(
    Geometry_group_definition&&                definition,
    std::unique_ptr<Geometry_group_subgraph>&& subgraph,
    Geometry_group_interface&&                 pins,
    std::string&&                              label
)
{
    m_path     = std::move(definition.path);
    m_entry    = std::move(definition.entry);
    m_file     = std::move(definition.file);
    m_label    = std::move(label);
    m_subgraph = std::move(subgraph);
    m_definition_error.clear();
    m_outdated_reason.clear();
    replace_pins(std::move(pins));
    prune_values();
}

auto Group_node::reload_definition(const Lost_link_policy policy, const std::shared_ptr<const Geometry_group_file>& file) -> std::string
{
    return replace_definition(Geometry_group_definition{.path = m_path, .entry = m_entry, .file = file}, policy);
}

auto Group_node::replace_definition(Geometry_group_definition&& definition, const Lost_link_policy policy) -> std::string
{
    m_reload_pending = false;
    if (!definition.entry && definition.path.empty()) {
        return "the group has no definition to load";
    }
    std::unique_ptr<Geometry_group_subgraph> subgraph = std::make_unique<Geometry_group_subgraph>();
    Geometry_group_interface                 pins;
    std::string                              label;
    std::string                              refusal;
    const std::uint64_t                      save_serial = get_geometry_group_save_serial();
    const std::size_t                        node_count  = t_loading.node_count;
    {
        // A load in progress on this thread has the enclosing groups in its chain.
        std::optional<Loading_scope> enclosing_scope;
        if (t_loading.chain.empty()) {
            std::vector<Loading_group> enclosing;
            const Group_node*          outermost = this;
            for (const Group_node* group = as_group(get_enclosing_group()); group != nullptr; group = as_group(group->get_enclosing_group())) {
                enclosing.push_back(Loading_group{
                    .name     = group->m_entry ? group->m_entry->name : group->m_path,
                    .file_key = group->m_entry ? std::string{} : make_geometry_group_file_key(group->m_path)
                });
                outermost = group;
            }
            if (!enclosing.empty()) {
                std::reverse(enclosing.begin(), enclosing.end());
                enclosing_scope.emplace(std::move(enclosing), count_nodes(outermost->m_subgraph->nodes) - count_nodes(m_subgraph->nodes));
            }
        }
        refusal = build_checked_subgraph(definition, *subgraph, pins, label);
    }
    if (refusal.empty() && (policy == Lost_link_policy::keep_definition)) {
        refusal = refuse_lost_links(pins);
    }
    if (!refusal.empty()) {
        t_loading.node_count = node_count; // of the discarded subgraph
        if (is_loaded()) {
            m_outdated_reason = refusal + "; the node keeps its previous definition";
        } else {
            m_definition_error = refusal;
        }
        log_graph_editor->warn("Group node '{}': {}", get_name(), is_loaded() ? m_outdated_reason : m_definition_error);
        update_enclosing_groups();
        return refusal;
    }
    m_save_serial   = save_serial;
    m_entry_missing = false;
    ++m_definition_serial;
    adopt_definition(std::move(definition), std::move(subgraph), std::move(pins), std::move(label));
    if (m_entry) {
        set_factory_type_name(m_entry->name);
    }
    mark_dirty(); // and the enclosing groups
    update_committed_parameters();
    update_enclosing_groups();
    return {};
}

void Group_node::update_committed_parameters()
{
    // The baseline of the next parameter undo; a node that was never drawn takes its own when it is.
    if (!get_committed_parameters().empty()) {
        set_committed_parameters(dump_parameters());
    }
}

void Group_node::update_enclosing_groups()
{
    for (Group_node* group = as_group(get_enclosing_group()); group != nullptr; group = as_group(group->get_enclosing_group())) {
        group->m_subgraph->update_derived_state();
    }
}

auto Group_node::fit_pins(const Geometry_group_interface& pins, const nlohmann::json* const saved) const -> std::string
{
    const std::string& source = m_entry ? m_entry->name : m_path;
    if (saved != nullptr) {
        Geometry_group_interface saved_pins;
        if (!read_saved_geometry_group_interface(*saved, saved_pins)) {
            return fmt::format("group '{}': the saved interface is malformed", source);
        }
        if (!has_same_pins(saved_pins, pins)) {
            return fmt::format("group '{}' has {}, the node was saved with {}", source, describe_pins(pins), describe_pins(saved_pins));
        }
    }
    if (has_links() && !has_same_pins(m_group_pins, pins)) {
        return fmt::format("group '{}' has {}, the linked node has {}", source, describe_pins(pins), describe_pins(m_group_pins));
    }
    return {};
}

auto Group_node::refuse_lost_links(const Geometry_group_interface& pins) const -> std::string
{
    std::string lost;
    for (const erhe::graph::Pin& pin : get_input_pins()) {
        if (!pin.get_links().empty() && !find_group_pin(pins.inputs, pin.get_name(), pin.get_key()).has_value()) {
            lost += fmt::format("{}input '{}' ({})", lost.empty() ? "" : ", ", pin.get_name(), geometry_pin_type_name(pin.get_key()));
        }
    }
    for (const erhe::graph::Pin& pin : get_output_pins()) {
        if (!pin.get_links().empty() && !find_group_pin(pins.outputs, pin.get_name(), pin.get_key()).has_value()) {
            lost += fmt::format("{}output '{}' ({})", lost.empty() ? "" : ", ", pin.get_name(), geometry_pin_type_name(pin.get_key()));
        }
    }
    return lost.empty() ? std::string{} : fmt::format("group '{}' no longer has {}, which is linked", m_entry ? m_entry->name : m_path, lost);
}

void Group_node::replace_pins(Geometry_group_interface&& pins)
{
    if (has_same_pins(m_group_pins, pins)) {
        m_group_pins = std::move(pins); // the defaults too
        return;
    }
    class Held_link
    {
    public:
        erhe::graph::Link* link;
        std::size_t        slot; // of the new pin
    };
    std::vector<Held_link>          held_inputs;
    std::vector<Held_link>          held_outputs;
    std::vector<erhe::graph::Link*> lost;
    const auto hold = [&lost](erhe::graph::Pin& pin, const std::vector<Geometry_group_pin>& new_pins, std::vector<Held_link>& held) {
        const std::optional<std::size_t> slot = find_group_pin(new_pins, pin.get_name(), pin.get_key());
        for (erhe::graph::Link* const link : pin.get_links()) {
            if (slot.has_value()) {
                held.push_back(Held_link{.link = link, .slot = slot.value()});
            } else {
                lost.push_back(link);
            }
        }
    };
    for (erhe::graph::Pin& pin : get_input_pins()) {
        hold(pin, pins.inputs, held_inputs);
    }
    for (erhe::graph::Pin& pin : get_output_pins()) {
        hold(pin, pins.outputs, held_outputs);
    }
    if (!lost.empty()) {
        const std::shared_ptr<Graph_mesh> graph_mesh = get_owning_graph_mesh();
        const Group_node* const           enclosing  = as_group(get_enclosing_group());
        ERHE_VERIFY((enclosing != nullptr) || graph_mesh);
        Geometry_graph& graph = (enclosing != nullptr) ? enclosing->m_subgraph->graph : graph_mesh->graph();
        for (erhe::graph::Link* const link : lost) {
            static_cast<Geometry_graph_node&>(*link->get_sink()->get_owner_node()).mark_dirty();
            graph.disconnect(link);
        }
    }
    for (const Held_link& held : held_inputs) {
        held.link->get_sink()->remove_link(held.link);
    }
    for (const Held_link& held : held_outputs) {
        held.link->get_source()->remove_link(held.link);
    }
    m_group_pins = std::move(pins);
    rebuild_pins();
    for (const Held_link& held : held_inputs) {
        erhe::graph::Pin& pin = get_input_pins()[held.slot];
        pin.add_link(held.link);
        held.link->set_sink(&pin);
    }
    for (const Held_link& held : held_outputs) {
        erhe::graph::Pin& pin = get_output_pins()[held.slot];
        pin.add_link(held.link);
        held.link->set_source(&pin);
    }
}

void Group_node::take_saved_pins(const nlohmann::json* const saved)
{
    Geometry_group_interface saved_pins;
    if ((saved == nullptr) || !read_saved_geometry_group_interface(*saved, saved_pins) || has_same_pins(saved_pins, m_group_pins)) {
        return;
    }
    if (has_links()) {
        log_graph_editor->warn("Group node '{}': the linked node keeps its pins ({}), not {}", get_name(), describe_pins(m_group_pins), describe_pins(saved_pins));
        return;
    }
    m_group_pins = std::move(saved_pins);
    rebuild_pins();
}

void Group_node::prune_values()
{
    nlohmann::json kept = nlohmann::json::object();
    for (nlohmann::json::const_iterator i = m_values.cbegin(), end = m_values.cend(); i != end; ++i) {
        const std::vector<Geometry_group_pin>::const_iterator pin = std::find_if(
            m_group_pins.inputs.begin(), m_group_pins.inputs.end(), [&i](const Geometry_group_pin& input) { return input.name == i.key(); }
        );
        if ((pin != m_group_pins.inputs.end()) && is_geometry_group_value(pin->key, i.value())) {
            kept[i.key()] = i.value();
        } else {
            log_graph_editor->warn("Group node '{}': the group has no value input '{}' that takes {}; the value is dropped", get_name(), i.key(), i.value().dump());
        }
    }
    m_values = std::move(kept);
}

auto Group_node::get_input_value(const Geometry_group_pin& pin) const -> const nlohmann::json&
{
    const nlohmann::json::const_iterator value = m_values.find(pin.name);
    return (value != m_values.end()) ? *value : pin.default_value;
}

void Group_node::set_owning_graph_mesh(const std::shared_ptr<Graph_mesh>& graph_mesh)
{
    Geometry_graph_node::set_owning_graph_mesh(graph_mesh);
    for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph->nodes) {
        node->set_owning_graph_mesh(graph_mesh);
    }
}

void Group_node::set_item_host(erhe::Item_host* const item_host)
{
    const bool arrives = (get_item_host() == nullptr) && (item_host != nullptr);
    Geometry_graph_node::set_item_host(item_host);
    // An undo brings the node or its graph back: a save of the file in between did not reach it.
    if (arrives && is_geometry_group_file_saved_since(m_path, m_save_serial)) {
        m_reload_pending = true;
        mark_dirty();
    }
    for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph->nodes) {
        node->set_item_host(item_host);
    }
}

void Group_node::on_removed_from_graph()
{
    Geometry_graph_node::on_removed_from_graph();
    for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph->nodes) {
        node->on_removed_from_graph();
    }
    m_subgraph->graph.mark_dirty(); // the results of a run in flight do not reach a node that left the graph
    m_materials.clear();
}

auto Group_node::build_checked_subgraph(
    Geometry_group_definition& definition,
    Geometry_group_subgraph&   out_subgraph,
    Geometry_group_interface&  out_pins,
    std::string&               out_label
) -> std::string
{
    try {
        return build_subgraph(definition, out_subgraph, out_pins, out_label);
    } catch (const nlohmann::json::exception& exception) {
        return fmt::format("invalid group asset '{}': {}", definition.entry ? definition.entry->name : definition.path, exception.what());
    }
}

auto Group_node::build_subgraph(
    Geometry_group_definition& definition,
    Geometry_group_subgraph&   out_subgraph,
    Geometry_group_interface&  out_pins,
    std::string&               out_label
) -> std::string
{
    const std::shared_ptr<const Embedded_group>& entry = definition.entry;
    const std::string&                           name  = entry ? entry->name : definition.path;
    out_label.clear();
    const std::string source   = fmt::format("{} '{}'", entry ? "group" : "group asset", name);
    const std::string file_key = entry ? std::string{} : make_geometry_group_file_key(definition.path);
    const auto is_loading = [&file_key](const Loading_group& group) { return group.file_key == file_key; };
    if (!file_key.empty() && std::any_of(t_loading.chain.begin(), t_loading.chain.end(), is_loading)) {
        return refuse_loading(fmt::format("{} contains itself ({})", source, loading_chain(name)));
    }
    if (t_loading.chain.size() >= embedded_group_max_depth) {
        return refuse_loading(fmt::format("{} nests deeper than {} ({})", source, embedded_group_max_depth, loading_chain(name)));
    }
    const Loading_scope loading_scope{Loading_group{.name = name, .file_key = file_key}};

    erhe::asset_store::Key hash;
    Embedded_group_table   groups; // the entries the asset's nodes name
    if (entry) {
        std::string refusal;
        for (const std::shared_ptr<const Embedded_group>& nested : entry->groups) {
            if (!groups.add(nested, refusal)) {
                return refusal;
            }
        }
        const std::string text = entry->asset.dump();
        hash = erhe::asset_store::Content_hasher::hash(std::as_bytes(std::span{text.data(), text.size()}));
    } else {
        if (!definition.file) {
            std::shared_ptr<Geometry_group_file> file = std::make_shared<Geometry_group_file>();
            if (std::string error = read_geometry_group_file(definition.path, *file); !error.empty()) {
                return error;
            }
            definition.file = std::move(file);
        }
        hash = definition.file->hash;
        const nlohmann::json&        file_root = definition.file->root;
        const Geometry_group_lookup& lookup = get_geometry_group_lookup();
        for (const std::string& type_name : node_type_names(file_root)) {
            if (const std::string refusal = lookup.refuse_node_type(type_name); !refusal.empty()) {
                return refuse_loading(fmt::format("{}: {}", source, refusal));
            }
        }
        if (file_root.contains("groups")) {
            if (const std::string refusal = groups.read_json(file_root["groups"], lookup); !refusal.empty()) {
                return refuse_loading(fmt::format("{}: {}", source, refusal));
            }
        }
    }
    const nlohmann::json& root = entry ? entry->asset : definition.file->root;
    if (const nlohmann::json::const_iterator label = root.find("label"); (label != root.end()) && label->is_string()) {
        out_label = label->get<std::string>();
    }
    if (std::string refusal = read_geometry_group_interface(root, out_pins); !refusal.empty()) {
        return fmt::format("{}: {}", source, refusal);
    }
    t_loading.node_count += root["nodes"].size();
    if (t_loading.node_count > embedded_group_max_instantiated_nodes) {
        return refuse_loading(fmt::format("{} instantiates more than {} nodes", loading_chain("..."), embedded_group_max_instantiated_nodes));
    }

    for (const nlohmann::json& node_json : root["nodes"]) {
        const std::string    type_name  = node_json["type"].get<std::string>();
        const nlohmann::json parameters = (node_json.contains("parameters") && node_json["parameters"].is_object()) ? node_json["parameters"] : nlohmann::json::object();
        const std::shared_ptr<Geometry_graph_node> node = make_saved_geometry_graph_node(m_context, groups, type_name, parameters);
        if (!node) {
            return fmt::format("{}: unknown node type '{}'", source, type_name);
        }
        node->read_parameters(parameters);
        if (!t_loading.refusal.empty()) {
            return t_loading.refusal;
        }
        out_subgraph.nodes.push_back(node);
        out_subgraph.graph.register_node(node.get());
    }

    const int node_count = static_cast<int>(out_subgraph.nodes.size());
    const nlohmann::json links_json = root.value("links", nlohmann::json::array());
    for (const nlohmann::json& link_json : links_json) {
        const int         source_node = link_json.value("source_node", -1);
        const std::size_t source_slot = link_json.value("source_slot", std::size_t{0});
        const int         sink_node   = link_json.value("sink_node",   -1);
        const std::size_t sink_slot   = link_json.value("sink_slot",   std::size_t{0});
        if ((source_node < 0) || (source_node >= node_count) || (sink_node < 0) || (sink_node >= node_count)) {
            return fmt::format("{}: link node index out of range", source);
        }
        Geometry_graph_node* source_graph_node = out_subgraph.nodes[static_cast<std::size_t>(source_node)].get();
        Geometry_graph_node* sink_graph_node   = out_subgraph.nodes[static_cast<std::size_t>(sink_node)].get();
        if ((source_slot >= source_graph_node->get_output_pins().size()) || (sink_slot >= sink_graph_node->get_input_pins().size())) {
            return fmt::format("{}: link pin slot out of range", source);
        }
        if (out_subgraph.graph.connect(&source_graph_node->get_output_pins().at(source_slot), &sink_graph_node->get_input_pins().at(sink_slot)) == nullptr) {
            return fmt::format("{}: link rejected (pin key mismatch or cycle)", source);
        }
    }

    const std::shared_ptr<Graph_mesh> graph_mesh = get_owning_graph_mesh();
    for (std::size_t i = 0, end = out_subgraph.nodes.size(); i < end; ++i) {
        Geometry_graph_node& node = *out_subgraph.nodes[i];
        node.set_enclosing_group(this);
        node.set_owning_graph_mesh(graph_mesh);
        if (dynamic_cast<const Group_input_node*>(&node) != nullptr) {
            out_subgraph.input_nodes.push_back(i);
        } else if (dynamic_cast<const Group_output_node*>(&node) != nullptr) {
            out_subgraph.output_nodes.push_back(i);
        } else if (Group_node* const group = as_group(&node); (group != nullptr) && group->m_reload_pending) {
            static_cast<void>(group->reload_definition(Lost_link_policy::keep_definition)); // its links are there now
            if (!t_loading.refusal.empty()) {
                return t_loading.refusal;
            }
        }
    }
    out_subgraph.update_derived_state();
    // The order sort_geometry_group_pins() gave the definition's pins.
    const auto get_order = [&out_subgraph](const std::size_t index) { return static_cast<const Group_interface_node&>(*out_subgraph.nodes[index]).get_group_pin().order; };
    const auto by_order  = [&get_order](const std::size_t lhs, const std::size_t rhs) { return get_order(lhs) < get_order(rhs); };
    std::stable_sort(out_subgraph.input_nodes .begin(), out_subgraph.input_nodes .end(), by_order);
    std::stable_sort(out_subgraph.output_nodes.begin(), out_subgraph.output_nodes.end(), by_order);
    out_subgraph.input_sources.resize(out_subgraph.input_nodes.size());
    if (out_subgraph.output_nodes.empty()) {
        log_graph_editor->warn("Group node: {} has no Group Output node; the group produces no output", source);
    }
    out_subgraph.definition_hash = hash;
    log_graph_editor->info("Group node: loaded {} ({} nodes)", source, node_count);
    return {};
}

auto Group_node::make_shadow() -> std::shared_ptr<Group_node>
{
    std::shared_ptr<Group_node> shadow = std::make_shared<Group_node>(m_context);
    shadow->set_name(get_name()); // the evaluation trace names it
    shadow->set_factory_type_name(get_factory_type_name());
    Geometry_group_subgraph& subgraph = *shadow->m_subgraph;
    shadow->m_path              = m_path;
    shadow->m_entry             = m_entry;
    shadow->m_entry_missing     = m_entry_missing;
    shadow->m_group_pins        = m_group_pins;
    shadow->m_values            = m_values;
    shadow->m_materials         = m_materials;
    shadow->m_definition_serial = m_definition_serial;
    subgraph.input_nodes        = m_subgraph->input_nodes;
    subgraph.output_nodes       = m_subgraph->output_nodes;
    subgraph.input_sources      = m_subgraph->input_sources;
    shadow->rebuild_pins();
    make_evaluation_snapshot(m_context, m_subgraph->nodes, m_subgraph->graph, subgraph.graph, subgraph.nodes);
    return shadow;
}

void Group_node::take_evaluation_state(const Geometry_graph_node& from)
{
    const Group_node& shadow = static_cast<const Group_node&>(from);
    m_subgraph->input_sources = shadow.m_subgraph->input_sources;
    for (std::size_t i = 0, end = shadow.m_subgraph->nodes.size(); i < end; ++i) {
        Geometry_graph_node&       shadow_node = *shadow.m_subgraph->nodes[i];
        Geometry_graph_node* const live_node   = find_live_node(m_subgraph->nodes, i, shadow_node);
        if (live_node != nullptr) {
            static_cast<void>(take_evaluation_results(*live_node, shadow_node));
        }
    }
}

void Group_node::take_back_dirty_state(const Geometry_graph_node& shadow_node)
{
    // The request leaves this node clean, so a run that fails is not repeated at once.
    if (shadow_node.is_dirty() || static_cast<const Group_node&>(shadow_node).is_subgraph_evaluation_needed()) {
        m_subgraph->graph.mark_dirty();
    }
}

auto Group_node::is_subgraph_evaluation_needed() const -> bool
{
    return m_subgraph->is_evaluation_needed();
}

auto Group_node::takes_results_of(const Geometry_graph_node& shadow_node) const -> bool
{
    return static_cast<const Group_node&>(shadow_node).m_definition_serial == m_definition_serial;
}

auto Group_node::append_external_bake_inputs(Graph_mesh_bake_inputs& inputs) const -> bool
{
    if (!m_subgraph->definition_hash.has_value() || m_subgraph->output_nodes.empty()) {
        return false;
    }
    for (std::size_t slot = 0, end = m_group_pins.inputs.size(); slot < end; ++slot) {
        // The key has no field for a material, as a material node has none.
        const Geometry_group_pin& pin = m_group_pins.inputs[slot];
        if (
            (pin.key == Geometry_pin_key::material) &&
            get_input_pins().at(slot).get_links().empty() &&
            !get_input_value(pin).get_ref<const std::string&>().empty()
        ) {
            return false;
        }
    }
    inputs.fields().add_content_hash(m_subgraph->definition_hash.value());
    inputs.fields().add_uint_setting("group_nodes", m_subgraph->nodes.size());
    return append_node_bake_inputs(m_subgraph->nodes, inputs);
}

void Group_node::mark_all_dirty()
{
    mark_dirty();
    m_subgraph->graph.mark_dirty();
}

void Group_node::release_intermediates()
{
    Geometry_graph_node::release_intermediates();
    for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph->nodes) {
        node->release_intermediates();
    }
}

void Group_node::start_with_released_intermediates()
{
    Geometry_graph_node::start_with_released_intermediates();
    for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph->nodes) {
        node->start_with_released_intermediates();
    }
    std::fill(m_subgraph->input_sources.begin(), m_subgraph->input_sources.end(), std::nullopt);
}

auto Group_node::has_released_inner() const -> bool
{
    return std::any_of(m_subgraph->nodes.begin(), m_subgraph->nodes.end(), [](const std::shared_ptr<Geometry_graph_node>& node) {
        return node->has_released_input() || node->has_released_output() || node->has_released_inner();
    });
}

auto Group_node::make_input_payload(const std::size_t slot) const -> Geometry_payload
{
    const Geometry_group_pin& pin        = m_group_pins.inputs[slot];
    const bool                uses_value = get_input_pins().at(slot).get_links().empty() && is_geometry_group_value_type(pin.key);
    return uses_value ? make_geometry_group_payload(pin.key, get_input_value(pin), m_materials) : get_input(slot);
}

auto Group_node::get_input_sources(const std::size_t slot) const -> Group_input_sources
{
    Group_input_sources sources;
    for (const erhe::graph::Link* const link : get_input_pins().at(slot).get_links()) {
        const Geometry_graph_node& node = static_cast<const Geometry_graph_node&>(*link->get_source()->get_owner_node());
        sources.push_back(Group_input_source{.node_id = node.get_log_id(), .slot = link->get_source()->get_slot(), .revision = node.get_output_revision()});
    }
    return sources;
}

void Group_node::evaluate(Geometry_graph& graph)
{
    pull_inputs();
    if (m_subgraph->nodes.empty()) {
        for (std::size_t slot = 0, end = get_output_pins().size(); slot < end; ++slot) {
            set_output(slot, Geometry_payload{});
        }
        return;
    }
    for (std::size_t slot = 0, end = m_subgraph->input_nodes.size(); slot < end; ++slot) {
        Group_input_node&      node    = static_cast<Group_input_node&>(*m_subgraph->nodes[m_subgraph->input_nodes[slot]]);
        const Geometry_payload payload = make_input_payload(slot);
        Group_input_sources    sources = get_input_sources(slot);
        // A released payload is gone and its restored twin is another object: the sources tell whether it is the same.
        const bool is_unchanged = node.has_released_output()
            ? (payload.is_intermediate() && (m_subgraph->input_sources[slot] == sources))
            : (payload == node.get_output(0));
        node.set_group_value(payload);
        if (!is_unchanged) {
            node.mark_dirty();
        }
        m_subgraph->input_sources[slot] = std::move(sources);
    }
    for (const std::size_t index : m_subgraph->output_nodes) {
        Geometry_graph_node& node = *m_subgraph->nodes[index];
        if (node.has_released_input()) {
            node.set_restoring(true);
        }
    }
    m_subgraph->graph.set_evaluation_scope(graph.get_evaluation_scope());
    m_subgraph->graph.evaluate();
    for (std::size_t slot = 0, end = m_subgraph->output_nodes.size(); slot < end; ++slot) {
        set_output(slot, m_subgraph->nodes[m_subgraph->output_nodes[slot]]->get_input(0));
    }
}

void Group_node::imgui()
{
    if (is_entry_instance()) {
        graph_text_line();
        ImGui::Text("Entry: %s", get_factory_type_name().c_str());
    } else {
        // Group asset path; committed (and made undoable via the parameter
        // edit gesture) when the input defocuses, not on every keystroke.
        graph_line();
        const ImGuiStyle& style = ImGui::GetStyle();
        ImGui::SetNextItemWidth(-(ImGui::CalcTextSize("Embed").x + (2.0f * style.FramePadding.x) + style.ItemSpacing.x));
        ImGui::InputText("##group_path", &m_path_edit);
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            set_path(m_path_edit);
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!is_loaded());
        if (ImGui::Button("Embed")) {
            // Next frame: the operation replaces the subgraph this widget code reads.
            m_context.imgui_windows->queue([&context = m_context, weak_node = weak_from_this()]() {
                const std::shared_ptr<Geometry_graph_node> node = std::dynamic_pointer_cast<Geometry_graph_node>(weak_node.lock());
                std::string refusal;
                if (node && !context.geometry_graph_window->embed_group(node, refusal)) {
                    log_graph_editor->warn("Embed of group node '{}' refused: {}", node->get_name(), refusal);
                }
            });
        }
        ImGui::EndDisabled();
    }
    if (m_subgraph->nodes.empty()) {
        graph_text_line();
        ImGui::TextUnformatted("(no group loaded)");
    } else {
        graph_text_line();
        ImGui::Text("Nodes: %zu", m_subgraph->nodes.size());
    }
    for (const std::string* const error : {&m_definition_error, &m_outdated_reason, &m_subgraph->nested_error}) {
        if (!error->empty()) {
            graph_text_line();
            ImGui::TextColored(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, "%s", error->c_str());
        }
    }

    for (std::size_t slot = 0, end = get_output_pins().size(); slot < end; ++slot) {
        const std::shared_ptr<erhe::geometry::Geometry> geometry = get_output(slot).get_geometry();
        if (geometry) {
            const GEO::Mesh& mesh = geometry->get_mesh();
            graph_text_line();
            ImGui::Text("Vertices: %u Facets: %u", mesh.vertices.nb(), mesh.facets.nb());
        }
    }
}

void Group_node::prepare_for_evaluation()
{
    if (m_reload_pending) {
        static_cast<void>(reload_definition(Lost_link_policy::keep_definition));
    }
    std::set<std::string> names;
    for (const Geometry_group_pin& pin : m_group_pins.inputs) {
        if (pin.key == Geometry_pin_key::material) {
            const nlohmann::json& value = get_input_value(pin);
            if (value.is_string()) { // null: a failed node, whose saved pins have no default
                names.insert(value.get<std::string>());
            }
        }
    }
    resolve_group_materials(*this, names, m_materials);
    for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph->nodes) {
        node->prepare_for_evaluation();
    }
    // A run that restores released outputs would run a pending subgraph change without the nodes after the group.
    if (!is_dirty() && is_subgraph_evaluation_needed() && (has_released_output() || has_released_inner())) {
        mark_dirty();
    }
}

void Group_node::update_live()
{
    for (Geometry_graph_node* const node : m_subgraph->updated_nodes) {
        node->update_live();
    }
}

auto Group_node::is_updated_live() const -> bool
{
    return !m_subgraph->updated_nodes.empty();
}

auto Group_node::get_embedded_group() const -> const std::shared_ptr<const Embedded_group>&
{
    return m_entry;
}

auto Group_node::is_entry_instance() const -> bool
{
    return m_entry || m_entry_missing;
}

auto Group_node::get_path() const -> const std::string&
{
    return m_path;
}

auto Group_node::get_label() const -> const std::string&
{
    return m_label;
}

auto Group_node::get_group_pins() const -> const Geometry_group_interface&
{
    return m_group_pins;
}

auto Group_node::get_definition_error() const -> const std::string&
{
    return m_definition_error;
}

auto Group_node::get_outdated_reason() const -> const std::string&
{
    return m_outdated_reason;
}

auto Group_node::get_nested_error() const -> const std::string&
{
    return m_subgraph->nested_error;
}

auto Group_node::get_subgraph_nodes() const -> const std::vector<std::shared_ptr<Geometry_graph_node>>&
{
    return m_subgraph->nodes;
}

auto Group_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    if (!m_definition_error.empty()) {
        warnings.push_back(m_definition_error);
    }
    if (!m_outdated_reason.empty()) {
        warnings.push_back(m_outdated_reason);
    }
    if (!m_subgraph->nested_error.empty()) {
        warnings.push_back(m_subgraph->nested_error);
    }
    return warnings;
}

void Group_node::write_parameters(nlohmann::json& out) const
{
    if (!is_entry_instance()) {
        out["path"] = m_path;
    }
    out["interface"] = geometry_group_interface_json(m_group_pins);
    out["values"]    = m_values;
}

auto Group_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    if (in.contains("path")) {
        if (is_entry_instance()) {
            return "an instance of an embedded group has no 'path'";
        }
        if (!in["path"].is_string()) {
            return "'path' must be a string";
        }
    }
    if (in.contains("interface") && (in["interface"] != geometry_group_interface_json(m_group_pins))) {
        return "'interface' is what the group's definition states; it cannot be set";
    }
    if (!in.contains("values")) {
        return {};
    }
    if (!in["values"].is_object()) {
        return "'values' must be an object of input name: value";
    }
    if (in.contains("path") || !m_definition_error.empty()) {
        return {}; // the inputs are not known yet
    }
    for (nlohmann::json::const_iterator i = in["values"].cbegin(), end = in["values"].cend(); i != end; ++i) {
        const std::vector<Geometry_group_pin>::const_iterator pin = std::find_if(
            m_group_pins.inputs.begin(), m_group_pins.inputs.end(), [&i](const Geometry_group_pin& input) { return input.name == i.key(); }
        );
        if ((pin == m_group_pins.inputs.end()) || !is_geometry_group_value_type(pin->key)) {
            return fmt::format("the group has no value input '{}'", i.key());
        }
        if (!is_geometry_group_value(pin->key, i.value())) {
            return fmt::format("value {} of '{}' is not a {}", i.value().dump(), i.key(), geometry_pin_type_name(pin->key));
        }
    }
    return {};
}

void Group_node::read_parameters(const nlohmann::json& in)
{
    if (in.contains("values") && in["values"].is_object()) {
        m_values = in["values"]; // the whole set: an undo also removes values
    }
    const nlohmann::json::const_iterator interface_json = in.find("interface");
    const nlohmann::json* const          saved          = (interface_json != in.end()) ? &*interface_json : nullptr;
    const bool                           has_path       = !is_entry_instance() && in.contains("path") && in["path"].is_string();
    // A path alone reads its file again. Undo applies a whole state to a node of a graph, whose interface may be
    // older than a reload; a load applies one to a node that is in no graph yet, whose links wait for the saved pins.
    const bool is_in_graph      = (get_owning_graph_mesh() != nullptr);
    const bool keeps_definition = is_loaded() && (
        (saved == nullptr)
            ? !has_path
            : ((!has_path || (in["path"] == m_path)) && (is_in_graph || (*saved == geometry_group_interface_json(m_group_pins))))
    );
    if (has_path) {
        m_path_edit = in["path"].get<std::string>();
    }
    if (keeps_definition) {
        prune_values();
    } else if (saved != nullptr) {
        if (has_path) {
            m_path = m_path_edit;
        }
        load_definition(saved, is_in_graph ? Pin_fit::rebind : Pin_fit::same);
    } else if (has_path) {
        set_path(m_path_edit);
    }
    mark_dirty();
}

auto refuse_geometry_group_file(App_context& context, const std::string& path, const std::shared_ptr<const Geometry_group_file>& file) -> std::string
{
    Group_node probe{context}; // in no graph
    return probe.replace_definition(Geometry_group_definition{.path = path, .entry = {}, .file = file}, Lost_link_policy::keep_definition);
}

namespace {

class File_user_reload
{
public:
    void visit(const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes, const Geometry_graph_node* const top_level_node)
    {
        for (const std::shared_ptr<Geometry_graph_node>& node : nodes) {
            Group_node* const group = as_group(node.get());
            if (group == nullptr) {
                continue;
            }
            const Geometry_graph_node& top      = (top_level_node != nullptr) ? *top_level_node : *node;
            const bool                 is_user  = !group->get_path().empty() && (make_geometry_group_file_key(group->get_path()) == m_file_key);
            const bool                 is_retry = !group->get_definition_error().empty() || !group->get_outdated_reason().empty();
            if (is_user || is_retry) {
                std::string refusal = group->reload_definition(Lost_link_policy::keep_definition, is_user ? m_file : std::shared_ptr<const Geometry_group_file>{});
                if (is_user || refusal.empty()) {
                    m_results.push_back(Geometry_group_reload_result{
                        .graph_mesh = {}, .node_id = top.get_id(), .is_nested = (top_level_node != nullptr), .refusal = std::move(refusal)
                    });
                    continue; // a new subgraph read the file
                }
            }
            visit(group->get_subgraph_nodes(), &top);
        }
    }

    const std::string                                 m_file_key;
    const std::shared_ptr<const Geometry_group_file>& m_file;
    std::vector<Geometry_group_reload_result>&        m_results;
};

} // anonymous namespace

void reload_geometry_group_file_users(
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes,
    const std::string&                                       path,
    const std::shared_ptr<const Geometry_group_file>&        file,
    std::vector<Geometry_group_reload_result>&               out_results
)
{
    File_user_reload{.m_file_key = make_geometry_group_file_key(path), .m_file = file, .m_results = out_results}.visit(nodes, nullptr);
}

}
