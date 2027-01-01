#include "geometry_graph/nodes/lathe_nodes.hpp"

#include "geometry_graph/nodes/block_part_node.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "graph_editor/json_number.hpp"
#include "level/kit_field_reader.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_part_list.hpp"
#include "level/kit_profile.hpp"
#include "level/kit_region_blocks.hpp"

#include "erhe_geometry/region_2d.hpp"
#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace editor {

using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;

namespace {

constexpr std::size_t c_profile_before_slot = 0;
constexpr std::size_t c_profile_scale_slot  = 1;
constexpr std::size_t c_profile_offset_slot = 3;

constexpr std::size_t c_lathe_frame_slot    = 0;
constexpr std::size_t c_lathe_profile_slot  = 1;
constexpr std::size_t c_lathe_plan_slot     = 2;
constexpr std::size_t c_lathe_segments_slot = 3;
constexpr std::size_t c_lathe_bottom_y_slot = 4;
constexpr std::size_t c_lathe_top_y_slot    = 5;
constexpr std::size_t c_lathe_scales_slot   = 6;
constexpr std::size_t c_lathe_region_slot   = 7;

constexpr erhe::property::Enum_entry c_phase_entries[] = {
    {"Point", static_cast<int32_t>(Kit_lathe_phase::point)},
    {"Side",  static_cast<int32_t>(Kit_lathe_phase::side)},
};
const erhe::property::Enum_info c_phase_enum_info{"Kit_lathe_phase", c_phase_entries};

constexpr erhe::property::Enum_entry c_cap_entries[] = {
    {"Polygon", static_cast<int32_t>(Kit_lathe_cap::polygon)},
    {"Point",   static_cast<int32_t>(Kit_lathe_cap::point)},
    {"Loop",    static_cast<int32_t>(Kit_lathe_cap::loop)},
};
const erhe::property::Enum_info c_cap_enum_info{"Kit_lathe_cap", c_cap_entries};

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

[[nodiscard]] auto make_enum_metadata(const char* const label, const char* const tooltip) -> Property_metadata
{
    return Property_metadata{
        .flags = erhe::property::Property_flags::none,
        .ui    = Property_ui{.group = "Parameters", .tooltip = tooltip, .label = label}
    };
}

[[nodiscard]] auto is_finite(const glm::vec2& v) -> bool
{
    return std::isfinite(v.x) && std::isfinite(v.y);
}

} // anonymous namespace

// Profile_node

auto Profile_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Profile_node");
    return s_id;
}

auto Profile_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<glm::vec2> Profile_node::scale_property = Property<glm::vec2>::register_member(
    "scale", Profile_node::property_owner_type(), &Profile_node::m_scale,
    make_metadata(glm::vec2{1.0f}, Property_ui{.step = 0.01f, .tooltip = "Of the typed rows", .label = "Scale"}), mark_node_dirty
);

const Property<glm::vec2> Profile_node::offset_property = Property<glm::vec2>::register_member(
    "offset", Profile_node::property_owner_type(), &Profile_node::m_offset,
    make_metadata(glm::vec2{0.0f}, Property_ui{.step = 0.01f, .tooltip = "Added to the scaled rows", .label = "Offset"}), mark_node_dirty
);

Profile_node::Profile_node()
    : Geometry_graph_node{"Profile"}
{
    make_input_pin(Geometry_pin_key::profile,     "before");
    make_input_pin(Geometry_pin_key::float_value, "scale x");
    make_input_pin(Geometry_pin_key::float_value, "scale y");
    make_input_pin(Geometry_pin_key::float_value, "offset x");
    make_input_pin(Geometry_pin_key::float_value, "offset y");
    make_output_pin(Geometry_pin_key::profile, "profile");
}

auto Profile_node::get_pair(const std::size_t first_slot, const glm::vec2& constant) const -> glm::vec2
{
    return glm::vec2{get_input(first_slot).get_float(constant.x), get_input(first_slot + 1).get_float(constant.y)};
}

auto Profile_node::get_evaluation_problem() const -> std::string
{
    const std::shared_ptr<const Kit_profile> before = get_input(c_profile_before_slot).get_profile();
    const std::size_t                        count  = m_rows.size() + (before ? before->points.size() : 0);
    if (count > c_max_kit_profile_points) {
        return fmt::format("{} points; a profile takes at most {}", count, c_max_kit_profile_points);
    }
    if (!is_finite(get_pair(c_profile_scale_slot, m_scale)) || !is_finite(get_pair(c_profile_offset_slot, m_offset))) {
        return "the scale or the offset is not finite";
    }
    return {};
}

