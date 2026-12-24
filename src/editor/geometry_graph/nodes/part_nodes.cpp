#include "geometry_graph/nodes/part_nodes.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "graph_editor/json_number.hpp"
#include "level/kit_field_reader.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_part_list.hpp"

#include "erhe_geometry/geometry.hpp"

#include <geogram/mesh/mesh.h>

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace editor {

using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;

namespace {

constexpr std::size_t c_box_frame_slot         = 0;
constexpr std::size_t c_box_lo_slot            = 1;
constexpr std::size_t c_box_hi_slot            = 4;
constexpr std::size_t c_box_texture_frame_slot = 7;

constexpr erhe::property::Enum_entry c_map_mode_entries[] = {
    {"Upright", static_cast<int32_t>(Kit_box_map_mode::upright)},
    {"Along",   static_cast<int32_t>(Kit_box_map_mode::along)},
    {"Longest", static_cast<int32_t>(Kit_box_map_mode::longest)},
    {"Fitted",  static_cast<int32_t>(Kit_box_map_mode::fitted)},
};
const erhe::property::Enum_info c_map_mode_enum_info{"Kit_box_map_mode", c_map_mode_entries};

constexpr erhe::property::Enum_entry c_axis_entries[] = {
    {"X", static_cast<int32_t>(Kit_axis::x)},
    {"Y", static_cast<int32_t>(Kit_axis::y)},
    {"Z", static_cast<int32_t>(Kit_axis::z)},
};
const erhe::property::Enum_info c_axis_enum_info{"Kit_axis", c_axis_entries};

constexpr erhe::property::Enum_entry c_map_space_entries[] = {
    {"Part",  static_cast<int32_t>(Kit_map_space::part)},
    {"Piece", static_cast<int32_t>(Kit_map_space::piece)},
};
const erhe::property::Enum_info c_map_space_enum_info{"Kit_map_space", c_map_space_entries};

[[nodiscard]] auto visible_for_map_mode(const Kit_box_map_mode mode) -> Property_ui::Visible_when
{
    return [mode](const erhe::property::Dependency_object& object) -> bool {
        return static_cast<const Box_part_node&>(object).get_map_mode() == mode;
    };
}

template <typename T>
[[nodiscard]] auto make_metadata(const T& default_value, Property_ui&& ui) -> Property_metadata
{
    ui.group = "Parameters";
    return Property_metadata{
        .default_value = default_value,
        .flags         = erhe::property::Property_flags::none, // the graph JSON is the serializer
        .ui            = std::move(ui)
    };
}

constexpr std::size_t c_prism_frame_slot    = 0;
constexpr std::size_t c_prism_segments_slot = 1;
constexpr std::size_t c_prism_radius_slot   = 2;
constexpr std::size_t c_prism_low_y_slot    = 3;
constexpr std::size_t c_prism_high_y_slot   = 4;

constexpr erhe::property::Enum_entry c_phase_entries[] = {
    {"Point", static_cast<int32_t>(Kit_lathe_phase::point)},
    {"Side",  static_cast<int32_t>(Kit_lathe_phase::side)},
};
const erhe::property::Enum_info c_phase_enum_info{"Kit_lathe_phase", c_phase_entries};

} // anonymous namespace

// Box_part_node

auto Box_part_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Box_part_node");
    return s_id;
}

auto Box_part_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<glm::vec3> Box_part_node::lo_property = Property<glm::vec3>::register_member(
    "lo", Box_part_node::property_owner_type(), &Box_part_node::m_lo,
    make_metadata(glm::vec3{-0.5f, 0.0f, -0.5f}, Property_ui{.step = 0.01f, .tooltip = "The one corner, in the frame", .label = "Low corner"}), mark_node_dirty
);

const Property<glm::vec3> Box_part_node::hi_property = Property<glm::vec3>::register_member(
    "hi", Box_part_node::property_owner_type(), &Box_part_node::m_hi,
    make_metadata(glm::vec3{0.5f, 1.0f, 0.5f}, Property_ui{.step = 0.01f, .tooltip = "The opposite corner, in the frame", .label = "High corner"}), mark_node_dirty
);

