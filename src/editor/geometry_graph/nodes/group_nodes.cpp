#include "geometry_graph/nodes/group_nodes.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include "content_library/content_library.hpp"
#include "editor_log.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/geometry_graph_snapshot.hpp"
#include "geometry_graph/graph_mesh_serialization.hpp"
#include "scene/scene_root.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_primitive/material.hpp"

#include <geogram/mesh/mesh.h>

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cfloat>
#include <filesystem>
#include <set>
#include <span>
#include <system_error>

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
    explicit Loading_scope(Loading_group&& group) { t_loading.chain.push_back(std::move(group)); }
    ~Loading_scope() noexcept
    {
        t_loading.chain.pop_back();
        if (t_loading.chain.empty()) {
            t_loading.node_count = 0;
            t_loading.refusal.clear();
        }
    }
    Loading_scope(const Loading_scope&) = delete;
    void operator=(const Loading_scope&) = delete;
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

[[nodiscard]] auto make_file_key(const std::string& path) -> std::string
{
    std::error_code             error;
    const std::filesystem::path canonical = std::filesystem::weakly_canonical(std::filesystem::path{path}, error);
    return error ? path : canonical.generic_string();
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

// Group_node

Group_node::Group_node(App_context& context)
    : Geometry_graph_node{"Group"}
    , m_context          {context}
{
    // Until a definition is set: one geometry in, one geometry out.
    m_group_pins.inputs .push_back(Geometry_group_pin{.name = "in"});
    m_group_pins.outputs.push_back(Geometry_group_pin{.name = "out"});
    rebuild_pins();
}

Group_node::~Group_node() noexcept
{
    unload_subgraph();
}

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

void Group_node::read_label(const nlohmann::json& asset)
{
    m_label.clear();
    const nlohmann::json::const_iterator label = asset.find("label");
    if ((label != asset.end()) && label->is_string()) {
        m_label = label->get<std::string>();
    }
}

void Group_node::set_embedded_group(const std::shared_ptr<const Embedded_group>& entry)
{
    m_entry         = entry;
    m_entry_missing = false;
    read_label(entry->asset);
    if (!m_label.empty()) {
        set_name(m_label);
    }
    load_definition(nullptr);
}

void Group_node::set_missing_entry(std::string&& error)
{
    m_entry.reset();
    m_entry_missing    = true;
    m_definition_error = std::move(error);
    log_graph_editor->warn("Group node: {}", m_definition_error);
}

void Group_node::load_definition(const nlohmann::json* const saved)
{
    unload_subgraph();
    ++m_definition_serial;
    mark_dirty();
    if (m_entry_missing) {
        take_saved_pins(saved);
        return;
    }
    m_definition_error.clear();
    if (!m_entry) {
        m_label.clear();
        if (m_path.empty()) {
            take_saved_pins(saved);
            return;
        }
    }
    Geometry_group_interface definition;
    std::string              error;
    try {
        error = build_subgraph(definition);
    } catch (const nlohmann::json::exception& exception) {
        error = fmt::format("invalid group asset '{}': {}", m_entry ? m_entry->name : m_path, exception.what());
    }
    if (error.empty()) {
        error = fit_pins(definition, saved);
    }
    if (!error.empty()) {
        unload_subgraph();
        m_definition_error = std::move(error);
        log_graph_editor->warn("Group node: {}", m_definition_error);
        take_saved_pins(saved);
        return;
    }
    const bool keeps_pins = has_same_pins(m_group_pins, definition);
    m_group_pins = std::move(definition); // the defaults too
    if (!keeps_pins) {
        rebuild_pins();
    }
    prune_values();
}

auto Group_node::fit_pins(const Geometry_group_interface& definition, const nlohmann::json* const saved) const -> std::string
{
    const std::string& source = m_entry ? m_entry->name : m_path;
    if (saved != nullptr) {
        Geometry_group_interface saved_pins;
        if (!read_saved_geometry_group_interface(*saved, saved_pins)) {
            return fmt::format("group '{}': the saved interface is malformed", source);
        }
        if (!has_same_pins(saved_pins, definition)) {
            return fmt::format("group '{}' has {}, the node was saved with {}", source, describe_pins(definition), describe_pins(saved_pins));
        }
    }
    if (has_links() && !has_same_pins(m_group_pins, definition)) {
        return fmt::format("group '{}' has {}, the linked node has {}", source, describe_pins(definition), describe_pins(m_group_pins));
    }
    return {};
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
    for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph_nodes) {
        node->set_owning_graph_mesh(graph_mesh);
    }
}