void Profile_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    if (!get_evaluation_problem().empty()) {
        set_output(0, Geometry_payload{});
        return;
    }
    const std::shared_ptr<const Kit_profile> before  = get_input(c_profile_before_slot).get_profile();
    const std::shared_ptr<Kit_profile>       profile = before ? std::make_shared<Kit_profile>(*before) : std::make_shared<Kit_profile>();
    const glm::vec2                          scale   = get_pair(c_profile_scale_slot,  m_scale);
    const glm::vec2                          offset  = get_pair(c_profile_offset_slot, m_offset);
    for (const glm::vec2& row : m_rows) {
        const glm::vec2 scaled = row * scale;
        profile->points.push_back(offset + scaled);
    }
    if (!profile->slots.empty()) {
        profile->slots.resize(profile->points.size(), c_kit_part_own_slot);
    }
    set_output(0, Geometry_payload{.value = std::shared_ptr<const Kit_profile>{profile}});
}

auto Profile_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    if (std::string problem = get_evaluation_problem(); !problem.empty()) {
        warnings.push_back(std::move(problem));
    }
    return warnings;
}

auto Profile_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {scale_property, c_profile_scale_slot, get_pair(c_profile_scale_slot, m_scale), Property_pins::per_component},
        {offset_property, c_profile_offset_slot, get_pair(c_profile_offset_slot, m_offset), Property_pins::per_component}
    });
}

void Profile_node::imgui()
{
    const std::shared_ptr<const Kit_profile> before = get_input(c_profile_before_slot).get_profile();
    const std::string                        text   = before ? fmt::format("{} points", before->points.size()) : std::string{"none"};
    graph_input_row(get_input_pins()[c_profile_before_slot], text.c_str());
    for (const std::size_t first_slot : {c_profile_scale_slot, c_profile_offset_slot}) {
        glm::vec2&      pair   = (first_slot == c_profile_scale_slot) ? m_scale : m_offset;
        const glm::vec2 values = get_pair(first_slot, pair);
        for (std::size_t i = 0; i < 2; ++i) {
            const glm::length_t     axis = static_cast<glm::length_t>(i);
            const erhe::graph::Pin& pin  = get_input_pins()[first_slot + i];
            if (graph_input_row(pin, &pair[axis], pin.get_links().empty() ? nullptr : &values[axis], 1)) { mark_dirty(); }
        }
    }
    for (std::size_t i = 0; i < m_rows.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        graph_parameter_row(fmt::format("Row {}", i + 1).c_str());
        if (ImGui::DragFloat2("##row", &m_rows[i].x, 0.01f)) { mark_dirty(); }
        ImGui::PopID();
    }
    graph_line();
    ImGui::BeginDisabled(m_rows.size() >= c_max_kit_profile_points);
    if (ImGui::Button("Add row")) {
        m_rows.push_back(m_rows.empty() ? glm::vec2{0.5f, 0.0f} : (m_rows.back() + glm::vec2{0.0f, 0.1f}));
        mark_dirty();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(m_rows.empty());
    if (ImGui::Button("Remove last")) {
        m_rows.pop_back();
        mark_dirty();
    }
    ImGui::EndDisabled();
    graph_show_warnings(*this);
}

void Profile_node::write_parameters(nlohmann::json& out) const
{
    nlohmann::json& rows = out["rows"];
    rows = nlohmann::json::array();
    for (const glm::vec2& row : m_rows) {
        rows.push_back({row.x, row.y});
    }
    out["scale"]  = { m_scale.x,  m_scale.y  };
    out["offset"] = { m_offset.x, m_offset.y };
}

auto Profile_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Profile_node read;
    return read.read_fields(in);
}

