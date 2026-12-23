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

constexpr erhe::property::Enum_entry c_plane_entries[] = {
    {"Free", static_cast<int32_t>(Schematic_plane::free)},
    {"XZ",   static_cast<int32_t>(Schematic_plane::xz)},
    {"XY",   static_cast<int32_t>(Schematic_plane::xy)},
    {"YZ",   static_cast<int32_t>(Schematic_plane::yz)}
};
const erhe::property::Enum_info c_plane_enum_info{"Schematic_plane", c_plane_entries};

constexpr erhe::property::Enum_entry c_point_snap_entries[] = {
    {"Step",         static_cast<int32_t>(Schematic_point_snap::step)},
    {"Level Module", static_cast<int32_t>(Schematic_point_snap::module)}
};
const erhe::property::Enum_info c_point_snap_enum_info{"Schematic_point_snap", c_point_snap_entries};

[[nodiscard]] auto get_moved_axes(const Schematic_plane plane) -> glm::bvec3
{
    switch (plane) {
        case Schematic_plane::xz: return glm::bvec3{true,  false, true };
        case Schematic_plane::xy: return glm::bvec3{true,  true,  false};
        case Schematic_plane::yz: return glm::bvec3{false, true,  true };
        case Schematic_plane::free: break;
    }
    return glm::bvec3{true};
}

} // anonymous namespace

auto c_str(const Schematic_plane plane) -> const char*
{
    switch (plane) {
        case Schematic_plane::free: return "free";
        case Schematic_plane::xz:   return "xz";
        case Schematic_plane::xy:   return "xy";
        case Schematic_plane::yz:   return "yz";
        default:                    return "?";
    }
}

auto c_str(const Schematic_point_snap snap) -> const char*
{
    switch (snap) {
        case Schematic_point_snap::step:   return "step";
        case Schematic_point_snap::module: return "module";
        default:                           return "?";
    }
}