const Property<Kit_box_map_mode> Box_part_node::map_mode_property = Property<Kit_box_map_mode>::register_member(
    "map_mode", Box_part_node::property_owner_type(), c_map_mode_enum_info, &Box_part_node::m_map_mode,
    Property_metadata{
        .flags = erhe::property::Property_flags::none,
        .ui    = Property_ui{.group = "Parameters", .tooltip = "How the texture runs over the faces", .label = "Texture map"}
    },
    mark_node_dirty
);

const Property<Kit_axis> Box_part_node::map_axis_property = Property<Kit_axis>::register_member(
    "map_axis", Box_part_node::property_owner_type(), c_axis_enum_info, &Box_part_node::m_map_axis,
    Property_metadata{
        .flags = erhe::property::Property_flags::none,
        .ui    = Property_ui{.group = "Parameters", .label = "Map axis", .visible_when = visible_for_map_mode(Kit_box_map_mode::along)}
    },
    mark_node_dirty
);

const Property<Kit_map_space> Box_part_node::map_space_property = Property<Kit_map_space>::register_member(
    "map_space", Box_part_node::property_owner_type(), c_map_space_enum_info, &Box_part_node::m_map_space,
    Property_metadata{
        .flags = erhe::property::Property_flags::none,
        .ui    = Property_ui{.group = "Parameters", .tooltip = "Part: each copy has the same map. Piece: one map runs on over the copies", .label = "Map space"}
    },
    mark_node_dirty
);

const Property<float> Box_part_node::longest_ratio_property = Property<float>::register_member(
    "longest_ratio", Box_part_node::property_owner_type(), &Box_part_node::m_longest_ratio,
    make_metadata(4.0f, Property_ui{.min = 1.0f, .max = 100.0f, .step = 0.01f, .label = "Longest ratio", .visible_when = visible_for_map_mode(Kit_box_map_mode::longest)}),
    mark_node_dirty
);

const Property<glm::vec2> Box_part_node::offset_property = Property<glm::vec2>::register_member(
    "offset", Box_part_node::property_owner_type(), &Box_part_node::m_offset,
    make_metadata(glm::vec2{0.0f}, Property_ui{.step = 0.01f, .tooltip = "Moves the texture: meters, images when fitted", .label = "Map offset"}), mark_node_dirty
);

const Property<int> Box_part_node::quarter_turns_property = Property<int>::register_member(
    "quarter_turns", Box_part_node::property_owner_type(), &Box_part_node::m_quarter_turns,
    make_metadata(0, Property_ui{.min = 0.0f, .max = 3.0f, .step = 1.0f, .label = "Quarter turns"}), mark_node_dirty
);

const Property<int> Box_part_node::slot_property = Property<int>::register_member(
    "slot", Box_part_node::property_owner_type(), &Box_part_node::m_slot,
    make_metadata(0, Property_ui{.min = 0.0f, .max = static_cast<float>(c_last_kit_part_slot), .step = 1.0f, .tooltip = "The index of the material slot", .label = "Slot"}), mark_node_dirty
);

Box_part_node::Box_part_node()
    : Geometry_graph_node{"Box"}
{
    make_input_pin(Geometry_pin_key::mat4_value,  "frame");
    make_input_pin(Geometry_pin_key::float_value, "low x");
    make_input_pin(Geometry_pin_key::float_value, "low y");
    make_input_pin(Geometry_pin_key::float_value, "low z");
    make_input_pin(Geometry_pin_key::float_value, "high x");
    make_input_pin(Geometry_pin_key::float_value, "high y");
    make_input_pin(Geometry_pin_key::float_value, "high z");
    make_input_pin(Geometry_pin_key::mat4_value,  "texture frame");
    make_output_pin(Geometry_pin_key::part, "part");
}