auto Profile_node::read_fields(const nlohmann::json& in) -> std::string
{
    std::vector<glm::vec2> rows   = m_rows;
    glm::vec2              scale  = m_scale;
    glm::vec2              offset = m_offset;
    Kit_field_reader       reader{in};
    reader.read_list("rows", "a list of pairs of numbers", rows, [](const nlohmann::json& entry, glm::vec2& row) {
        if (!entry.is_array() || (entry.size() != 2) || !is_json_number<float>(entry[0]) || !is_json_number<float>(entry[1])) {
            return false;
        }
        row = glm::vec2{entry[0].get<float>(), entry[1].get<float>()};
        return is_finite(row);
    });
    if (rows.size() > c_max_kit_profile_points) {
        reader.refuse("rows", fmt::format("a list of at most {}", c_max_kit_profile_points));
    }
    reader.read_vec2("scale",  scale);
    reader.read_vec2("offset", offset);
    if (std::string refusal = reader.finish(); !refusal.empty()) {
        return refusal;
    }
    m_rows   = std::move(rows);
    m_scale  = scale;
    m_offset = offset;
    return {};
}

void Profile_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

// Lathe_part_node

auto Lathe_part_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Lathe_part_node");
    return s_id;
}

auto Lathe_part_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<int> Lathe_part_node::segments_property = Property<int>::register_member(
    "segments", Lathe_part_node::property_owner_type(), &Lathe_part_node::m_segments,
    make_metadata(16, Property_ui{.min = static_cast<float>(c_min_kit_part_segments), .max = static_cast<float>(c_max_kit_part_segments), .step = 1.0f, .tooltip = "Points around, without a plan", .label = "Segments"}),
    mark_node_dirty
);

const Property<Kit_lathe_phase> Lathe_part_node::phase_property = Property<Kit_lathe_phase>::register_member(
    "phase", Lathe_part_node::property_owner_type(), c_phase_enum_info, &Lathe_part_node::m_phase,
    make_enum_metadata("Phase", "What of a ring lies on +X, without a plan: a point or the middle of a side"), mark_node_dirty
);

const Property<Kit_lathe_cap> Lathe_part_node::bottom_property = Property<Kit_lathe_cap>::register_member(
    "bottom", Lathe_part_node::property_owner_type(), c_cap_enum_info, &Lathe_part_node::m_bottom,
    make_enum_metadata("Bottom", "The first ring's polygon, a point on the axis, or the last ring joined to the first"), mark_node_dirty
);

const Property<Kit_lathe_cap> Lathe_part_node::top_property = Property<Kit_lathe_cap>::register_member(
    "top", Lathe_part_node::property_owner_type(), c_cap_enum_info, &Lathe_part_node::m_top,
    make_enum_metadata("Top", "The last ring's polygon, a point on the axis, or the last ring joined to the first"), mark_node_dirty
);

const Property<float> Lathe_part_node::bottom_y_property = Property<float>::register_member(
    "bottom_y", Lathe_part_node::property_owner_type(), &Lathe_part_node::m_bottom_y,
    make_metadata(0.0f, Property_ui{.step = 0.01f, .tooltip = "The y of a point at the bottom", .label = "Bottom y"}), mark_node_dirty
);

const Property<float> Lathe_part_node::top_y_property = Property<float>::register_member(
    "top_y", Lathe_part_node::property_owner_type(), &Lathe_part_node::m_top_y,
    make_metadata(1.0f, Property_ui{.step = 0.01f, .tooltip = "The y of a point at the top", .label = "Top y"}), mark_node_dirty
);

const Property<int> Lathe_part_node::slot_property = Property<int>::register_member(
    "slot", Lathe_part_node::property_owner_type(), &Lathe_part_node::m_slot,
    make_metadata(0, Property_ui{.min = 0.0f, .max = static_cast<float>(c_last_kit_part_slot), .step = 1.0f, .tooltip = "The index of the material slot", .label = "Slot"}), mark_node_dirty
);

Lathe_part_node::Lathe_part_node()
    : Geometry_graph_node{"Lathe"}
{
    make_input_pin(Geometry_pin_key::mat4_value,  "frame");
    make_input_pin(Geometry_pin_key::profile,     "profile");
    make_input_pin(Geometry_pin_key::profile,     "plan");
    make_input_pin(Geometry_pin_key::int_value,   "segments");
    make_input_pin(Geometry_pin_key::float_value, "bottom y");
    make_input_pin(Geometry_pin_key::float_value, "top y");
    make_input_pin(Geometry_pin_key::profile,     "point scales");
    make_input_pin(Geometry_pin_key::region,      "region");
    make_output_pin(Geometry_pin_key::part, "part");
}

