#include "schematic/schematic_handle_nodes.hpp"

#include "editor_log.hpp"
#include "geometry_graph/geometry_graph_owner.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "level/kit_field_reader.hpp"
#include "schematic/schematic_anchor_row.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_scene/node.hpp"

#include <fmt/format.h>
#include <glm/gtc/type_ptr.hpp>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <utility>

namespace editor {

using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;

namespace {

constexpr uint32_t none = erhe::property::Property_flags::none; // the graph JSON is the serializer

[[nodiscard]] auto is_finite(const glm::vec3& v) -> bool
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

[[nodiscard]] auto make_ui(const char* const label) -> Property_ui
{
    return Property_ui{.step = 0.01f, .group = "Parameters", .label = label};
}

} // anonymous namespace

auto is_schematic_handle_type(const std::string_view type_name) -> bool
{
    return type_name == c_handle_distance_type_name;
}

auto Schematic_handle_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Schematic_handle_node");
    return s_id;
}

auto Schematic_handle_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<float> Schematic_handle_node::value_property = Property<float>::register_member(
    "value", Schematic_handle_node::property_owner_type(), &Schematic_handle_node::m_value, Property_metadata{.flags = none, .ui = make_ui("Value")}, mark_node_dirty
);
const Property<float> Schematic_handle_node::min_property = Property<float>::register_member(
    "min", Schematic_handle_node::property_owner_type(), &Schematic_handle_node::m_min, Property_metadata{.flags = none, .ui = make_ui("Min")}, mark_node_dirty
);
const Property<float> Schematic_handle_node::max_property = Property<float>::register_member(
    "max", Schematic_handle_node::property_owner_type(), &Schematic_handle_node::m_max, Property_metadata{.flags = none, .ui = make_ui("Max")}, mark_node_dirty
);
const Property<float> Schematic_handle_node::snap_property = Property<float>::register_member(
    "snap", Schematic_handle_node::property_owner_type(), &Schematic_handle_node::m_snap, Property_metadata{.flags = none, .ui = make_ui("Snap")}, mark_node_dirty
);
const Property<glm::vec3> Schematic_handle_node::origin_property = Property<glm::vec3>::register_member(
    "origin", Schematic_handle_node::property_owner_type(), &Schematic_handle_node::m_origin, Property_metadata{.flags = none, .ui = make_ui("Origin")}, mark_node_dirty
);

Schematic_handle_node::Schematic_handle_node(App_context& context, const char* const label)
    : Geometry_graph_node{label}
    , m_context          {context}
{
    make_input_pin (Geometry_pin_key::float_value, "value");
    make_input_pin (Geometry_pin_key::vec3_value,  "origin");
    make_output_pin(Geometry_pin_key::float_value, "value");
}

auto Schematic_handle_node::is_linked(const std::size_t input_slot) const -> bool
{
    return !get_input_pins()[input_slot].get_links().empty();
}

auto Schematic_handle_node::get_vec3_input(const std::size_t input_slot, const glm::vec3& constant) const -> glm::vec3
{
    return is_linked(input_slot) ? get_input(input_slot).get_vec3(constant) : constant;
}

auto Schematic_handle_node::get_value() const -> float
{
    const float value = is_linked(c_value_slot) ? get_input(c_value_slot).get_float(m_value) : m_value;
    return (m_min <= m_max) ? std::clamp(value, m_min, m_max) : value;
}

auto Schematic_handle_node::get_min() const -> float
{
    return (m_min <= m_max) ? m_min : std::numeric_limits<float>::lowest();
}

auto Schematic_handle_node::get_max() const -> float
{
    return (m_min <= m_max) ? m_max : std::numeric_limits<float>::max();
}

auto Schematic_handle_node::get_snap() const -> float
{
    return m_snap;
}

auto Schematic_handle_node::get_value_driver() const -> const erhe::graph::Pin*
{
    return is_linked(c_value_slot) ? get_input_pins()[c_value_slot].get_links().front()->get_source() : nullptr;
}

