#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/for_each_index_node.hpp"
#include "geometry_graph/nodes/group_value.hpp"
#include "geometry_graph/nodes/shape_output_node.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include "app_context.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "editor_log.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/geometry_graph_snapshot.hpp"
#include "geometry_graph/geometry_graph_services.hpp"
#include "geometry_graph/geometry_graph_window.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/geometry_group_edit.hpp"
#include "geometry_graph/graph_mesh_serialization.hpp"
#include "graph_editor/graph_serialization.hpp"
#include "graph_editor/json_number.hpp"
#include "level/kit_graph_shape.hpp"
#include "level/kit_part_list.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_verify/verify.hpp"

#include <geogram/mesh/mesh.h>

#include <fmt/format.h>
#include <fmt/ranges.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <array>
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
void resolve_group_materials(const App_context& context, const Geometry_graph_node& node, const std::set<std::string>& names, Geometry_group_materials& out_materials)
{
    out_materials.clear();
    if (names.empty() || (context.geometry_graph_services == nullptr)) {
        return;
    }
    const std::vector<std::shared_ptr<erhe::primitive::Material>>* const materials = context.geometry_graph_services->get_materials(node);
    if (materials == nullptr) {
        return;
    }
    for (const std::shared_ptr<erhe::primitive::Material>& material : *materials) {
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

constexpr const char* c_for_each_key = "for_each";

[[nodiscard]] auto get_default_name(const Group_run run) -> const char*
{
    return (run == Group_run::for_each_index) ? "For Each Part" : "Group";
}

// Null: a group with those pins can run once per index.
[[nodiscard]] auto refuse_for_each(const Geometry_group_interface& pins) -> const char*
{
    const auto is_count = [](const Geometry_group_pin& pin) { return (pin.name == c_for_each_count_input) && (pin.key == Geometry_pin_key::int_value); };
    if (std::ranges::none_of(pins.inputs, is_count)) {
        return "a group that runs once per index needs an int input 'count'";
    }
    const auto is_part = [](const Geometry_group_pin& pin) { return pin.key == Geometry_pin_key::part; };
    if (pins.outputs.empty() || !std::ranges::all_of(pins.outputs, is_part)) {
        return "a group that runs once per index has outputs of the type part alone, which are joined";
    }
    return nullptr;
}

constexpr const char* c_unsaved_edits = "The group holds edits that are not saved in its definition";

// Puts the groups around a live group into the loading state, unless a load in progress on this thread has them.
void begin_enclosing_load(const Group_node& node, std::optional<Loading_scope>& out_scope)
{
    if (!t_loading.chain.empty()) {
        return;
    }
    std::vector<Loading_group> enclosing;
    const Group_node*          outermost = &node;
    for (const Group_node* group = as_group(node.get_enclosing_group()); group != nullptr; group = as_group(group->get_enclosing_group())) {
        enclosing.push_back(Loading_group{
            .name     = group->is_entry_instance() ? group->get_factory_type_name() : group->get_path(),
            .file_key = group->is_entry_instance() ? std::string{} : make_geometry_group_file_key(group->get_path())
        });
        outermost = group;
    }
    if (!enclosing.empty()) {
        std::reverse(enclosing.begin(), enclosing.end());
        out_scope.emplace(std::move(enclosing), count_nodes(outermost->get_subgraph_nodes()) - count_nodes(node.get_subgraph_nodes()));
    }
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
        make_input_pin(m_pin.key, geometry_pin_type_name(m_pin.key), m_pin.key == Geometry_pin_key::part); // parts join, as at a shape_output
    }
}

// An input that can take its value from the seed has a pin for the link from the input 'seed'.
void Group_interface_node::update_seed_pin()
{
    if (m_direction != Geometry_group_direction::input) {
        return;
    }
    const bool has_pin = !get_input_pins().empty();
    if (m_pin.parameter.derive.has_value() && !has_pin) {
        make_input_pin(Geometry_pin_key::kit_seed, "seed");
    } else if (!m_pin.parameter.derive.has_value() && has_pin) {
        clear_input_pins();
    }
}

auto Group_interface_node::get_group_pin() const -> const Geometry_group_pin&
{
    return m_pin;
}

auto Group_interface_node::get_direction() const -> Geometry_group_direction
{
    return m_direction;
}

void Group_interface_node::imgui()
{
    pin_imgui();
    edit_refusal_imgui();
}

void Group_interface_node::pin_imgui()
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
        const std::vector<std::string>& type_names = get_geometry_group_pin_type_names();
        int type_index = static_cast<int>(std::ranges::find(type_names, geometry_pin_type_name(m_pin.key)) - type_names.begin());
        graph_parameter_row("Type");
        if (imgui_enum_combo("type", type_index, type_names, content_scale())) {
            read_parameters(nlohmann::json{{"type", type_names.at(static_cast<std::size_t>(type_index))}});
        }
    }
    graph_parameter_row("Order");
    if (ImGui::DragInt("##order", &m_pin.order, 0.1f)) {
        mark_dirty();
    }
}

void Group_interface_node::edit_refusal_imgui()
{
    if (!m_edit_refusal.empty()) {
        graph_wrapped_text(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, m_edit_refusal.c_str());
    }
}

// A change of the node or of a link to it, which may be what the refusal asks for.
void Group_interface_node::on_dirty()
{
    m_edit_refusal.clear();
    Geometry_graph_node::on_dirty();
}

void Group_interface_node::write_parameters(nlohmann::json& out) const
{
    write_geometry_group_pin(m_pin, out);
}