auto Box_part_node::get_corner(const std::size_t first_slot, const glm::vec3& corner) const -> glm::vec3
{
    return glm::vec3{
        get_input(first_slot    ).get_float(corner.x),
        get_input(first_slot + 1).get_float(corner.y),
        get_input(first_slot + 2).get_float(corner.z)
    };
}

auto Box_part_node::get_refusal() const -> std::string
{
    const std::array corners{get_corner(c_box_lo_slot, m_lo), get_corner(c_box_hi_slot, m_hi)};
    const glm::vec3  extent = glm::abs(corners[1] - corners[0]);
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        if (!std::isfinite(extent[axis]) || !(extent[axis] > 0.0f)) {
            return fmt::format("The box has no thickness along {}", "xyz"[axis]);
        }
    }
    if (std::string refusal = check_kit_reach(get_kit_reach(corners)); !refusal.empty()) {
        return refusal;
    }
    for (const std::size_t slot : {c_box_frame_slot, c_box_texture_frame_slot}) {
        if (!is_kit_part_transform(get_input(slot).get_mat4())) {
            return fmt::format("The {} mirrors or flattens", (slot == c_box_frame_slot) ? "frame" : "texture frame");
        }
    }
    return check_kit_texture_frame(get_input(c_box_texture_frame_slot).get_mat4());
}

void Box_part_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    if (std::string refusal = get_refusal(); !refusal.empty()) {
        set_output(0, Geometry_payload{.value = make_refused_kit_part(std::move(refusal))});
        return;
    }

    glm::vec3 lo = get_corner(c_box_lo_slot, m_lo);
    glm::vec3 hi = get_corner(c_box_hi_slot, m_hi);
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        if (hi[axis] < lo[axis]) {
            std::swap(lo[axis], hi[axis]);
        }
    }
    Kit_box_map map{.mode = m_map_mode, .axis = m_map_axis, .longest_ratio = m_longest_ratio, .offset = m_offset, .quarter_turns = m_quarter_turns};
    if (get_input(c_box_texture_frame_slot).has_value()) {
        const Kit_frame frame = make_kit_frame(get_input(c_box_texture_frame_slot).get_mat4());
        map.texture_frame = Kit_texture_frame{.origin = frame.origin, .x_axis = frame.x, .up_axis = frame.y};
    }
    const Kit_frame frame = make_kit_frame(get_input(c_box_frame_slot).get_mat4());
    set_output(0, Geometry_payload{.value = make_kit_part(std::make_shared<const Kit_box_part>(lo, hi, map, m_map_space), frame, static_cast<uint32_t>(m_slot))});
}

auto Box_part_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {lo_property, c_box_lo_slot, get_corner(c_box_lo_slot, m_lo), Property_pins::per_component},
        {hi_property, c_box_hi_slot, get_corner(c_box_hi_slot, m_hi), Property_pins::per_component}
    });
}

