#include "geometry_graph/nodes/extrusion_node.hpp"

#include "geometry_graph/nodes/block_part_node.hpp"
#include "geometry_graph/nodes/shape_rows.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_field_reader.hpp"
#include "level/kit_part_list.hpp"
#include "level/kit_region_blocks.hpp"

#include "erhe_geometry/region_2d.hpp"
#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>

namespace editor {

namespace {

constexpr std::size_t c_frame_slot   = 0;
constexpr std::size_t c_outline_slot = 1;
constexpr std::size_t c_front_slot   = 2;
constexpr std::size_t c_back_slot    = 3;
constexpr std::size_t c_point_slot   = 4; // two pins
constexpr std::size_t c_repeat_slot  = 6;
constexpr std::size_t c_region_slot  = 7;

} // anonymous namespace

Extrusion_part_node::Extrusion_part_node()
    : Shown_text_node{"Extrusion"}
{
    make_input_pin(Geometry_pin_key::mat4_value,  "frame");
    make_input_pin(Geometry_pin_key::profile,     "outline");
    make_input_pin(Geometry_pin_key::float_value, "front");
    make_input_pin(Geometry_pin_key::float_value, "back");
    make_input_pin(Geometry_pin_key::float_value, "point 1");
    make_input_pin(Geometry_pin_key::float_value, "point 2");
    make_input_pin(Geometry_pin_key::int_value,   "piece count");
    make_input_pin(Geometry_pin_key::region,      "region");
    make_output_pin(Geometry_pin_key::part, "part");
}

auto Extrusion_part_node::uses_pin(const erhe::graph::Pin& pin) const -> bool
{
    if (pin.is_source() || (pin.get_slot() < c_point_slot) || (pin.get_slot() == c_region_slot)) {
        return true;
    }
    if (pin.get_slot() == c_repeat_slot) {
        return m_pieces.uses_repeat() && !is_linked(get_input_pins()[c_region_slot]);
    }
    return m_shape.end == Kit_extrusion_end::point;
}

auto Extrusion_part_node::get_shape() const -> Kit_extrusion_shape
{
    Kit_extrusion_shape shape = m_shape;
    shape.front   = get_input(c_front_slot).get_float(m_shape.front);
    shape.back    = get_input(c_back_slot ).get_float(m_shape.back);
    shape.point.x = get_input(c_point_slot    ).get_float(m_shape.point.x);
    shape.point.y = get_input(c_point_slot + 1).get_float(m_shape.point.y);
    return shape;
}

auto Extrusion_part_node::make_region_block(std::shared_ptr<const Kit_part_block>& out_block) const -> std::string
{
    if (is_linked(get_input_pins()[c_outline_slot])) {
        return "The extrusion has an outline and a region; it takes one of them";
    }
    if (std::string refusal = check_region_input(get_input_pins()[c_region_slot], get_input(c_region_slot)); !refusal.empty()) {
        return refusal;
    }
    const std::shared_ptr<const erhe::geometry::Region_2d> region = get_input(c_region_slot).get_region();
    Kit_extrusion_shape                                    shape  = get_shape();
    if (shape.end == Kit_extrusion_end::flat) {
        std::shared_ptr<const Kit_region_extrusion_part> part;
        const Kit_region_extrusion_shape                 region_shape{
            .axis       = shape.axis,
            .front      = shape.front,
            .back       = shape.back,
            .map        = shape.map,
            .map_space  = shape.map_space,
            .front_slot = shape.front_slot,
            .back_slot  = shape.back_slot
        };
        std::string refusal = make_kit_region_extrusion(region, region_shape, part);
        out_block = part;
        return refusal;
    }
    if (region->get_loops().size() != 1) {
        return fmt::format("The region has {} outlines and holes; an extrusion to a point takes one outline without holes", region->get_loops().size());
    }
    const bool                                is_forward = (shape.front > shape.back) == (shape.axis == Kit_axis::z); // as check_kit_extrusion() has it
    const Kit_region_turn                     turn       = is_forward ? Kit_region_turn::as_region : Kit_region_turn::reversed;
    const float                               reach      = std::max({get_kit_region_reach(*region), std::abs(shape.front), std::abs(shape.back), std::abs(shape.point.x), std::abs(shape.point.y)});
    const std::shared_ptr<Kit_region_section> section    = std::make_shared<Kit_region_section>();
    if (const erhe::geometry::Region_status status = make_kit_region_section(region, turn, get_kit_least_corner_height(reach), *section); status != erhe::geometry::Region_status::ok) {
        return erhe::geometry::c_str(status);
    }
    const std::shared_ptr<Kit_profile> outline = std::make_shared<Kit_profile>();
    outline->points = section->points;
    shape.pieces    = section->pieces;
    shape.region    = section;
    std::string refusal = check_kit_extrusion(*outline, shape);
    if (refusal.empty()) {
        refusal = check_kit_section_pieces(section->pieces, section->points, turn, reach);
    }
    if (refusal.empty()) {
        out_block = std::make_shared<const Kit_extrusion_part>(outline, shape);
    }
    return refusal;
}

auto Extrusion_part_node::make_outline_block(std::shared_ptr<const Kit_part_block>& out_block) const -> std::string
{
    const std::shared_ptr<const Kit_profile> outline = get_input(c_outline_slot).get_profile();
    Kit_extrusion_shape                      shape   = get_shape();
    std::string refusal = outline ? m_pieces.make(outline->points.size(), get_input(c_repeat_slot).get_int(m_piece_count), shape.pieces) : std::string{"The extrusion has no outline"};
    if (refusal.empty()) {
        refusal = check_kit_extrusion(*outline, shape);
    }
    if (refusal.empty()) {
        out_block = std::make_shared<const Kit_extrusion_part>(outline, shape);
    }
    return refusal;
}

void Extrusion_part_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const glm::mat4                       frame = get_input(c_frame_slot).get_mat4();
    std::shared_ptr<const Kit_part_block> block;
    std::string                           refusal = is_linked(get_input_pins()[c_region_slot]) ? make_region_block(block) : make_outline_block(block);
    if (refusal.empty() && !is_kit_part_transform(frame)) {
        refusal = "The frame mirrors or flattens";
    }
    if (!refusal.empty()) {
        set_output(0, Geometry_payload{.value = make_refused_kit_part(std::move(refusal))});
        return;
    }
    set_output(0, Geometry_payload{.value = make_kit_part(block, make_kit_frame(frame), static_cast<uint32_t>(m_slot))});
}