auto Group_interface_node::apply_parameters(const nlohmann::json& in, Geometry_group_pin& out_pin) const -> std::string
{
    // What write_parameters() writes is the whole state: an undo also removes optional fields.
    const std::optional<std::size_t> whole_key = (in.contains("name") && in.contains("order") && in.contains("type") && in["type"].is_string())
        ? geometry_group_pin_key_from_type_name(in["type"].get_ref<const std::string&>())
        : std::nullopt;
    const bool is_whole = whole_key.has_value() && (
        in.contains("default") || (m_direction == Geometry_group_direction::output) || !is_geometry_group_value_type(whole_key.value())
    );
    nlohmann::json merged = nlohmann::json::object();
    if (!is_whole) {
        write_parameters(merged);
        if (in.contains("type") && (in["type"] != merged["type"])) {
            merged.erase("default"); // of the old type, as is a range
            for (const std::string& key : get_geometry_group_parameter_keys()) {
                if (key != "description") {
                    merged.erase(key);
                }
            }
        }
    }
    merged.update(in);
    if (std::string refusal = read_geometry_group_pin(merged, m_direction, out_pin); !refusal.empty()) {
        return refusal;
    }
    if ((out_pin.key != m_pin.key) && has_links()) {
        return "the type of a linked interface node cannot change; disconnect it first";
    }
    const bool has_seed_link = (m_direction == Geometry_group_direction::input) && !get_input_pins().empty() && !get_input_pins()[0].get_links().empty();
    if (has_seed_link && !out_pin.parameter.derive.has_value()) {
        return "the seed is linked; disconnect it first";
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
    if (std::string refusal = apply_parameters(in, pin); !refusal.empty()) {
        log_graph_editor->warn("{} node: {}; its parameters stay as they were", get_name(), refusal);
        m_edit_refusal = fmt::format("Not changed: {}", refusal);
        return;
    }
    const bool is_retyped = (pin.key != m_pin.key);
    m_pin       = std::move(pin);
    m_name_edit = m_pin.name;
    if (is_retyped) {
        rebuild_pin();
    }
    update_seed_pin();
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

void Group_input_node::imgui()
{
    node_imgui();
    edit_refusal_imgui();
}

void Group_input_node::node_imgui()
{
    pin_imgui();
    default_imgui();
    if (!get_input_pins().empty()) {
        graph_input_row(get_input_pins()[0], get_input_pins()[0].get_links().empty() ? "not linked" : "gives a random value");
    }
}

void Group_input_node::properties_widgets()
{
    node_imgui();
    parameter_imgui();
    edit_refusal_imgui();
}

void Group_input_node::read_parameters(const nlohmann::json& in)
{
    Group_interface_node::read_parameters(in);
    const Geometry_group_parameter& parameter = get_group_pin().parameter;
    m_description_edit = parameter.description;
    m_labels_edit      = fmt::format("{}", fmt::join(parameter.labels, ", "));
}

void Group_input_node::edit_parameters(const nlohmann::json& in)
{
    read_parameters(in);
    m_parameter_edit_in_progress = true; // also when an evaluation of the node waited
}

namespace {

[[nodiscard]] auto range_json(const std::size_t key, const double min_value, const double max_value) -> nlohmann::json
{
    return (key == Geometry_pin_key::int_value)
        ? nlohmann::json{{"min", static_cast<int>(min_value)}, {"max", static_cast<int>(max_value)}}
        : nlohmann::json{{"min", min_value}, {"max", max_value}};
}

// The two ends of a range in one row; returns their keys with new values on a change.
[[nodiscard]] auto range_imgui(const std::size_t key, const Geometry_group_parameter::Range& range) -> std::optional<nlohmann::json>
{
    if (key == Geometry_pin_key::int_value) {
        std::array<int, 2> ends{static_cast<int>(range.min_value), static_cast<int>(range.max_value)};
        return ImGui::DragInt2("##range", ends.data(), 0.1f) ? std::optional<nlohmann::json>{range_json(key, ends[0], std::max(ends[0], ends[1]))} : std::nullopt;
    }
    std::array<float, 2> ends{static_cast<float>(range.min_value), static_cast<float>(range.max_value)};
    return ImGui::DragFloat2("##range", ends.data(), 0.01f) ? std::optional<nlohmann::json>{range_json(key, ends[0], std::max(ends[0], ends[1]))} : std::nullopt;
}

} // anonymous namespace

void Group_input_node::parameter_imgui()
{
    const std::size_t               key       = get_group_pin().key;
    const Geometry_group_parameter& parameter = get_group_pin().parameter;
    graph_parameter_row("Description");
    ImGui::InputText("##description", &m_description_edit);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        edit_parameters(nlohmann::json{{"description", m_description_edit}});
    }
    if ((key != Geometry_pin_key::float_value) && (key != Geometry_pin_key::int_value)) {
        return;
    }
    constexpr const char* c_units[] = {"Meters", "Degrees", "Count", "Ratio", "None"};
    int unit = static_cast<int>(parameter.unit);
    graph_parameter_row("Unit");
    if (imgui_enum_combo("unit", unit, c_units, IM_ARRAYSIZE(c_units), content_scale())) {
        edit_parameters(nlohmann::json{{"unit", c_str(static_cast<Kit_unit>(unit))}});
    }
    if (key == Geometry_pin_key::int_value) {
        graph_parameter_row("Labels");
        ImGui::InputText("##labels", &m_labels_edit);
        ImGui::SetItemTooltip("%s", "The names of the values from 0, with commas between them");
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            edit_parameters(make_geometry_group_label_edit(parameter, m_labels_edit));
        }
    } else {
        constexpr const char* c_scales[] = {"Meters", "Modules", "Wall heights"};
        int scale = static_cast<int>(parameter.default_scale);
        graph_parameter_row("Default in");
        if (imgui_enum_combo("default scale", scale, c_scales, IM_ARRAYSIZE(c_scales), content_scale())) {
            edit_parameters(nlohmann::json{{"default_scale", c_str(static_cast<Kit_default_scale>(scale))}});
        }
    }
    if (parameter.labels.empty()) {
        bool has_range = parameter.range.has_value();
        graph_parameter_row("Has range");
        if (ImGui::Checkbox("##has_range", &has_range)) {
            edit_parameters(has_range ? range_json(key, 0.0, 1.0) : nlohmann::json{{"min", nullptr}, {"max", nullptr}});
        }
        if (parameter.range.has_value()) {
            graph_parameter_row("Range");
            if (const std::optional<nlohmann::json> range = range_imgui(key, parameter.range.value()); range.has_value()) {
                edit_parameters(range.value());
            }
        }
    }
    derive_imgui();
    if ((key == Geometry_pin_key::float_value) || !parameter.labels.empty()) {
        bool leaves_out = (parameter.text_presence == Kit_text_presence::unless_default);
        graph_parameter_row("Save if changed");
        if (ImGui::Checkbox("##text", &leaves_out)) {
            edit_parameters(nlohmann::json{{"text", leaves_out ? nlohmann::json{"unless_default"} : nlohmann::json{}}});
        }
        ImGui::SetItemTooltip("%s", "The text of a kit piece names the parameter only when it is not at its default");
    }
}

// How a level kit piece takes the value from its seed.
void Group_input_node::derive_imgui()
{
    const std::size_t               key       = get_group_pin().key;
    const Geometry_group_parameter& parameter = get_group_pin().parameter;
    nlohmann::json written = nlohmann::json::object();
    write_geometry_group_parameter(parameter, key, written);
    ImGui::PushID("derive");
    bool is_derivable = parameter.derive.has_value();
    graph_parameter_row("From seed");
    if (ImGui::Checkbox("##is_derivable", &is_derivable)) {
        const Geometry_group_parameter::Range range = parameter.range.value_or(Geometry_group_parameter::Range{0.0, 1.0});
        const nlohmann::json rule = !parameter.labels.empty() ? nlohmann::json::object() : range_json(key, range.min_value, range.max_value);
        edit_parameters(nlohmann::json{{"derive", is_derivable ? rule : nlohmann::json{}}});
    } else if (is_derivable) {
        nlohmann::json rule       = written["derive"];
        bool           is_changed = false;
        if (parameter.derive->range.has_value()) {
            graph_parameter_row("Seed range");
            if (const std::optional<nlohmann::json> range = range_imgui(key, parameter.derive->range.value()); range.has_value()) {
                rule.update(range.value());
                is_changed = true;
            }
        }
        if (key == Geometry_pin_key::float_value) {
            float step = static_cast<float>(parameter.derive->step);
            graph_parameter_row("Seed step");
            if (ImGui::DragFloat("##step", &step, 0.01f, 0.0f, 100.0f)) {
                rule["step"] = std::max(step, 0.0f);
                is_changed   = true;
            }
        }
        bool by_default = (parameter.derive->default_source == Kit_value_source::seed);
        graph_parameter_row("Seed by default");
        if (ImGui::Checkbox("##by_default", &by_default)) {
            rule["by_default"] = by_default;
            is_changed         = true;
        }
        if (is_changed) {
            edit_parameters(nlohmann::json{{"derive", rule}});
        }
    }
    ImGui::PopID();
}

