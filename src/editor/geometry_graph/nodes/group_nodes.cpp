#include "geometry_graph/nodes/group_nodes.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include "content_library/content_library.hpp"
#include "editor_log.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/graph_mesh_serialization.hpp"
#include "geometry_graph/nodes/geometry_output_node.hpp"
#include "geometry_graph/nodes/sdf_raymarch_node.hpp"
#include "scene/scene_root.hpp"

#include "erhe_asset_store/item_kind.hpp"
#include "erhe_defer/defer.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_primitive/material.hpp"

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

// Breaks group reference cycles (a group asset containing a group node
// that leads back to the same asset) and runaway nesting.
constexpr int max_group_evaluation_depth = 8;
thread_local int g_group_evaluation_depth = 0;

constexpr const char* c_sdf_raymarch_text = "The group's sdf_raymarch nodes do not publish (only a top-level sdf_raymarch does)";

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

// Group_input_node

Group_input_node::Group_input_node(App_context& context)
    : Group_interface_node{Geometry_group_direction::input}
    , m_context           {context}
{
}

void Group_input_node::set_group_value(const Geometry_payload& value)
{
    m_group_value     = value;
    m_has_group_value = true;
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

void Group_input_node::evaluate(Geometry_graph&)
{
    if (m_has_group_value) {
        set_output(0, m_group_value);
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
    std::vector<std::shared_ptr<const Embedded_group>> closure;
    collect_embedded_group_closure(entry, closure);
    std::set<std::string> names;
    for (const std::shared_ptr<const Embedded_group>& group : closure) {
        collect_geometry_group_material_names(group->asset, names);
    }
    m_definition_materials.assign(names.begin(), names.end());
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
    m_load_attempted = false;
    m_evaluation_error.clear();
    if (m_entry_missing) {
        take_saved_pins(saved);
        return;
    }
    Geometry_group_interface definition;
    if (m_entry) {
        if (std::string refusal = read_geometry_group_interface(m_entry->asset, definition); !refusal.empty()) {
            fail(fmt::format("group '{}': {}", m_entry->name, refusal), saved);
            return;
        }
        apply_definition(std::move(definition), saved);
        return;
    }
    m_label.clear();
    m_definition_materials.clear();
    if (m_path.empty()) {
        m_definition_error.clear();
        take_saved_pins(saved);
        return;
    }
    nlohmann::json         root;
    erhe::asset_store::Key hash;
    if (std::string error = read_geometry_group_file(m_path, root, hash); !error.empty()) {
        fail(std::move(error), saved);
        return;
    }
    if (std::string refusal = read_geometry_group_interface(root, definition); !refusal.empty()) {
        fail(fmt::format("group asset '{}': {}", m_path, refusal), saved);
        return;
    }
    std::set<std::string> names;
    collect_geometry_group_material_names(root, names);
    m_definition_materials.assign(names.begin(), names.end());
    read_label(root);
    apply_definition(std::move(definition), saved);
}

void Group_node::apply_definition(Geometry_group_interface&& definition, const nlohmann::json* const saved)
{
    const std::string source = m_entry ? m_entry->name : m_path;
    if (saved != nullptr) {
        Geometry_group_interface saved_pins;
        if (!read_saved_geometry_group_interface(*saved, saved_pins)) {
            fail(fmt::format("group '{}': the saved interface is malformed", source), nullptr);
            return;
        }
        if (!has_same_pins(saved_pins, definition)) {
            fail(fmt::format("group '{}' has {}, the node was saved with {}", source, describe_pins(definition), describe_pins(saved_pins)), saved);
            return;
        }
    }
    if (!has_same_pins(m_group_pins, definition)) {
        if (has_links()) {
            fail(fmt::format("group '{}' has {}, the linked node has {}", source, describe_pins(definition), describe_pins(m_group_pins)), saved);
            return;
        }
        m_group_pins = std::move(definition);
        rebuild_pins();
    } else {
        m_group_pins = std::move(definition); // the defaults
    }
    m_definition_error.clear();
    prune_values();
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

void Group_node::fail(std::string&& error, const nlohmann::json* const saved)
{
    m_definition_error = std::move(error);
    log_graph_editor->warn("Group node: {}", m_definition_error);
    take_saved_pins(saved);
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

void Group_node::on_removed_from_graph()
{
    Geometry_graph_node::on_removed_from_graph();
    // Release internal side effects (an output node inside the asset
    // owns a scene mesh) and force a reload when re-inserted (undo).
    unload_subgraph();
    m_materials.clear();
}

void Group_node::unload_subgraph()
{
    for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph_nodes) {
        m_subgraph.unregister_node(node.get());
        node->on_removed_from_graph();
    }
    m_subgraph_nodes.clear();
    m_input_nodes.clear();
    m_output_nodes.clear();
    m_loaded_pins = Geometry_group_interface{};
    m_loaded_hash.reset();
    m_load_attempted = false;
}

auto Group_node::load_subgraph() -> std::string
{
    // A file is read again here: an edited file reaches the instance at its next evaluation.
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
        if (file_root.contains("groups")) {
            if (std::string refusal = groups.read_json(file_root["groups"], get_geometry_group_lookup()); !refusal.empty()) {
                return fmt::format("group asset '{}': {}", m_path, refusal);
            }
        }
    }
    const nlohmann::json& root   = m_entry ? m_entry->asset : file_root;
    const std::string     source = m_entry ? fmt::format("group '{}'", m_entry->name) : fmt::format("group asset '{}'", m_path);
    if (std::string refusal = read_geometry_group_interface(root, m_loaded_pins); !refusal.empty()) {
        return fmt::format("{}: {}", source, refusal);
    }
    if (!has_same_pins(m_loaded_pins, m_group_pins)) {
        return fmt::format("{} now has {}, the node has {}; set its path again", source, describe_pins(m_loaded_pins), describe_pins(m_group_pins));
    }
    if (count_instantiated_nodes(node_type_names(root), groups) > embedded_group_max_instantiated_nodes) {
        return fmt::format("{} instantiates more than {} nodes", source, embedded_group_max_instantiated_nodes);
    }

    for (const nlohmann::json& node_json : root["nodes"]) {
        const std::string    type_name  = node_json["type"].get<std::string>();
        const nlohmann::json parameters = (node_json.contains("parameters") && node_json["parameters"].is_object()) ? node_json["parameters"] : nlohmann::json::object();
        const std::shared_ptr<Geometry_graph_node> node = make_saved_geometry_graph_node(m_context, groups, type_name, parameters);
        if (!node) {
            return fmt::format("{}: unknown node type '{}'", source, type_name);
        }
        node->read_parameters(parameters);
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

    for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph_nodes) {
        if (Group_input_node* input = dynamic_cast<Group_input_node*>(node.get()); input != nullptr) {
            m_input_nodes.push_back(input);
        } else if (Group_output_node* output = dynamic_cast<Group_output_node*>(node.get()); output != nullptr) {
            m_output_nodes.push_back(output);
        }
    }
    // The order sort_geometry_group_pins() gave m_loaded_pins.
    const auto by_order = [](const Group_interface_node* lhs, const Group_interface_node* rhs) { return lhs->get_group_pin().order < rhs->get_group_pin().order; };
    std::stable_sort(m_input_nodes .begin(), m_input_nodes .end(), by_order);
    std::stable_sort(m_output_nodes.begin(), m_output_nodes.end(), by_order);
    if (m_output_nodes.empty()) {
        log_graph_editor->warn("Group node: {} has no Group Output node; the group produces no output", source);
    }
    m_loaded_hash = hash;
    log_graph_editor->info("Group node: loaded {} ({} nodes)", source, node_count);
    return {};
}

void Group_node::ensure_loaded()
{
    if (m_load_attempted) {
        return;
    }
    unload_subgraph();
    m_load_attempted = true;
    if (!m_definition_error.empty() || (!m_entry && m_path.empty())) {
        return;
    }
    std::string error;
    try {
        error = load_subgraph();
    } catch (const nlohmann::json::exception& exception) {
        error = fmt::format("invalid group asset '{}': {}", m_entry ? m_entry->name : m_path, exception.what());
    }
    if (error.empty()) {
        return;
    }
    log_graph_editor->warn("Group node: {}", error);
    unload_subgraph();
    m_evaluation_error = std::move(error);
    m_load_attempted   = true; // the failure stands until the definition is set again
}

auto Group_node::make_shadow() const -> std::shared_ptr<Group_node>
{
    std::shared_ptr<Group_node> shadow = std::make_shared<Group_node>(m_context);
    shadow->set_factory_type_name(get_factory_type_name());
    shadow->m_path             = m_path;
    shadow->m_entry            = m_entry;
    shadow->m_entry_missing    = m_entry_missing;
    shadow->m_group_pins       = m_group_pins;
    shadow->m_values           = m_values;
    shadow->m_definition_error = m_definition_error;
    shadow->m_materials        = m_materials;
    shadow->rebuild_pins();
    return shadow;
}

auto Group_node::prepare_bake_key(const int depth) -> std::optional<erhe::asset_store::Key>
{
    m_prepared_bake_key.reset();
    if (depth < max_group_evaluation_depth) {
        ensure_loaded();
        if (m_loaded_hash.has_value() && !m_output_nodes.empty()) {
            erhe::asset_store::Key_builder builder{erhe::asset_store::Item_kind::graph_mesh_bake};
            builder.add_format_stamp("geometry group");
            builder.add_content_hash(*m_loaded_hash);
            bool keyed = true;
            for (std::size_t i = 0, end = m_loaded_pins.inputs.size(); i < end; ++i) {
                // The key has no field for a material, as a material node has none.
                const Geometry_group_pin& pin = m_loaded_pins.inputs[i];
                if (
                    (pin.key == Geometry_pin_key::material) &&
                    get_input_pins().at(i).get_links().empty() &&
                    !get_input_value(pin).get_ref<const std::string&>().empty()
                ) {
                    keyed = false;
                }
            }
            for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph_nodes) {
                Group_node* group = dynamic_cast<Group_node*>(node.get());
                if (group != nullptr) {
                    const std::optional<erhe::asset_store::Key> nested = group->prepare_bake_key(depth + 1);
                    if (nested.has_value()) {
                        builder.add_key(*nested);
                    } else {
                        keyed = false;
                    }
                } else if (
                    (dynamic_cast<const Group_interface_node*>(node.get()) == nullptr) &&
                    (node->is_scene_output() || !is_self_contained_graph_mesh_node(*node))
                ) {
                    keyed = false;
                }
            }
            if (keyed) {
                m_prepared_bake_key = builder.finish();
            }
        }
    }
    if (m_prepared_bake_key != m_evaluated_bake_key) {
        mark_dirty();
    }
    return m_prepared_bake_key;
}

void Group_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    ensure_loaded();
    m_evaluated_bake_key = m_prepared_bake_key;
    m_has_sdf_raymarch = false;
    for (std::size_t slot = 0, end = get_output_pins().size(); slot < end; ++slot) {
        set_output(slot, Geometry_payload{});
    }
    if (m_subgraph_nodes.empty()) {
        return;
    }
    m_evaluation_error.clear();
    if (g_group_evaluation_depth >= max_group_evaluation_depth) {
        m_evaluation_error = fmt::format(
            "group nesting depth exceeds {} (reference cycle?); '{}' evaluates to empty", max_group_evaluation_depth, m_entry ? m_entry->name : m_path
        );
        log_graph_editor->warn("Group node: {}", m_evaluation_error);
        return;
    }
    ++g_group_evaluation_depth;
    const erhe::defer::Defer depth_scope{[] { --g_group_evaluation_depth; }};

    for (std::size_t slot = 0, end = m_input_nodes.size(); slot < end; ++slot) {
        const Geometry_group_pin& pin        = m_loaded_pins.inputs[slot];
        const bool                uses_value = get_input_pins().at(slot).get_links().empty() && is_geometry_group_value_type(pin.key);
        m_input_nodes[slot]->set_group_value(uses_value ? make_geometry_group_payload(pin.key, get_input_value(pin), m_materials) : get_input(slot));
    }
    m_subgraph.sort();
    for (erhe::graph::Node* node : m_subgraph.get_nodes()) {
        Geometry_graph_node* geometry_graph_node = dynamic_cast<Geometry_graph_node*>(node);
        if (geometry_graph_node != nullptr) {
            Group_node* nested_group = dynamic_cast<Group_node*>(geometry_graph_node);
            if (nested_group != nullptr) {
                nested_group->m_materials = m_materials;
            }
            geometry_graph_node->evaluate(m_subgraph);
            geometry_graph_node->clear_dirty();
            if ((dynamic_cast<const Sdf_raymarch_node*>(geometry_graph_node) != nullptr) || ((nested_group != nullptr) && nested_group->has_sdf_raymarch())) {
                m_has_sdf_raymarch = true;
            }
            if ((nested_group != nullptr) && m_evaluation_error.empty()) {
                m_evaluation_error = nested_group->m_definition_error.empty() ? nested_group->m_evaluation_error : nested_group->m_definition_error;
            }
        }
    }
    for (std::size_t slot = 0, end = m_output_nodes.size(); slot < end; ++slot) {
        set_output(slot, m_output_nodes[slot]->get_input(0));
    }
}