void Extrusion_part_node::make_shown(Shown& out) const
{
    const std::shared_ptr<const Kit_profile> outline = get_input(c_outline_slot).get_profile();
    out.inputs.push_back(get_input_pins()[c_frame_slot].get_links().empty() ? "identity" : "linked");
    out.inputs.push_back(outline ? fmt::format("{} points", outline->points.size()) : std::string{"none"});
    out.inputs.resize(c_region_slot + 1);
    const std::shared_ptr<const erhe::geometry::Region_2d> region = get_input(c_region_slot).get_region();
    out.inputs[c_region_slot] = region ? fmt::format("{} points", region->get_points().size()) : std::string{"none"};
    if (is_linked(get_input_pins()[c_region_slot]) && !m_pieces.is_empty()) {
        out.warnings.push_back("The pieces are not used: the region gives its own");
    }
    add_part_refusal(get_output(0).get_part(), out.warnings);
}

void Extrusion_part_node::imgui()
{
    constexpr const char* c_axes  [] = {"X", "Y", "Z"};
    constexpr const char* c_ends  [] = {"Flat", "Point"};
    constexpr const char* c_maps  [] = {"Around", "Along"};
    constexpr const char* c_spaces[] = {"Part", "Piece"};
    show_input_text(c_frame_slot);
    show_input_text(c_outline_slot);
    show_input_text(c_region_slot);
    ImGui::SetItemTooltip("%s", "A region in place of the outline, with holes; it runs the right way by itself and gives its own pieces");
    const Kit_extrusion_shape shape = get_shape();
    bool is_changed = graph_enum_row("Axis", m_shape.axis, c_axes, content_scale());
    ImGui::SetItemTooltip("%s", "The points of the outline are (z, y) for X, (x, z) for Y and (x, y) for Z, counter-clockwise seen from the front");
    is_changed = graph_enum_row("End", m_shape.end, c_ends, content_scale()) || is_changed;
    class Value
    {
    public:
        std::size_t slot;
        float*      constant;
        float       value;
    };
    for (const Value& row : {
        Value{c_front_slot,     &m_shape.front,   shape.front},   Value{c_back_slot,      &m_shape.back,    shape.back},
        Value{c_point_slot,     &m_shape.point.x, shape.point.x}, Value{c_point_slot + 1, &m_shape.point.y, shape.point.y}
    }) {
        const erhe::graph::Pin& pin = get_input_pins()[row.slot];
        if (is_pin_shown(pin)) {
            is_changed = graph_input_row(pin, row.constant, pin.get_links().empty() ? nullptr : &row.value, 1) || is_changed;
        }
    }
    is_changed = graph_enum_row("Texture map", m_shape.map,       c_maps,   content_scale()) || is_changed;
    is_changed = graph_enum_row("Map space",   m_shape.map_space, c_spaces, content_scale()) || is_changed;
    is_changed = m_pieces_row.imgui(m_pieces) || is_changed;
    if (const erhe::graph::Pin& pin = get_input_pins()[c_repeat_slot]; is_pin_shown(pin)) {
        is_changed = graph_input_row(pin, "Piece count", m_piece_count, get_input(c_repeat_slot).get_int(m_piece_count), Graph_drag{.speed = 0.05f, .min_value = 0.0f, .max_value = static_cast<float>(c_max_kit_profile_points), .flags = ImGuiSliderFlags_AlwaysClamp}) || is_changed;
        ImGui::SetItemTooltip("%s", "How often the pieces repeat; i counts from 0");
    }
    graph_parameter_row("Slot");
    is_changed = ImGui::DragInt("##slot", &m_slot, 0.05f, 0, c_last_kit_part_slot, "%d", ImGuiSliderFlags_AlwaysClamp) || is_changed;
    for (const auto& [label, slot] : {std::pair{"Front slot", &m_shape.front_slot}, std::pair{"Back slot", &m_shape.back_slot}}) {
        ImGui::PushID(label);
        graph_parameter_row(label);
        is_changed = ImGui::DragInt("##end_slot", slot, 0.05f, c_kit_part_own_slot, c_last_kit_part_slot, (*slot == c_kit_part_own_slot) ? "as Slot" : "%d", ImGuiSliderFlags_AlwaysClamp) || is_changed;
        ImGui::PopID();
    }
    if (is_changed) {
        mark_dirty();
    }
    m_pieces_row.refusal_imgui();
    graph_show_warnings(get_shown().warnings);
}