void Group_input_node::default_imgui()
{
    const Geometry_group_pin& pin = get_group_pin();
    if (is_geometry_group_value_type(pin.key)) {
        graph_parameter_row("Default");
        if (const std::optional<nlohmann::json> value = group_value_imgui(m_context, *this, pin, pin.default_value); value.has_value()) {
            edit_parameters(nlohmann::json{{"default", value.value()}});
        }
    }
    graph_text_line();
    group_payload_imgui("Value: ", pin, get_output(0)); // in an entered group what its instance hands in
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
    resolve_group_materials(m_context, *this, names, m_materials);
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
    find_index_nodes();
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

void Geometry_group_subgraph::find_index_nodes()
{
    index_nodes.clear();
    for (const std::shared_ptr<Geometry_graph_node>& node : nodes) {
        if (For_each_index_node* const index_node = dynamic_cast<For_each_index_node*>(node.get()); index_node != nullptr) {
            index_nodes.push_back(index_node);
        }
    }
}

void Geometry_group_subgraph::map_interface(const Geometry_group_interface& pins)
{
    const auto map = [this](const std::vector<Geometry_group_pin>& direction_pins, const Geometry_group_direction direction, std::vector<std::optional<std::size_t>>& out) {
        out.assign(direction_pins.size(), std::nullopt);
        for (std::size_t slot = 0, slot_end = direction_pins.size(); slot < slot_end; ++slot) {
            for (std::size_t i = 0, end = nodes.size(); (i < end) && !out[slot].has_value(); ++i) {
                const Group_interface_node* const node = dynamic_cast<const Group_interface_node*>(nodes[i].get());
                if (
                    (node != nullptr) && (node->get_direction() == direction) &&
                    (node->get_group_pin().name == direction_pins[slot].name) && (node->get_group_pin().key == direction_pins[slot].key)
                ) {
                    out[slot] = i;
                }
            }
        }
    };
    map(pins.inputs,  Geometry_group_direction::input,  input_nodes);
    map(pins.outputs, Geometry_group_direction::output, output_nodes);
    // The mesh of a shape that no group_output gives.
    for (std::size_t slot = 0, slot_end = pins.outputs.size(); slot < slot_end; ++slot) {
        const Geometry_group_pin& pin = pins.outputs[slot];
        if (output_nodes[slot].has_value() || (pin.name != c_shape_mesh_output) || (pin.key != Geometry_pin_key::geometry)) {
            continue;
        }
        for (std::size_t i = 0, end = nodes.size(); (i < end) && !output_nodes[slot].has_value(); ++i) {
            if (dynamic_cast<const Shape_output_node*>(nodes[i].get()) != nullptr) {
                output_nodes[slot] = i;
            }
        }
    }
}

auto make_group_edit_filter(const std::shared_ptr<Group_edit_scope>& scope) -> Edit_filter
{
    return [scope](const erhe::Item_base& item) -> bool {
        const Geometry_graph_node* const node = dynamic_cast<const Geometry_graph_node*>(&item);
        return (node != nullptr) && (node->get_edit_scope() == scope);
    };
}

// Group_node

Group_node::Group_node(App_context& context, const Group_run run)
    : Geometry_graph_node{get_default_name(run)}
    , m_context          {context}
    , m_save_serial      {get_geometry_group_save_serial()}
    , m_subgraph         {std::make_unique<Geometry_group_subgraph>()}
    , m_run              {run}
{
    // Until a definition is set: one geometry in, one geometry out, or the count and the parts.
    if (run == Group_run::for_each_index) {
        m_group_pins.inputs .push_back(Geometry_group_pin{.name = std::string{c_for_each_count_input}, .key = Geometry_pin_key::int_value, .default_value = 1});
        m_group_pins.outputs.push_back(Geometry_group_pin{.name = "part", .key = Geometry_pin_key::part});
    } else {
        m_group_pins.inputs .push_back(Geometry_group_pin{.name = "in"});
        m_group_pins.outputs.push_back(Geometry_group_pin{.name = "out"});
    }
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
    close_edits();
    m_path          = definition.path;
    m_path_edit     = m_path;
    m_entry         = definition.entry;
    m_entry_missing = false;
    set_factory_type_name(m_entry ? m_entry->name : std::string{(m_run == Group_run::for_each_index) ? c_for_each_part_node_type : c_group_node_type});
    load_definition(nullptr, Pin_fit::rebind, definition.file);
    if (m_entry && !m_label.empty() && (get_name() == get_default_name(m_run))) {
        set_name(m_label); // unless it was named by hand
    }
    forget_changed_definition();
    update_committed_parameters();
    note_groups_changed();
    if (definition.file && is_geometry_group_file_saved_since(m_path, definition.file->save_serial)) {
        m_reload_pending = true;
    }
}

void Group_node::switch_definition(const Geometry_group_definition& definition, const std::shared_ptr<Group_definition>& group_definition)
{
    const bool is_named_by_label = (get_name() == get_default_name(m_run)) || (!m_label.empty() && (get_name() == m_label));
    set_definition(definition);
    set_group_definition(group_definition);
    if (is_named_by_label) {
        set_name((m_entry && !m_label.empty()) ? m_label : std::string{get_default_name(m_run)});
    }
    update_enclosing_groups();
}

auto Group_node::get_current_definition() const -> Geometry_group_definition
{
    return Geometry_group_definition{.path = m_path, .entry = (m_entry && m_group_definition) ? m_group_definition->entry : m_entry, .file = {}};
}

auto Group_node::retry_definition() -> std::string
{
    return m_outdated_reason.empty() ? std::string{} : replace_definition(get_current_definition(), Lost_link_policy::keep_definition);
}

auto Group_node::find_blocking_links(std::vector<erhe::graph::Link*>& out_links) -> std::string
{
    out_links.clear();
    Group_node probe{m_context};
    probe.set_enclosing_group(get_enclosing_group()); // what fails only in this group fails here too
    if (std::string refusal = probe.replace_definition(get_current_definition(), Lost_link_policy::keep_definition); !refusal.empty()) {
        return refusal;
    }
    const auto collect = [&out_links](const etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins, const std::vector<Geometry_group_pin>& new_pins) {
        for (const erhe::graph::Pin& pin : pins) {
            if (!find_group_pin(new_pins, pin.get_name(), pin.get_key()).has_value()) {
                out_links.insert(out_links.end(), pin.get_links().begin(), pin.get_links().end());
            }
        }
    };
    collect(get_input_pins(),  probe.m_group_pins.inputs);
    collect(get_output_pins(), probe.m_group_pins.outputs);
    return {};
}

namespace {

// An outdated instance as it was while a link held it back.
class Group_pin_state final : public Graph_pin_state
{
public:
    Geometry_group_definition definition;
    nlohmann::json            values;
    std::string               outdated_reason;
};

} // anonymous namespace

auto Group_node::capture_pin_state() const -> std::shared_ptr<const Graph_pin_state>
{
    if (m_outdated_reason.empty()) {
        return {};
    }
    const std::shared_ptr<Group_pin_state> state = std::make_shared<Group_pin_state>();
    state->definition      = get_definition();
    state->values          = m_values;
    state->outdated_reason = m_outdated_reason;
    return state;
}

void Group_node::restore_pin_state(const Graph_pin_state& state)
{
    const Group_pin_state&                  held             = static_cast<const Group_pin_state&>(state);
    const std::shared_ptr<Group_definition> group_definition = m_group_definition; // the current one stays what the node is outdated of
    m_values = held.values;
    set_definition(held.definition);
    set_group_definition(group_definition);
    m_outdated_reason = held.outdated_reason;
    update_enclosing_groups();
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
    close_edits();
    m_path = path;
    set_group_definition({});
    load_definition(nullptr, Pin_fit::same); // reads the file also when the path is unchanged
}

void Group_node::load_definition(const nlohmann::json* const saved, const Pin_fit fit, const std::shared_ptr<const Geometry_group_file>& file)
{
    ERHE_VERIFY(!m_edit); // each caller closes it before it changes what the node is an instance of
    m_subgraph = std::make_unique<Geometry_group_subgraph>();
    m_file.reset();
    m_outdated_reason.clear();
    m_reload_pending = false;
    m_save_serial    = get_geometry_group_save_serial();
    ++m_definition_serial;
    mark_dirty();
    if (m_entry_missing) {
        take_saved_pins(saved);
        update_value_objects();
        return;
    }
    m_definition_error.clear();
    if (!m_entry && m_path.empty()) {
        m_label.clear();
        take_saved_pins(saved);
        update_value_objects();
        return;
    }
    Geometry_group_definition                definition{.path = m_path, .entry = m_entry, .file = file};
    std::unique_ptr<Geometry_group_subgraph> subgraph = std::make_unique<Geometry_group_subgraph>();
    Geometry_group_interface                 pins;
    const std::size_t                        node_count = t_loading.node_count;
    {
        std::optional<Loading_scope> enclosing_scope;
        begin_enclosing_load(*this, enclosing_scope);
        m_definition_error = build_checked_subgraph(definition, *subgraph, pins, m_label);
    }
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
    update_value_objects();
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
    close_edits();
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
        std::optional<Loading_scope> enclosing_scope;
        begin_enclosing_load(*this, enclosing_scope);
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
    forget_changed_definition();
    mark_dirty(); // and the enclosing groups
    update_committed_parameters();
    update_enclosing_groups();
    note_groups_changed();
    return {};
}

void Group_node::note_groups_changed()
{
    if (get_owning_graph_mesh()) {
        m_context.geometry_graph_services->note_groups_changed();
    }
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
    std::vector<erhe::graph::Link*> lost;
    const auto find_new_slots = [&lost](etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& old_pins, const std::vector<Geometry_group_pin>& new_pins) -> New_slots {
        New_slots new_slots;
        for (erhe::graph::Pin& pin : old_pins) {
            new_slots.push_back(find_group_pin(new_pins, pin.get_name(), pin.get_key()));
            if (!new_slots.back().has_value()) {
                lost.insert(lost.end(), pin.get_links().begin(), pin.get_links().end());
            }
        }
        return new_slots;
    };
    const New_slots input_slots  = find_new_slots(get_input_pins(),  pins.inputs);
    const New_slots output_slots = find_new_slots(get_output_pins(), pins.outputs);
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
    m_group_pins = std::move(pins);
    remake_pins(input_slots, output_slots, [this]() { rebuild_pins(); });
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
            continue;
        }
        const std::vector<std::unique_ptr<Group_value>>::const_iterator object = std::ranges::find_if( // of the input that went
            m_value_objects, [&i](const std::unique_ptr<Group_value>& value) { return value->is_present() && (value->get_name() == i.key()); }
        );
        if (object != m_value_objects.end()) {
            const std::size_t key = (*object)->get_key();
            std::erase_if(m_held_values, [&i, key](const Held_value& held) { return (held.name == i.key()) && (held.key == key); });
            m_held_values.push_back(Held_value{.name = i.key(), .key = key, .value = i.value()});
        }
        log_graph_editor->warn("Group node '{}': the group has no value input '{}' that takes {}; the instance has no such value now", get_name(), i.key(), i.value().dump());
    }
    std::erase_if(m_held_values, [this, &kept](const Held_value& held) {
        if (!find_group_pin(m_group_pins.inputs, held.name, held.key).has_value()) {
            return false;
        }
        if (!kept.contains(held.name)) {
            kept[held.name] = held.value;
        }
        return true;
    });
    m_values = std::move(kept);
    update_value_objects();
}

