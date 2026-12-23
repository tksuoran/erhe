#include "geometry_graph/nodes/extrusion_node.hpp"

#include "geometry_graph/nodes/formula_inputs.hpp"
#include "geometry_graph/nodes/shape_rows.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_field_reader.hpp"
#include "level/kit_part_list.hpp"

#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace editor {

namespace {

constexpr std::size_t c_frame_slot   = 0;
constexpr std::size_t c_outline_slot = 1;
constexpr std::size_t c_front_slot   = 2;
constexpr std::size_t c_back_slot    = 3;
constexpr std::size_t c_point_slot   = 4; // two pins
constexpr std::size_t c_repeat_slot  = 6;

constexpr const char* c_pieces_tooltip =
    "The convex pieces of a concave outline by the points of each, from 0: 0 1 2 7, 7 2 3 4.\n"
    "A point may be a formula without spaces over n, the points of the outline, and i, which counts the piece count: "
    "i i+1 n-2-i n-1-i";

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
    make_output_pin(Geometry_pin_key::part, "part");
}

auto Extrusion_part_node::uses_pin(const erhe::graph::Pin& pin) const -> bool
{
    return pin.is_source() || (pin.get_slot() < c_point_slot) || ((pin.get_slot() == c_repeat_slot) ? uses_repeat() : (m_shape.end == Kit_extrusion_end::point));
}

auto Extrusion_part_node::parse_piece_point(const std::string_view text, Piece_point& out_point) -> std::string
{
    int depth = 0;
    for (const char c : text) {
        depth += (c == '(') ? 1 : ((c == ')') ? -1 : 0);
        if ((depth == 0) && ((c == ' ') || (c == ','))) {
            return fmt::format("'{}' is not one point: spaces and commas stand between points", text);
        }
    }
    if (text.size() > c_max_formula_row_length) {
        return fmt::format("a point has {} characters; it takes {}", text.size(), c_max_formula_row_length);
    }
    static const std::array<std::string_view, 2> s_names{"i", "n"};
    std::string error;
    out_point.text    = text;
    out_point.formula = erhe::property::Formula::compile(text, s_names, error);
    return out_point.formula ? std::string{} : fmt::format("{} in the point '{}'", error, text);
}

auto Extrusion_part_node::parse_pieces(const std::string_view text, Pieces& out_pieces) -> std::string
{
    out_pieces.clear();
    if (trim_formula_text(text).empty()) {
        return {};
    }
    out_pieces.emplace_back();
    int depth = 0;
    for (std::size_t begin = 0, i = 0; i <= text.size(); ++i) {
        const char c = (i < text.size()) ? text[i] : ' ';
        depth += (c == '(') ? 1 : ((c == ')') ? -1 : 0);
        if ((i < text.size()) && ((depth > 0) || ((c != ' ') && (c != ',')))) {
            continue;
        }
        if (i > begin) {
            if (std::string refusal = parse_piece_point(text.substr(begin, i - begin), out_pieces.back().emplace_back()); !refusal.empty()) {
                return refusal;
            }
        }
        if (c == ',') {
            out_pieces.emplace_back();
        }
        begin = i + 1;
    }
    return {};
}

auto Extrusion_part_node::uses_repeat() const -> bool
{
    return std::ranges::any_of(m_pieces, [](const std::vector<Piece_point>& piece) {
        return std::ranges::any_of(piece, [](const Piece_point& point) { return point.formula->uses(0); });
    });
}

auto Extrusion_part_node::make_pieces(const std::size_t outline_point_count, std::vector<std::vector<uint32_t>>& out_pieces) const -> std::string
{
    const int repeat_count = uses_repeat() ? get_input(c_repeat_slot).get_int(m_piece_count) : 1;
    if ((repeat_count < 0) || (repeat_count > static_cast<int>(c_max_kit_profile_points))) {
        return fmt::format("The piece count is {}; it is from 0 to {}", repeat_count, c_max_kit_profile_points);
    }
    for (int i = 0; i < repeat_count; ++i) {
        const std::array<double, 2> values{static_cast<double>(i), static_cast<double>(outline_point_count)};
        for (const std::vector<Piece_point>& piece : m_pieces) {
            std::vector<uint32_t>& points = out_pieces.emplace_back();
            for (const Piece_point& point : piece) {
                const double index = std::round(point.formula->evaluate(values));
                if (!(index >= 0.0) || !(index < values[1])) {
                    return fmt::format("The piece {} has the point {} of {}, counted from 0, by '{}'", out_pieces.size(), index, outline_point_count, point.text);
                }
                points.push_back(static_cast<uint32_t>(index));
            }
        }
    }
    return {};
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

void Extrusion_part_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<const Kit_profile> outline = get_input(c_outline_slot).get_profile();
    const glm::mat4                          frame   = get_input(c_frame_slot).get_mat4();
    Kit_extrusion_shape                      shape   = get_shape();
    std::string refusal = outline ? make_pieces(outline->points.size(), shape.pieces) : std::string{"The extrusion has no outline"};
    if (refusal.empty()) {
        refusal = check_kit_extrusion(*outline, shape);
    }
    if (refusal.empty() && !is_kit_part_transform(frame)) {
        refusal = "The frame mirrors or flattens";
    }
    if (!refusal.empty()) {
        set_output(0, Geometry_payload{.value = make_refused_kit_part(std::move(refusal))});
        return;
    }
    set_output(0, Geometry_payload{.value = make_kit_part(std::make_shared<const Kit_extrusion_part>(outline, shape), make_kit_frame(frame), static_cast<uint32_t>(m_slot))});
}