auto is_schematic_handle_type(const std::string_view type_name) -> bool
{
    return (type_name == c_handle_distance_type_name) || (type_name == c_handle_angle_type_name) || (type_name == c_handle_point_type_name);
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

const Property<glm::vec3> Schematic_handle_node::origin_property = Property<glm::vec3>::register_member(
    "origin", Schematic_handle_node::property_owner_type(), &Schematic_handle_node::m_origin, Property_metadata{.flags = none, .ui = make_ui("Origin")}, mark_node_dirty
);

Schematic_handle_node::Schematic_handle_node(App_context& context, const char* const label, const std::size_t value_pin_key)
    : Geometry_graph_node{label}
    , m_context          {context}
{
    make_input_pin (value_pin_key,                 "value");
    make_input_pin (Geometry_pin_key::vec3_value,  "origin");
    make_output_pin(value_pin_key,                 "value");
}

auto Schematic_handle_node::is_linked(const std::size_t input_slot) const -> bool
{
    return !get_input_pins()[input_slot].get_links().empty();
}

auto Schematic_handle_node::get_vec3_input(const std::size_t input_slot, const glm::vec3& constant) const -> glm::vec3
{
    return is_linked(input_slot) ? get_input(input_slot).get_vec3(constant) : constant;
}

auto Schematic_handle_node::get_value_driver() const -> const erhe::graph::Pin*
{
    return is_linked(c_value_slot) ? get_input_pins()[c_value_slot].get_links().front()->get_source() : nullptr;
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

auto Schematic_handle_node::take_search_request() -> bool
{
    const bool is_pending = (m_anchor_search == Anchor_search::pending);
    if (is_pending) {
        m_anchor_search = Anchor_search::done;
    }
    return is_pending;
}

void Schematic_handle_node::note_gone_uid(const std::string& uid)
{
    if ((m_anchor_search == Anchor_search::ambiguous) && (uid == m_anchor_uid)) {
        m_anchor_search = Anchor_search::pending; // one node may be left
    }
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

auto Schematic_handle_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    if (const std::string problem = get_evaluation_problem(); !problem.empty()) {
        warnings.push_back(fmt::format("No output: {}", problem));
    }
    if (const Schematic_handle handle = get_handle(); handle.problem != nullptr) {
        warnings.emplace_back(handle.problem);
    }
    if (const char* const problem = get_range_problem(); problem != nullptr) {
        warnings.emplace_back(problem);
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

auto Schematic_handle_node::constant_vec3_row(const char* const label, glm::vec3& value) -> bool
{
    graph_parameter_row(label);
    ImGui::PushID(label);
    const bool is_changed = ImGui::DragFloat3("##value", glm::value_ptr(value), 0.01f);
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

void Schematic_handle_node::unregistered_parameters_imgui(App_context&)
{
    static_cast<void>(anchor_row()); // set_anchor() marks the node dirty
}

void Schematic_handle_node::imgui()
{
    value_imgui();
    graph_line_pin(get_output_pins()[0]);
    static_cast<void>(anchor_row()); // set_anchor() marks the node dirty
    if (vec3_row(c_origin_slot, m_origin)) { mark_dirty(); }
    kind_imgui();
    graph_show_warnings(*this);
}

void Schematic_handle_node::write_float(nlohmann::json& out, const char* const key, const float value)
{
    out[key] = std::isfinite(value) ? nlohmann::json(value) : nlohmann::json(nullptr);
}

void Schematic_handle_node::write_parameters(nlohmann::json& out) const
{
    out[std::string{c_schematic_anchor_parameter}] = m_anchor_uid;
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
    read_vec3(reader, "origin", m_origin);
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

auto Scalar_handle_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Schematic_handle_node::property_owner_type(), "Scalar_handle_node");
    return s_id;
}

auto Scalar_handle_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<float> Scalar_handle_node::value_property = Property<float>::register_member(
    "value", Scalar_handle_node::property_owner_type(), &Scalar_handle_node::m_value, Property_metadata{.flags = none, .ui = make_ui("Value")}, mark_node_dirty
);
const Property<float> Scalar_handle_node::min_property = Property<float>::register_member(
    "min", Scalar_handle_node::property_owner_type(), &Scalar_handle_node::m_min, Property_metadata{.flags = none, .ui = make_ui("Min")}, mark_node_dirty
);
const Property<float> Scalar_handle_node::max_property = Property<float>::register_member(
    "max", Scalar_handle_node::property_owner_type(), &Scalar_handle_node::m_max, Property_metadata{.flags = none, .ui = make_ui("Max")}, mark_node_dirty
);
const Property<float> Scalar_handle_node::snap_property = Property<float>::register_member(
    "snap", Scalar_handle_node::property_owner_type(), &Scalar_handle_node::m_snap, Property_metadata{.flags = none, .ui = make_ui("Snap")}, mark_node_dirty
);

Scalar_handle_node::Scalar_handle_node(App_context& context, const char* const label, const float value, const float min_value, const float max_value)
    : Schematic_handle_node{context, label, Geometry_pin_key::float_value}
    , m_value              {value}
    , m_min                {min_value}
    , m_max                {max_value}
{
}

auto Scalar_handle_node::get_value() const -> float
{
    const float value = is_linked(c_value_slot) ? get_input(c_value_slot).get_float(m_value) : m_value;
    return (m_min <= m_max) ? std::clamp(value, m_min, m_max) : value;
}

auto Scalar_handle_node::get_value_json() const -> nlohmann::json
{
    const float value = get_value();
    return std::isfinite(value) ? nlohmann::json(value) : nlohmann::json(nullptr);
}

void Scalar_handle_node::begin_drag()
{
    m_start_value = get_value();
}

void Scalar_handle_node::drag_by(const float change, const Schematic_drag_snap& snap, const float editor_step)
{
    const float step    = (snap.source == Schematic_snap_step::given) ? snap.step : ((m_snap > 0.0f) ? m_snap : editor_step);
    const float snapped = snap_kit_handle_value(m_start_value, m_start_value + change, Kit_handle_drag_options{.snap = snap.mode, .snap_step = step});
    const float value   = (m_min <= m_max) ? std::clamp(snapped, m_min, m_max) : snapped;
    if (std::isfinite(value) && (value != m_value)) {
        m_value = value;
        mark_dirty();
    }
}

void Scalar_handle_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const float value = get_value();
    set_output(0, std::isfinite(value) ? Geometry_payload{.value = value} : Geometry_payload{});
}

auto Scalar_handle_node::get_evaluation_problem() const -> std::string
{
    return std::isfinite(get_value()) ? std::string{} : std::string{"the value is not finite"};
}

auto Scalar_handle_node::get_range_problem() const -> const char*
{
    return (m_min <= m_max) ? nullptr : "Min is above max: the value has no range";
}

void Scalar_handle_node::value_imgui()
{
    const float shown = get_value();
    if (graph_input_row(get_input_pins()[c_value_slot], &m_value, is_linked(c_value_slot) ? &shown : nullptr, 1)) { mark_dirty(); }
}

void Scalar_handle_node::range_imgui()
{
    if (float_row("Min",  m_min )) { mark_dirty(); }
    if (float_row("Max",  m_max )) { mark_dirty(); }
    if (float_row("Snap", m_snap)) { mark_dirty(); }
}

void Scalar_handle_node::write_parameters(nlohmann::json& out) const
{
    Schematic_handle_node::write_parameters(out);
    write_float(out, "value", m_value);
    write_float(out, "min",   m_min);
    write_float(out, "max",   m_max);
    write_float(out, "snap",  m_snap);
}

void Scalar_handle_node::read_kind_fields(Kit_field_reader& reader)
{
    read_float(reader, "value", m_value);
    read_float(reader, "min",   m_min);
    read_float(reader, "max",   m_max);
    read_float(reader, "snap",  m_snap);
}

auto Handle_distance_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Scalar_handle_node::property_owner_type(), "Handle_distance_node");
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
    : Scalar_handle_node{context, "Distance Handle", 1.0f, 0.0f, 100.0f}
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

void Handle_distance_node::drag_to(const Schematic_handle& pressed, const Schematic_handle_motion& motion, const Schematic_drag_snap& snap)
{
    drag_by(motion.amount / pressed.world_per_unit, snap, snap.step / pressed.meters_per_unit);
}

void Handle_distance_node::write_readout(std::string& out) const
{
    fmt::format_to(std::back_inserter(out), "{} {:.3f}", get_name(), get_value());
    if (m_meters_per_unit == 1.0f) {
        out += " m";
    }
}

void Handle_distance_node::write_change(std::string& out) const
{
    const float change = get_value() - m_start_value;
    fmt::format_to(std::back_inserter(out), "{:+.3f}", (std::abs(change) < 0.0005f) ? 0.0f : change);
    if (m_meters_per_unit == 1.0f) {
        out += " m";
    }
}

void Handle_distance_node::kind_imgui()
{
    if (vec3_row(c_axis_slot, m_axis)) { mark_dirty(); }
    if (float_row("Meters per Unit", m_meters_per_unit)) { mark_dirty(); }
    range_imgui();
}

void Handle_distance_node::write_parameters(nlohmann::json& out) const
{
    Scalar_handle_node::write_parameters(out);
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
    Scalar_handle_node::read_kind_fields(reader);
    read_vec3 (reader, "axis", m_axis);
    read_float(reader, "meters_per_unit", m_meters_per_unit);
}

auto Handle_angle_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Scalar_handle_node::property_owner_type(), "Handle_angle_node");
    return s_id;
}