void Group_node::update_value_objects()
{
    for (const std::unique_ptr<Group_value>& object : m_value_objects) {
        object->set_absent();
    }
    for (const Geometry_group_pin& pin : m_group_pins.inputs) {
        if (!is_geometry_group_value_type(pin.key)) {
            continue;
        }
        const auto                                               is_of_pin = [&pin](const std::unique_ptr<Group_value>& object) { return (object->get_name() == pin.name) && (object->get_key() == pin.key); };
        std::vector<std::unique_ptr<Group_value>>::const_iterator i        = std::ranges::find_if(m_value_objects, is_of_pin);
        if (i == m_value_objects.end()) {
            m_value_objects.push_back(std::make_unique<Group_value>(*this, pin.name, pin.key));
            i = std::prev(m_value_objects.end());
        }
        (*i)->set_parameter(pin.parameter);
        const nlohmann::json::const_iterator value = m_values.find(pin.name);
        // A failed instance keeps values it could not check.
        const bool has_value = (value != m_values.end()) && is_geometry_group_value(pin.key, *value);
        (*i)->take(has_value ? &*value : nullptr, pin.default_value);
    }
}

void Group_node::on_value_changed(const Group_value& value)
{
    if (const std::optional<nlohmann::json> json = value.get_json(); json.has_value()) {
        m_values[value.get_name()] = json.value();
    } else {
        m_values.erase(value.get_name());
    }
    mark_dirty();
    if (!m_parameter_edit_in_progress) {
        update_committed_parameters();
    }
}

auto Group_node::get_value_index(const std::size_t slot) const -> std::optional<std::size_t>
{
    const Geometry_group_pin& pin = m_group_pins.inputs.at(slot);
    for (std::size_t i = 0, end = m_value_objects.size(); i < end; ++i) {
        if ((m_value_objects[i]->get_name() == pin.name) && (m_value_objects[i]->get_key() == pin.key)) {
            return i;
        }
    }
    return {};
}

auto Group_node::get_property_sub_object_count() const -> std::size_t
{
    return m_value_objects.size();
}

auto Group_node::get_property_sub_object(const std::size_t index) -> erhe::property::Dependency_object*
{
    return ((index < m_value_objects.size()) && m_value_objects[index]->is_present()) ? m_value_objects[index].get() : nullptr;
}

auto Group_node::get_property_sub_object(const std::size_t index) const -> const erhe::property::Dependency_object*
{
    return ((index < m_value_objects.size()) && m_value_objects[index]->is_present()) ? m_value_objects[index].get() : nullptr;
}

auto Group_node::get_property_sub_object_label(const std::size_t index) const -> std::string
{
    return (index < m_value_objects.size()) ? m_value_objects[index]->get_name() : std::string{};
}

auto Group_node::get_input_value(const Geometry_group_pin& pin) const -> const nlohmann::json&
{
    const nlohmann::json::const_iterator value = m_values.find(pin.name);
    return (value != m_values.end()) ? *value : pin.default_value;
}

void Group_node::set_owner(const std::shared_ptr<IGeometry_graph_owner>& owner)
{
    Geometry_graph_node::set_owner(owner);
    note_groups_changed();
    for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph->nodes) {
        node->set_owner(owner);
    }
}