void Group_node::set_item_host(erhe::Item_host* const item_host)
{
    Geometry_graph_node::set_item_host(item_host);
    for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph_nodes) {
        node->set_item_host(item_host);
    }
}

void Group_node::on_removed_from_graph()
{
    Geometry_graph_node::on_removed_from_graph();
    for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph_nodes) {
        node->on_removed_from_graph();
    }
    m_subgraph.mark_dirty(); // the results of a run in flight do not reach a node that left the graph
    m_materials.clear();
}

void Group_node::unload_subgraph()
{
    for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph_nodes) {
        node->set_enclosing_group(nullptr);
        m_subgraph.unregister_node(node.get());
    }
    m_subgraph_nodes.clear();
    m_input_nodes.clear();
    m_output_nodes.clear();
    m_updated_nodes.clear();
    m_input_sources.clear();
    m_definition_hash.reset();
    m_nested_error.clear();
}

auto Group_node::build_subgraph(Geometry_group_interface& out_definition) -> std::string
{
    const std::string source   = m_entry ? fmt::format("group '{}'", m_entry->name) : fmt::format("group asset '{}'", m_path);
    const std::string file_key = m_entry ? std::string{} : make_file_key(m_path);
    const auto is_loading = [&file_key](const Loading_group& group) { return group.file_key == file_key; };
    if (!file_key.empty() && std::any_of(t_loading.chain.begin(), t_loading.chain.end(), is_loading)) {
        return refuse_loading(fmt::format("{} contains itself ({})", source, loading_chain(m_path)));
    }
    if (t_loading.chain.size() >= embedded_group_max_depth) {
        return refuse_loading(fmt::format("{} nests deeper than {} ({})", source, embedded_group_max_depth, loading_chain(m_entry ? m_entry->name : m_path)));
    }
    const Loading_scope loading_scope{Loading_group{.name = m_entry ? m_entry->name : m_path, .file_key = file_key}};

    nlohmann::json         file_root;
    erhe::asset_store::Key hash;
    Embedded_group_table   groups; // the entries the asset's nodes name
    if (m_entry) {
        std::string refusal;
        for (const std::shared_ptr<const Embedded_group>& nested : m_entry->groups) {
            if (!groups.add(nested, refusal)) {
                return refusal;
            }
        }
        const std::string text = m_entry->asset.dump();
        hash = erhe::asset_store::Content_hasher::hash(std::as_bytes(std::span{text.data(), text.size()}));
    } else {
        if (std::string error = read_geometry_group_file(m_path, file_root, hash); !error.empty()) {
            return error;
        }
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
        read_label(file_root);
    }
    const nlohmann::json& root = m_entry ? m_entry->asset : file_root;
    if (std::string refusal = read_geometry_group_interface(root, out_definition); !refusal.empty()) {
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
        m_subgraph_nodes.push_back(node);
        m_subgraph.register_node(node.get());
    }

    const int node_count = static_cast<int>(m_subgraph_nodes.size());
    const nlohmann::json links_json = root.value("links", nlohmann::json::array());
    for (const nlohmann::json& link_json : links_json) {
        const int         source_node = link_json.value("source_node", -1);
        const std::size_t source_slot = link_json.value("source_slot", std::size_t{0});
        const int         sink_node   = link_json.value("sink_node",   -1);
        const std::size_t sink_slot   = link_json.value("sink_slot",   std::size_t{0});
        if ((source_node < 0) || (source_node >= node_count) || (sink_node < 0) || (sink_node >= node_count)) {
            return fmt::format("{}: link node index out of range", source);
        }
        Geometry_graph_node* source_graph_node = m_subgraph_nodes[static_cast<std::size_t>(source_node)].get();
        Geometry_graph_node* sink_graph_node   = m_subgraph_nodes[static_cast<std::size_t>(sink_node)].get();
        if ((source_slot >= source_graph_node->get_output_pins().size()) || (sink_slot >= sink_graph_node->get_input_pins().size())) {
            return fmt::format("{}: link pin slot out of range", source);
        }
        if (m_subgraph.connect(&source_graph_node->get_output_pins().at(source_slot), &sink_graph_node->get_input_pins().at(sink_slot)) == nullptr) {
            return fmt::format("{}: link rejected (pin key mismatch or cycle)", source);
        }
    }

    const std::shared_ptr<Graph_mesh> graph_mesh = get_owning_graph_mesh();
    for (std::size_t i = 0, end = m_subgraph_nodes.size(); i < end; ++i) {
        Geometry_graph_node& node = *m_subgraph_nodes[i];
        node.set_enclosing_group(this);
        node.set_owning_graph_mesh(graph_mesh);
        if (node.is_updated_live()) {
            m_updated_nodes.push_back(&node);
        }
        if (dynamic_cast<const Group_input_node*>(&node) != nullptr) {
            m_input_nodes.push_back(i);
        } else if (dynamic_cast<const Group_output_node*>(&node) != nullptr) {
            m_output_nodes.push_back(i);
        } else if (const Group_node* const group = dynamic_cast<const Group_node*>(&node); (group != nullptr) && m_nested_error.empty()) {
            m_nested_error = group->get_definition_error().empty() ? group->get_nested_error() : group->get_definition_error();
        }
    }
    // The order sort_geometry_group_pins() gave the definition's pins.
    const auto get_order = [this](const std::size_t index) { return static_cast<const Group_interface_node&>(*m_subgraph_nodes[index]).get_group_pin().order; };
    const auto by_order  = [&get_order](const std::size_t lhs, const std::size_t rhs) { return get_order(lhs) < get_order(rhs); };
    std::stable_sort(m_input_nodes .begin(), m_input_nodes .end(), by_order);
    std::stable_sort(m_output_nodes.begin(), m_output_nodes.end(), by_order);
    m_input_sources.resize(m_input_nodes.size());
    if (m_output_nodes.empty()) {
        log_graph_editor->warn("Group node: {} has no Group Output node; the group produces no output", source);
    }
    m_definition_hash = hash;
    log_graph_editor->info("Group node: loaded {} ({} nodes)", source, node_count);
    return {};
}