void Schematic_handle_node::set_dragged_value(const float value)
{
    if (value != m_value) {
        m_value = value;
        mark_dirty();
    }
}

auto Schematic_handle_node::get_anchor() const -> std::shared_ptr<erhe::scene::Node>
{
    const std::shared_ptr<IGeometry_graph_owner> owner  = get_owner();
    std::shared_ptr<erhe::scene::Node>           anchor = m_anchor.lock();
    return (anchor && owner && (anchor->get_item_host() != nullptr) && (anchor->get_item_host() == owner->get_owner_item().get_item_host()))
        ? anchor
        : std::shared_ptr<erhe::scene::Node>{};
}

auto Schematic_handle_node::get_anchor_uid() const -> const std::string&
{
    return m_anchor_uid;
}

void Schematic_handle_node::set_anchor(const std::shared_ptr<erhe::scene::Node>& node)
{
    m_anchor        = node;
    m_anchor_uid    = node ? node->get_gltf_uid() : std::string{};
    m_anchor_search = Anchor_search::done;
    mark_dirty();
}

auto Schematic_handle_node::is_anchor_missing() const -> bool
{
    return !m_anchor_uid.empty() && m_anchor.expired();
}

auto Schematic_handle_node::take_anchor_uid_change() -> bool
{
    const bool is_new = (m_anchor_search == Anchor_search::pending);
    if (is_new) {
        m_anchor_search = Anchor_search::done;
    }
    return is_new;
}

void Schematic_handle_node::offer_anchor(const std::shared_ptr<erhe::scene::Node>& node)
{
    if ((m_anchor_search == Anchor_search::ambiguous) || (node->get_gltf_uid() != m_anchor_uid)) {
        return;
    }
    if (const std::shared_ptr<erhe::scene::Node> other = m_anchor.lock(); other && (other != node)) {
        m_anchor.reset();
        m_anchor_search = Anchor_search::ambiguous;
        return;
    }
    m_anchor = node;
}

auto Schematic_handle_node::read_frame(glm::mat4& out_world_from_frame) const -> const char*
{
    out_world_from_frame = glm::mat4{1.0f};
    if (m_anchor_uid.empty()) {
        return nullptr;
    }
    const std::shared_ptr<erhe::scene::Node> anchor = get_anchor();
    if (!anchor) {
        return (m_anchor_search == Anchor_search::ambiguous) ? "No handle: more than one scene node has the uid of the anchor" : "No handle: the anchor is not in the scene";
    }
    out_world_from_frame = anchor->world_from_node();
    return nullptr;
}

void Schematic_handle_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const float value = get_value();
    set_output(0, std::isfinite(value) ? Geometry_payload{.value = value} : Geometry_payload{});
}

auto Schematic_handle_node::get_evaluation_problem() const -> std::string
{
    return std::isfinite(get_value()) ? std::string{} : std::string{"the value is not finite"};
}

auto Schematic_handle_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    if (const std::string problem = get_evaluation_problem(); !problem.empty()) {
        warnings.push_back(fmt::format("No output: {}", problem));
    }
    if (const Schematic_handle handle = get_handle(); handle.problem != nullptr) {
        warnings.emplace_back(handle.problem);
    }
    if (!(m_min <= m_max)) {
        warnings.emplace_back("Min is above max: the value has no range");
    }
    return warnings;
}

auto Schematic_handle_node::vec3_row(const std::size_t input_slot, glm::vec3& constant) -> bool
{
    const glm::vec3 shown = get_vec3_input(input_slot, constant);
    return graph_input_row(get_input_pins()[input_slot], glm::value_ptr(constant), is_linked(input_slot) ? glm::value_ptr(shown) : nullptr, 3);
}

auto Schematic_handle_node::float_row(const char* const label, float& value) -> bool
{
    graph_parameter_row(label);
    ImGui::PushID(label);
    const bool is_changed = ImGui::DragFloat("##value", &value, 0.01f);
    ImGui::PopID();
    return is_changed;
}