void Group_node::set_item_host(erhe::Item_host* const item_host)
{
    const bool arrives = (get_item_host() == nullptr) && (item_host != nullptr);
    Geometry_graph_node::set_item_host(item_host);
    // An undo brings the node or its graph back: a save of the file in between did not reach it.
    if (arrives && !holds_unsaved_edits() && is_geometry_group_file_saved_since(m_path, m_save_serial)) {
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
    note_groups_changed();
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
            if (std::string error = read_geometry_group_file(m_context, definition.path, *file); !error.empty()) {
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
        read_graph_node_layout(*node, node_json);
        node->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
        if (!t_loading.refusal.empty()) {
            return t_loading.refusal;
        }
        out_subgraph.nodes.push_back(node);
        out_subgraph.graph.register_node(node.get());
    }

    const int node_count = static_cast<int>(out_subgraph.nodes.size());
    const nlohmann::json links_json = root.value("links", nlohmann::json::array());
    for (const nlohmann::json& link_json : links_json) {
        const int         source_node = read_json_number(link_json, "source_node", -1);
        const std::size_t source_slot = read_json_number(link_json, "source_slot", std::size_t{0});
        const int         sink_node   = read_json_number(link_json, "sink_node",   -1);
        const std::size_t sink_slot   = read_json_number(link_json, "sink_slot",   std::size_t{0});
        if ((source_node < 0) || (source_node >= node_count) || (sink_node < 0) || (sink_node >= node_count)) {
            return fmt::format("{}: link node index out of range", source);
        }
        Geometry_graph_node* source_graph_node = out_subgraph.nodes[static_cast<std::size_t>(source_node)].get();
        Geometry_graph_node* sink_graph_node   = out_subgraph.nodes[static_cast<std::size_t>(sink_node)].get();
        if ((source_slot >= source_graph_node->get_output_pins().size()) || (sink_slot >= sink_graph_node->get_input_pins().size())) {
            return fmt::format("{}: link pin slot out of range", source);
        }
        erhe::graph::Link* const link = out_subgraph.graph.connect(&source_graph_node->get_output_pins().at(source_slot), &sink_graph_node->get_input_pins().at(sink_slot));
        if (link == nullptr) {
            return fmt::format("{}: link rejected (pin key mismatch or cycle)", source);
        }
        if (!read_graph_link_layout(*link, link_json)) {
            log_graph_editor->warn("Group node: {}: the mid points of a link are malformed and dropped", source);
        }
    }

    const std::shared_ptr<IGeometry_graph_owner> owner = get_owner();
    for (std::size_t i = 0, end = out_subgraph.nodes.size(); i < end; ++i) {
        Geometry_graph_node& node = *out_subgraph.nodes[i];
        node.set_enclosing_group(this);
        node.set_edit_scope(out_subgraph.edit_scope);
        node.set_owner(owner);
        if (Group_node* const group = as_group(&node); (group != nullptr) && group->m_reload_pending) {
            static_cast<void>(group->reload_definition(Lost_link_policy::keep_definition)); // its links are there now
            if (!t_loading.refusal.empty()) {
                return t_loading.refusal;
            }
        }
    }
    out_subgraph.update_derived_state();
    out_subgraph.map_interface(out_pins);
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
    shadow->m_run               = m_run;
    shadow->m_run_problem       = m_run_problem;
    shadow->m_run_count         = m_run_count;
    shadow->m_path              = m_path;
    shadow->m_entry             = m_entry;
    shadow->m_entry_missing     = m_entry_missing;
    shadow->m_group_pins        = m_group_pins;
    shadow->m_values            = m_values;
    shadow->m_materials         = m_materials;
    shadow->m_shape_lengths     = m_shape_lengths;
    shadow->m_definition_serial = m_definition_serial;
    subgraph.input_nodes        = m_subgraph->input_nodes;
    subgraph.output_nodes       = m_subgraph->output_nodes;
    subgraph.input_sources      = m_subgraph->input_sources;
    subgraph.run_outputs        = m_subgraph->run_outputs;
    shadow->m_makes_inner_previews = builds_inner_previews();
    shadow->rebuild_pins();
    make_evaluation_snapshot(m_context, m_subgraph->nodes, m_subgraph->graph, subgraph.graph, subgraph.nodes);
    subgraph.find_index_nodes();
    return shadow;
}

void Group_node::take_evaluation_state(const Geometry_graph_node& from)
{
    const Group_node& shadow = static_cast<const Group_node&>(from);
    m_subgraph->input_sources = shadow.m_subgraph->input_sources;
    m_subgraph->run_outputs   = shadow.m_subgraph->run_outputs;
    m_run_problem             = shadow.m_run_problem;
    m_run_count               = shadow.m_run_count;
    if (shadow.m_subgraph->graph.is_forced_full()) {
        m_subgraph->graph.mark_dirty(); // no index ran
    }
    for (std::size_t i = 0, end = shadow.m_subgraph->nodes.size(); i < end; ++i) {
        Geometry_graph_node&       shadow_node = *shadow.m_subgraph->nodes[i];
        Geometry_graph_node* const live_node   = find_live_node(m_subgraph->nodes, i, shadow_node);
        if (live_node != nullptr) {
            if (!take_evaluation_results(*live_node, shadow_node)) {
                continue;
            }
            if (shadow_node.is_dirty()) {
                live_node->restore_dirty(); // no index ran
            }
            live_node->take_preview(shadow_node);
            if (live_node->get_preview_sdf().input && (live_node->get_preview_sdf_status() == Sdf_raymarch_status::pending) && (m_context.sdf_raymarch_renderer != nullptr)) {
                live_node->prepare_preview_sdf(*m_context.sdf_raymarch_renderer);
            }
        }
    }
}

void Group_node::take_back_dirty_state(const Geometry_graph_node& shadow_node)
{
    const Group_node& shadow = static_cast<const Group_node&>(shadow_node);
    if (shadow.is_dirty()) {
        m_subgraph->graph.mark_dirty(); // this node stays clean, so a run that fails is not repeated at once
        return;
    }
    take_back_inner_dirty_state(shadow);
}

void Group_node::take_back_inner_dirty_state(const Group_node& shadow)
{
    if (shadow.m_subgraph->graph.is_forced_full()) {
        m_subgraph->graph.mark_dirty();
    }
    for (std::size_t i = 0, end = shadow.m_subgraph->nodes.size(); i < end; ++i) {
        const Geometry_graph_node& shadow_node = *shadow.m_subgraph->nodes[i];
        Geometry_graph_node* const live_node   = find_live_node(m_subgraph->nodes, i, shadow_node);
        if ((live_node == nullptr) || !live_node->takes_results_of(shadow_node)) {
            continue;
        }
        if (shadow_node.is_dirty()) {
            live_node->restore_dirty();
        }
        live_node->take_back_dirty_state(shadow_node);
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
    if (!m_subgraph->definition_hash.has_value() || m_subgraph->output_nodes.empty() || has_unsaved_edits()) {
        return false; // no key names what an unsaved edit makes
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
    const bool needs_previews = m_makes_inner_previews || builds_inner_previews();
    return std::any_of(m_subgraph->nodes.begin(), m_subgraph->nodes.end(), [needs_previews](const std::shared_ptr<Geometry_graph_node>& node) {
        return
            node->has_released_input() || node->has_released_output() || node->has_released_inner() ||
            (needs_previews && node->is_preview_missing());
    });
}

auto Group_node::make_input_payload(const std::size_t slot) const -> Geometry_payload
{
    const Geometry_group_pin& pin        = m_group_pins.inputs[slot];
    const bool                uses_value = get_input_pins().at(slot).get_links().empty() && is_geometry_group_value_type(pin.key);
    if (!uses_value) {
        return get_input(slot);
    }
    const std::map<std::string, nlohmann::json>::const_iterator shape_default = m_values.contains(pin.name) ? m_shape_defaults.end() : m_shape_defaults.find(pin.name);
    return make_geometry_group_payload(pin.key, (shape_default != m_shape_defaults.end()) ? shape_default->second : get_input_value(pin), m_materials);
}

void Group_node::set_shape_lengths(const Kit_lengths& lengths)
{
    if (m_shape_lengths == lengths) {
        return;
    }
    m_shape_lengths = lengths;
    mark_dirty();
}

void Group_node::give_shape_defaults()
{
    if (!m_shape_lengths.has_value()) {
        return;
    }
    // Of the nodes, not of the pins: an edit that is not saved changes a node alone.
    std::vector<Geometry_group_pin> pins;
    std::vector<Group_input_node*>  nodes;
    for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph->nodes) {
        if (Group_input_node* const input = dynamic_cast<Group_input_node*>(node.get()); input != nullptr) {
            pins .push_back(input->get_group_pin());
            nodes.push_back(input);
        }
    }
    m_shape_defaults = make_kit_shape_input_defaults(pins, m_shape_lengths.value());
    for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
        const std::map<std::string, nlohmann::json>::const_iterator value = m_shape_defaults.find(pins[i].name);
        if ((value == m_shape_defaults.end()) || m_values.contains(pins[i].name)) {
            continue;
        }
        const Geometry_payload payload = make_geometry_group_payload(pins[i].key, value->second, m_materials);
        nodes[i]->set_group_value(payload);
        if (!(payload == nodes[i]->get_output(0))) {
            nodes[i]->mark_dirty();
        }
    }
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
    give_shape_defaults();
    Group_count group_count = Group_count::same;
    for (std::size_t slot = 0, end = m_subgraph->input_nodes.size(); slot < end; ++slot) {
        if (!m_subgraph->input_nodes[slot].has_value()) {
            continue; // an interface node without a pin outputs its default until the edit is saved
        }
        Group_input_node&      node    = static_cast<Group_input_node&>(*m_subgraph->nodes[m_subgraph->input_nodes[slot].value()]);
        const Geometry_payload payload = make_input_payload(slot);
        Group_input_sources    sources = get_input_sources(slot);
        // A released payload is gone and its restored twin is another object: the sources tell whether it is the same.
        const bool is_unchanged = node.has_released_output()
            ? (payload.is_intermediate() && (m_subgraph->input_sources[slot] == sources))
            : (payload == node.get_output(0));
        node.set_group_value(payload);
        if (!is_unchanged && (m_run == Group_run::for_each_index) && (m_group_pins.inputs[slot].name == c_for_each_count_input)) {
            group_count = Group_count::changed; // evaluate_for_each() marks it, as few groups read it
        } else if (!is_unchanged) {
            node.mark_dirty();
        }
        m_subgraph->input_sources[slot] = std::move(sources);
    }
    for (const std::optional<std::size_t>& index : m_subgraph->output_nodes) {
        if (!index.has_value()) {
            continue;
        }
        Geometry_graph_node& node = *m_subgraph->nodes[index.value()];
        if (node.has_released_input()) {
            node.set_restoring(true);
        }
    }
    m_subgraph->graph.set_evaluation_scope(graph.get_evaluation_scope());
    m_subgraph->graph.set_outer_boolean_mode(graph.get_boolean_mode());
    if (m_makes_inner_previews) {
        m_subgraph->graph.set_preview_mesh_memory(graph.get_preview_mesh_memory());
    }
    m_subgraph->graph.set_render_geometries(graph.get_render_geometries());
    m_subgraph->graph.set_mesh_reports(graph.get_mesh_reports());
    m_subgraph->graph.set_sdf_raymarch_renderer(graph.get_sdf_raymarch_renderer());
    if (m_run == Group_run::for_each_index) {
        evaluate_for_each(group_count);
        return;
    }
    m_run_count = 1;
    set_index(0, 1);
    m_subgraph->graph.evaluate();
    for (std::size_t slot = 0, end = m_subgraph->output_nodes.size(); slot < end; ++slot) {
        set_output(slot, make_output_payload(slot));
    }
}

auto Group_node::make_output_payload(const std::size_t slot) const -> Geometry_payload
{
    const std::optional<std::size_t> index = m_subgraph->output_nodes[slot];
    if (!index.has_value()) {
        return {};
    }
    Geometry_graph_node&     node  = *m_subgraph->nodes[index.value()];
    Shape_output_node* const shape = dynamic_cast<Shape_output_node*>(&node);
    return (shape != nullptr) ? shape->get_mesh_output() : node.get_input(0);
}

void Group_node::set_index(const int index, const int count)
{
    for (For_each_index_node* const node : m_subgraph->index_nodes) {
        node->set_index(index, count);
    }
}

void Group_node::evaluate_for_each(const Group_count group_count)
{
    Geometry_group_subgraph& subgraph     = *m_subgraph;
    const std::size_t        output_count = get_output_pins().size();
    int                      count        = 0;
    // The runs there are stay unless something changed that they read.
    // A node that waits in a group within does not count: that group is clean, as it ran no index.
    bool is_changed = subgraph.graph.is_evaluation_needed();
    for (std::size_t slot = 0, end = m_group_pins.inputs.size(); slot < end; ++slot) {
        const std::optional<std::size_t>& index = subgraph.input_nodes[slot];
        if (m_group_pins.inputs[slot].name != c_for_each_count_input) {
            continue;
        }
        count = make_input_payload(slot).get_int();
        if ((group_count == Group_count::changed) && index.has_value()) {
            subgraph.nodes[index.value()]->mark_dirty();
            const bool is_read = !subgraph.nodes[index.value()]->get_output_pins()[0].get_links().empty();
            is_changed = is_changed || is_read || std::ranges::any_of(subgraph.index_nodes, &For_each_index_node::is_count_read);
        }
    }
    if (is_changed) {
        subgraph.run_outputs.reset();
    }
    m_run_count = 0;
    erhe::scene_renderer::Mesh_memory* const preview_mesh_memory = subgraph.graph.get_preview_mesh_memory();
    subgraph.graph.set_preview_mesh_memory(nullptr); // only what shows in the end gets previews
    const char* const refusal = refuse_for_each(m_group_pins);
    if (refusal != nullptr) {
        m_run_problem = refusal;
    } else if ((count < 0) || (count > c_max_for_each_count)) {
        m_run_problem = fmt::format("the count is {}; it is from 0 to {}", count, c_max_for_each_count);
    } else {
        const std::size_t held_count   = subgraph.run_outputs ? subgraph.run_outputs->size() : 0;
        const std::size_t wanted_count = static_cast<std::size_t>(count) * output_count;
        m_run_count = count;
        m_run_problem.clear();
        if (held_count != wanted_count) {
            const std::shared_ptr<std::vector<Geometry_payload>> outputs = std::make_shared<std::vector<Geometry_payload>>();
            outputs->reserve(wanted_count);
            if (held_count > 0) {
                outputs->assign(subgraph.run_outputs->begin(), subgraph.run_outputs->begin() + static_cast<std::ptrdiff_t>(std::min(held_count, wanted_count)));
            }
            m_run_problem = run_indices(count, *outputs);
            subgraph.run_outputs = outputs;
        }
        if (m_run_problem.empty() && (count > 0)) {
            set_index(count - 1, count); // after a smaller count: what shows is of the last index there is
        }
    }
    if (preview_mesh_memory != nullptr) {
        subgraph.graph.set_preview_mesh_memory(preview_mesh_memory);
        subgraph.graph.set_evaluation_scope(Evaluation_scope::missing);
    }
    // The count that nothing reads when no index ran, the last index of a smaller count, previews, and released payloads.
    if (((count > 0) && m_run_problem.empty() && subgraph.graph.is_evaluation_needed()) || (subgraph.graph.get_evaluation_scope() == Evaluation_scope::missing)) {
        subgraph.graph.evaluate();
    }
    if (!m_run_problem.empty()) {
        for (std::size_t slot = 0; slot < output_count; ++slot) {
            set_output(slot, Geometry_payload{});
        }
        return;
    }
    for (std::size_t slot = 0; slot < output_count; ++slot) {
        Geometry_payload joined;
        for (std::size_t i = slot, end = subgraph.run_outputs ? subgraph.run_outputs->size() : 0; i < end; i += output_count) {
            joined += (*subgraph.run_outputs)[i];
        }
        set_output(slot, joined);
    }
}

auto Group_node::run_indices(const int count, std::vector<Geometry_payload>& io_outputs) -> std::string
{
    Geometry_group_subgraph& subgraph = *m_subgraph;
    for (int i = static_cast<int>(io_outputs.size() / get_output_pins().size()); i < count; ++i) {
        set_index(i, count);
        subgraph.graph.evaluate();
        for (const std::shared_ptr<Geometry_graph_node>& node : subgraph.nodes) {
            if (const std::string problem = find_evaluation_problem(*node); !problem.empty()) {
                return fmt::format("at index {}, {}", i, problem);
            }
        }
        for (const std::optional<std::size_t>& index : subgraph.output_nodes) {
            Geometry_payload                           output  = index.has_value() ? subgraph.nodes[index.value()]->get_input(0) : Geometry_payload{};
            const std::shared_ptr<const Kit_part_list> part    = output.get_part();
            const std::string* const                   refusal = part ? part->get_refusal() : nullptr;
            if (refusal != nullptr) {
                output.value = make_refused_kit_part(fmt::format("at index {}: {}", i, *refusal));
            }
            io_outputs.push_back(std::move(output));
        }
    }
    return {};
}

auto find_evaluation_problem(const Geometry_graph_node& node) -> std::string
{
    if (const std::string problem = node.get_evaluation_problem(); !problem.empty()) {
        return fmt::format("the node '{}': {}", node.get_name(), problem);
    }
    const Group_node* const group = dynamic_cast<const Group_node*>(&node);
    if ((group != nullptr) && (group->get_run() == Group_run::once)) { // else the nodes are at their last index alone
        for (const std::shared_ptr<Geometry_graph_node>& inner : group->get_subgraph_nodes()) {
            if (std::string problem = find_evaluation_problem(*inner); !problem.empty()) {
                return problem;
            }
        }
    }
    return {};
}

auto Group_node::get_evaluation_problem() const -> std::string
{
    return m_run_problem;
}

auto Group_node::get_run_count() const -> int
{
    return m_run_count;
}

auto Group_node::get_run() const -> Group_run
{
    return m_run;
}

void Group_node::set_run(const Group_run run)
{
    if (run == m_run) {
        return;
    }
    if (get_name() == get_default_name(m_run)) {
        set_name(get_default_name(run));
    }
    m_run = run;
    m_run_problem.clear();
    m_subgraph->run_outputs.reset();
    if (!is_entry_instance()) {
        set_factory_type_name(std::string{(run == Group_run::for_each_index) ? c_for_each_part_node_type : c_group_node_type});
    }
    mark_dirty();
}

void Group_node::run_imgui()
{
    const bool is_for_each = (m_run == Group_run::for_each_index);
    if (!is_for_each && (refuse_for_each(m_group_pins) != nullptr)) {
        return;
    }
    bool is_checked = is_for_each;
    graph_line();
    if (ImGui::Checkbox("For each index", &is_checked)) {
        set_run(is_checked ? Group_run::for_each_index : Group_run::once);
    }
    ImGui::SetItemTooltip("%s", "The group runs 'count' times, its node For Each Index gives the index of the run, and the parts are joined");
}

void Group_node::queue_action(const Geometry_group_action action)
{
    // Next frame: the operation replaces the subgraph the widget code reads.
    m_context.imgui_windows->queue([&context = m_context, weak_node = weak_from_this(), action]() {
        if (const std::shared_ptr<Group_node> node = std::dynamic_pointer_cast<Group_node>(weak_node.lock()); node) {
            context.geometry_graph_services->run_group_action(node, action);
        }
    });
}

void Group_node::definition_imgui()
{
    if (is_entry_instance()) {
        graph_text_line();
        ImGui::Text("Entry: %s", get_factory_type_name().c_str());
        return;
    }
    // Group asset path; committed (and made undoable via the parameter
    // edit gesture) when the input defocuses, not on every keystroke.
    graph_line();
    const ImGuiStyle& style = ImGui::GetStyle();
    ImGui::SetNextItemWidth(-(ImGui::CalcTextSize("Embed").x + (2.0f * style.FramePadding.x) + style.ItemSpacing.x));
    ImGui::InputText("##group_path", &m_path_edit);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        if (const std::string refusal = refuse_parameters(nlohmann::json{{"path", m_path_edit}}); refusal.empty()) {
            set_path(m_path_edit);
        } else {
            log_graph_editor->warn("Group node '{}': {}; its path stays '{}'", get_name(), refusal, m_path);
            m_path_edit = m_path;
        }
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!is_loaded());
    if (ImGui::Button("Embed")) {
        queue_action(Geometry_group_action::embed);
    }
    ImGui::EndDisabled();
}