auto Handle_angle_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<glm::vec3> Handle_angle_node::axis_property = Property<glm::vec3>::register_member(
    "axis", Handle_angle_node::property_owner_type(), &Handle_angle_node::m_axis, Property_metadata{.flags = none, .ui = make_ui("Axis")}, mark_node_dirty
);
const Property<glm::vec3> Handle_angle_node::reference_property = Property<glm::vec3>::register_member(
    "reference", Handle_angle_node::property_owner_type(), &Handle_angle_node::m_reference, Property_metadata{.flags = none, .ui = make_ui("Reference")}, mark_node_dirty
);
const Property<float> Handle_angle_node::radius_property = Property<float>::register_member(
    "radius", Handle_angle_node::property_owner_type(), &Handle_angle_node::m_radius, Property_metadata{.flags = none, .ui = make_ui("Radius")}, mark_node_dirty
);

Handle_angle_node::Handle_angle_node(App_context& context)
    : Scalar_handle_node{context, "Angle Handle", 0.0f, -180.0f, 180.0f}
{
    make_input_pin(Geometry_pin_key::vec3_value, "axis");
    make_input_pin(Geometry_pin_key::vec3_value, "reference");
}

auto Handle_angle_node::get_handle() const -> Schematic_handle
{
    constexpr float  min_reference_sine = 1.0e-3f; // nearer to the axis a reference gives no direction
    Schematic_handle handle{.kind = Schematic_handle_kind::angle};
    glm::mat4        world_from_frame;
    handle.problem = read_frame(world_from_frame);
    if (handle.problem != nullptr) {
        return handle;
    }
    const float     value     = get_value();
    const glm::vec3 origin    = get_vec3_input(c_origin_slot,    m_origin);
    const glm::vec3 axis      = get_vec3_input(c_axis_slot,      m_axis);
    const glm::vec3 reference = get_vec3_input(c_reference_slot, m_reference);
    if (!std::isfinite(value) || !is_finite(origin) || !is_finite(axis) || !is_finite(reference) || !std::isfinite(m_radius)) {
        handle.problem = "No handle: the value, the origin, the axis, the reference or the radius is not finite";
        return handle;
    }
    if (!(glm::length(axis) > 0.0f)) {
        handle.problem = "No handle: the axis is zero";
        return handle;
    }
    if (!(m_radius > 0.0f)) {
        handle.problem = "No handle: the radius is not above zero";
        return handle;
    }
    const glm::vec3 unit_axis = glm::normalize(axis);
    const glm::vec3 across    = reference - (glm::dot(reference, unit_axis) * unit_axis);
    if (!(glm::length(across) > (min_reference_sine * glm::length(reference)))) {
        handle.problem = "No handle: the reference is zero or along the axis";
        return handle;
    }
    const glm::mat3 basis {world_from_frame};
    const glm::vec3 unit_u = glm::normalize(across);
    handle.start  = glm::vec3{world_from_frame * glm::vec4{origin, 1.0f}};
    handle.axis_u = basis * (m_radius * unit_u);
    handle.axis_v = basis * (m_radius * glm::cross(unit_axis, unit_u));
    handle.angle  = glm::radians(value);
    handle.grip   = handle.start + (std::cos(handle.angle) * handle.axis_u) + (std::sin(handle.angle) * handle.axis_v);
    const glm::vec3 normal = glm::cross(handle.axis_u, handle.axis_v);
    if (!(glm::length(normal) > 0.0f) || !is_finite(normal) || !is_finite(handle.grip)) {
        handle.problem = "No handle: the anchor's scale leaves the arc no plane";
        return handle;
    }
    handle.direction = glm::normalize(normal);
    return handle;
}