void Box_part_node::imgui()
{
    const auto is_linked = [this](const std::size_t slot) { return !get_input_pins()[slot].get_links().empty(); };
    graph_input_row(get_input_pins()[c_box_frame_slot], is_linked(c_box_frame_slot) ? "linked" : "identity");
    for (const std::size_t first_slot : {c_box_lo_slot, c_box_hi_slot}) {
        glm::vec3&      corner = (first_slot == c_box_lo_slot) ? m_lo : m_hi;
        const glm::vec3 values = get_corner(first_slot, corner);
        for (std::size_t i = 0; i < 3; ++i) {
            const glm::length_t axis = static_cast<glm::length_t>(i);
            if (graph_input_row(get_input_pins()[first_slot + i], &corner[axis], is_linked(first_slot + i) ? &values[axis] : nullptr, 1)) { mark_dirty(); }
        }
    }
    graph_input_row(get_input_pins()[c_box_texture_frame_slot], is_linked(c_box_texture_frame_slot) ? "linked" : "not set");
    const char* mode_names[] = { "Upright", "Along", "Longest", "Fitted" };
    int mode = static_cast<int>(m_map_mode);
    graph_parameter_row("Texture map");
    if (imgui_enum_combo("map mode", mode, mode_names, IM_ARRAYSIZE(mode_names), content_scale())) {
        m_map_mode = static_cast<Kit_box_map_mode>(mode);
        mark_dirty();
    }
    if (m_map_mode == Kit_box_map_mode::along) {
        const char* axis_names[] = { "X", "Y", "Z" };
        int axis = static_cast<int>(m_map_axis);
        graph_parameter_row("Map axis");
        if (imgui_enum_combo("map axis", axis, axis_names, IM_ARRAYSIZE(axis_names), content_scale())) {
            m_map_axis = static_cast<Kit_axis>(axis);
            mark_dirty();
        }
    }
    if (m_map_mode == Kit_box_map_mode::longest) {
        graph_parameter_row("Longest ratio");
        if (ImGui::DragFloat("##longest_ratio", &m_longest_ratio, 0.01f, 1.0f, 100.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp)) { mark_dirty(); }
    }
    const char* space_names[] = { "Part", "Piece" };
    int space = static_cast<int>(m_map_space);
    graph_parameter_row("Map space");
    if (imgui_enum_combo("map space", space, space_names, IM_ARRAYSIZE(space_names), content_scale())) {
        m_map_space = static_cast<Kit_map_space>(space);
        mark_dirty();
    }
    graph_parameter_row("Map offset");
    if (ImGui::DragFloat2("##offset", &m_offset.x, 0.01f)) { mark_dirty(); }
    graph_parameter_row("Quarter turns");
    if (ImGui::DragInt("##quarter_turns", &m_quarter_turns, 0.05f, 0, 3, "%d", ImGuiSliderFlags_AlwaysClamp)) { mark_dirty(); }
    graph_parameter_row("Slot");
    if (ImGui::DragInt("##slot", &m_slot, 0.05f, 0, c_last_kit_part_slot, "%d", ImGuiSliderFlags_AlwaysClamp)) { mark_dirty(); }
    graph_show_warnings(*this);
}

auto Box_part_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    add_part_refusal(get_output(0).get_part(), warnings);
    return warnings;
}

void Box_part_node::write_parameters(nlohmann::json& out) const
{
    write_vec3(out, "lo", m_lo);
    write_vec3(out, "hi", m_hi);
    out["map_mode"]      = c_str(m_map_mode);
    out["map_axis"]      = c_str(m_map_axis);
    out["map_space"]     = c_str(m_map_space);
    out["longest_ratio"] = m_longest_ratio;
    out["offset"]        = { m_offset.x, m_offset.y };
    out["quarter_turns"] = m_quarter_turns;
    out["slot"]          = m_slot;
}

auto Box_part_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Box_part_node read;
    return read.read_fields(in);
}

auto Box_part_node::read_fields(const nlohmann::json& in) -> std::string
{
    glm::vec3        lo            = m_lo;
    glm::vec3        hi            = m_hi;
    Kit_box_map_mode map_mode      = m_map_mode;
    Kit_axis         map_axis      = m_map_axis;
    Kit_map_space    map_space     = m_map_space;
    float            longest_ratio = m_longest_ratio;
    glm::vec2        offset        = m_offset;
    int              quarter_turns = m_quarter_turns;
    int              slot          = m_slot;
    Kit_field_reader reader{in};
    reader.read_vec3  ("lo",            lo);
    reader.read_vec3  ("hi",            hi);
    reader.read_name  ("map_mode",      Kit_box_map_mode::fitted, map_mode);
    reader.read_name  ("map_axis",      Kit_axis::z, map_axis);
    reader.read_name  ("map_space",     Kit_map_space::piece, map_space);
    reader.read_float ("longest_ratio", longest_ratio);
    reader.read_vec2  ("offset",        offset);
    reader.read_int_in("quarter_turns", 0, 3, quarter_turns);
    reader.read_int_in("slot",          0, c_last_kit_part_slot, slot);
    if ((longest_ratio < 1.0f) && (reader.find("longest_ratio") != nullptr)) {
        reader.refuse("longest_ratio", "at least 1");
    }
    if (std::string refusal = reader.finish(); !refusal.empty()) {
        return refusal;
    }
    m_lo            = lo;
    m_hi            = hi;
    m_map_mode      = map_mode;
    m_map_axis      = map_axis;
    m_map_space     = map_space;
    m_longest_ratio = longest_ratio;
    m_offset        = offset;
    m_quarter_turns = quarter_turns;
    m_slot          = slot;
    return {};
}