void Group_node::values_imgui()
{
    constexpr std::size_t max_row_count = 6; // the canvas node stays small; Node Properties has them all
    std::size_t           count         = 0;
    for (std::size_t slot = 0, end = m_group_pins.inputs.size(); slot < end; ++slot) {
        const Geometry_group_pin& pin = m_group_pins.inputs[slot];
        if (!is_geometry_group_value_type(pin.key) || (++count > max_row_count)) {
            continue;
        }
        ImGui::PushID(static_cast<int>(slot));
        graph_parameter_row(pin.name.c_str());
        const erhe::graph::Pin&       input_pin = get_input_pins().at(slot);
        std::optional<nlohmann::json> new_value;
        graph_line_pin(input_pin);
        {
            const Graph_input_scope scope{input_pin};
            if (is_linked(input_pin)) {
                ImGui::AlignTextToFramePadding();
                group_payload_imgui("", pin, accumulate_input_from_links(slot));
            } else {
                const nlohmann::json& constant = get_input_value(pin);
                new_value = group_value_imgui(m_context, *this, pin, constant);
                if (erhe::imgui::is_item_recording()) {
                    scope.record(constant.dump());
                }
            }
        }
        if (new_value.has_value()) {
            m_values[pin.name]           = new_value.value();
            m_parameter_edit_in_progress = true; // also when an evaluation of the node waited
            update_value_objects();
            mark_dirty();
        }
        if (!pin.parameter.description.empty()) {
            ImGui::SetItemTooltip("%s", pin.parameter.description.c_str());
        }
        ImGui::PopID();
    }
    if (count > max_row_count) {
        graph_text_line();
        ImGui::Text("+ %zu more in Node Properties", count - max_row_count);
    }
}