void Handle_angle_node::drag_to(const Schematic_handle&, const Schematic_handle_motion& motion, const Schematic_drag_snap& snap)
{
    drag_by(motion.amount, snap, snap.step);
}

void Handle_angle_node::write_readout(std::string& out) const
{
    fmt::format_to(std::back_inserter(out), "{} {:.1f} deg", get_name(), get_value());
}

void Handle_angle_node::write_change(std::string& out) const
{
    const float change = get_value() - m_start_value;
    fmt::format_to(std::back_inserter(out), "{:+.1f} deg", (std::abs(change) < 0.05f) ? 0.0f : change);
}

void Handle_angle_node::kind_imgui()
{
    if (vec3_row(c_axis_slot, m_axis)) { mark_dirty(); }
    if (vec3_row(c_reference_slot, m_reference)) { mark_dirty(); }
    if (float_row("Radius", m_radius)) { mark_dirty(); }
    range_imgui();
}

void Handle_angle_node::write_parameters(nlohmann::json& out) const
{
    Scalar_handle_node::write_parameters(out);
    write_vec3 (out, "axis", m_axis);
    write_vec3 (out, "reference", m_reference);
    write_float(out, "radius", m_radius);
}

auto Handle_angle_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Handle_angle_node read{m_context};
    return read.read_fields(in);
}

void Handle_angle_node::read_kind_fields(Kit_field_reader& reader)
{
    Scalar_handle_node::read_kind_fields(reader);
    read_vec3 (reader, "axis", m_axis);
    read_vec3 (reader, "reference", m_reference);
    read_float(reader, "radius", m_radius);
}

auto Handle_point_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Schematic_handle_node::property_owner_type(), "Handle_point_node");
    return s_id;
}