void Box_part_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

// Prism_part_node

auto Prism_part_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Prism_part_node");
    return s_id;
}

auto Prism_part_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<int> Prism_part_node::segments_property = Property<int>::register_member(
    "segments", Prism_part_node::property_owner_type(), &Prism_part_node::m_segments,
    make_metadata(16, Property_ui{.min = static_cast<float>(c_min_kit_part_segments), .max = static_cast<float>(c_max_kit_part_segments), .step = 1.0f, .tooltip = "Sides around the axis", .label = "Segments"}), mark_node_dirty
);

const Property<float> Prism_part_node::radius_property = Property<float>::register_member(
    "radius", Prism_part_node::property_owner_type(), &Prism_part_node::m_radius, make_metadata(0.5f, Property_ui{.step = 0.01f, .label = "Radius"}), mark_node_dirty
);

const Property<float> Prism_part_node::low_y_property = Property<float>::register_member(
    "low_y", Prism_part_node::property_owner_type(), &Prism_part_node::m_low_y, make_metadata(0.0f, Property_ui{.step = 0.01f, .label = "Low y"}), mark_node_dirty
);

const Property<float> Prism_part_node::high_y_property = Property<float>::register_member(
    "high_y", Prism_part_node::property_owner_type(), &Prism_part_node::m_high_y, make_metadata(1.0f, Property_ui{.step = 0.01f, .label = "High y"}), mark_node_dirty
);

const Property<Kit_lathe_phase> Prism_part_node::phase_property = Property<Kit_lathe_phase>::register_member(
    "phase", Prism_part_node::property_owner_type(), c_phase_enum_info, &Prism_part_node::m_phase,
    Property_metadata{
        .flags = erhe::property::Property_flags::none,
        .ui    = Property_ui{.group = "Parameters", .tooltip = "What of the ring is on the x axis of the frame", .label = "Phase"}
    },
    mark_node_dirty
);

const Property<int> Prism_part_node::slot_property = Property<int>::register_member(
    "slot", Prism_part_node::property_owner_type(), &Prism_part_node::m_slot,
    make_metadata(0, Property_ui{.min = 0.0f, .max = static_cast<float>(c_last_kit_part_slot), .step = 1.0f, .tooltip = "The index of the material slot", .label = "Slot"}), mark_node_dirty
);

Prism_part_node::Prism_part_node()
    : Geometry_graph_node{"Prism"}
{
    make_input_pin(Geometry_pin_key::mat4_value,  "frame");
    make_input_pin(Geometry_pin_key::int_value,   "segments");
    make_input_pin(Geometry_pin_key::float_value, "radius");
    make_input_pin(Geometry_pin_key::float_value, "low y");
    make_input_pin(Geometry_pin_key::float_value, "high y");
    make_output_pin(Geometry_pin_key::part, "part");
}

auto Prism_part_node::get_refusal() const -> std::string
{
    const int   segments = get_input(c_prism_segments_slot).get_int  (m_segments);
    const float radius   = get_input(c_prism_radius_slot  ).get_float(m_radius);
    const float high_y   = get_input(c_prism_high_y_slot  ).get_float(m_high_y);
    const float low_y    = get_input(c_prism_low_y_slot   ).get_float(m_low_y);
    const float height   = std::abs(high_y - low_y);
    if ((segments < c_min_kit_part_segments) || (segments > c_max_kit_part_segments)) {
        return fmt::format("The prism has {} sides; it takes {} to {}", segments, c_min_kit_part_segments, c_max_kit_part_segments);
    }
    if (!std::isfinite(radius) || !(radius > 0.0f)) {
        return "The prism has no radius";
    }
    if (!std::isfinite(height) || !(height > 0.0f)) {
        return "The prism has no height";
    }
    if (std::string refusal = check_kit_reach(get_kit_reach(std::array{glm::vec3{radius, low_y, high_y}})); !refusal.empty()) {
        return refusal;
    }
    return is_kit_part_transform(get_input(c_prism_frame_slot).get_mat4()) ? std::string{} : std::string{"The frame mirrors or flattens"};
}