auto Lathe_part_node::get_lathe() const -> Kit_lathe
{
    return Kit_lathe{
        .segments = get_input(c_lathe_segments_slot).get_int(m_segments),
        .phase    = m_phase,
        .bottom   = m_bottom,
        .top      = m_top,
        .bottom_y = get_input(c_lathe_bottom_y_slot).get_float(m_bottom_y),
        .top_y    = get_input(c_lathe_top_y_slot).get_float(m_top_y)
    };
}

auto Lathe_part_node::has_region() const -> bool
{
    return !get_input_pins()[c_lathe_region_slot].get_links().empty();
}

// The ends of a region are its own.
auto Lathe_part_node::uses_pin(const erhe::graph::Pin& pin) const -> bool
{
    return pin.is_source() || !has_region() || ((pin.get_slot() != c_lathe_bottom_y_slot) && (pin.get_slot() != c_lathe_top_y_slot));
}

auto Lathe_part_node::get_refusal() const -> std::string
{
    const std::shared_ptr<const Kit_profile> profile = get_input(c_lathe_profile_slot).get_profile();
    const std::shared_ptr<const Kit_profile> plan    = get_input(c_lathe_plan_slot).get_profile();
    const std::shared_ptr<const Kit_profile> scales  = get_input(c_lathe_scales_slot).get_profile();
    const Kit_lathe                          lathe   = get_lathe();
    if (!has_region() && (!profile || profile->points.empty())) {
        return "The lathe has no profile";
    }
    if (plan) {
        if (plan->points.size() < 3) {
            return fmt::format("The plan has {} points; it takes 3 or more", plan->points.size());
        }
        if (!std::ranges::all_of(plan->points, is_finite)) {
            return "The plan is not finite";
        }
        if (const std::size_t i = find_doubled_kit_point(plan->points, Kit_loft_wrap::closed); i < plan->points.size()) {
            return fmt::format("The points {} and {} of the plan are one", i + 1, ((i + 1) % plan->points.size()) + 1);
        }
        if (!(get_doubled_kit_area(plan->points) < 0.0f)) { // (x, z): x toward -z is counter-clockwise from above
            return "The plan runs clockwise seen from above";
        }
    } else if ((lathe.segments < c_min_kit_part_segments) || (lathe.segments > c_max_kit_part_segments)) {
        return fmt::format("The lathe has {} segments; it takes {} to {}", lathe.segments, c_min_kit_part_segments, c_max_kit_part_segments);
    }
    if (scales) {
        const std::size_t around = plan ? plan->points.size() : static_cast<std::size_t>(lathe.segments);
        if (scales->points.size() != around) {
            return fmt::format("There are {} point scales for {} points around", scales->points.size(), around);
        }
        if (!std::ranges::all_of(scales->points, [](const glm::vec2& point) { return std::isfinite(point.x) && (point.x > 0.0f); })) {
            return "A point scale is not above 0";
        }
    }
    float wide = 1.0f; // of the plan or the point scales
    for (const std::shared_ptr<const Kit_profile>& factors : {plan, scales}) {
        float most = 0.0f;
        for (std::size_t i = 0; factors && (i < factors->points.size()); ++i) {
            most = std::max({most, std::abs(factors->points[i].x), (factors == plan) ? std::abs(factors->points[i].y) : 0.0f});
        }
        wide *= factors ? std::max(most, 1.0f) : 1.0f;
    }
    return has_region() ? get_region_refusal(wide) : get_profile_refusal(*profile, lathe, wide);
}

auto Lathe_part_node::get_region_refusal(const float wide) const -> std::string
{
    if (!get_input_pins()[c_lathe_profile_slot].get_links().empty()) {
        return "The lathe has a profile and a region; it takes one of them";
    }
    if (std::string refusal = check_region_input(get_input_pins()[c_lathe_region_slot], get_input(c_lathe_region_slot)); !refusal.empty()) {
        return refusal;
    }
    glm::dvec2 low{0.0};
    glm::dvec2 high{0.0};
    static_cast<void>(erhe::geometry::region_bounds(*get_input(c_lathe_region_slot).get_region(), low, high));
    return check_kit_reach(wide * static_cast<float>(std::max({std::abs(low.x), std::abs(low.y), std::abs(high.x), std::abs(high.y)})));
}