void Group_node::status_imgui()
{
    graph_text_line();
    if (m_subgraph->nodes.empty()) {
        ImGui::TextUnformatted("(no group loaded)");
    } else {
        ImGui::Text("Nodes: %zu", m_subgraph->nodes.size());
    }
    if (has_unsaved_edits()) {
        graph_text_line();
        ImGui::TextColored(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, "%s", c_unsaved_edits);
    }
    if (!m_outdated_reason.empty()) {
        graph_line();
        if (ImGui::Button("Update Interface")) {
            queue_action(Geometry_group_action::update_interface);
        }
        ImGui::SetItemTooltip("%s", "Takes the group as it is now and drops the links on pins it no longer has");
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

void Group_node::imgui()
{
    definition_imgui();
    run_imgui();
    values_imgui();
    status_imgui();
}

void Group_node::properties_widgets()
{
    definition_imgui(); // the values are rows of their own
    run_imgui();
    graph_line();
    ImGui::BeginDisabled(!is_loaded());
    if (ImGui::Button("Make Unique")) {
        queue_action(Geometry_group_action::make_unique);
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("%s", "Gives this instance a copy of its group: edits of either do not reach the other");
    status_imgui();
}

void Group_node::prepare_for_evaluation()
{
    if (m_reload_pending) {
        static_cast<void>(reload_definition(Lost_link_policy::keep_definition));
    }
    if (m_edit) {
        m_subgraph->map_interface(m_group_pins);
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
    resolve_group_materials(m_context, *this, names, m_materials);
    for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph->nodes) {
        node->prepare_for_evaluation();
    }
    // A run that restores released outputs would run a pending subgraph change without the nodes after the group.
    if (!is_dirty() && is_subgraph_evaluation_needed() && (has_released_output() || has_released_inner())) {
        mark_dirty();
    }
}

void Group_node::forget_changed_definition()
{
    if (m_group_definition && (!m_entry || (m_entry->name != m_group_definition->entry->name))) {
        set_group_definition({});
    }
}

auto Group_node::refuse_edit() const -> std::string
{
    if (!is_loaded()) {
        return "the group has no definition loaded";
    }
    if (m_edit) {
        return {};
    }
    if (!m_outdated_reason.empty()) {
        return m_outdated_reason;
    }
    if (m_file) {
        Geometry_group_file disk_file;
        if (read_geometry_group_file(m_context, m_path, disk_file).empty() && (disk_file.hash != m_file->hash)) {
            return fmt::format("group asset '{}' changed on disk since the instance loaded it; set its path again to load it", m_path);
        }
    }
    return {};
}

void Group_node::begin_edit(const std::shared_ptr<const Group_content>& content)
{
    m_edit = std::make_unique<Edit>(Edit{.content = content, .saved = content});
}

void Group_node::end_edit()
{
    m_edit.reset();
    for (const std::shared_ptr<Geometry_graph_node>& node : m_subgraph->nodes) {
        if (node->has_preview()) {
            node->mark_preview_missing();
        }
    }
}

void Group_node::close_edits()
{
    if (m_edit) { // a group in it is open only while it is
        m_context.geometry_graph_services->close_group(*this);
    }
}

auto Group_node::is_open() const -> bool
{
    return static_cast<bool>(m_edit);
}

auto Group_node::has_unsaved_edits() const -> bool
{
    if (!m_edit) {
        return false;
    }
    if (!m_edit->is_checked) {
        // A gesture changes parameters before its undo step: the nodes it touched are compared, not the graph.
        m_edit->is_touched_edited = std::any_of(m_subgraph->nodes.begin(), m_subgraph->nodes.end(), [this](const std::shared_ptr<Geometry_graph_node>& node) {
            if (std::find(m_edit->touched.begin(), m_edit->touched.end(), node->get_content_key()) == m_edit->touched.end()) {
                return false;
            }
            const std::map<std::string, Group_content_node>::const_iterator held = m_edit->content->nodes.find(node->get_content_key());
            if (held == m_edit->content->nodes.end()) {
                return true;
            }
            nlohmann::json parameters = nlohmann::json::object();
            node->write_parameters(parameters);
            if (as_group(node.get()) != nullptr) {
                parameters.erase("interface");
            }
            return parameters != held->second.json->value("parameters", nlohmann::json::object());
        });
        m_edit->is_checked = true;
    }
    return m_edit->is_content_edited || m_edit->is_touched_edited;
}

auto Group_node::holds_unsaved_edits() const -> bool
{
    return m_edit && (
        has_unsaved_edits() ||
        std::any_of(m_subgraph->nodes.begin(), m_subgraph->nodes.end(), [](const std::shared_ptr<Geometry_graph_node>& node) {
            const Group_node* const group = as_group(node.get());
            return (group != nullptr) && group->holds_unsaved_edits();
        })
    );
}

auto Group_node::get_subgraph() const -> Geometry_group_subgraph&
{
    return *m_subgraph;
}

auto Group_node::get_group_definition() const -> const std::shared_ptr<Group_definition>&
{
    return m_group_definition;
}

void Group_node::set_group_definition(const std::shared_ptr<Group_definition>& definition)
{
    m_group_definition  = definition;
    m_group_definitions = definition ? definition->owner.lock() : std::shared_ptr<Group_definitions>{};
}

void Group_node::on_inner_node_dirty(const Geometry_graph_node& node)
{
    if (!m_edit) {
        return;
    }
    m_edit->is_outdated = true;
    m_edit->is_checked  = false;
    if (std::find(m_edit->touched.begin(), m_edit->touched.end(), node.get_content_key()) == m_edit->touched.end()) {
        m_edit->touched.push_back(node.get_content_key());
    }
}

void Group_node::on_inner_layout_changed()
{
    if (m_edit) {
        m_edit->is_outdated = true;
    }
}

void Group_node::on_inner_layout_built(const Geometry_graph_node& node)
{
    if (m_edit) {
        m_edit->placed.push_back(Placed_node{.key = node.get_content_key(), .x = node.get_canvas_x(), .y = node.get_canvas_y()});
    }
}

// A position the canvas chose is no edit: both contents take it, unless an edit moved the node.
void Group_node::settle_placed_nodes()
{
    if (m_edit->placed.empty()) {
        return;
    }
    Group_content content = *m_edit->content;
    Group_content saved   = *m_edit->saved;
    for (const Placed_node& placed : m_edit->placed) {
        const std::map<std::string, Group_content_node>::iterator node       = content.nodes.find(placed.key);
        const std::map<std::string, Group_content_node>::iterator saved_node = saved.nodes.find(placed.key);
        if (node == content.nodes.end()) {
            continue;
        }
        const auto place = [&placed](const nlohmann::json& node_json) {
            nlohmann::json result = node_json;
            result["x"] = placed.x;
            result["y"] = placed.y;
            return std::make_shared<const nlohmann::json>(std::move(result));
        };
        const bool is_shared = (saved_node != saved.nodes.end()) && (saved_node->second.json == node->second.json);
        if ((saved_node != saved.nodes.end()) && !is_shared) {
            const nlohmann::json none;
            if (saved_node->second.json->value("x", none) == node->second.json->value("x", none)) {
                saved_node->second.json = place(*saved_node->second.json);
            }
        }
        node->second.json = place(*node->second.json);
        if (is_shared) {
            saved_node->second.json = node->second.json;
        }
    }
    m_edit->placed.clear();
    m_edit->content = std::make_shared<const Group_content>(std::move(content));
    m_edit->saved   = std::make_shared<const Group_content>(std::move(saved));
}

auto Group_node::get_edit_content() -> const std::shared_ptr<const Group_content>&
{
    settle_placed_nodes();
    return m_edit->content;
}

auto Group_node::get_saved_content() -> const std::shared_ptr<const Group_content>&
{
    settle_placed_nodes();
    return m_edit->saved;
}

auto Group_node::is_edit_structure_changed() const -> bool
{
    return m_edit && m_edit->is_structure_changed;
}

void Group_node::on_inner_links_changed()
{
    if (m_edit) {
        m_edit->is_outdated          = true;
        m_edit->is_structure_changed = true;
    }
}

auto Group_node::is_edit_content_outdated() const -> bool
{
    return m_edit && m_edit->is_outdated;
}

void Group_node::on_inner_nodes_changed()
{
    on_inner_links_changed();
    m_subgraph->update_derived_state();
    update_enclosing_groups();
}

void Group_node::adopt_edited_definition(Geometry_group_definition&& definition)
{
    m_entry = std::move(definition.entry);
    m_file  = std::move(definition.file);
    m_outdated_reason.clear();
    m_save_serial = get_geometry_group_save_serial();
    const nlohmann::json& asset = m_entry ? m_entry->asset : m_file->root;
    if (m_entry) {
        const std::string text = asset.dump();
        m_subgraph->definition_hash = erhe::asset_store::Content_hasher::hash(std::as_bytes(std::span{text.data(), text.size()}));
        set_factory_type_name(m_entry->name);
    } else {
        m_subgraph->definition_hash = m_file->hash;
    }
    Geometry_group_interface pins;
    const std::string refusal = read_geometry_group_interface(asset, pins);
    ERHE_VERIFY(refusal.empty()); // the save refuses such a definition
    if (!has_same_pins(pins, m_group_pins)) {
        ++m_definition_serial;            // a run in flight has the old pins,
        m_subgraph->graph.mark_dirty();   // and took the dirty state of nodes whose results do not come
        m_subgraph->input_sources.assign(pins.inputs.size(), std::nullopt);
    }
    m_subgraph->map_interface(pins);
    replace_pins(std::move(pins));
    prune_values();
    mark_dirty(); // the run stores the bake under the new definition
    update_committed_parameters();
    update_enclosing_groups();
}

auto Group_node::builds_inner_previews() const -> bool
{
    if (!m_edit || (m_context.editor_settings == nullptr) || !m_context.editor_settings->graph_node_previews.enabled) {
        return false;
    }
    const std::shared_ptr<Graph_mesh> graph_mesh = get_owning_graph_mesh();
    return graph_mesh && m_context.geometry_graph_services->is_shown(*graph_mesh); // a group stays open behind another dock tab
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
    if (!m_run_problem.empty()) {
        warnings.push_back(fmt::format("No output: {}", m_run_problem));
    }
    // The nodes inside show the last run alone.
    for (std::size_t slot = 0; (m_run == Group_run::for_each_index) && (slot < get_output_pins().size()); ++slot) {
        const std::shared_ptr<const Kit_part_list> part = get_output(slot).get_part();
        if (part && (part->get_refusal() != nullptr)) {
            warnings.push_back(*part->get_refusal());
        }
    }
    if (has_unsaved_edits()) {
        warnings.push_back(c_unsaved_edits);
    }
    if (m_group_definition && !m_group_definition->held_reason.empty()) {
        warnings.push_back(fmt::format("An undo or redo left the group at a state no instance can take: {}", m_group_definition->held_reason));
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
    if (m_run == Group_run::for_each_index) {
        out[c_for_each_key] = true;
    }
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
        if (holds_unsaved_edits()) {
            return "the group holds edits that are not saved; enter it and save or undo them first";
        }
        if (Geometry_graph_node* const enclosing = get_enclosing_group(); (enclosing != nullptr) && (in["path"] != m_path)) {
            // What fails only inside this group nests a definition around it, or nests too deep.
            const Geometry_group_definition definition{.path = in["path"].get<std::string>(), .entry = {}, .file = {}};
            Group_node inner{m_context};
            Group_node outer{m_context};
            inner.set_enclosing_group(enclosing);
            if (
                !definition.path.empty() && outer.replace_definition(Geometry_group_definition{definition}, Lost_link_policy::keep_definition).empty()
            ) {
                if (std::string refusal = inner.replace_definition(Geometry_group_definition{definition}, Lost_link_policy::keep_definition); !refusal.empty()) {
                    return refusal;
                }
            }
        }
    }
    if (in.contains(c_for_each_key)) {
        if (!in[c_for_each_key].is_boolean()) {
            return "'for_each' must be true or false";
        }
        const char* const refusal = (in[c_for_each_key].get<bool>() && is_loaded() && !in.contains("path")) ? refuse_for_each(m_group_pins) : nullptr;
        if (refusal != nullptr) {
            return refusal;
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
    if (in.contains(c_for_each_key) || in.contains("interface")) { // a whole state, as an undo gives, has the key only when it is true
        const nlohmann::json for_each = in.value(c_for_each_key, nlohmann::json{});
        set_run((for_each.is_boolean() && for_each.get<bool>()) ? Group_run::for_each_index : Group_run::once);
    }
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
        close_edits();
        if (has_path && (m_path != m_path_edit)) {
            set_group_definition({});
        }
        if (has_path) {
            m_path = m_path_edit;
        }
        load_definition(saved, is_in_graph ? Pin_fit::rebind : Pin_fit::same);
    } else if (has_path) {
        set_path(m_path_edit);
    } else {
        update_value_objects(); // values alone, on an instance that is not loaded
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
            const bool                 is_retry = !group->holds_unsaved_edits() && (!group->get_definition_error().empty() || !group->get_outdated_reason().empty());
            if (group == m_entered) {
                continue;
            }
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
    const Group_node*                                 m_entered;
    std::vector<Geometry_group_reload_result>&        m_results;
};

} // anonymous namespace

void reload_geometry_group_file_users(
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes,
    const std::string&                                       path,
    const std::shared_ptr<const Geometry_group_file>&        file,
    const Group_node* const                                  entered,
    std::vector<Geometry_group_reload_result>&               out_results
)
{
    File_user_reload{.m_file_key = make_geometry_group_file_key(path), .m_file = file, .m_entered = entered, .m_results = out_results}.visit(nodes, nullptr);
}

}