void Prism_part_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    if (std::string refusal = get_refusal(); !refusal.empty()) {
        set_output(0, Geometry_payload{.value = make_refused_kit_part(std::move(refusal))});
        return;
    }
    const auto [low_y, high_y] = std::minmax({get_input(c_prism_low_y_slot).get_float(m_low_y), get_input(c_prism_high_y_slot).get_float(m_high_y)});
    set_output(
        0,
        Geometry_payload{
            .value = make_kit_part(
                std::make_shared<const Kit_prism_part>(get_input(c_prism_segments_slot).get_int(m_segments), get_input(c_prism_radius_slot).get_float(m_radius), low_y, high_y, m_phase),
                make_kit_frame(get_input(c_prism_frame_slot).get_mat4()), static_cast<uint32_t>(m_slot)
            )
        }
    );
}

auto Prism_part_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {segments_property, c_prism_segments_slot, get_input(c_prism_segments_slot).get_int(m_segments)},
        {radius_property, c_prism_radius_slot, get_input(c_prism_radius_slot).get_float(m_radius)},
        {low_y_property, c_prism_low_y_slot, get_input(c_prism_low_y_slot).get_float(m_low_y)},
        {high_y_property, c_prism_high_y_slot, get_input(c_prism_high_y_slot).get_float(m_high_y)}
    });
}

void Prism_part_node::imgui()
{
    const auto  is_linked = [this](const std::size_t slot) { return !get_input_pins()[slot].get_links().empty(); };
    graph_input_row(get_input_pins()[c_prism_frame_slot], is_linked(c_prism_frame_slot) ? "linked" : "identity");
    if (graph_input_row(get_input_pins()[c_prism_segments_slot], "segments", m_segments, get_input(c_prism_segments_slot).get_int(m_segments), Graph_drag{.speed = 0.1f, .min_value = static_cast<float>(c_min_kit_part_segments), .max_value = static_cast<float>(c_max_kit_part_segments), .flags = ImGuiSliderFlags_AlwaysClamp})) { mark_dirty(); }
    const std::pair<std::size_t, float*> rows[] = {{c_prism_radius_slot, &m_radius}, {c_prism_low_y_slot, &m_low_y}, {c_prism_high_y_slot, &m_high_y}};
    for (const auto& [slot, constant] : rows) {
        const float value = get_input(slot).get_float(*constant);
        if (graph_input_row(get_input_pins()[slot], constant, is_linked(slot) ? &value : nullptr, 1)) { mark_dirty(); }
    }
    const char* phase_names[] = { "Point", "Side" };
    int phase = static_cast<int>(m_phase);
    graph_parameter_row("Phase");
    if (imgui_enum_combo("phase", phase, phase_names, IM_ARRAYSIZE(phase_names), content_scale())) {
        m_phase = static_cast<Kit_lathe_phase>(phase);
        mark_dirty();
    }
    graph_parameter_row("Slot");
    if (ImGui::DragInt("##slot", &m_slot, 0.05f, 0, c_last_kit_part_slot, "%d", ImGuiSliderFlags_AlwaysClamp)) { mark_dirty(); }
    graph_show_warnings(*this);
}

auto Prism_part_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    add_part_refusal(get_output(0).get_part(), warnings);
    return warnings;
}

void Prism_part_node::write_parameters(nlohmann::json& out) const
{
    out["segments"] = m_segments;
    out["radius"]   = m_radius;
    out["low_y"]    = m_low_y;
    out["high_y"]   = m_high_y;
    out["phase"]    = c_str(m_phase);
    out["slot"]     = m_slot;
}

