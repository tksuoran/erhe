#include "texture_graph/nodes/texture_group_node.hpp"
#include "json_read.hpp"
#include "texture_graph/nodes/texture_descriptor_node.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/graph_texture_serialization.hpp"
#include "texture_graph/texture_embedded_group.hpp"
#include "texture_graph/texture_graph_compose.hpp"
#include "texture_graph/texture_payload.hpp"
#include "texture_graph/texture_group_library.hpp"
#include "texture_graph/texture_renderer.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "app_context.hpp"
#include "assets/asset_paths.hpp"
#include "editor_log.hpp"

#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>

namespace editor {

namespace {

[[nodiscard]] auto value_type_from_name(const std::string& name, erhe::texgen::Value_type& out_type) -> bool
{
    for (std::size_t i = 0; i < erhe::texgen::value_type_count; ++i) {
        const erhe::texgen::Value_type type = static_cast<erhe::texgen::Value_type>(i);
        if (name == erhe::texgen::value_type_name(type)) {
            out_type = type;
            return true;
        }
    }
    return false;
}

// Asset keys of the group assets being loaded on this thread, outermost first.
thread_local std::vector<std::string> t_loading_assets;

class Loading_asset_scope
{
public:
    explicit Loading_asset_scope(const std::string& key) { t_loading_assets.push_back(key); }
    ~Loading_asset_scope() noexcept { t_loading_assets.pop_back(); }
    Loading_asset_scope(const Loading_asset_scope&) = delete;
    void operator=(const Loading_asset_scope&) = delete;
};

[[nodiscard]] auto loading_chain(const std::string& last) -> std::string
{
    std::string chain;
    for (const std::string& key : t_loading_assets) {
        chain += key;
        chain += " -> ";
    }
    chain += last;
    return chain;
}

[[nodiscard]] auto parse_pin_specs(const nlohmann::json& array, std::vector<Texture_group_pin_spec>& out) -> bool
{
    out.clear();
    if (!array.is_array()) {
        return false;
    }
    for (const nlohmann::json& entry : array) {
        if (!entry.is_object()) {
            return false;
        }
        Texture_group_pin_spec spec{};
        spec.name = get_json_string(entry, "name");
        if (!value_type_from_name(get_json_string(entry, "type"), spec.type)) {
            return false;
        }
        out.push_back(std::move(spec));
    }
    return out.size() <= erhe::graph::max_pin_count;
}

[[nodiscard]] auto pins_match(const etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins, const std::vector<Texture_group_pin_spec>& specs) -> bool
{
    if (pins.size() != specs.size()) {
        return false;
    }
    for (std::size_t i = 0, end = specs.size(); i < end; ++i) {
        if ((pins[i].get_key() != value_type_to_pin_key(specs[i].type)) || (pins[i].get_name() != specs[i].name)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] auto specs_equal(const std::vector<Texture_group_pin_spec>& lhs, const std::vector<Texture_group_pin_spec>& rhs) -> bool
{
    return std::equal(
        lhs.begin(), lhs.end(), rhs.begin(), rhs.end(),
        [](const Texture_group_pin_spec& a, const Texture_group_pin_spec& b) { return (a.name == b.name) && (a.type == b.type); }
    );
}

[[nodiscard]] auto describe_specs(const std::vector<Texture_group_pin_spec>& specs) -> std::string
{
    std::string text;
    for (const Texture_group_pin_spec& spec : specs) {
        text += fmt::format("{}{} {}", text.empty() ? "" : ", ", spec.name, erhe::texgen::value_type_name(spec.type));
    }
    return text;
}

[[nodiscard]] auto pin_specs_of(const etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins) -> std::vector<Texture_group_pin_spec>
{
    std::vector<Texture_group_pin_spec> specs;
    for (const erhe::graph::Pin& pin : pins) {
        specs.push_back(Texture_group_pin_spec{.name = std::string{pin.get_name()}, .type = pin_key_to_value_type(pin.get_key())});
    }
    return specs;
}

// Whether value can replace current: the same JSON kind (numbers interchange), arrays of the same length.
[[nodiscard]] auto same_json_kind(const nlohmann::json& current, const nlohmann::json& value) -> bool
{
    if (current.is_number()) {
        return value.is_number();
    }
    if (current.is_array()) {
        return value.is_array() && (value.size() == current.size());
    }
    return current.type() == value.type();
}

[[nodiscard]] auto pin_specs_json(const etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins) -> nlohmann::json
{
    nlohmann::json array = nlohmann::json::array();
    for (const erhe::graph::Pin& pin : pins) {
        array.push_back(
            nlohmann::json{
                {"name", std::string{pin.get_name()}},
                {"type", erhe::texgen::value_type_name(pin_key_to_value_type(pin.get_key()))}
            }
        );
    }
    return array;
}

// A library asset is shared by every instance, so its failure is logged once per reason.
[[nodiscard]] auto first_library_failure(const std::string& key, const std::string& error) -> bool
{
    static std::mutex                                   mutex;
    static std::set<std::pair<std::string, std::string>> logged;
    const std::lock_guard<std::mutex> lock{mutex};
    return logged.emplace(key, error).second;
}

class Interface_entry
{
public:
    int                           order{0};
    Texture_group_interface_node* node {nullptr};
};

} // namespace

auto texture_group_target_map_from_name(const std::string_view name, Texture_group_target_map& out_map) -> bool
{
    for (const Texture_group_target_map map : {Texture_group_target_map::none, Texture_group_target_map::pow2, Texture_group_target_map::f32_format}) {
        if (name == texture_group_target_map_name(map)) {
            out_map = map;
            return true;
        }
    }
    return false;
}

auto texture_group_target_map_name(const Texture_group_target_map map) -> const char*
{
    switch (map) {
        case Texture_group_target_map::none:       return "";
        case Texture_group_target_map::pow2:       return "pow2";
        case Texture_group_target_map::f32_format: return "f32_format";
        default:                                   return "";
    }
}

auto apply_texture_group_target_map(const Texture_group_target_map map, const nlohmann::json& value, nlohmann::json& out_value) -> bool
{
    switch (map) {
        case Texture_group_target_map::none: {
            out_value = value;
            return true;
        }
        case Texture_group_target_map::pow2: {
            // Target sizes are 2^7 - 2^11 (Texture_buffer_node, Texture_iterate_end_node); Material Maker's reach 2^4 - 2^13.
            if (!value.is_number_integer() || (value.get<int>() < texture_group_min_size_exponent) || (value.get<int>() > texture_group_max_size_exponent)) {
                return false;
            }
            out_value = 1 << value.get<int>();
            return true;
        }
        case Texture_group_target_map::f32_format: {
            if (!value.is_boolean()) {
                return false;
            }
            out_value = value.get<bool>() ? "float32" : "float16";
            return true;
        }
        default: {
            return false;
        }
    }
}

auto get_texture_group_parameter_refusal(const nlohmann::json& entry) -> std::string
{
    const auto is_text_or_missing = [](const nlohmann::json& object, const char* const key) -> bool {
        const nlohmann::json* const value = find_json(object, key);
        return (value == nullptr) || value->is_string();
    };
    if (!entry.is_object()) {
        return "an entry of 'parameters' is not an object";
    }
    if (!is_text_or_missing(entry, "name") || !is_text_or_missing(entry, "label")) {
        return "the name or label of a parameter is not a text";
    }
    const std::string           name           = get_json_string(entry, "name");
    const nlohmann::json* const configurations = find_json(entry, "configurations");
    if (entry.contains("targets") || (configurations == nullptr) || !configurations->is_array()) {
        return {};
    }
    if (entry.contains("default") && !find_json_integer(entry, "default", 0, std::numeric_limits<int>::max()).has_value()) {
        return fmt::format("parameter '{}': default {} is not the index of a configuration", name, entry["default"].dump());
    }
    for (const nlohmann::json& configuration : *configurations) {
        const nlohmann::json* const values = find_json(configuration, "values");
        if (!configuration.is_object() || !is_text_or_missing(configuration, "label") || ((values != nullptr) && !values->is_array())) {
            return fmt::format("parameter '{}': a configuration is an object with a text 'label' and an array 'values'", name);
        }
    }
    return {};
}

auto read_texture_group_parameter_statement(const nlohmann::json& entry, nlohmann::json& out_statement) -> std::string
{
    out_statement = nlohmann::json{};
    if (!entry.contains("kind")) {
        return {};
    }
    const nlohmann::json& kind = entry["kind"];
    if (!kind.is_string() || ((kind != "bool") && (kind != "float") && (kind != "size"))) {
        return fmt::format("kind {} is not bool, float or size", kind.dump());
    }
    if (!entry.contains("default")) {
        return "a stated kind needs a default";
    }
    const nlohmann::json& value = entry["default"];
    const bool valid_default =
        (kind == "bool")  ? value.is_boolean() :
        (kind == "float") ? value.is_number() :
                            value.is_number_integer();
    if (!valid_default) {
        return fmt::format("default {} is not a {}", value.dump(), kind.get<std::string>());
    }
    out_statement = nlohmann::json{{"kind", kind}, {"default", value}};
    if (kind != "bool") {
        for (const char* key : {"min", "max"}) {
            if (entry.contains(key)) {
                if (!entry[key].is_number()) {
                    return fmt::format("'{}' is not a number", key);
                }
                out_statement[key] = entry[key];
            }
        }
    }
    return {};
}

auto texture_group_asset_key(const std::string& path) -> std::string
{
    return asset_path_to_string(make_asset_path_key(path));
}

auto read_texture_group_asset_graph(Graph_texture& graph_texture, const nlohmann::json& root, const std::string& asset_key, App_context& context, const Embedded_group* embedded_asset) -> bool
{
    const Loading_asset_scope scope{asset_key};
    return read_graph_texture_graph(graph_texture, root, context, embedded_asset);
}

auto embedded_group_guard_key(const Embedded_group& entry) -> std::string
{
    return fmt::format("embedded:{}@{}", entry.name, static_cast<const void*>(&entry));
}

auto read_texture_group_asset_file(const std::filesystem::path& path, nlohmann::json& out_root, std::string& out_error) -> bool
{
    std::ifstream stream{find_asset_file(path)};
    if (!stream) {
        out_error = fmt::format("cannot open '{}'", path.string());
        return false;
    }
    std::stringstream buffer;
    buffer << stream.rdbuf();
    out_root = parse_json(buffer.str());
    if (out_root.is_discarded() || !out_root.is_object()) {
        out_error = fmt::format("'{}' is not a JSON object", path.string());
        return false;
    }
    return true;
}

// Texture_group_interface_node

Texture_group_interface_node::Texture_group_interface_node(const Texture_group_direction direction)
    : Texture_graph_node{(direction == Texture_group_direction::input) ? "Group Input" : "Group Output"}
    , m_direction       {direction}
    , m_interface_name  {(direction == Texture_group_direction::input) ? "in" : "out"}
    , m_name_edit       {m_interface_name}
{
    rebuild_pin();
}

void Texture_group_interface_node::rebuild_pin()
{
    clear_pins();
    const std::size_t key = value_type_to_pin_key(m_value_type);
    if (m_direction == Texture_group_direction::input) {
        make_output_pin(key, erhe::texgen::value_type_name(m_value_type));
    } else {
        make_input_pin(key, erhe::texgen::value_type_name(m_value_type));
    }
    m_self_payload = Texture_payload{.source_node = this, .output_index = 0, .value_type = m_value_type};
    if (m_direction == Texture_group_direction::input) {
        set_output(0, m_self_payload);
    }
}

void Texture_group_interface_node::imgui()
{
    graph_parameter_row("Name");
    ImGui::InputText("##name", &m_name_edit);
    if (ImGui::IsItemDeactivatedAfterEdit() && (m_name_edit != m_interface_name)) {
        m_interface_name = m_name_edit;
        mark_dirty();
    }
    if (has_links()) {
        graph_text_line();
        ImGui::Text("Type: %s", erhe::texgen::value_type_name(m_value_type));
    } else {
        static constexpr const char* c_type_names[] = {"f", "rgb", "rgba", "sdf2d", "fill"};
        static_assert(std::size(c_type_names) == erhe::texgen::value_type_count);
        int type_index = static_cast<int>(m_value_type);
        graph_parameter_row("Type");
        if (imgui_enum_combo("type", type_index, c_type_names, static_cast<int>(erhe::texgen::value_type_count), content_scale())) {
            m_value_type = static_cast<erhe::texgen::Value_type>(type_index);
            rebuild_pin();
            mark_dirty();
        }
    }
    graph_parameter_row("Order");
    if (ImGui::DragInt("##order", &m_order, 0.1f)) {
        mark_dirty();
    }
}

void Texture_group_interface_node::write_parameters(nlohmann::json& out) const
{
    out["name"]  = m_interface_name;
    out["type"]  = erhe::texgen::value_type_name(m_value_type);
    out["order"] = m_order;
}

void Texture_group_interface_node::read_parameters(const nlohmann::json& in)
{
    if (in.contains("name") && in["name"].is_string()) {
        m_interface_name = in["name"].get<std::string>();
        m_name_edit      = m_interface_name;
    }
    if (in.contains("type") && in["type"].is_string()) {
        erhe::texgen::Value_type type{};
        if (value_type_from_name(in["type"].get<std::string>(), type) && (type != m_value_type)) {
            m_value_type = type;
            rebuild_pin();
        }
    }
    if (in.contains("order") && in["order"].is_number_integer()) {
        m_order = in["order"].get<int>();
    }
    mark_dirty();
}

auto Texture_group_interface_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    if (!in.contains("type")) {
        return {};
    }
    erhe::texgen::Value_type type{};
    if (!in["type"].is_string() || !value_type_from_name(in["type"].get<std::string>(), type)) {
        return "'type' must be one of f, rgb, rgba, sdf2d, fill";
    }
    if ((type != m_value_type) && has_links()) {
        return "the type of a linked interface node cannot change; disconnect it first";
    }
    return {};
}

auto Texture_group_interface_node::descriptor() const -> const erhe::texgen::Node_descriptor*
{
    // An interface node composes as an identity of its type, converting what crosses the group boundary.
    return &texture_conversion_descriptor(m_value_type);
}

auto Texture_group_interface_node::preview_output_index() const -> int
{
    return -1;
}

auto Texture_group_interface_node::get_interface_name() const -> const std::string&
{
    return m_interface_name;
}

auto Texture_group_interface_node::get_value_type() const -> erhe::texgen::Value_type
{
    return m_value_type;
}

auto Texture_group_interface_node::get_order() const -> int
{
    return m_order;
}

// Texture_group_input_node

Texture_group_input_node::Texture_group_input_node()
    : Texture_group_interface_node{Texture_group_direction::input}
{
}

void Texture_group_input_node::evaluate(Texture_graph&)
{
    // The value is resolved through the group at each link read (get_linked_output()).
}

auto Texture_group_input_node::get_linked_output(const std::size_t) const -> Texture_payload
{
    if (m_group == nullptr) {
        return {};
    }
    const Texture_payload outer = m_group->input_from_links(m_input_index);
    if (outer.source_node == nullptr) {
        return {};
    }
    // The outer value passes through as is, unless the interface type converts it.
    return (outer.value_type == m_value_type) ? outer : m_self_payload;
}

auto Texture_group_input_node::compose_input_count() const -> std::size_t
{
    return (m_group != nullptr) ? 1 : 0;
}

auto Texture_group_input_node::compose_input(const std::size_t) const -> Texture_payload
{
    return (m_group != nullptr) ? m_group->input_from_links(m_input_index) : Texture_payload{};
}

void Texture_group_input_node::set_group(const Texture_group_node* group, const std::size_t input_index)
{
    m_group       = group;
    m_input_index = input_index;
}

// Texture_group_output_node

Texture_group_output_node::Texture_group_output_node()
    : Texture_group_interface_node{Texture_group_direction::output}
{
}

void Texture_group_output_node::evaluate(Texture_graph&)
{
    pull_inputs();
}

auto Texture_group_output_node::resolve() const -> Texture_payload
{
    const Texture_payload inner = input_from_links(0);
    if (inner.source_node == nullptr) {
        return {};
    }
    return (inner.value_type == m_value_type) ? inner : m_self_payload;
}

// Texture_group_node

Texture_group_node::Texture_group_node(App_context& context)
    : Texture_graph_node{"Group"}
    , m_context         {context}
{
}

Texture_group_node::~Texture_group_node() noexcept
{
    release_subgraph();
}

void Texture_group_node::release_subgraph()
{
    request_target_sizes(); // every change of the subgraph, a new asset included, releases the previous one
    if (m_subgraph) {
        for (const std::shared_ptr<Texture_graph_node>& node : m_subgraph->nodes()) {
            node->set_enclosing_group(nullptr);
        }
    }
    for (Texture_group_input_node* input_node : m_input_nodes) {
        input_node->set_group(nullptr, 0);
    }
    m_subgraph.reset();
    m_input_nodes.clear();
    m_output_nodes.clear();
    m_parameters.clear();
    m_parameter_sources.clear(); // the expressions reading them become unresolved
}

void Texture_group_node::make_parameter_sources()
{
    m_parameter_sources.clear();
    for (const Texture_group_parameter& parameter : m_parameters) {
        m_parameter_sources.push_back(std::make_unique<Texture_group_parameter_source>(parameter.name));
    }
}

void Texture_group_node::update_parameter_source(const Texture_group_parameter& parameter)
{
    float number = 0.0f;
    if (!texture_group_parameter_number(parameter.value, number)) {
        return;
    }
    for (const std::unique_ptr<Texture_group_parameter_source>& source : m_parameter_sources) {
        if (source->get_name() == parameter.name) {
            source->set_number(number); // re-evaluates the inner expressions reading it
            return;
        }
    }
}

auto Texture_group_node::resolve_expression_source(const std::string_view property_name) const -> erhe::property::Expression_source
{
    for (const Texture_group_parameter& parameter : m_parameters) {
        if (parameter.name != property_name) {
            continue;
        }
        float number = 0.0f;
        if (!texture_group_parameter_number(parameter.value, number)) {
            return {}; // a value that is no number (a color) has no source
        }
        for (const std::unique_ptr<Texture_group_parameter_source>& source : m_parameter_sources) {
            if (source->get_name() == property_name) {
                return erhe::property::Expression_source{.object = source.get(), .property = &Texture_group_parameter_source::value_property()};
            }
        }
    }
    return Texture_graph_node::resolve_expression_source(property_name);
}

void Texture_group_node::resolve_inner_expressions()
{
    for (const std::shared_ptr<Texture_graph_node>& node : m_subgraph->nodes()) {
        node->resolve_expressions();
        const Texture_descriptor_node* descriptor_node = dynamic_cast<const Texture_descriptor_node*>(node.get());
        if (descriptor_node == nullptr) {
            continue;
        }
        const erhe::texgen::Node_descriptor& descriptor = *descriptor_node->descriptor();
        const auto report = [this, descriptor_node](const std::string& name) {
            const erhe::property::Dependency_property* property = descriptor_node->find_parameter_property(name);
            if (property == nullptr) {
                return;
            }
            const std::optional<std::string_view> text = descriptor_node->get_expression(*property);
            const std::string_view               error = descriptor_node->get_expression_error(*property);
            if (text.has_value() && !error.empty()) {
                log_graph_editor->warn("Texture group '{}': inner node '{}' expression '{}' for '{}': {}", m_asset_key, descriptor_node->get_name(), text.value(), name, error);
            }
        };
        for (const erhe::texgen::Parameter_descriptor& parameter : descriptor.parameters) {
            report(parameter.name);
        }
        report("seed");
    }
}

void Texture_group_node::set_interface_pins(const std::vector<Texture_group_pin_spec>& inputs, const std::vector<Texture_group_pin_spec>& outputs)
{
    clear_pins();
    for (const Texture_group_pin_spec& spec : inputs) {
        make_input_pin(value_type_to_pin_key(spec.type), spec.name);
    }
    for (const Texture_group_pin_spec& spec : outputs) {
        make_output_pin(value_type_to_pin_key(spec.type), spec.name);
    }
}

void Texture_group_node::fail(std::string&& error, const nlohmann::json& saved_interface)
{
    // A failed group keeps the values of its exposed parameters for the next save and load.
    for (const Texture_group_parameter& parameter : m_parameters) {
        m_failed_values[parameter.name] = parameter.value;
    }
    release_subgraph();
    m_state = Texture_group_state::failed;
    m_error = std::move(error);
    if (m_missing_library_type) {
        if (first_library_failure(get_factory_type_name(), m_error)) {
            log_graph_editor->error("Texture group: saved library group '{}' fails to load: {}", get_factory_type_name(), m_error);
        }
    } else if (m_embedded) {
        if (first_library_failure(m_asset_key, m_error)) {
            log_graph_editor->error("Texture group: embedded group '{}' fails to load: {}", m_asset_key, m_error);
        }
    } else if (m_library == nullptr) {
        log_graph_editor->warn("Texture group: asset '{}' refused: {}", m_path, m_error);
    } else if (first_library_failure(m_asset_key, m_error)) {
        log_graph_editor->error("Texture group: library group '{}' ({}) fails to load: {}", m_asset_key, m_path, m_error);
    }
    apply_saved_interface(saved_interface);
}

void Texture_group_node::apply_saved_interface(const nlohmann::json& saved_interface)
{
    if (has_links()) {
        return; // the linked pins stay; the group forwards nothing
    }
    // The pins the saved graph links to, so the graph loads with the group in its failed state.
    std::vector<Texture_group_pin_spec> inputs;
    std::vector<Texture_group_pin_spec> outputs;
    if (
        !saved_interface.is_object() ||
        !parse_pin_specs(saved_interface.value("inputs",  nlohmann::json::array()), inputs) ||
        !parse_pin_specs(saved_interface.value("outputs", nlohmann::json::array()), outputs)
    ) {
        inputs.clear();
        outputs.clear();
    }
    set_interface_pins(inputs, outputs);
}

void Texture_group_node::set_library_entry(const Texture_group_library_entry& entry)
{
    m_library   = &entry;
    m_path      = entry.path;
    m_path_edit = entry.path;
    m_asset_key = entry.key;
    std::string error;
    const nlohmann::json* root = read_texture_group_library_asset(entry, error);
    if (root == nullptr) {
        fail(std::move(error), nlohmann::json{});
        return;
    }
    load_asset(*root, entry.key, nlohmann::json{});
}

void Texture_group_node::set_embedded_group(const std::shared_ptr<const Embedded_group>& entry)
{
    m_embedded  = entry;
    m_asset_key = fmt::format("embedded:{}", entry->name);
    const nlohmann::json::const_iterator label = entry->asset.find("label");
    if ((label != entry->asset.end()) && label->is_string() && !label->get_ref<const std::string&>().empty()) {
        set_name(label->get<std::string>()); // the node's title (G6)
    }
    load_asset(entry->asset, m_asset_key, nlohmann::json{});
}

auto Texture_group_node::get_embedded_group() const -> const std::shared_ptr<const Embedded_group>&
{
    return m_embedded;
}

void Texture_group_node::set_missing_library_type(std::string&& error)
{
    m_missing_library_type = true;
    m_asset_key            = fmt::format("library:{}", get_factory_type_name());
    fail(std::move(error), nlohmann::json{});
}

auto Texture_group_node::get_library_entry() const -> const Texture_group_library_entry*
{
    return m_library;
}

auto Texture_group_node::get_input_nodes() const -> const std::vector<Texture_group_input_node*>&
{
    return m_input_nodes;
}

auto Texture_group_node::get_output_nodes() const -> const std::vector<Texture_group_output_node*>&
{
    return m_output_nodes;
}

void Texture_group_node::load_path(const nlohmann::json& saved_interface)
{
    m_path_edit = m_path;
    if (m_path.empty()) {
        release_subgraph();
        m_state = Texture_group_state::empty;
        m_error.clear();
        m_asset_key.clear();
        if (!has_links()) {
            set_interface_pins({}, {});
        }
        return;
    }
    const std::filesystem::path path{m_path};
    nlohmann::json root;
    std::string    error;
    if (!read_texture_group_asset_file(path, root, error)) {
        m_asset_key = texture_group_asset_key(m_path);
        fail(std::move(error), saved_interface);
        return;
    }
    load_asset(root, texture_group_asset_key(m_path), saved_interface);
}

auto Texture_group_node::prepare_asset(const nlohmann::json& root, const std::string& asset_key, Texture_group_prepared_asset& out) const -> std::string
{
    const std::string guard_key = m_embedded ? embedded_group_guard_key(*m_embedded) : asset_key;
    if (std::find(t_loading_assets.begin(), t_loading_assets.end(), guard_key) != t_loading_assets.end()) {
        return fmt::format("the group asset contains itself ({})", loading_chain(guard_key));
    }
    if (t_loading_assets.size() >= texture_group_max_depth) {
        return fmt::format("group assets nest deeper than {} ({})", texture_group_max_depth, loading_chain(guard_key));
    }

    std::shared_ptr<Graph_texture> subgraph = std::make_shared<Graph_texture>(fmt::format("Group {}", asset_key));
    {
        const Loading_asset_scope scope{guard_key};
        if (!read_graph_texture_graph(*subgraph, root, m_context, m_embedded.get())) {
            return "the asset is not a valid texture graph (the log names the error)";
        }
    }
    const std::vector<std::shared_ptr<Texture_graph_node>>& nodes = subgraph->nodes();

    std::vector<Interface_entry> input_entries;
    std::vector<Interface_entry> output_entries;
    for (const std::shared_ptr<Texture_graph_node>& node : nodes) {
        if (const Texture_group_node* inner_group = dynamic_cast<const Texture_group_node*>(node.get()); inner_group != nullptr) {
            if (inner_group->get_state() == Texture_group_state::failed) {
                return fmt::format("its group '{}' failed: {}", inner_group->get_path().empty() ? inner_group->get_asset_key() : inner_group->get_path(), inner_group->get_error());
            }
        }
        if (Texture_group_interface_node* interface_node = dynamic_cast<Texture_group_interface_node*>(node.get()); interface_node != nullptr) {
            std::vector<Interface_entry>& entries = (dynamic_cast<Texture_group_input_node*>(interface_node) != nullptr) ? input_entries : output_entries;
            entries.push_back(Interface_entry{.order = interface_node->get_order(), .node = interface_node});
        }
    }
    // Pins follow the interface nodes' order, then their order in the asset.
    const auto by_order = [](const Interface_entry& lhs, const Interface_entry& rhs) { return lhs.order < rhs.order; };
    std::stable_sort(input_entries.begin(),  input_entries.end(),  by_order);
    std::stable_sort(output_entries.begin(), output_entries.end(), by_order);
    if ((input_entries.size() > erhe::graph::max_pin_count) || (output_entries.size() > erhe::graph::max_pin_count)) {
        return fmt::format("more than {} group inputs or outputs", erhe::graph::max_pin_count);
    }
    std::vector<Texture_group_pin_spec> input_specs;
    std::vector<Texture_group_pin_spec> output_specs;
    for (const Interface_entry& entry : input_entries) {
        input_specs.push_back(Texture_group_pin_spec{.name = entry.node->get_interface_name(), .type = entry.node->get_value_type()});
    }
    for (const Interface_entry& entry : output_entries) {
        output_specs.push_back(Texture_group_pin_spec{.name = entry.node->get_interface_name(), .type = entry.node->get_value_type()});
    }
    const bool same_pins = pins_match(get_input_pins(), input_specs) && pins_match(get_output_pins(), output_specs);
    if (!same_pins && has_links()) {
        return "the asset's interface differs from the linked pins; disconnect them first";
    }

    // Exposed parameters: {name, label, targets} or {name, label, configurations, default}.
    std::vector<Texture_group_parameter> parameters;
    const nlohmann::json parameters_json = root.value("parameters", nlohmann::json::array());
    if (!parameters_json.is_array()) {
        return "'parameters' is not an array";
    }
    const auto node_parameter_error = [&nodes](const nlohmann::json& reference, std::size_t& out_node, std::string& out_parameter) -> std::string {
        if (!reference.is_object() || !reference.contains("node") || !reference["node"].is_number_integer() || (reference["node"].get<std::int64_t>() < 0) || !reference.contains("parameter") || !reference["parameter"].is_string()) {
            return "a target needs 'node' (an index) and 'parameter'";
        }
        out_node      = reference["node"].get<std::size_t>();
        out_parameter = reference["parameter"].get<std::string>();
        if (out_node >= nodes.size()) {
            return fmt::format("node index {} is out of range", out_node);
        }
        nlohmann::json node_parameters = nlohmann::json::object();
        nodes[out_node]->write_parameters(node_parameters);
        if (!node_parameters.contains(out_parameter)) {
            return fmt::format("node {} ({}) has no parameter '{}'", out_node, nodes[out_node]->get_factory_type_name(), out_parameter);
        }
        // An arity change rebuilds the node's pins, which a linked node inside the asset cannot take.
        if (out_parameter == texture_expressions_key) {
            return fmt::format("node {} ({}): 'expressions' holds the node's expressions, not a parameter a group sets", out_node, nodes[out_node]->get_factory_type_name());
        }
        if (out_parameter == "arity") {
            return fmt::format("node {} ({}): 'arity' is the node's arity, not a parameter a group sets", out_node, nodes[out_node]->get_factory_type_name());
        }
        return {};
    };
    for (const nlohmann::json& parameter_json : parameters_json) {
        if (std::string refusal = get_texture_group_parameter_refusal(parameter_json); !refusal.empty()) {
            return refusal;
        }
        Texture_group_parameter parameter{};
        parameter.name  = parameter_json.value("name", std::string{});
        parameter.label = parameter_json.value("label", parameter.name);
        if (parameter.name.empty() || (parameter.name == "path") || (parameter.name == "interface")) {
            return fmt::format("parameter name '{}' is empty or reserved", parameter.name);
        }
        for (const Texture_group_parameter& other : parameters) {
            if (other.name == parameter.name) {
                return fmt::format("parameter '{}' is listed twice", parameter.name);
            }
        }
        if (parameter_json.contains("targets")) {
            parameter.kind = Texture_group_parameter_kind::linked;
            const nlohmann::json& targets = parameter_json["targets"];
            const std::string statement_error = read_texture_group_parameter_statement(parameter_json, parameter.statement);
            if (!statement_error.empty()) {
                return fmt::format("parameter '{}': {}", parameter.name, statement_error);
            }
            // A parameter that states its kind needs no target (an unused named parameter of Material Maker).
            if (!targets.is_array() || (targets.empty() && parameter.statement.is_null())) {
                return fmt::format("parameter '{}' has no targets", parameter.name);
            }
            for (const nlohmann::json& target_json : targets) {
                Texture_group_parameter_target target{};
                const std::string error = node_parameter_error(target_json, target.node, target.parameter);
                if (!error.empty()) {
                    return fmt::format("parameter '{}': {}", parameter.name, error);
                }
                if (target_json.contains("map")) {
                    const nlohmann::json& map = target_json["map"];
                    if (!map.is_string() || !texture_group_target_map_from_name(map.get<std::string>(), target.map) || (target.map == Texture_group_target_map::none)) {
                        return fmt::format("parameter '{}': unknown target map {} (pow2, f32_format)", parameter.name, map.dump());
                    }
                    if (parameter.targets.empty() && parameter.statement.is_null()) {
                        return fmt::format("parameter '{}': the first target gives the kind and range and carries no map; a parameter whose targets all carry one states its kind and default", parameter.name);
                    }
                }
                parameter.targets.push_back(std::move(target));
            }
        } else if (parameter_json.contains("configurations")) {
            parameter.kind = Texture_group_parameter_kind::configuration;
            const nlohmann::json& configurations = parameter_json["configurations"];
            if (!configurations.is_array() || configurations.empty()) {
                return fmt::format("parameter '{}' has no configurations", parameter.name);
            }
            for (const nlohmann::json& configuration_json : configurations) {
                Texture_group_configuration configuration{};
                configuration.label = configuration_json.value("label", std::string{});
                for (const nlohmann::json& value_json : configuration_json.value("values", nlohmann::json::array())) {
                    Texture_group_configuration_value value{};
                    const std::string error = node_parameter_error(value_json, value.node, value.parameter);
                    if (!error.empty() || !value_json.contains("value")) {
                        return fmt::format("parameter '{}': {}", parameter.name, error.empty() ? std::string{"a configuration value needs 'value'"} : error);
                    }
                    value.value = value_json["value"];
                    configuration.values.push_back(std::move(value));
                }
                parameter.configuration_labels.push_back(configuration.label);
                parameter.configurations.push_back(std::move(configuration));
            }
            const int default_index = parameter_json.value("default", 0);
            if ((default_index < 0) || (static_cast<std::size_t>(default_index) >= parameter.configurations.size())) {
                return fmt::format("parameter '{}': default {} is out of range", parameter.name, default_index);
            }
            parameter.value = default_index;
        } else {
            return fmt::format("parameter '{}' has neither 'targets' nor 'configurations'", parameter.name);
        }
        parameters.push_back(std::move(parameter));
    }

    out.subgraph = std::move(subgraph);
    for (const Interface_entry& entry : input_entries) {
        out.input_nodes.push_back(static_cast<Texture_group_input_node*>(entry.node));
    }
    for (const Interface_entry& entry : output_entries) {
        out.output_nodes.push_back(static_cast<Texture_group_output_node*>(entry.node));
    }
    out.input_specs  = std::move(input_specs);
    out.output_specs = std::move(output_specs);
    out.parameters   = std::move(parameters);
    out.same_pins    = same_pins;
    return {};
}

void Texture_group_node::commit_asset(Texture_group_prepared_asset&& prepared, const std::string& asset_key)
{
    release_subgraph();
    m_subgraph = std::move(prepared.subgraph);
    m_subgraph->set_item_host(get_item_host());
    for (const std::shared_ptr<Texture_graph_node>& node : m_subgraph->nodes()) {
        node->set_enclosing_group(this);
    }
    for (std::size_t i = 0, end = prepared.input_nodes.size(); i < end; ++i) {
        prepared.input_nodes[i]->set_group(this, i);
    }
    m_input_nodes  = std::move(prepared.input_nodes);
    m_output_nodes = std::move(prepared.output_nodes);
    if (!prepared.same_pins) {
        set_interface_pins(prepared.input_specs, prepared.output_specs);
    }
    m_parameters = std::move(prepared.parameters);
    make_parameter_sources();
    for (Texture_group_parameter& parameter : m_parameters) {
        if ((parameter.kind == Texture_group_parameter_kind::linked) && !parameter.statement.is_null()) {
            const nlohmann::json default_value = parameter.statement["default"];
            set_parameter_value(parameter, default_value);
        } else if (parameter.kind == Texture_group_parameter_kind::linked) {
            const Texture_group_parameter_target& first = parameter.targets.front();
            Texture_graph_node& first_node = *m_subgraph->nodes()[first.node];
            nlohmann::json first_parameters = nlohmann::json::object();
            first_node.write_parameters(first_parameters);
            const nlohmann::json default_value = first_parameters[first.parameter];
            const erhe::texgen::Node_descriptor* descriptor = first_node.descriptor();
            if ((dynamic_cast<Texture_descriptor_node*>(&first_node) != nullptr) && (descriptor != nullptr)) {
                for (std::size_t i = 0, end = descriptor->parameters.size(); i < end; ++i) {
                    if (descriptor->parameters[i].name == first.parameter) {
                        parameter.widget = descriptor->parameters[i];
                        parameter.widget->label = parameter.label;
                        // A size exponent that also sizes a target stays within the target sizes.
                        const bool sizes_target = std::any_of(
                            parameter.targets.begin(), parameter.targets.end(),
                            [](const Texture_group_parameter_target& target) { return target.map == Texture_group_target_map::pow2; }
                        );
                        if (sizes_target && (parameter.widget->kind == erhe::texgen::Parameter_kind::size_parameter)) {
                            parameter.widget->min_size_exponent = std::max(parameter.widget->min_size_exponent, texture_group_min_size_exponent);
                            parameter.widget->max_size_exponent = std::min(parameter.widget->max_size_exponent, texture_group_max_size_exponent);
                        }
                        parameter.widget_parameter_index = i;
                        break;
                    }
                }
            }
            set_parameter_value(parameter, default_value);
        } else {
            const nlohmann::json default_value = parameter.value;
            set_parameter_value(parameter, default_value);
        }
    }
    m_asset_key = asset_key;
    m_state     = Texture_group_state::loaded;
    m_error.clear();
    resolve_inner_expressions();
    apply_failed_values();
    log_graph_editor->info(
        "Texture group: loaded '{}' ({} nodes, {} inputs, {} outputs, {} parameters)",
        asset_key, m_subgraph->nodes().size(), m_input_nodes.size(), m_output_nodes.size(), m_parameters.size()
    );
}

void Texture_group_node::load_asset(const nlohmann::json& root, const std::string& asset_key, const nlohmann::json& saved_interface)
{
    m_asset_key = asset_key;
    Texture_group_prepared_asset prepared{};
    std::string error = prepare_asset(root, asset_key, prepared);
    if (error.empty()) {
        error = saved_interface_mismatch(saved_interface, prepared.input_specs, prepared.output_specs);
    }
    if (!error.empty()) {
        fail(std::move(error), saved_interface);
        return;
    }
    commit_asset(std::move(prepared), asset_key);
}

auto Texture_group_node::saved_interface_mismatch(
    const nlohmann::json&                      saved_interface,
    const std::vector<Texture_group_pin_spec>& inputs,
    const std::vector<Texture_group_pin_spec>& outputs
) const -> std::string
{
    // The saved graph's links name pins by slot, so an asset with other pins loads as a failed group with the saved ones.
    std::vector<Texture_group_pin_spec> saved_inputs;
    std::vector<Texture_group_pin_spec> saved_outputs;
    if (
        !saved_interface.is_object() ||
        !parse_pin_specs(saved_interface.value("inputs",  nlohmann::json::array()), saved_inputs) ||
        !parse_pin_specs(saved_interface.value("outputs", nlohmann::json::array()), saved_outputs)
    ) {
        return {};
    }
    if (specs_equal(saved_inputs, inputs) && specs_equal(saved_outputs, outputs)) {
        return {};
    }
    return fmt::format(
        "the asset's pins (inputs [{}], outputs [{}]) differ from the saved pins (inputs [{}], outputs [{}]); {}",
        describe_specs(inputs), describe_specs(outputs), describe_specs(saved_inputs), describe_specs(saved_outputs),
        (m_library != nullptr) ? "replace the node to take the library's pins" : (m_embedded ? "replace the node to take the embedded asset's pins" : "disconnect the pins and set the path again to take the asset's")
    );
}

void Texture_group_node::apply_failed_values()
{
    for (Texture_group_parameter& parameter : m_parameters) {
        const nlohmann::json::const_iterator value = m_failed_values.find(parameter.name);
        if ((value != m_failed_values.end()) && parameter_value_refusal(parameter, *value).empty()) {
            set_parameter_value(parameter, *value);
        }
    }
    m_failed_values = nlohmann::json::object();
}

auto Texture_group_node::reload_asset(const nlohmann::json& root, const std::string& asset_key) -> std::string
{
    Texture_group_prepared_asset prepared{};
    std::string error = prepare_asset(root, asset_key, prepared);
    if (!error.empty()) {
        log_graph_editor->warn("Texture group: reload of '{}' refused, the group keeps its previous asset: {}", asset_key, error);
        return error;
    }
    std::vector<Texture_group_parameter> previous = std::move(m_parameters);
    commit_asset(std::move(prepared), asset_key);
    // The instance's own values outlive the reload where the parameter still takes them.
    for (Texture_group_parameter& parameter : m_parameters) {
        for (const Texture_group_parameter& old : previous) {
            if ((old.name == parameter.name) && (old.kind == parameter.kind) && parameter_value_refusal(parameter, old.value).empty()) {
                set_parameter_value(parameter, old.value);
            }
        }
    }
    mark_dirty();
    set_committed_parameters(dump_parameters()); // the baseline of the next parameter undo
    return {};
}

auto Texture_group_node::replace_embedded_group(const std::shared_ptr<const Embedded_group>& entry) -> std::string
{
    // prepare_asset() resolves the nested entries and the guard key through m_embedded.
    const std::shared_ptr<const Embedded_group> previous = m_embedded;
    const std::string previous_type = get_factory_type_name();
    m_embedded = entry;
    set_factory_type_name(entry->name);
    std::string error = reload_asset(entry->asset, fmt::format("embedded:{}", entry->name));
    if (!error.empty()) {
        m_embedded = previous;
        set_factory_type_name(previous_type);
    }
    return error;
}

void Texture_group_node::set_parameter_value(Texture_group_parameter& parameter, const nlohmann::json& value)
{
    // The edit reaches every target at once; the targets mark the group dirty.
    if (parameter.kind == Texture_group_parameter_kind::linked) {
        parameter.value = value;
        update_parameter_source(parameter);
        for (const Texture_group_parameter_target& target : parameter.targets) {
            if (m_subgraph->nodes()[target.node]->has_parameter_expression(target.parameter)) {
                continue; // the target's expression drives it
            }
            nlohmann::json in = nlohmann::json::object();
            if (!apply_texture_group_target_map(target.map, value, in[target.parameter])) {
                log_graph_editor->warn("Texture group '{}': {} does not take map {} of '{}'", m_asset_key, value.dump(), texture_group_target_map_name(target.map), parameter.name);
                continue;
            }
            m_subgraph->nodes()[target.node]->read_parameters(in);
        }
        return;
    }
    const std::size_t index = value.get<std::size_t>();
    parameter.value = index;
    update_parameter_source(parameter);
    for (const Texture_group_configuration_value& entry : parameter.configurations[index].values) {
        if (m_subgraph->nodes()[entry.node]->has_parameter_expression(entry.parameter)) {
            continue;
        }
        nlohmann::json in = nlohmann::json::object();
        in[entry.parameter] = entry.value;
        m_subgraph->nodes()[entry.node]->read_parameters(in);
    }
}

auto Texture_group_node::parameter_value_refusal(const Texture_group_parameter& parameter, const nlohmann::json& value) const -> std::string
{
    if (parameter.kind == Texture_group_parameter_kind::configuration) {
        if (!value.is_number_integer() || (value.get<std::int64_t>() < 0) || (value.get<std::size_t>() >= parameter.configurations.size())) {
            return fmt::format("'{}' takes a configuration index below {}", parameter.name, parameter.configurations.size());
        }
        return {};
    }
    if (!same_json_kind(parameter.value, value)) {
        return fmt::format("'{}' takes a value like {}", parameter.name, parameter.value.dump());
    }
    if (!parameter.statement.is_null()) {
        if ((parameter.statement["kind"] == "size") && !value.is_number_integer()) {
            return fmt::format("'{}' takes an integer", parameter.name);
        }
        if (value.is_number() && (
            (parameter.statement.contains("min") && (value.get<double>() < parameter.statement["min"].get<double>())) ||
            (parameter.statement.contains("max") && (value.get<double>() > parameter.statement["max"].get<double>()))
        )) {
            return fmt::format("'{}' takes a value in [{}, {}]", parameter.name, parameter.statement.value("min", nlohmann::json{}).dump(), parameter.statement.value("max", nlohmann::json{}).dump());
        }
    }
    nlohmann::json mapped;
    for (const Texture_group_parameter_target& target : parameter.targets) {
        if (!apply_texture_group_target_map(target.map, value, mapped)) {
            return fmt::format("'{}': {} does not take the target map {}", parameter.name, value.dump(), texture_group_target_map_name(target.map));
        }
    }
    return {};
}

void Texture_group_node::read_parameters(const nlohmann::json& in)
{
    if ((m_library != nullptr) || m_missing_library_type || m_embedded) {
        // The type names the asset; a saved graph's pins are kept for an asset that failed or has other pins.
        if (in.contains("interface")) {
            if (m_state == Texture_group_state::failed) {
                apply_saved_interface(in["interface"]);
            } else if (!has_links()) {
                std::string mismatch = saved_interface_mismatch(in["interface"], pin_specs_of(get_input_pins()), pin_specs_of(get_output_pins()));
                if (!mismatch.empty()) {
                    fail(std::move(mismatch), in["interface"]);
                }
            }
        }
    } else if (in.contains("path") && in["path"].is_string()) {
        const std::string path = in["path"].get<std::string>();
        // A failed asset is read again when its path is set again.
        if ((path != m_path) || (m_state == Texture_group_state::failed)) {
            if (path != m_path) {
                m_failed_values = nlohmann::json::object(); // values of another asset
            }
            m_path = path;
            load_path(in.value("interface", nlohmann::json{}));
            mark_dirty();
        }
    }
    if (m_state == Texture_group_state::failed) {
        for (const auto& [key, value] : in.items()) {
            if ((key != "path") && (key != "interface")) {
                m_failed_values[key] = value;
            }
        }
    }
    for (Texture_group_parameter& parameter : m_parameters) {
        if (!in.contains(parameter.name)) {
            continue;
        }
        const nlohmann::json& value = in[parameter.name];
        const std::string refusal = parameter_value_refusal(parameter, value);
        if (!refusal.empty()) {
            log_graph_editor->warn("Texture group '{}': {}", m_path.empty() ? m_asset_key : m_path, refusal);
            continue;
        }
        set_parameter_value(parameter, value);
    }
    Texture_graph_node::on_dirty();
    invalidate_expression_readers();
}

auto Texture_group_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    if (in.contains("interface") && (in["interface"] != write_interface())) {
        return "'interface' is the group's pins, written by the group; it is not set";
    }
    if (in.contains("path")) {
        if (m_missing_library_type) {
            return fmt::format("'{}' is a saved library group; 'path' does not apply", get_factory_type_name());
        }
        if (m_library != nullptr) {
            return fmt::format("the asset of a library group is its type '{}'; 'path' does not apply", m_library->name);
        }
        if (m_embedded) {
            return fmt::format("the asset of an embedded group is its type '{}'; 'path' does not apply", m_embedded->name);
        }
        if (!in["path"].is_string()) {
            return "'path' must be a string";
        }
        if ((in["path"].get<std::string>() != m_path) && has_links()) {
            return "the asset of a linked group cannot change; disconnect its pins first";
        }
        return {}; // the parameters of another asset are read after it loads
    }
    for (const Texture_group_parameter& parameter : m_parameters) {
        if (in.contains(parameter.name)) {
            std::string refusal = parameter_value_refusal(parameter, in[parameter.name]);
            if (!refusal.empty()) {
                return refusal;
            }
        }
    }
    return {};
}

auto Texture_group_node::write_interface() const -> nlohmann::json
{
    return nlohmann::json{
        {"inputs",  pin_specs_json(get_input_pins())},
        {"outputs", pin_specs_json(get_output_pins())}
    };
}

void Texture_group_node::write_parameters(nlohmann::json& out) const
{
    if ((m_library == nullptr) && !m_missing_library_type && !m_embedded) {
        out["path"] = m_path; // a library or embedded group's type names its asset
    }
    out["interface"] = write_interface();
    for (const auto& [key, value] : m_failed_values.items()) {
        out[key] = value;
    }
    for (const Texture_group_parameter& parameter : m_parameters) {
        out[parameter.name] = parameter.value;
    }
}

void Texture_group_node::on_dirty()
{
    // Any change from outside the subgraph may change what enters it.
    m_inputs_dirty = true;
    Texture_graph_node::on_dirty();
}

void Texture_group_node::on_inner_change()
{
    Texture_graph_node::on_dirty();
}

void Texture_group_node::evaluate(Texture_graph&)
{
    pull_inputs();
    if (!m_subgraph) {
        return;
    }
    if (m_inputs_dirty) {
        for (Texture_group_input_node* input_node : m_input_nodes) {
            input_node->mark_dirty();
        }
        m_inputs_dirty = false;
    }
    m_subgraph->graph().evaluate_subgraph_if_dirty();
}

auto Texture_group_node::get_linked_output(const std::size_t i) const -> Texture_payload
{
    return (i < m_output_nodes.size()) ? m_output_nodes[i]->resolve() : Texture_payload{};
}

auto Texture_group_node::forwards_outputs() const -> bool
{
    return true;
}

auto Texture_group_node::exports_input() const -> bool
{
    return false;
}

void Texture_group_node::render_inner_targets(App_context& context, Texture_renderer& renderer)
{
    if (!m_subgraph) {
        return;
    }
    // Topological order (the subgraph is sorted by its evaluation): sampled targets render before their consumers.
    for (erhe::graph::Node* graph_node : m_subgraph->graph().get_nodes()) {
        Texture_graph_node* node = dynamic_cast<Texture_graph_node*>(graph_node);
        if ((node == nullptr) || !node->preview_needs_render()) {
            continue;
        }
        node->clear_preview_needs_render();
        if (Texture_group_node* inner_group = dynamic_cast<Texture_group_node*>(node); inner_group != nullptr) {
            inner_group->render_inner_targets(context, renderer);
        } else if (node->is_sampler_source()) {
            node->render_products(context, renderer);
        }
    }
}

auto Texture_group_node::request_inner_programs(Texture_renderer& renderer) -> Texture_program_state
{
    Texture_program_state state = Texture_program_state::ready;
    if (!m_subgraph) {
        return state;
    }
    // The nodes render_inner_targets() renders; every request is made, so their compiles run together.
    for (erhe::graph::Node* graph_node : m_subgraph->graph().get_nodes()) {
        Texture_graph_node* node = dynamic_cast<Texture_graph_node*>(graph_node);
        if ((node == nullptr) || !node->preview_needs_render()) {
            continue;
        }
        if (Texture_group_node* inner_group = dynamic_cast<Texture_group_node*>(node); inner_group != nullptr) {
            state = combine_program_states(state, inner_group->request_inner_programs(renderer));
        } else if (node->is_sampler_source()) {
            state = combine_program_states(state, node->request_programs(renderer));
        }
    }
    return state;
}

void Texture_group_node::render_products(App_context& context, Texture_renderer& renderer)
{
    const bool has_output = !get_output_pins().empty();
    const Texture_input input{
        .source = has_output ? get_linked_output(0) : Texture_payload{},
        .type   = has_output ? pin_key_to_value_type(get_output_pins().at(0).get_key()) : erhe::texgen::Value_type::rgba
    };
    const Texture_compose_dag dag = (input.source.source_node != nullptr) ? build_texture_input_dag(input) : Texture_compose_dag{};

    // All inner targets and the preview render with ready programs, or none does (the previous images stay).
    Texture_program_state state = request_inner_programs(renderer);
    if (input.source.source_node != nullptr) {
        state = combine_program_states(state, request_dag_program(renderer, dag, m_preview_texture));
    }
    if (state == Texture_program_state::pending) {
        return;
    }

    render_inner_targets(context, renderer);
    if (!has_output) {
        return;
    }
    if (input.source.source_node == nullptr) {
        m_preview_texture.reset();
        return;
    }
    render_preview_dag(context, renderer, dag);
}

void Texture_group_node::release_intermediates()
{
    Texture_graph_node::release_intermediates();
    if (!m_subgraph) {
        return;
    }
    for (const std::shared_ptr<Texture_graph_node>& node : m_subgraph->nodes()) {
        node->release_intermediates();
    }
}

void Texture_group_node::collect_textures(Texture_graph_textures& out) const
{
    Texture_graph_node::collect_textures(out);
    if (!m_subgraph) {
        return;
    }
    for (const std::shared_ptr<Texture_graph_node>& node : m_subgraph->nodes()) {
        node->collect_textures(out);
    }
}

auto Texture_group_node::has_run_in_progress() const -> bool
{
    if (!m_subgraph) {
        return false;
    }
    const std::vector<std::shared_ptr<Texture_graph_node>>& nodes = m_subgraph->nodes();
    return std::any_of(
        nodes.begin(), nodes.end(),
        [](const std::shared_ptr<Texture_graph_node>& node) -> bool { return node->has_run_in_progress(); }
    );
}

void Texture_group_node::on_removed_from_graph()
{
    // The subgraph stays (an undo re-inserts this node with its pins); its side effects are released.
    m_preview_texture.reset();
    if (!m_subgraph) {
        return;
    }
    for (const std::shared_ptr<Texture_graph_node>& node : m_subgraph->nodes()) {
        node->on_removed_from_graph();
    }
    m_subgraph->graph().mark_dirty();
}

void Texture_group_node::set_item_host(erhe::Item_host* item_host)
{
    Texture_graph_node::set_item_host(item_host);
    if (m_subgraph) {
        m_subgraph->set_item_host(item_host);
    }
}

void Texture_group_node::imgui()
{
    graph_text_line();
    ImGui::TextUnformatted("Asset");
    if (m_library != nullptr) {
        graph_text_line();
        ImGui::Text("Library: %s", m_library->label.c_str());
    } else if (m_missing_library_type) {
        graph_text_line();
        ImGui::Text("Library: %s", get_factory_type_name().c_str());
    } else if (m_embedded) {
        graph_text_line();
        ImGui::Text("Embedded: %s", m_embedded->name.c_str());
    } else if (has_links()) {
        graph_text_line();
        ImGui::TextUnformatted(m_path.c_str());
    } else {
        graph_line();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputText("##path", &m_path_edit);
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            if (m_path_edit != m_path) {
                m_failed_values = nlohmann::json::object(); // values of another asset
            }
            m_path = m_path_edit;
            load_path(nlohmann::json{});
            mark_dirty();
        }
    }
    switch (m_state) {
        case Texture_group_state::empty:  graph_text_line(); ImGui::TextUnformatted("(no asset)"); break;
        case Texture_group_state::loaded: graph_text_line(); ImGui::Text("Nodes: %zu", m_subgraph->nodes().size()); break;
        case Texture_group_state::failed: graph_text_line(); ImGui::TextColored(ImVec4{1.0f, 0.4f, 0.3f, 1.0f}, "Failed: %s", m_error.c_str()); break;
        default: break;
    }
    for (std::size_t i = 0, end = m_parameters.size(); i < end; ++i) {
        Texture_group_parameter& parameter = m_parameters[i];
        ImGui::PushID(static_cast<int>(i));
        if (parameter.kind == Texture_group_parameter_kind::configuration) {
            int index = parameter.value.get<int>();
            graph_parameter_row(parameter.label.c_str());
            if (imgui_enum_combo(parameter.label.c_str(), index, parameter.configuration_labels, content_scale())) {
                set_parameter_value(parameter, nlohmann::json(index));
            }
        } else if (parameter.widget.has_value()) {
            const Texture_group_parameter_target& first = parameter.targets.front();
            Texture_descriptor_node* target = static_cast<Texture_descriptor_node*>(m_subgraph->nodes()[first.node].get());
            if (texture_parameter_widget(parameter.widget.value(), target->parameter_value(parameter.widget_parameter_index), content_scale())) {
                nlohmann::json target_parameters = nlohmann::json::object();
                target->write_parameters(target_parameters);
                set_parameter_value(parameter, target_parameters[first.parameter]);
            }
        } else if (parameter.value.is_boolean()) {
            bool value = parameter.value.get<bool>();
            graph_parameter_row(parameter.label.c_str());
            if (ImGui::Checkbox("##bool", &value)) {
                set_parameter_value(parameter, nlohmann::json(value));
            }
        } else if (parameter.value.is_number_integer()) {
            int value = parameter.value.get<int>();
            const int min_value = parameter.statement.is_object() ? parameter.statement.value("min", 0) : 0;
            const int max_value = parameter.statement.is_object() ? parameter.statement.value("max", 0) : 0;
            graph_parameter_row(parameter.label.c_str());
            if (ImGui::DragInt("##int", &value, 0.1f, min_value, max_value) && parameter_value_refusal(parameter, nlohmann::json(value)).empty()) {
                set_parameter_value(parameter, nlohmann::json(value));
            }
        } else if (parameter.value.is_number()) {
            float value = parameter.value.get<float>();
            const float min_value = parameter.statement.is_object() ? parameter.statement.value("min", 0.0f) : 0.0f;
            const float max_value = parameter.statement.is_object() ? parameter.statement.value("max", 0.0f) : 0.0f;
            graph_parameter_row(parameter.label.c_str());
            if (ImGui::DragFloat("##float", &value, 0.01f, min_value, max_value) && parameter_value_refusal(parameter, nlohmann::json(value)).empty()) {
                set_parameter_value(parameter, nlohmann::json(value));
            }
        } else {
            graph_text_line();
            ImGui::Text("%s (set over MCP)", parameter.label.c_str());
        }
        ImGui::PopID();
    }
}

auto Texture_group_node::get_state() const -> Texture_group_state
{
    return m_state;
}

auto Texture_group_node::get_error() const -> const std::string&
{
    return m_error;
}

auto Texture_group_node::get_path() const -> const std::string&
{
    return m_path;
}

auto Texture_group_node::get_asset_key() const -> const std::string&
{
    return m_asset_key;
}

auto Texture_group_node::get_parameters() const -> const std::vector<Texture_group_parameter>&
{
    return m_parameters;
}

auto Texture_group_node::get_subgraph() const -> const std::shared_ptr<Graph_texture>&
{
    return m_subgraph;
}

} // namespace editor