auto Lathe_part_node::get_profile_refusal(const Kit_profile& profile, const Kit_lathe& lathe, const float wide) const -> std::string
{
    if (!std::isfinite(lathe.bottom_y) || !std::isfinite(lathe.top_y)) {
        return "The y of an end is not finite";
    }
    for (std::size_t i = 0, end = profile.points.size(); i < end; ++i) {
        if (!is_finite(profile.points[i]) || !(profile.points[i].x > 0.0f)) {
            return fmt::format("The point {} of the profile has no radius", i + 1);
        }
    }
    float reach = std::max(std::abs(lathe.bottom_y), std::abs(lathe.top_y));
    for (const glm::vec2& point : profile.points) {
        reach = std::max({reach, point.x, std::abs(point.y)});
    }
    if (std::string refusal = check_kit_reach(wide * reach); !refusal.empty()) {
        return refusal;
    }
    const bool is_loop = (lathe.bottom == Kit_lathe_cap::loop) || (lathe.top == Kit_lathe_cap::loop);
    if (const std::size_t i = find_doubled_kit_point(profile.points, is_loop ? Kit_loft_wrap::closed : Kit_loft_wrap::open); i < profile.points.size()) {
        return fmt::format("The points {} and {} of the profile are one", i + 1, ((i + 1) % profile.points.size()) + 1);
    }
    std::vector<glm::vec2> section = profile.points; // of the solid on one side of the axis
    if (!is_loop) {
        section.emplace_back(0.0f, (lathe.top    == Kit_lathe_cap::point) ? lathe.top_y    : profile.points.back ().y);
        section.emplace_back(0.0f, (lathe.bottom == Kit_lathe_cap::point) ? lathe.bottom_y : profile.points.front().y);
    }
    if (!(get_doubled_kit_area(section) > 0.0f)) {
        return "The profile encloses nothing or runs the wrong way: it goes from the bottom outward, up and back inward";
    }
    return {};
}

void Lathe_part_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const glm::mat4                          frame   = get_input(c_lathe_frame_slot).get_mat4();
    const std::shared_ptr<const Kit_profile> plan    = get_input(c_lathe_plan_slot).get_profile();
    const std::shared_ptr<const Kit_profile> scales  = get_input(c_lathe_scales_slot).get_profile();
    std::shared_ptr<const Kit_part_block>    block;
    std::string                              refusal = get_refusal();
    if (refusal.empty() && has_region()) {
        std::shared_ptr<const Kit_region_lathe_part> part;
        refusal = make_kit_region_lathe(get_input(c_lathe_region_slot).get_region(), plan, scales, get_lathe(), part);
        block   = part;
    } else if (refusal.empty()) {
        block = std::make_shared<const Kit_lathe_part>(get_input(c_lathe_profile_slot).get_profile(), plan, scales, get_lathe());
    }
    if (refusal.empty() && !is_kit_part_transform(frame)) {
        refusal = "The frame mirrors or flattens";
    }
    set_output(0, Geometry_payload{.value = refusal.empty() ? make_kit_part(block, make_kit_frame(frame), static_cast<uint32_t>(m_slot)) : make_refused_kit_part(std::move(refusal))});
}

auto Lathe_part_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {segments_property, c_lathe_segments_slot, get_input(c_lathe_segments_slot).get_int(m_segments)},
        {bottom_y_property, c_lathe_bottom_y_slot, get_input(c_lathe_bottom_y_slot).get_float(m_bottom_y)},
        {top_y_property, c_lathe_top_y_slot, get_input(c_lathe_top_y_slot).get_float(m_top_y)}
    });
}