void Extrusion_part_node::write_parameters(nlohmann::json& out) const
{
    out["axis"]       = c_str(m_shape.axis);
    out["front"]      = m_shape.front;
    out["back"]       = m_shape.back;
    out["end"]        = c_str(m_shape.end);
    out["point"]      = {m_shape.point.x, m_shape.point.y};
    out["map"]        = c_str(m_shape.map);
    out["map_space"]  = c_str(m_shape.map_space);
    out["pieces"]     = m_pieces.write();
    out["piece_count"] = m_piece_count;
    out["slot"]       = m_slot;
    out["front_slot"] = m_shape.front_slot;
    out["back_slot"]  = m_shape.back_slot;
}

auto Extrusion_part_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Extrusion_part_node read;
    return read.read_fields(in);
}

auto Extrusion_part_node::read_fields(const nlohmann::json& in) -> std::string
{
    Kit_extrusion_shape shape = m_shape;
    int                 slot  = m_slot;
    int                 count = m_piece_count;
    Outline_pieces      pieces;
    Kit_field_reader    reader{in};
    reader.read_name  ("axis",       Kit_axis::z, shape.axis);
    reader.read_float ("front",      shape.front);
    reader.read_float ("back",       shape.back);
    reader.read_name  ("end",        Kit_extrusion_end::point, shape.end);
    reader.read_vec2  ("point",      shape.point);
    reader.read_name  ("map",        Kit_extrusion_map::along, shape.map);
    reader.read_name  ("map_space",  Kit_map_space::piece, shape.map_space);
    const std::string refused_point = pieces.read(reader);
    const bool        has_pieces    = reader.find("pieces") != nullptr;
    reader.read_int_in("piece_count", 0, static_cast<int>(c_max_kit_profile_points), count);
    reader.read_int_in("slot",       0,                   c_last_kit_part_slot, slot);
    reader.read_int_in("front_slot", c_kit_part_own_slot, c_last_kit_part_slot, shape.front_slot);
    reader.read_int_in("back_slot",  c_kit_part_own_slot, c_last_kit_part_slot, shape.back_slot);
    if (std::string refusal = reader.finish(); !refusal.empty()) {
        return refused_point.empty() ? refusal : refused_point;
    }
    m_shape       = shape;
    m_slot        = slot;
    m_piece_count = count;
    if (has_pieces) {
        m_pieces = std::move(pieces);
    }
    m_pieces_row.set_text(m_pieces);
    return {};
}

void Extrusion_part_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

}