auto Schematic_handle_node::anchor_row() -> bool
{
    graph_parameter_row("Anchor");
    std::shared_ptr<erhe::scene::Node> anchor = get_anchor();
    if (!schematic_anchor_row(m_context, m_anchor_uid.empty() ? "(drop node)" : "(not in scene)", anchor)) {
        return false;
    }
    if (anchor && (anchor->get_item_host() != get_owner()->get_owner_item().get_item_host())) {
        log_graph_editor->warn("{}: '{}' is no anchor, it is of another scene", get_name(), anchor->get_name());
        return false;
    }
    set_anchor(anchor);
    return true;
}

void Schematic_handle_node::unregistered_parameters_imgui(App_context& context)
{
    // The edit gesture of properties_imgui()
    if (m_committed_parameters.empty()) {
        m_committed_parameters = dump_parameters();
    }
    if (anchor_row()) {
        note_widget_change();
    }
    commit_parameter_edit(context);
}

void Schematic_handle_node::imgui()
{
    const float shown = get_value();
    if (graph_input_row(get_input_pins()[c_value_slot], &m_value, is_linked(c_value_slot) ? &shown : nullptr, 1)) { mark_dirty(); }
    graph_line_pin(get_output_pins()[0]);
    static_cast<void>(anchor_row()); // set_anchor() marks the node dirty
    if (vec3_row(c_origin_slot, m_origin)) { mark_dirty(); }
    kind_imgui();
    if (float_row("Min",  m_min )) { mark_dirty(); }
    if (float_row("Max",  m_max )) { mark_dirty(); }
    if (float_row("Snap", m_snap)) { mark_dirty(); }
    graph_show_warnings(*this);
}

void Schematic_handle_node::write_float(nlohmann::json& out, const char* const key, const float value)
{
    out[key] = std::isfinite(value) ? nlohmann::json(value) : nlohmann::json(nullptr);
}

void Schematic_handle_node::write_parameters(nlohmann::json& out) const
{
    out[std::string{c_schematic_anchor_parameter}] = m_anchor_uid;
    write_float(out, "value", m_value);
    write_float(out, "min",   m_min);
    write_float(out, "max",   m_max);
    write_float(out, "snap",  m_snap);
    write_vec3 (out, "origin", m_origin);
}

void Schematic_handle_node::read_float(Kit_field_reader& reader, const char* const key, float& out)
{
    if (const nlohmann::json* const value = reader.find(key); (value != nullptr) && value->is_null()) {
        out = std::numeric_limits<float>::quiet_NaN();
    } else {
        reader.read_float(key, out);
    }
}

void Schematic_handle_node::read_vec3(Kit_field_reader& reader, const char* const key, glm::vec3& out)
{
    const nlohmann::json* const value = reader.find(key);
    if ((value != nullptr) && value->is_array() && std::ranges::any_of(*value, [](const nlohmann::json& component) { return component.is_null(); })) {
        out = glm::vec3{std::numeric_limits<float>::quiet_NaN()};
    } else {
        reader.read_vec3(key, out);
    }
}

auto Schematic_handle_node::read_fields(const nlohmann::json& in) -> std::string
{
    std::string      anchor_uid = m_anchor_uid;
    Kit_field_reader reader{in};
    reader.read_text(c_schematic_anchor_parameter.data(), anchor_uid);
    read_float(reader, "value",  m_value);
    read_float(reader, "min",    m_min);
    read_float(reader, "max",    m_max);
    read_float(reader, "snap",   m_snap);
    read_vec3 (reader, "origin", m_origin);
    read_kind_fields(reader);
    if (anchor_uid != m_anchor_uid) {
        m_anchor_uid = std::move(anchor_uid);
        m_anchor.reset();
        m_anchor_search = Anchor_search::pending;
    }
    return reader.finish();
}