void Group_node::adopt_subgraph_outputs(Group_node& shadow, const int depth)
{
    if (depth >= max_group_evaluation_depth) {
        return;
    }
    if (shadow.m_subgraph_nodes.empty()) {
        return; // shadow never evaluated (clean at snapshot) or failed to load
    }
    if ((m_path != shadow.m_path) || (m_entry != shadow.m_entry)) {
        return; // definition changed between snapshot and finish; a re-evaluation is already pending
    }
    ensure_loaded();
    if (m_loaded_hash != shadow.m_loaded_hash) {
        return; // as above, for the file's content
    }
    for (std::size_t i = 0, end = m_subgraph_nodes.size(); i < end; ++i) {
        Geometry_graph_node* live_node   = m_subgraph_nodes[i].get();
        Geometry_graph_node* shadow_node = shadow.m_subgraph_nodes[i].get();
        Geometry_output_node* live_output   = dynamic_cast<Geometry_output_node*>(live_node);
        Geometry_output_node* shadow_output = dynamic_cast<Geometry_output_node*>(shadow_node);
        if ((live_output != nullptr) && (shadow_output != nullptr)) {
            live_output->take_evaluated(*shadow_output);
            live_output->apply_evaluated_to_scene();
            continue;
        }
        Group_node* live_group   = dynamic_cast<Group_node*>(live_node);
        Group_node* shadow_group = dynamic_cast<Group_node*>(shadow_node);
        if ((live_group != nullptr) && (shadow_group != nullptr)) {
            live_group->adopt_subgraph_outputs(*shadow_group, depth + 1);
        }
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
            mark_dirty();
        }
    }
    if (m_subgraph_nodes.empty()) {
        graph_text_line();
        ImGui::TextUnformatted("(no group loaded)");
    } else {
        graph_text_line();
        ImGui::Text("Nodes: %zu", m_subgraph_nodes.size());
    }
    for (const std::string* const error : {&m_definition_error, &m_evaluation_error}) {
        if (!error->empty()) {
            graph_text_line();
            ImGui::TextColored(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, "%s", error->c_str());
        }
    }
    if (m_has_sdf_raymarch) {
        graph_text_line();
        ImGui::TextColored(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, "%s", c_sdf_raymarch_text);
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
    std::set<std::string> names{m_definition_materials.begin(), m_definition_materials.end()};
    for (const Geometry_group_pin& pin : m_group_pins.inputs) {
        if (pin.key == Geometry_pin_key::material) {
            const nlohmann::json& value = get_input_value(pin);
            if (value.is_string()) { // null: a failed node, whose saved pins have no default
                names.insert(value.get<std::string>());
            }
        }
    }
    resolve_group_materials(*this, names, m_materials);
}