void Lathe_part_node::imgui()
{
    const auto is_linked       = [this](const std::size_t slot) { return !get_input_pins()[slot].get_links().empty(); };
    const auto get_point_count = [this](const std::size_t slot, const char* const none) {
        const std::shared_ptr<const Kit_profile> profile = get_input(slot).get_profile();
        return profile ? fmt::format("{} points", profile->points.size()) : std::string{none};
    };
    graph_input_row(get_input_pins()[c_lathe_frame_slot],   is_linked(c_lathe_frame_slot) ? "linked" : "identity");
    graph_input_row(get_input_pins()[c_lathe_profile_slot], get_point_count(c_lathe_profile_slot, "none").c_str());
    const std::shared_ptr<const erhe::geometry::Region_2d> region = get_input(c_lathe_region_slot).get_region();
    graph_input_row(get_input_pins()[c_lathe_region_slot], region ? fmt::format("{} points", region->get_points().size()).c_str() : "none");
    ImGui::SetItemTooltip("%s", "A region in place of the profile, x the radius and y the height, with holes; where it ends at the axis it has an edge on it");
    graph_input_row(get_input_pins()[c_lathe_plan_slot],    get_point_count(c_lathe_plan_slot, "circle").c_str());
    ImGui::BeginDisabled(is_linked(c_lathe_plan_slot)); // the plan has the points around
    if (graph_input_row(get_input_pins()[c_lathe_segments_slot], "segments", m_segments, get_lathe().segments, Graph_drag{.speed = 0.1f, .min_value = static_cast<float>(c_min_kit_part_segments), .max_value = static_cast<float>(c_max_kit_part_segments), .flags = ImGuiSliderFlags_AlwaysClamp})) { mark_dirty(); }
    ImGui::EndDisabled();
    const std::pair<std::size_t, float*> rows[] = {{c_lathe_bottom_y_slot, &m_bottom_y}, {c_lathe_top_y_slot, &m_top_y}};
    for (const auto& [slot, constant] : rows) {
        const float value = get_input(slot).get_float(*constant);
        if (is_pin_shown(get_input_pins()[slot]) && graph_input_row(get_input_pins()[slot], constant, is_linked(slot) ? &value : nullptr, 1)) { mark_dirty(); }
    }
    graph_input_row(get_input_pins()[c_lathe_scales_slot], get_point_count(c_lathe_scales_slot, "none").c_str());
    const char* phase_names[] = { "Point", "Side" };
    int phase = static_cast<int>(m_phase);
    graph_parameter_row("Phase");
    if (imgui_enum_combo("phase", phase, phase_names, IM_ARRAYSIZE(phase_names), content_scale())) {
        m_phase = static_cast<Kit_lathe_phase>(phase);
        mark_dirty();
    }
    const char* cap_names[] = { "Polygon", "Point", "Loop" };
    const std::pair<const char*, Kit_lathe_cap*> caps[] = {{"Bottom", &m_bottom}, {"Top", &m_top}};
    for (const auto& [label, cap] : caps) {
        if (has_region()) {
            break;
        }
        int index = static_cast<int>(*cap);
        graph_parameter_row(label);
        if (imgui_enum_combo(label, index, cap_names, IM_ARRAYSIZE(cap_names), content_scale())) {
            *cap = static_cast<Kit_lathe_cap>(index);
            mark_dirty();
        }
    }
    graph_parameter_row("Slot");
    if (ImGui::DragInt("##slot", &m_slot, 0.05f, 0, c_last_kit_part_slot, "%d", ImGuiSliderFlags_AlwaysClamp)) { mark_dirty(); }
    graph_show_warnings(*this);
}

auto Lathe_part_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    add_part_refusal(get_output(0).get_part(), warnings);
    return warnings;
}

void Lathe_part_node::write_parameters(nlohmann::json& out) const
{
    out["segments"] = m_segments;
    out["phase"]    = c_str(m_phase);
    out["bottom"]   = c_str(m_bottom);
    out["top"]      = c_str(m_top);
    out["bottom_y"] = m_bottom_y;
    out["top_y"]    = m_top_y;
    out["slot"]     = m_slot;
}

auto Lathe_part_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Lathe_part_node read;
    return read.read_fields(in);
}

auto Lathe_part_node::read_fields(const nlohmann::json& in) -> std::string
{
    int              segments = m_segments;
    Kit_lathe_phase  phase    = m_phase;
    Kit_lathe_cap    bottom   = m_bottom;
    Kit_lathe_cap    top      = m_top;
    float            bottom_y = m_bottom_y;
    float            top_y    = m_top_y;
    int              slot     = m_slot;
    Kit_field_reader reader{in};
    reader.read_int_in("segments", c_min_kit_part_segments, c_max_kit_part_segments, segments);
    reader.read_name  ("phase",    Kit_lathe_phase::side, phase);
    reader.read_name  ("bottom",   Kit_lathe_cap::loop, bottom);
    reader.read_name  ("top",      Kit_lathe_cap::loop, top);
    reader.read_float ("bottom_y", bottom_y);
    reader.read_float ("top_y",    top_y);
    reader.read_int_in("slot",     0, c_last_kit_part_slot, slot);
    if (std::string refusal = reader.finish(); !refusal.empty()) {
        return refusal;
    }
    m_segments = segments;
    m_phase    = phase;
    m_bottom   = bottom;
    m_top      = top;
    m_bottom_y = bottom_y;
    m_top_y    = top_y;
    m_slot     = slot;
    return {};
}

void Lathe_part_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

}