auto Prism_part_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Prism_part_node read;
    return read.read_fields(in);
}

auto Prism_part_node::read_fields(const nlohmann::json& in) -> std::string
{
    int              segments = m_segments;
    float            radius   = m_radius;
    float            low_y    = m_low_y;
    float            high_y   = m_high_y;
    Kit_lathe_phase  phase    = m_phase;
    int              slot     = m_slot;
    Kit_field_reader reader{in};
    reader.read_int_in("segments", c_min_kit_part_segments, c_max_kit_part_segments, segments);
    reader.read_float ("radius",   radius);
    reader.read_float ("low_y",    low_y);
    reader.read_float ("high_y",   high_y);
    reader.read_name  ("phase",    Kit_lathe_phase::side, phase);
    reader.read_int_in("slot",     0, c_last_kit_part_slot, slot);
    if (std::string refusal = reader.finish(); !refusal.empty()) {
        return refusal;
    }
    m_segments = segments;
    m_radius   = radius;
    m_low_y    = low_y;
    m_high_y   = high_y;
    m_phase    = phase;
    m_slot     = slot;
    return {};
}

void Prism_part_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

// Part_to_geometry_node

auto Part_to_geometry_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Part_to_geometry_node");
    return s_id;
}

auto Part_to_geometry_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<float> Part_to_geometry_node::hard_edge_angle_property = Property<float>::register_member(
    "hard_edge_angle", Part_to_geometry_node::property_owner_type(), &Part_to_geometry_node::m_hard_edge_angle,
    make_metadata(
        c_kit_default_hard_edge_degrees,
        Property_ui{.min = 0.0f, .max = 180.0f, .step = 0.5f, .tooltip = "Faces that meet at more than this angle have a hard edge", .label = "Hard edge (deg)"}
    ),
    mark_node_dirty
);

Part_to_geometry_node::Part_to_geometry_node()
    : Geometry_graph_node{"Part to Geometry"}
{
    make_input_pin(Geometry_pin_key::part, "part", true);
    make_output_pin(Geometry_pin_key::geometry, "geometry");
}

void Part_to_geometry_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<const Kit_part_list>      part     = get_input(0).get_part();
    const std::shared_ptr<erhe::geometry::Geometry> geometry = part ? make_part_geometry(*part, m_hard_edge_angle) : nullptr;
    set_output(0, geometry ? Geometry_payload{.value = geometry, .normal_style = erhe::primitive::Normal_style::corner_normals} : Geometry_payload{});
}

void Part_to_geometry_node::imgui()
{
    graph_parameter_row("Hard edge (deg)");
    if (ImGui::DragFloat("##hard_edge_angle", &m_hard_edge_angle, 0.5f, 0.0f, 180.0f)) { mark_dirty(); }
    const std::shared_ptr<const Kit_part_list>      part     = get_input(0).get_part();
    const std::shared_ptr<erhe::geometry::Geometry> geometry = get_output(0).get_geometry();
    if (part && geometry) {
        const GEO::Mesh& mesh = geometry->get_mesh();
        graph_text_line();
        ImGui::Text("Parts: %zu Vertices: %u Facets: %u", part->get_part_count(), mesh.vertices.nb(), mesh.facets.nb());
    }
    graph_show_warnings(*this);
}

auto Part_to_geometry_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string>                   warnings = Geometry_graph_node::get_warnings();
    const std::shared_ptr<const Kit_part_list> part     = get_input(0).get_part();
    if (part && (part->get_part_count() > c_max_kit_part_count)) {
        warnings.push_back(fmt::format("{} parts; a mesh takes at most {}", part->get_part_count(), c_max_kit_part_count));
    }
    return warnings;
}

void Part_to_geometry_node::write_parameters(nlohmann::json& out) const
{
    out["hard_edge_angle"] = m_hard_edge_angle;
}

void Part_to_geometry_node::read_parameters(const nlohmann::json& in)
{
    m_hard_edge_angle = read_json_number(in, "hard_edge_angle", m_hard_edge_angle);
    mark_dirty();
}

}