void Group_node::capture_evaluation_state(const Geometry_graph_node& live_node)
{
    m_evaluated_bake_key = static_cast<const Group_node&>(live_node).m_evaluated_bake_key;
}

void Group_node::take_evaluation_state(const Geometry_graph_node& from)
{
    const Group_node& shadow = static_cast<const Group_node&>(from);
    m_evaluated_bake_key = shadow.m_evaluated_bake_key;
    m_has_sdf_raymarch   = shadow.m_has_sdf_raymarch;
    m_evaluation_error   = shadow.m_evaluation_error;
}

auto Group_node::has_sdf_raymarch() const -> bool
{
    return m_has_sdf_raymarch;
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

auto Group_node::get_evaluation_error() const -> const std::string&
{
    return m_evaluation_error;
}

auto Group_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    if (!m_definition_error.empty()) {
        warnings.push_back(m_definition_error);
    }
    if (!m_evaluation_error.empty()) {
        warnings.push_back(m_evaluation_error);
    }
    if (m_has_sdf_raymarch) {
        warnings.emplace_back(c_sdf_raymarch_text);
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
    if (has_path) {
        m_path      = in["path"].get<std::string>();
        m_path_edit = m_path;
    }
    if (has_path || (saved != nullptr)) {
        load_definition(saved);
    } else if (m_definition_error.empty() && (m_entry || !m_path.empty())) {
        prune_values();
    }
    mark_dirty();
}

}