void Extrusion_part_node::make_shown(Shown& out) const
{
    const std::shared_ptr<const Kit_profile> outline = get_input(c_outline_slot).get_profile();
    out.inputs.push_back(get_input_pins()[c_frame_slot].get_links().empty() ? "identity" : "linked");
    out.inputs.push_back(outline ? fmt::format("{} points", outline->points.size()) : std::string{"none"});
    const std::shared_ptr<const Kit_part_list> part = get_output(0).get_part();
    if (part && (part->get_refusal() != nullptr)) {
        out.warnings.push_back(*part->get_refusal());
    }
}

void Extrusion_part_node::imgui()
{
    constexpr const char* c_axes  [] = {"X", "Y", "Z"};
    constexpr const char* c_ends  [] = {"Flat", "Point"};
    constexpr const char* c_maps  [] = {"Around", "Along"};
    constexpr const char* c_spaces[] = {"Part", "Piece"};
    show_input_text(c_frame_slot);
    show_input_text(c_outline_slot);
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
    graph_parameter_row("Pieces");
    ImGui::InputText("##pieces", &m_pieces_edit);
    const bool is_edited = ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SetItemTooltip("%s", c_pieces_tooltip);
    if (is_edited) {
        Pieces pieces;
        m_pieces_refusal = parse_pieces(m_pieces_edit, pieces); // a refused text stays in the field
        if (m_pieces_refusal.empty()) {
            m_pieces   = std::move(pieces);
            is_changed = true;
        }
    }
    if (const erhe::graph::Pin& pin = get_input_pins()[c_repeat_slot]; is_pin_shown(pin)) {
        int count = get_input(c_repeat_slot).get_int(m_piece_count);
        ImGui::BeginDisabled(!pin.get_links().empty());
        graph_parameter_row("Piece count");
        graph_line_pin(pin);
        if (ImGui::DragInt("##piece_count", &count, 0.05f, 0, static_cast<int>(c_max_kit_profile_points), "%d", ImGuiSliderFlags_AlwaysClamp)) {
            m_piece_count = count;
            is_changed    = true;
        }
        ImGui::SetItemTooltip("%s", "How often the pieces repeat; i counts from 0");
        ImGui::EndDisabled();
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
    if (!m_pieces_refusal.empty()) {
        graph_wrapped_text(ImGui::GetStyleColorVec4(ImGuiCol_Text), m_pieces_refusal.c_str());
    }
    graph_show_warnings(get_shown().warnings);
}

void Extrusion_part_node::set_pieces_text()
{
    m_pieces_edit.clear();
    m_pieces_refusal.clear();
    for (const std::vector<Piece_point>& piece : m_pieces) {
        m_pieces_edit += m_pieces_edit.empty() ? "" : ", ";
        for (std::size_t i = 0; i < piece.size(); ++i) {
            m_pieces_edit += fmt::format("{}{}", (i == 0) ? "" : " ", piece[i].text);
        }
    }
}

void Extrusion_part_node::write_parameters(nlohmann::json& out) const
{
    nlohmann::json pieces = nlohmann::json::array();
    for (const std::vector<Piece_point>& piece : m_pieces) {
        nlohmann::json& points = pieces.emplace_back(nlohmann::json::array());
        for (const Piece_point& point : piece) {
            const bool is_number = (point.text.size() < 6) && std::ranges::all_of(point.text, [](const char c) { return (c >= '0') && (c <= '9'); });
            points.push_back(is_number ? nlohmann::json(std::stoi(point.text)) : nlohmann::json(point.text));
        }
    }
    out["axis"]       = c_str(m_shape.axis);
    out["front"]      = m_shape.front;
    out["back"]       = m_shape.back;
    out["end"]        = c_str(m_shape.end);
    out["point"]      = {m_shape.point.x, m_shape.point.y};
    out["map"]        = c_str(m_shape.map);
    out["map_space"]  = c_str(m_shape.map_space);
    out["pieces"]     = std::move(pieces);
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
    Pieces              pieces;
    std::string         refused_point;
    Kit_field_reader    reader{in};
    reader.read_name  ("axis",       Kit_axis::z, shape.axis);
    reader.read_float ("front",      shape.front);
    reader.read_float ("back",       shape.back);
    reader.read_name  ("end",        Kit_extrusion_end::point, shape.end);
    reader.read_vec2  ("point",      shape.point);
    reader.read_name  ("map",        Kit_extrusion_map::along, shape.map);
    reader.read_name  ("map_space",  Kit_map_space::piece, shape.map_space);
    reader.read_list  ("pieces", "a list of lists of points, each a number or a formula", pieces, [&refused_point](const nlohmann::json& entry, std::vector<Piece_point>& piece) {
        for (const nlohmann::json& point : entry) {
            if (!point.is_string() && (!point.is_number_integer() || (point.get<std::int64_t>() < 0))) {
                return false;
            }
            refused_point = parse_piece_point(point.is_string() ? point.get<std::string>() : point.dump(), piece.emplace_back());
            if (!refused_point.empty()) {
                return false;
            }
        }
        return entry.is_array();
    });
    const bool has_pieces = reader.find("pieces") != nullptr;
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
    set_pieces_text();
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