void Schematic_handle_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in); !refusal.empty()) {
        log_graph_editor->warn("{} node: {}", get_name(), refusal);
    }
    mark_dirty();
}

auto Handle_distance_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Schematic_handle_node::property_owner_type(), "Handle_distance_node");
    return s_id;
}

auto Handle_distance_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<glm::vec3> Handle_distance_node::axis_property = Property<glm::vec3>::register_member(
    "axis", Handle_distance_node::property_owner_type(), &Handle_distance_node::m_axis, Property_metadata{.flags = none, .ui = make_ui("Axis")}, mark_node_dirty
);
const Property<float> Handle_distance_node::meters_per_unit_property = Property<float>::register_member(
    "meters_per_unit", Handle_distance_node::property_owner_type(), &Handle_distance_node::m_meters_per_unit,
    Property_metadata{.flags = none, .ui = make_ui("Meters per Unit")}, mark_node_dirty
);

Handle_distance_node::Handle_distance_node(App_context& context)
    : Schematic_handle_node{context, "Distance Handle"}
{
    make_input_pin(Geometry_pin_key::vec3_value, "axis");
}

auto Handle_distance_node::get_handle() const -> Schematic_handle
{
    Schematic_handle handle{.kind = Schematic_handle_kind::distance};
    glm::mat4        world_from_frame;
    handle.problem = read_frame(world_from_frame);
    if (handle.problem != nullptr) {
        return handle;
    }
    const float     value  = get_value();
    const glm::vec3 origin = get_vec3_input(c_origin_slot, m_origin);
    const glm::vec3 step   = m_meters_per_unit * get_vec3_input(c_axis_slot, m_axis); // in the frame, for a value of 1
    if (!std::isfinite(value) || !is_finite(origin) || !is_finite(step)) {
        handle.problem = "No handle: the value, the origin or the axis is not finite";
        return handle;
    }
    if (!(glm::length(step) > 0.0f)) {
        handle.problem = "No handle: the axis or the meters per unit are zero";
        return handle;
    }
    const glm::vec3 world_step = glm::mat3{world_from_frame} * step;
    handle.world_per_unit  = glm::length(world_step);
    handle.meters_per_unit = glm::length(step);
    handle.start           = glm::vec3{world_from_frame * glm::vec4{origin, 1.0f}};
    handle.grip            = handle.start + (value * world_step);
    if (!(handle.world_per_unit > 0.0f) || !is_finite(world_step) || !is_finite(handle.grip)) {
        handle.problem = "No handle: the anchor's scale leaves the axis no length";
        return handle;
    }
    handle.direction = world_step / handle.world_per_unit;
    return handle;
}

void Handle_distance_node::write_readout(const float value, std::string& out) const
{
    fmt::format_to(std::back_inserter(out), "{} {:.3f}", get_name(), value);
    if (m_meters_per_unit == 1.0f) {
        out += " m";
    }
}

void Handle_distance_node::write_change(const float change, std::string& out) const
{
    fmt::format_to(std::back_inserter(out), "{:+.3f}", (std::abs(change) < 0.0005f) ? 0.0f : change);
    if (m_meters_per_unit == 1.0f) {
        out += " m";
    }
}

void Handle_distance_node::kind_imgui()
{
    if (vec3_row(c_axis_slot, m_axis)) { mark_dirty(); }
    if (float_row("Meters per Unit", m_meters_per_unit)) { mark_dirty(); }
}

void Handle_distance_node::write_parameters(nlohmann::json& out) const
{
    Schematic_handle_node::write_parameters(out);
    write_vec3 (out, "axis", m_axis);
    write_float(out, "meters_per_unit", m_meters_per_unit);
}

auto Handle_distance_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Handle_distance_node read{m_context};
    return read.read_fields(in);
}

void Handle_distance_node::read_kind_fields(Kit_field_reader& reader)
{
    read_vec3 (reader, "axis", m_axis);
    read_float(reader, "meters_per_unit", m_meters_per_unit);
}

} // namespace editor