auto Group_node::make_shadow() -> std::shared_ptr<Group_node>
{
    std::shared_ptr<Group_node> shadow = std::make_shared<Group_node>(m_context);
    shadow->set_name(get_name()); // the evaluation trace names it
    shadow->set_factory_type_name(get_factory_type_name());
    shadow->m_path              = m_path;
    shadow->m_entry             = m_entry;
    shadow->m_entry_missing     = m_entry_missing;
    shadow->m_group_pins        = m_group_pins;
    shadow->m_values            = m_values;
    shadow->m_materials         = m_materials;
    shadow->m_definition_serial = m_definition_serial;
    shadow->m_input_nodes       = m_input_nodes;
    shadow->m_output_nodes      = m_output_nodes;
    shadow->m_input_sources     = m_input_sources;
    shadow->rebuild_pins();
    make_evaluation_snapshot(m_context, m_subgraph_nodes, m_subgraph, shadow->m_subgraph, shadow->m_subgraph_nodes);
    return shadow;
}

void Group_node::take_evaluation_state(const Geometry_graph_node& from)
{
    const Group_node& shadow = static_cast<const Group_node&>(from);
    m_input_sources = shadow.m_input_sources;
    for (std::size_t i = 0, end = shadow.m_subgraph_nodes.size(); i < end; ++i) {
        Geometry_graph_node&       shadow_node = *shadow.m_subgraph_nodes[i];
        Geometry_graph_node* const live_node   = find_live_node(m_subgraph_nodes, i, shadow_node);
        if (live_node != nullptr) {
            static_cast<void>(take_evaluation_results(*live_node, shadow_node));
        }
    }
}

void Group_node::take_back_dirty_state(const Geometry_graph_node& shadow_node)
{
    // The request leaves this node clean, so a run that fails is not repeated at once.
    if (shadow_node.is_dirty() || static_cast<const Group_node&>(shadow_node).is_subgraph_evaluation_needed()) {
        m_subgraph.mark_dirty();
    }
}

auto Group_node::is_subgraph_evaluation_needed() const -> bool
{
    return m_subgraph.is_evaluation_needed() || std::any_of(m_subgraph_nodes.begin(), m_subgraph_nodes.end(), [](const std::shared_ptr<Geometry_graph_node>& node) {
        const Group_node* const group = dynamic_cast<const Group_node*>(node.get());
        return (group != nullptr) && group->is_subgraph_evaluation_needed();
    });
}

auto Group_node::takes_results_of(const Geometry_graph_node& shadow_node) const -> bool
{
    return static_cast<const Group_node&>(shadow_node).m_definition_serial == m_definition_serial;
}