auto Handle_point_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<glm::vec3> Handle_point_node::value_property = Property<glm::vec3>::register_member(
    "value", Handle_point_node::property_owner_type(), &Handle_point_node::m_value, Property_metadata{.flags = none, .ui = make_ui("Value")}, mark_node_dirty
);
const Property<glm::vec3> Handle_point_node::min_property = Property<glm::vec3>::register_member(
    "min", Handle_point_node::property_owner_type(), &Handle_point_node::m_min, Property_metadata{.flags = none, .ui = make_ui("Min")}, mark_node_dirty
);
const Property<glm::vec3> Handle_point_node::max_property = Property<glm::vec3>::register_member(
    "max", Handle_point_node::property_owner_type(), &Handle_point_node::m_max, Property_metadata{.flags = none, .ui = make_ui("Max")}, mark_node_dirty
);
const Property<glm::vec3> Handle_point_node::snap_property = Property<glm::vec3>::register_member(
    "snap", Handle_point_node::property_owner_type(), &Handle_point_node::m_snap, Property_metadata{.flags = none, .ui = make_ui("Snap")}, mark_node_dirty
);
const Property<Schematic_point_snap> Handle_point_node::snap_to_property = Property<Schematic_point_snap>::register_member(
    "snap_to", Handle_point_node::property_owner_type(), c_point_snap_enum_info, &Handle_point_node::m_snap_to, Property_metadata{.flags = none, .ui = make_ui("Snap To")}, mark_node_dirty
);
const Property<Schematic_plane> Handle_point_node::plane_property = Property<Schematic_plane>::register_member(
    "plane", Handle_point_node::property_owner_type(), c_plane_enum_info, &Handle_point_node::m_plane, Property_metadata{.flags = none, .ui = make_ui("Plane")}, mark_node_dirty
);

Handle_point_node::Handle_point_node(App_context& context)
    : Schematic_handle_node{context, "Point Handle", Geometry_pin_key::vec3_value}
{
}

auto Handle_point_node::get_value() const -> glm::vec3
{
    glm::vec3 value = get_vec3_input(c_value_slot, m_value);
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        if (m_min[axis] <= m_max[axis]) {
            value[axis] = std::clamp(value[axis], m_min[axis], m_max[axis]);
        }
    }
    return value;
}

auto Handle_point_node::get_value_json() const -> nlohmann::json
{
    const glm::vec3 value = get_value();
    return is_finite(value) ? nlohmann::json{value.x, value.y, value.z} : nlohmann::json(nullptr);
}

auto Handle_point_node::get_handle() const -> Schematic_handle
{
    Schematic_handle handle{.kind = Schematic_handle_kind::point, .moves = get_moved_axes(m_plane)};
    glm::mat4        world_from_frame;
    handle.problem = read_frame(world_from_frame);
    if (handle.problem != nullptr) {
        return handle;
    }
    const glm::vec3 value  = get_value();
    const glm::vec3 origin = get_vec3_input(c_origin_slot, m_origin);
    if (!is_finite(value) || !is_finite(origin)) {
        handle.problem = "No handle: the value or the origin is not finite";
        return handle;
    }
    handle.axes  = glm::mat3{world_from_frame};
    handle.start = glm::vec3{world_from_frame * glm::vec4{origin, 1.0f}};
    handle.grip  = handle.start + (handle.axes * value);
    const float volume = std::abs(glm::determinant(handle.axes));
    if (!(volume > 0.0f) || !std::isfinite(volume) || !is_finite(handle.grip)) {
        handle.problem = "No handle: the anchor's scale is zero along an axis";
    }
    return handle;
}

void Handle_point_node::begin_drag()
{
    m_start_value = get_value();
}