auto Group_node::append_external_bake_inputs(Graph_mesh_bake_inputs& inputs) const -> bool
{
    if (!m_definition_hash.has_value() || m_output_nodes.empty()) {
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
    inputs.fields().add_content_hash(m_definition_hash.value());
    inputs.fields().add_uint_setting("group_nodes", m_subgraph_nodes.size());
    return append_node_bake_inputs(m_subgraph_nodes, inputs);
}

void Group_node::mark_all_dirty()
{
    mark_dirty();
    m_subgraph.mark_dirty();
}

void Group_node::release_intermediates()
{
    Geometry_graph_node::release_intermediates();
    for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph_nodes) {
        node->release_intermediates();
    }
}

void Group_node::start_with_released_intermediates()
{
    Geometry_graph_node::start_with_released_intermediates();
    for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph_nodes) {
        node->start_with_released_intermediates();
    }
    std::fill(m_input_sources.begin(), m_input_sources.end(), std::nullopt);
}

auto Group_node::has_released_inner() const -> bool
{
    return std::any_of(m_subgraph_nodes.begin(), m_subgraph_nodes.end(), [](const std::shared_ptr<Geometry_graph_node>& node) {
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
    if (m_subgraph_nodes.empty()) {
        for (std::size_t slot = 0, end = get_output_pins().size(); slot < end; ++slot) {
            set_output(slot, Geometry_payload{});
        }
        return;
    }
    for (std::size_t slot = 0, end = m_input_nodes.size(); slot < end; ++slot) {
        Group_input_node&      node    = static_cast<Group_input_node&>(*m_subgraph_nodes[m_input_nodes[slot]]);
        const Geometry_payload payload = make_input_payload(slot);
        Group_input_sources    sources = get_input_sources(slot);
        // A released payload is gone and its restored twin is another object: the sources tell whether it is the same.
        const bool is_unchanged = node.has_released_output()
            ? (payload.is_intermediate() && (m_input_sources[slot] == sources))
            : (payload == node.get_output(0));
        node.set_group_value(payload);
        if (!is_unchanged) {
            node.mark_dirty();
        }
        m_input_sources[slot] = std::move(sources);
    }
    for (const std::size_t index : m_output_nodes) {
        Geometry_graph_node& node = *m_subgraph_nodes[index];
        if (node.has_released_input()) {
            node.set_restoring(true);
        }
    }
    m_subgraph.set_evaluation_scope(graph.get_evaluation_scope());
    m_subgraph.evaluate();
    for (std::size_t slot = 0, end = m_output_nodes.size(); slot < end; ++slot) {
        set_output(slot, m_subgraph_nodes[m_output_nodes[slot]]->get_input(0));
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
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputText("##group_path", &m_path_edit);
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            m_path = m_path_edit;
            load_definition(nullptr); // retries even when the path text is unchanged
        }
    }
    if (m_subgraph_nodes.empty()) {
        graph_text_line();
        ImGui::TextUnformatted("(no group loaded)");
    } else {
        graph_text_line();
        ImGui::Text("Nodes: %zu", m_subgraph_nodes.size());
    }
    for (const std::string* const error : {&m_definition_error, &m_nested_error}) {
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
    for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph_nodes) {
        node->prepare_for_evaluation();
    }
}

void Group_node::update_live()
{
    for (Geometry_graph_node* const node : m_updated_nodes) {
        node->update_live();
    }
}

auto Group_node::is_updated_live() const -> bool
{
    return !m_updated_nodes.empty();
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

auto Group_node::get_nested_error() const -> const std::string&
{
    return m_nested_error;
}

auto Group_node::get_subgraph_nodes() const -> const std::vector<std::shared_ptr<Geometry_graph_node>>&
{
    return m_subgraph_nodes;
}

auto Group_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    if (!m_definition_error.empty()) {
        warnings.push_back(m_definition_error);
    }
    if (!m_nested_error.empty()) {
        warnings.push_back(m_nested_error);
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
    // A whole parameter state (undo, a load) that fits the definition keeps it; a path alone reads its file again.
    const bool keeps_definition =
        m_definition_hash.has_value() &&
        (!has_path || ((saved != nullptr) && (in["path"] == m_path))) &&
        ((saved == nullptr) || (*saved == geometry_group_interface_json(m_group_pins)));
    if (has_path) {
        m_path      = in["path"].get<std::string>();
        m_path_edit = m_path;
    }
    if (keeps_definition) {
        prune_values();
    } else if (has_path || (saved != nullptr)) {
        load_definition(saved);
    }
    mark_dirty();
}

}