void Handle_point_node::drag_to(const Schematic_handle& pressed, const Schematic_handle_motion& motion, const Schematic_drag_snap& snap)
{
    constexpr float least_motion = 1.0e-5f; // meters: an axis that rests is not snapped
    const glm::vec3 change = glm::inverse(pressed.axes) * motion.offset;
    glm::vec3       value  = m_start_value;
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        const bool is_moved = pressed.moves[axis] && ((motion.part == c_kit_handle_whole) || (motion.part == axis));
        if (!is_moved || !(std::abs(change[axis]) > least_motion)) {
            continue;
        }
        float step = snap.step;
        if (snap.source == Schematic_snap_step::editor) {
            if ((m_snap_to == Schematic_point_snap::module) && (snap.module > 0.0f)) {
                step = snap.module;
            } else if (m_snap[axis] > 0.0f) {
                step = m_snap[axis];
            }
        }
        const float snapped = snap_kit_handle_value(value[axis], value[axis] + change[axis], Kit_handle_drag_options{.snap = snap.mode, .snap_step = step});
        value[axis] = (m_min[axis] <= m_max[axis]) ? std::clamp(snapped, m_min[axis], m_max[axis]) : snapped;
    }
    if (is_finite(value) && (value != m_value)) {
        m_value = value;
        mark_dirty();
    }
}

void Handle_point_node::write_readout(std::string& out) const
{
    const glm::vec3 value = get_value();
    fmt::format_to(std::back_inserter(out), "{} {:.3f}, {:.3f}, {:.3f} m", get_name(), value.x, value.y, value.z);
}

void Handle_point_node::write_change(std::string& out) const
{
    glm::vec3 change = get_value() - m_start_value;
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        change[axis] = (std::abs(change[axis]) < 0.0005f) ? 0.0f : change[axis];
    }
    fmt::format_to(std::back_inserter(out), "{:+.3f}, {:+.3f}, {:+.3f} m", change.x, change.y, change.z);
}

void Handle_point_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const glm::vec3 value = get_value();
    set_output(0, is_finite(value) ? Geometry_payload{.value = value} : Geometry_payload{});
}

auto Handle_point_node::get_evaluation_problem() const -> std::string
{
    return is_finite(get_value()) ? std::string{} : std::string{"the value is not finite"};
}

auto Handle_point_node::get_range_problem() const -> const char*
{
    return glm::all(glm::lessThanEqual(m_min, m_max)) ? nullptr : "Min is above max on an axis: the value has no range there";
}

void Handle_point_node::value_imgui()
{
    if (vec3_row(c_value_slot, m_value)) { mark_dirty(); }
}

void Handle_point_node::kind_imgui()
{
    static constexpr const char* plane_names  [] = {"Free", "XZ", "XY", "YZ"};
    static constexpr const char* snap_to_names[] = {"Step", "Level Module"};
    graph_parameter_row("Plane");
    int plane = static_cast<int>(m_plane);
    if (imgui_enum_combo("plane", plane, plane_names, IM_ARRAYSIZE(plane_names), content_scale())) {
        m_plane = static_cast<Schematic_plane>(plane);
        mark_dirty();
    }
    if (constant_vec3_row("Min", m_min)) { mark_dirty(); }
    if (constant_vec3_row("Max", m_max)) { mark_dirty(); }
    graph_parameter_row("Snap To");
    int snap_to = static_cast<int>(m_snap_to);
    if (imgui_enum_combo("snap_to", snap_to, snap_to_names, IM_ARRAYSIZE(snap_to_names), content_scale())) {
        m_snap_to = static_cast<Schematic_point_snap>(snap_to);
        mark_dirty();
    }
    if (m_snap_to == Schematic_point_snap::step) {
        if (constant_vec3_row("Snap", m_snap)) { mark_dirty(); }
    }
}

void Handle_point_node::write_parameters(nlohmann::json& out) const
{
    Schematic_handle_node::write_parameters(out);
    write_vec3(out, "value", m_value);
    write_vec3(out, "min",   m_min);
    write_vec3(out, "max",   m_max);
    write_vec3(out, "snap",  m_snap);
    out["snap_to"] = c_str(m_snap_to);
    out["plane"]   = c_str(m_plane);
}

auto Handle_point_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Handle_point_node read{m_context};
    return read.read_fields(in);
}

void Handle_point_node::read_kind_fields(Kit_field_reader& reader)
{
    read_vec3(reader, "value", m_value);
    read_vec3(reader, "min",   m_min);
    read_vec3(reader, "max",   m_max);
    read_vec3(reader, "snap",  m_snap);
    reader.read_name("snap_to", Schematic_point_snap::module, m_snap_to);
    reader.read_name("plane",   Schematic_plane::yz,          m_plane);
}

} // namespace editor
