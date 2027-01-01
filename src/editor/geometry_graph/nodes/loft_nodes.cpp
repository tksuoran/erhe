#include "geometry_graph/nodes/loft_nodes.hpp"

#include "geometry_graph/nodes/block_part_node.hpp"
#include "geometry_graph/nodes/formula_inputs.hpp"
#include "geometry_graph/nodes/shape_rows.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_field_reader.hpp"
#include "level/kit_part_list.hpp"

#include "erhe_geometry/region_2d.hpp"
#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>
#include <tuple>
#include <utility>

namespace editor {

namespace {

constexpr std::size_t c_loft_frame_slot         = 0;
constexpr std::size_t c_loft_points_slot        = 1;
constexpr std::size_t c_loft_ring_points_slot   = 2;
constexpr std::size_t c_loft_profile_slot       = 3;
constexpr std::size_t c_loft_first_point_slot   = 4;
constexpr std::size_t c_loft_last_point_slot    = 5;
constexpr std::size_t c_loft_around_length_slot = 6;
constexpr std::size_t c_loft_seam_point_slot    = 7;
constexpr std::size_t c_loft_piece_count_slot   = 8;
constexpr std::size_t c_loft_along_length_slot  = 9;
constexpr std::size_t c_loft_cell_slots_slot    = 10;
constexpr std::size_t c_loft_point_places_slot  = 11;
constexpr std::size_t c_loft_ring_places_slot   = 12;
constexpr std::size_t c_loft_ring_weights_slot  = 13;

constexpr std::size_t c_sweep_frame_slot      = 0;
constexpr std::size_t c_sweep_centers_slot    = 1;
constexpr std::size_t c_sweep_sides_slot      = 2;
constexpr std::size_t c_sweep_ups_slot        = 3;
constexpr std::size_t c_sweep_section_slot    = 4;
constexpr std::size_t c_sweep_side_scale_slot = 5;
constexpr std::size_t c_sweep_up_scale_slot   = 6;
constexpr std::size_t c_sweep_profile_slot    = 7;
constexpr std::size_t c_sweep_region_slot     = 8;

constexpr std::size_t c_plate_frame_slot   = 0;
constexpr std::size_t c_plate_outline_slot = 1;
constexpr std::size_t c_plate_bore_slot    = 2;
constexpr std::size_t c_plate_low_y_slot   = 3;
constexpr std::size_t c_plate_high_y_slot  = 4;

constexpr std::size_t c_wall_frame_slot    = 0;
constexpr std::size_t c_wall_outer_slot    = 1;
constexpr std::size_t c_wall_inner_slot    = 2;
constexpr std::size_t c_wall_low_y_slot    = 3;
constexpr std::size_t c_wall_high_y_slot   = 4;
constexpr std::size_t c_wall_openings_slot = 5;
constexpr std::size_t c_wall_splayed_slot  = 6;

constexpr const char* c_along_names[] = {"Middle", "Longest cell", "Profile"};
constexpr const char* c_along_tooltip =
    "The length of the texture along: the mean step of the rings or the step of the centers, the longest cell of each band, or the "
    "length along the points of the profile";

[[nodiscard]] auto get_point_text(const std::shared_ptr<const Point_cloud>& points, const char* const none) -> std::string
{
    return points ? fmt::format("{} points", points->positions.size()) : std::string{none};
}

[[nodiscard]] auto get_point_text(const std::shared_ptr<const Kit_profile>& profile, const char* const none) -> std::string
{
    return profile ? fmt::format("{} points", profile->points.size()) : std::string{none};
}

[[nodiscard]] auto make_part_payload(std::string&& refusal, std::shared_ptr<const Kit_part_block>&& block, const glm::mat4& frame, const int slot) -> Geometry_payload
{
    return Geometry_payload{
        .value = refusal.empty() ? make_kit_part(block, make_kit_frame(frame), static_cast<uint32_t>(slot)) : make_refused_kit_part(std::move(refusal))
    };
}

[[nodiscard]] auto slot_imgui(const char* const label, int& slot, const int least) -> bool
{
    graph_parameter_row(label);
    ImGui::PushID(label);
    const bool is_changed = ImGui::DragInt("##slot", &slot, 0.05f, least, c_last_kit_part_slot, (slot == c_kit_part_own_slot) ? "as its band" : "%d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::PopID();
    return is_changed;
}

} // anonymous namespace

// Loft_formula

auto Loft_formula::set(const std::string_view text) -> std::string
{
    static const std::array<std::string_view, 4> s_names{"i", "n", "j", "m"};
    const std::string_view                   trimmed = trim_formula_text(text);
    std::unique_ptr<erhe::property::Formula> formula;
    if (trimmed.size() > c_max_formula_row_length) {
        return fmt::format("the formula has {} characters; it takes {}", trimmed.size(), c_max_formula_row_length);
    }
    if (!trimmed.empty()) {
        std::string error;
        formula = erhe::property::Formula::compile(trimmed, s_names, error);
        if (!formula) {
            return fmt::format("{} in '{}'", error, trimmed);
        }
    }
    m_text    = trimmed;
    m_edit    = trimmed;
    m_formula = std::move(formula);
    m_refusal.clear();
    return {};
}

auto Loft_formula::read(Kit_field_reader& reader, const char* const key) -> std::string
{
    std::string text = m_text;
    reader.read_text(key, text);
    std::string refusal = set(text);
    return refusal.empty() ? refusal : fmt::format("'{}': {}", key, refusal);
}

auto Loft_formula::uses_ring() const -> bool
{
    return m_formula && m_formula->uses(0);
}

auto Loft_formula::uses_point() const -> bool
{
    return m_formula && m_formula->uses(2);
}

auto Loft_formula::evaluate(const std::size_t ring, const std::size_t ring_count, const std::size_t point, const std::size_t point_count) const -> double
{
    const std::array<double, 4> values{static_cast<double>(ring), static_cast<double>(ring_count), static_cast<double>(point), static_cast<double>(point_count)};
    return std::round(m_formula->evaluate(values));
}

auto Loft_formula::imgui(const char* const label, const char* const tooltip) -> bool
{
    graph_parameter_row(label);
    ImGui::PushID(label);
    ImGui::InputText("##formula", &m_edit);
    const bool is_edited = ImGui::IsItemDeactivatedAfterEdit() && (m_edit != m_text);
    ImGui::SetItemTooltip("%s", tooltip);
    ImGui::PopID();
    bool is_changed = false;
    if (is_edited) {
        std::string refusal = set(std::string{m_edit}); // a refused text stays in the field
        is_changed = refusal.empty();
        m_refusal  = std::move(refusal);
    }
    if (!m_refusal.empty()) {
        graph_wrapped_text(ImGui::GetStyleColorVec4(ImGuiCol_Text), m_refusal.c_str());
    }
    return is_changed;
}

// Loft_part_node

Loft_part_node::Loft_part_node()
    : Shown_text_node{"Loft"}
{
    make_input_pin(Geometry_pin_key::mat4_value,  "frame");
    make_input_pin(Geometry_pin_key::points,      "points");
    make_input_pin(Geometry_pin_key::int_value,   "ring points");
    make_input_pin(Geometry_pin_key::profile,     "profile");
    make_input_pin(Geometry_pin_key::vec3_value,  "first point");
    make_input_pin(Geometry_pin_key::vec3_value,  "last point");
    make_input_pin(Geometry_pin_key::float_value, "around length");
    make_input_pin(Geometry_pin_key::int_value,   "seam point");
    make_input_pin(Geometry_pin_key::int_value,   "piece count");
    make_input_pin(Geometry_pin_key::float_value, "along length");
    make_input_pin(Geometry_pin_key::points,      "cell slots");
    make_input_pin(Geometry_pin_key::points,      "point places");
    make_input_pin(Geometry_pin_key::points,      "ring places");
    make_input_pin(Geometry_pin_key::points,      "ring weights");
    make_output_pin(Geometry_pin_key::part, "part");
}

auto Loft_part_node::uses_pin(const erhe::graph::Pin& pin) const -> bool
{
    if (pin.is_source()) {
        return true;
    }
    switch (pin.get_slot()) {
        case c_loft_first_point_slot: return !m_shape.is_loop() && (m_shape.first_end == Kit_loft_part_end::point);
        case c_loft_last_point_slot:  return !m_shape.is_loop() && (m_shape.last_end  == Kit_loft_part_end::point);
        case c_loft_piece_count_slot: return m_pieces.uses_repeat();
        case c_loft_along_length_slot: return m_shape.along == Kit_along::longest_cell;
        default:                      return true;
    }
}

auto Loft_part_node::get_shape() const -> Kit_loft_shape
{
    Kit_loft_shape shape = m_shape;
    shape.ring_points   = get_input(c_loft_ring_points_slot  ).get_int  (m_shape.ring_points);
    shape.first_point   = get_input(c_loft_first_point_slot  ).get_vec3 (m_shape.first_point);
    shape.last_point    = get_input(c_loft_last_point_slot   ).get_vec3 (m_shape.last_point);
    shape.around_length = get_input(c_loft_around_length_slot).get_float(m_shape.around_length);
    shape.along_length  = get_input(c_loft_along_length_slot ).get_float(m_shape.along_length);
    shape.seam_point    = get_input(c_loft_seam_point_slot   ).get_int  (m_shape.seam_point);
    return shape;
}

auto Loft_part_node::make_lists(const std::size_t point_count, Kit_loft_shape& io_shape) const -> std::string
{
    const std::size_t m = static_cast<std::size_t>(std::clamp(io_shape.ring_points, 1, c_max_kit_part_segments)); // check_kit_loft() tells of others
    const std::size_t n = point_count / m;
    if (std::string refusal = m_pieces.make(m, get_input(c_loft_piece_count_slot).get_int(m_piece_count), io_shape.pieces); !refusal.empty()) {
        return refusal;
    }
    for (const std::size_t slot : {c_loft_cell_slots_slot, c_loft_point_places_slot, c_loft_ring_places_slot, c_loft_ring_weights_slot}) {
        const std::shared_ptr<const Point_cloud> list = get_input(slot).get_points();
        if (!list && !is_linked(get_input_pins()[slot])) {
            continue;
        }
        if (!list || list->positions.empty()) {
            return fmt::format("The {} have no points", get_input_pins()[slot].get_name());
        }
        for (const glm::vec3& point : list->positions) {
            if (slot == c_loft_cell_slots_slot) {
                io_shape.cell_slots.push_back(((point.x >= -1.0f) && (point.x <= static_cast<float>(c_last_kit_part_slot)) && (point.x == std::round(point.x))) ? static_cast<int>(point.x) : -2);
            } else if (slot == c_loft_ring_weights_slot) {
                io_shape.ring_w1.push_back(point.x);
            } else {
                ((slot == c_loft_point_places_slot) ? io_shape.point_s : io_shape.ring_t).push_back(point.x);
            }
        }
    }
    if (!io_shape.is_loop() && (io_shape.ring_t.size() == (n + 2))) {
        io_shape.end_t.assign(io_shape.ring_t.end() - 2, io_shape.ring_t.end());
        io_shape.ring_t.resize(n);
    }
    const std::size_t band_count = io_shape.is_loop() ? n : ((n > 0) ? (n - 1) : 0);
    if (!m_cells.is_empty()) {
        io_shape.cells.reserve(band_count * m);
        for (std::size_t i = 0; i < band_count; ++i) {
            for (std::size_t j = 0; j < m; ++j) {
                const double cell = m_cells.evaluate(i, n, j, m);
                if (!(cell >= 0.0) || !(cell <= 2.0)) {
                    return fmt::format("The cells are {} at i = {}, j = {}; 0 is a quad, 1 and 2 two triangles", cell, i, j);
                }
                io_shape.cells.push_back((cell == 0.0) ? Kit_loft_cell::quad : ((cell == 1.0) ? Kit_loft_cell::diagonal_a : Kit_loft_cell::diagonal_b));
            }
        }
    }
    for (std::size_t i = 0; !m_hard_rings.is_empty() && (i < n); ++i) {
        const double value = m_hard_rings.evaluate(i, n, 0, m);
        if (std::isnan(value)) {
            return fmt::format("The hard rings are no number at i = {}", i);
        }
        if (value != 0.0) {
            io_shape.hard_rings.push_back(static_cast<uint32_t>(i));
        }
    }
    for (std::size_t j = 0; !m_hard_lines.is_empty() && (j < m); ++j) {
        const double value = m_hard_lines.evaluate(0, n, j, m);
        if (std::isnan(value)) {
            return fmt::format("The hard lines are no number at j = {}", j);
        }
        if (value != 0.0) {
            io_shape.hard_lines.push_back(static_cast<uint32_t>(j));
        }
    }
    return {};
}

void Loft_part_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<const Point_cloud> points  = get_input(c_loft_points_slot).get_points();
    const std::shared_ptr<const Kit_profile> profile = get_input(c_loft_profile_slot).get_profile();
    const glm::mat4                          frame   = get_input(c_loft_frame_slot).get_mat4();
    Kit_loft_shape                           shape   = get_shape();
    std::string refusal = points ? make_lists(points->positions.size(), shape) : std::string{"The loft has no points"};
    if (refusal.empty() && !profile && is_linked(get_input_pins()[c_loft_profile_slot])) {
        refusal = "The profile has no output";
    }
    if (refusal.empty()) {
        refusal = check_kit_loft(points->positions, shape, profile.get());
    }
    if (refusal.empty() && !is_kit_part_transform(frame)) {
        refusal = "The frame mirrors or flattens";
    }
    std::shared_ptr<const Kit_part_block> block;
    if (refusal.empty()) {
        block = std::make_shared<const Kit_loft_part>(std::shared_ptr<const std::vector<glm::vec3>>{points, &points->positions}, profile, std::move(shape));
    }
    set_output(0, make_part_payload(std::move(refusal), std::move(block), frame, m_slot));
}

void Loft_part_node::make_shown(Shown& out) const
{
    out.inputs.resize(c_loft_ring_weights_slot + 1);
    out.inputs[c_loft_frame_slot]   = is_linked(get_input_pins()[c_loft_frame_slot]) ? "linked" : "identity";
    out.inputs[c_loft_points_slot]  = get_point_text(std::shared_ptr<const Point_cloud>{get_input(c_loft_points_slot).get_points()}, "none");
    out.inputs[c_loft_profile_slot] = get_point_text(get_input(c_loft_profile_slot).get_profile(), "none");
    for (const std::size_t slot : {c_loft_cell_slots_slot, c_loft_point_places_slot, c_loft_ring_places_slot, c_loft_ring_weights_slot}) {
        out.inputs[slot] = get_point_text(std::shared_ptr<const Point_cloud>{get_input(slot).get_points()}, "none");
    }
    add_part_refusal(get_output(0).get_part(), out.warnings);
}

void Loft_part_node::imgui()
{
    constexpr const char* c_ends   [] = {"Polygon", "Point", "Open", "Loop"};
    constexpr const char* c_maps   [] = {"Around", "Along"};
    constexpr const char* c_arounds[] = {"Longest ring", "Widest cell", "All rings"};
    show_input_text(c_loft_frame_slot);
    show_input_text(c_loft_points_slot);
    const Kit_loft_shape shape = get_shape();
    bool is_changed = graph_input_row(
        get_input_pins()[c_loft_ring_points_slot], "ring points", m_shape.ring_points, shape.ring_points,
        Graph_drag{.speed = 0.05f, .min_value = static_cast<float>(c_min_kit_part_segments), .max_value = static_cast<float>(c_max_kit_part_segments), .flags = ImGuiSliderFlags_AlwaysClamp}
    );
    ImGui::SetItemTooltip("%s", "The points are ring after ring; each runs counter-clockwise seen from the last ring's end");
    show_input_text(c_loft_profile_slot);
    ImGui::SetItemTooltip("%s", "A point for each ring, a loop's first ring twice: its slot is that of the band that ends at the ring, and Along may take its length");
    is_changed = graph_enum_row("First end", m_shape.first_end, c_ends, content_scale()) || is_changed;
    if (const erhe::graph::Pin& pin = get_input_pins()[c_loft_first_point_slot]; is_pin_shown(pin)) {
        is_changed = graph_input_row(pin, "first point", m_shape.first_point, shape.first_point) || is_changed;
    }
    is_changed = graph_enum_row("Last end", m_shape.last_end, c_ends, content_scale()) || is_changed;
    if (const erhe::graph::Pin& pin = get_input_pins()[c_loft_last_point_slot]; is_pin_shown(pin)) {
        is_changed = graph_input_row(pin, "last point", m_shape.last_point, shape.last_point) || is_changed;
    }
    is_changed = graph_enum_row("Texture map", m_shape.map, c_maps, content_scale()) || is_changed;
    is_changed = graph_enum_row("Around", m_shape.around, c_arounds, content_scale()) || is_changed;
    ImGui::SetItemTooltip("%s", "Each point's share of the way around: that on the longest ring, by the widest cell of each column, or by all rings together. The length around is that of the longest ring or of the widest cells where it is 0 below");
    show_input_text(c_loft_point_places_slot);
    ImGui::SetItemTooltip("%s", "In place of it: the x of each is the share of a point of a ring, rising by less than 1 in all");
    is_changed = graph_input_row(get_input_pins()[c_loft_around_length_slot], "around length", m_shape.around_length, shape.around_length, Graph_drag{.speed = 0.01f, .min_value = 0.0f, .max_value = 1.0e6f}) || is_changed;
    is_changed = graph_enum_row("Along", m_shape.along, c_along_names, content_scale()) || is_changed;
    ImGui::SetItemTooltip("%s", c_along_tooltip);
    if (const erhe::graph::Pin& pin = get_input_pins()[c_loft_along_length_slot]; is_pin_shown(pin)) {
        is_changed = graph_input_row(pin, "along length", m_shape.along_length, shape.along_length, Graph_drag{.speed = 0.01f, .min_value = 0.0f, .max_value = 1.0e6f}) || is_changed;
        ImGui::SetItemTooltip("%s", "The length that the longest cells of the bands share; 0: their sum");
    }
    show_input_text(c_loft_ring_places_slot);
    ImGui::SetItemTooltip("%s", "In place of Along: the x of each is the length in meters up to a ring, on a loop up to the first again; then, if there are two more, up to the points of the first and the last end");
    show_input_text(c_loft_ring_weights_slot);
    ImGui::SetItemTooltip("%s", "On a wind branch: the x of each is how far a ring follows its tip, 0 to 1. Without them a point goes by its place along the branch");
    is_changed = graph_input_row(
        get_input_pins()[c_loft_seam_point_slot], "seam point", m_shape.seam_point, shape.seam_point,
        Graph_drag{.speed = 0.05f, .min_value = static_cast<float>(c_kit_loft_seam_by_rule), .max_value = static_cast<float>(c_max_kit_part_segments - 1), .flags = ImGuiSliderFlags_AlwaysClamp}
    ) || is_changed;
    ImGui::SetItemTooltip("%s", "The point of a ring where the texture starts; -1: the one nearest the back of a standing loft, nearest down of a lying one");
    is_changed = m_cells     .imgui("Cells",      "0 is a quad, 1 and 2 are two triangles split from the cell's first or second point: a formula over the band i, the rings n, the point j and the points m of a ring") || is_changed;
    is_changed = m_hard_rings.imgui("Hard rings", "Not 0 where the ring i of n is a hard edge, besides those around flat faces") || is_changed;
    is_changed = m_hard_lines.imgui("Hard lines", "Not 0 where the line through the points j of m of the rings is a hard edge") || is_changed;
    is_changed = m_pieces_row.imgui(m_pieces) || is_changed;
    if (const erhe::graph::Pin& pin = get_input_pins()[c_loft_piece_count_slot]; is_pin_shown(pin)) {
        is_changed = graph_input_row(pin, "piece count", m_piece_count, get_input(c_loft_piece_count_slot).get_int(m_piece_count), Graph_drag{.speed = 0.05f, .min_value = 0.0f, .max_value = static_cast<float>(c_max_kit_profile_points), .flags = ImGuiSliderFlags_AlwaysClamp}) || is_changed;
        ImGui::SetItemTooltip("%s", "How often the pieces repeat; i counts from 0");
    }
    is_changed = slot_imgui("Slot",       m_slot,             0)                   || is_changed;
    show_input_text(c_loft_cell_slots_slot);
    ImGui::SetItemTooltip("%s", "The x of each is the slot of a cell, band after band, and then, if there are more, of the cells of the ends in a point; -1: as its band or end");
    is_changed = slot_imgui("First slot", m_shape.first_slot, c_kit_part_own_slot) || is_changed;
    is_changed = slot_imgui("Last slot",  m_shape.last_slot,  c_kit_part_own_slot) || is_changed;
    if (is_changed) {
        mark_dirty();
    }
    m_pieces_row.refusal_imgui();
    graph_show_warnings(get_shown().warnings);
}

void Loft_part_node::write_parameters(nlohmann::json& out) const
{
    out["ring_points"]   = m_shape.ring_points;
    out["first_end"]     = c_str(m_shape.first_end);
    out["last_end"]      = c_str(m_shape.last_end);
    out["first_point"]   = {m_shape.first_point.x, m_shape.first_point.y, m_shape.first_point.z};
    out["last_point"]    = {m_shape.last_point.x, m_shape.last_point.y, m_shape.last_point.z};
    out["map"]           = c_str(m_shape.map);
    out["around"]        = c_str(m_shape.around);
    out["around_length"] = m_shape.around_length;
    out["along"]         = c_str(m_shape.along);
    out["along_length"]  = m_shape.along_length;
    out["seam_point"]    = m_shape.seam_point;
    out["cells"]         = m_cells.get_text();
    out["hard_rings"]    = m_hard_rings.get_text();
    out["hard_lines"]    = m_hard_lines.get_text();
    out["pieces"]        = m_pieces.write();
    out["piece_count"]   = m_piece_count;
    out["slot"]          = m_slot;
    out["first_slot"]    = m_shape.first_slot;
    out["last_slot"]     = m_shape.last_slot;
}

auto Loft_part_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Loft_part_node read;
    return read.read_fields(in);
}

auto Loft_part_node::read_fields(const nlohmann::json& in) -> std::string
{
    Kit_loft_shape   shape       = m_shape;
    int              slot        = m_slot;
    int              piece_count = m_piece_count;
    Outline_pieces   pieces;
    Kit_field_reader reader{in};
    reader.read_int_in("ring_points",   c_min_kit_part_segments, c_max_kit_part_segments, shape.ring_points);
    reader.read_name  ("first_end",     Kit_loft_part_end::loop, shape.first_end);
    reader.read_name  ("last_end",      Kit_loft_part_end::loop, shape.last_end);
    reader.read_vec3  ("first_point",   shape.first_point);
    reader.read_vec3  ("last_point",    shape.last_point);
    reader.read_name  ("map",           Kit_loft_part_map::along, shape.map);
    reader.read_name  ("around",        Kit_loft_around::all_rings, shape.around);
    reader.read_float ("around_length", shape.around_length);
    reader.read_name  ("along",         Kit_along::profile, shape.along);
    reader.read_float ("along_length",  shape.along_length);
    reader.read_int_in("seam_point",    c_kit_loft_seam_by_rule, c_max_kit_part_segments - 1, shape.seam_point);
    std::string  refused = pieces.read(reader);
    const bool   has_pieces = reader.find("pieces") != nullptr;
    Loft_formula cells;
    Loft_formula hard_rings;
    Loft_formula hard_lines;
    for (const auto& [key, from, to] : {std::tuple{"cells", &m_cells, &cells}, std::tuple{"hard_rings", &m_hard_rings, &hard_rings}, std::tuple{"hard_lines", &m_hard_lines, &hard_lines}}) {
        static_cast<void>(to->set(from->get_text()));
        if (std::string refusal = to->read(reader, key); refused.empty()) {
            refused = std::move(refusal);
        }
    }
    if (refused.empty() && (hard_rings.uses_point() || hard_lines.uses_ring())) {
        refused = hard_rings.uses_point() ? "'hard_rings' reads j; a whole ring is hard" : "'hard_lines' reads i; a whole line is hard";
    }
    reader.read_int_in("piece_count", 0, static_cast<int>(c_max_kit_profile_points), piece_count);
    reader.read_int_in("slot",        0,                   c_last_kit_part_slot, slot);
    reader.read_int_in("first_slot",  c_kit_part_own_slot, c_last_kit_part_slot, shape.first_slot);
    reader.read_int_in("last_slot",   c_kit_part_own_slot, c_last_kit_part_slot, shape.last_slot);
    if (std::string refusal = reader.finish(); !refused.empty() || !refusal.empty()) {
        return refused.empty() ? refusal : refused;
    }
    m_shape       = std::move(shape);
    m_slot        = slot;
    m_piece_count = piece_count;
    m_cells       = std::move(cells);
    m_hard_rings  = std::move(hard_rings);
    m_hard_lines  = std::move(hard_lines);
    if (has_pieces) {
        m_pieces = std::move(pieces);
    }
    m_pieces_row.set_text(m_pieces);
    return {};
}

void Loft_part_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

// Sweep_part_node

Sweep_part_node::Sweep_part_node()
    : Shown_text_node{"Sweep"}
{
    make_input_pin(Geometry_pin_key::mat4_value,  "frame");
    make_input_pin(Geometry_pin_key::points,      "centers");
    make_input_pin(Geometry_pin_key::points,      "sides");
    make_input_pin(Geometry_pin_key::points,      "ups");
    make_input_pin(Geometry_pin_key::profile,     "section");
    make_input_pin(Geometry_pin_key::float_value, "side scale");
    make_input_pin(Geometry_pin_key::float_value, "up scale");
    make_input_pin(Geometry_pin_key::profile,     "profile");
    make_input_pin(Geometry_pin_key::region,      "region");
    make_output_pin(Geometry_pin_key::part, "part");
}

auto Sweep_part_node::uses_pin(const erhe::graph::Pin& pin) const -> bool
{
    const bool is_scale = (pin.get_slot() == c_sweep_side_scale_slot) || (pin.get_slot() == c_sweep_up_scale_slot);
    return pin.is_source() || !is_scale || !is_linked(get_input_pins()[c_sweep_region_slot]);
}

auto Sweep_part_node::make_shape(Kit_sweep_shape& out_shape) const -> std::string
{
    const std::shared_ptr<const Point_cloud> centers = get_input(c_sweep_centers_slot).get_points();
    if (!centers) {
        return "The sweep has no centers";
    }
    const std::size_t                        count      = centers->positions.size();
    const std::shared_ptr<const Point_cloud> sides      = get_input(c_sweep_sides_slot).get_points();
    const std::shared_ptr<const Point_cloud> ups        = get_input(c_sweep_ups_slot).get_points();
    const bool                               has_region = is_linked(get_input_pins()[c_sweep_region_slot]);
    const float                              side_scale = has_region ? 1.0f : get_input(c_sweep_side_scale_slot).get_float(m_side_scale); // a region is in meters
    const float                              up_scale   = has_region ? 1.0f : get_input(c_sweep_up_scale_slot).get_float(m_up_scale);
    for (const auto& [name, slot, list] : {std::tuple{"sides", c_sweep_sides_slot, &sides}, std::tuple{"ups", c_sweep_ups_slot, &ups}}) {
        if (!*list && is_linked(get_input_pins()[slot])) {
            return fmt::format("The {} have no output", name);
        }
        if (*list && ((*list)->positions.size() != 1) && ((*list)->positions.size() != count)) {
            return fmt::format("{} {} for {} centers; it takes one for all or one for each", (*list)->positions.size(), name, count);
        }
    }
    const auto get = [](const std::shared_ptr<const Point_cloud>& list, const std::size_t i, const glm::vec3& constant) {
        return list ? list->positions[(list->positions.size() == 1) ? 0 : i] : constant;
    };
    out_shape.stations.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        out_shape.stations.push_back(Kit_sweep_station{.center = centers->positions[i], .side = side_scale * get(sides, i, m_side), .up = up_scale * get(ups, i, m_up)});
    }
    const std::shared_ptr<const Kit_profile> section = get_input(c_sweep_section_slot).get_profile();
    if (!section && is_linked(get_input_pins()[c_sweep_section_slot])) {
        return "The section has no output";
    }
    out_shape.cell    = m_cell;
    out_shape.shading = m_shading;
    out_shape.along   = m_along;
    if (!has_region) {
        out_shape.section = section ? section->points : get_kit_wire_section();
        return {};
    }
    if (section) {
        return "The sweep has a section and a region; it takes one of them";
    }
    if (std::string refusal = check_region_input(get_input_pins()[c_sweep_region_slot], get_input(c_sweep_region_slot)); !refusal.empty()) {
        return refusal;
    }
    return make_kit_sweep_region(get_input(c_sweep_region_slot).get_region(), out_shape);
}

void Sweep_part_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<const Kit_profile> profile = get_input(c_sweep_profile_slot).get_profile();
    const glm::mat4                          frame   = get_input(c_sweep_frame_slot).get_mat4();
    Kit_sweep_shape                          shape;
    std::string                              refusal = make_shape(shape);
    if (refusal.empty() && !profile && is_linked(get_input_pins()[c_sweep_profile_slot])) {
        refusal = "The profile has no output";
    }
    if (refusal.empty()) {
        refusal = check_kit_sweep(shape, profile.get());
    }
    if (refusal.empty() && !is_kit_part_transform(frame)) {
        refusal = "The frame mirrors or flattens";
    }
    std::shared_ptr<const Kit_part_block> block;
    if (refusal.empty()) {
        block = std::make_shared<const Kit_sweep_part>(profile, std::move(shape));
    }
    set_output(0, make_part_payload(std::move(refusal), std::move(block), frame, m_slot));
}

void Sweep_part_node::make_shown(Shown& out) const
{
    out.inputs.resize(c_sweep_region_slot + 1);
    out.inputs[c_sweep_frame_slot]   = is_linked(get_input_pins()[c_sweep_frame_slot]) ? "linked" : "identity";
    out.inputs[c_sweep_centers_slot] = get_point_text(std::shared_ptr<const Point_cloud>{get_input(c_sweep_centers_slot).get_points()}, "none");
    out.inputs[c_sweep_sides_slot]   = get_point_text(std::shared_ptr<const Point_cloud>{get_input(c_sweep_sides_slot).get_points()}, "by Side");
    out.inputs[c_sweep_ups_slot]     = get_point_text(std::shared_ptr<const Point_cloud>{get_input(c_sweep_ups_slot).get_points()}, "by Up");
    const std::shared_ptr<const erhe::geometry::Region_2d> region = get_input(c_sweep_region_slot).get_region();
    out.inputs[c_sweep_section_slot] = get_point_text(get_input(c_sweep_section_slot).get_profile(), is_linked(get_input_pins()[c_sweep_region_slot]) ? "the region" : "a wire");
    out.inputs[c_sweep_region_slot]  = region ? fmt::format("{} points", region->get_points().size()) : std::string{"none"};
    out.inputs[c_sweep_profile_slot] = get_point_text(get_input(c_sweep_profile_slot).get_profile(), "none");
    add_part_refusal(get_output(0).get_part(), out.warnings);
}

void Sweep_part_node::imgui()
{
    constexpr const char* c_cells   [] = {"Quads", "Triangles A", "Triangles B"};
    constexpr const char* c_shadings[] = {"By angle", "Smooth"};
    for (const std::size_t slot : {c_sweep_frame_slot, c_sweep_centers_slot, c_sweep_sides_slot, c_sweep_ups_slot, c_sweep_section_slot}) {
        show_input_text(slot);
    }
    bool is_changed = false;
    for (const auto& [slot, label, constant] : {std::tuple{c_sweep_side_scale_slot, "side scale", &m_side_scale}, std::tuple{c_sweep_up_scale_slot, "up scale", &m_up_scale}}) {
        if (is_pin_shown(get_input_pins()[slot])) {
            is_changed = graph_input_row(get_input_pins()[slot], label, *constant, get_input(slot).get_float(*constant)) || is_changed;
        }
    }
    show_input_text(c_sweep_region_slot);
    ImGui::SetItemTooltip("%s", "A region in place of the section, with holes: its x along the sides, its y along the ups, both in meters");
    for (const auto& [slot, label, constant] : {std::tuple{c_sweep_sides_slot, "Side", &m_side}, std::tuple{c_sweep_ups_slot, "Up", &m_up}}) {
        if (!is_linked(get_input_pins()[slot])) {
            graph_parameter_row(label);
            ImGui::PushID(label);
            is_changed = ImGui::DragFloat3("##direction", &constant->x, 0.01f) || is_changed;
            ImGui::PopID();
        }
    }
    show_input_text(c_sweep_profile_slot);
    is_changed = graph_enum_row("Along", m_along, c_along_names, content_scale()) || is_changed;
    ImGui::SetItemTooltip("%s", c_along_tooltip);
    is_changed = graph_enum_row("Cells",   m_cell,    c_cells,    content_scale()) || is_changed;
    is_changed = graph_enum_row("Shading", m_shading, c_shadings, content_scale()) || is_changed;
    is_changed = slot_imgui("Slot", m_slot, 0) || is_changed;
    if (is_changed) {
        mark_dirty();
    }
    graph_show_warnings(get_shown().warnings);
}

void Sweep_part_node::write_parameters(nlohmann::json& out) const
{
    out["side"]       = {m_side.x, m_side.y, m_side.z};
    out["up"]         = {m_up.x, m_up.y, m_up.z};
    out["side_scale"] = m_side_scale;
    out["up_scale"]   = m_up_scale;
    out["cell"]       = c_str(m_cell);
    out["shading"]    = c_str(m_shading);
    out["along"]      = c_str(m_along);
    out["slot"]       = m_slot;
}

auto Sweep_part_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Sweep_part_node read;
    return read.read_fields(in);
}

auto Sweep_part_node::read_fields(const nlohmann::json& in) -> std::string
{
    glm::vec3        side       = m_side;
    glm::vec3        up         = m_up;
    float            side_scale = m_side_scale;
    float            up_scale   = m_up_scale;
    Kit_loft_cell    cell       = m_cell;
    Kit_loft_shading shading    = m_shading;
    Kit_along        along      = m_along;
    int              slot       = m_slot;
    Kit_field_reader reader{in};
    reader.read_vec3  ("side",       side);
    reader.read_vec3  ("up",         up);
    reader.read_float ("side_scale", side_scale);
    reader.read_float ("up_scale",   up_scale);
    reader.read_name  ("cell",       Kit_loft_cell::diagonal_b, cell);
    reader.read_name  ("shading",    Kit_loft_shading::smooth, shading);
    reader.read_name  ("along",      Kit_along::profile, along);
    reader.read_int_in("slot",       0, c_last_kit_part_slot, slot);
    if (std::string refusal = reader.finish(); !refusal.empty()) {
        return refusal;
    }
    m_side       = side;
    m_up         = up;
    m_side_scale = side_scale;
    m_up_scale   = up_scale;
    m_cell       = cell;
    m_shading    = shading;
    m_along      = along;
    m_slot       = slot;
    return {};
}

void Sweep_part_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

// Bored_plate_part_node

Bored_plate_part_node::Bored_plate_part_node()
    : Shown_text_node{"Bored Plate"}
{
    make_input_pin(Geometry_pin_key::mat4_value,  "frame");
    make_input_pin(Geometry_pin_key::profile,     "outline");
    make_input_pin(Geometry_pin_key::float_value, "bore");
    make_input_pin(Geometry_pin_key::float_value, "low y");
    make_input_pin(Geometry_pin_key::float_value, "high y");
    make_output_pin(Geometry_pin_key::part, "part");
}

auto Bored_plate_part_node::get_shape() const -> Kit_bored_plate_shape
{
    return Kit_bored_plate_shape{
        .bore   = get_input(c_plate_bore_slot  ).get_float(m_shape.bore),
        .low_y  = get_input(c_plate_low_y_slot ).get_float(m_shape.low_y),
        .high_y = get_input(c_plate_high_y_slot).get_float(m_shape.high_y)
    };
}

void Bored_plate_part_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<const Kit_profile> outline = get_input(c_plate_outline_slot).get_profile();
    const glm::mat4                          frame   = get_input(c_plate_frame_slot).get_mat4();
    const Kit_bored_plate_shape              shape   = get_shape();
    std::string refusal = outline ? check_kit_bored_plate(*outline, shape) : std::string{"The plate has no outline"};
    if (refusal.empty() && !is_kit_part_transform(frame)) {
        refusal = "The frame mirrors or flattens";
    }
    std::shared_ptr<const Kit_part_block> block;
    if (refusal.empty()) {
        block = std::make_shared<const Kit_bored_plate_part>(outline, shape);
    }
    set_output(0, make_part_payload(std::move(refusal), std::move(block), frame, m_slot));
}

void Bored_plate_part_node::make_shown(Shown& out) const
{
    out.inputs.push_back(is_linked(get_input_pins()[c_plate_frame_slot]) ? "linked" : "identity");
    out.inputs.push_back(get_point_text(get_input(c_plate_outline_slot).get_profile(), "none"));
    add_part_refusal(get_output(0).get_part(), out.warnings);
}

void Bored_plate_part_node::imgui()
{
    show_input_text(c_plate_frame_slot);
    show_input_text(c_plate_outline_slot);
    ImGui::SetItemTooltip("%s", "Points (x, z) of the frame around its y, counter-clockwise seen from above");
    const Kit_bored_plate_shape shape = get_shape();
    bool is_changed = graph_input_row(get_input_pins()[c_plate_bore_slot], "bore", m_shape.bore, shape.bore);
    ImGui::SetItemTooltip("%s", "The radius of the bore, which has a point in the direction of each point of the outline");
    is_changed = graph_input_row(get_input_pins()[c_plate_low_y_slot],  "low y",  m_shape.low_y,  shape.low_y)  || is_changed;
    is_changed = graph_input_row(get_input_pins()[c_plate_high_y_slot], "high y", m_shape.high_y, shape.high_y) || is_changed;
    is_changed = slot_imgui("Slot", m_slot, 0) || is_changed;
    if (is_changed) {
        mark_dirty();
    }
    graph_show_warnings(get_shown().warnings);
}

void Bored_plate_part_node::write_parameters(nlohmann::json& out) const
{
    out["bore"]   = m_shape.bore;
    out["low_y"]  = m_shape.low_y;
    out["high_y"] = m_shape.high_y;
    out["slot"]   = m_slot;
}

auto Bored_plate_part_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Bored_plate_part_node read;
    return read.read_fields(in);
}

auto Bored_plate_part_node::read_fields(const nlohmann::json& in) -> std::string
{
    Kit_bored_plate_shape shape = m_shape;
    int                   slot  = m_slot;
    Kit_field_reader      reader{in};
    reader.read_float ("bore",   shape.bore);
    reader.read_float ("low_y",  shape.low_y);
    reader.read_float ("high_y", shape.high_y);
    reader.read_int_in("slot",   0, c_last_kit_part_slot, slot);
    if (std::string refusal = reader.finish(); !refusal.empty()) {
        return refusal;
    }
    m_shape = shape;
    m_slot  = slot;
    return {};
}

void Bored_plate_part_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

// Ring_wall_part_node

Ring_wall_part_node::Ring_wall_part_node()
    : Shown_text_node{"Ring Wall"}
{
    make_input_pin(Geometry_pin_key::mat4_value,  "frame");
    make_input_pin(Geometry_pin_key::profile,     "outer");
    make_input_pin(Geometry_pin_key::profile,     "inner");
    make_input_pin(Geometry_pin_key::float_value, "low y");
    make_input_pin(Geometry_pin_key::float_value, "high y");
    make_input_pin(Geometry_pin_key::points,      "openings");
    make_input_pin(Geometry_pin_key::points,      "splayed openings");
    make_output_pin(Geometry_pin_key::part, "part");
}

auto Ring_wall_part_node::get_wall() const -> Kit_ring_wall
{
    return Kit_ring_wall{
        .low_y     = get_input(c_wall_low_y_slot ).get_float(m_low_y),
        .high_y    = get_input(c_wall_high_y_slot).get_float(m_high_y),
        .clearance = m_clearance
    };
}

auto Ring_wall_part_node::read_openings(const std::size_t slot, std::vector<Kit_wall_opening>& out_openings) const -> std::string
{
    const std::string_view                   name   = get_input_pins()[slot].get_name();
    const std::shared_ptr<const Point_cloud> points = get_input(slot).get_points();
    if (!points) {
        return is_linked(get_input_pins()[slot]) ? fmt::format("The points of the {} have no output", name) : std::string{};
    }
    const std::size_t             side_count = (slot == c_wall_splayed_slot) ? 3 : 2; // points through the wall
    const std::vector<glm::vec3>& positions  = points->positions;
    if ((positions.size() % (2 * side_count)) != 0) {
        return fmt::format("The {} points of the {} are no whole number of {}", positions.size(), name, 2 * side_count);
    }
    for (std::size_t first = 0; first < positions.size(); first += 2 * side_count) {
        Kit_wall_opening opening{.low_y = positions[first].y, .high_y = positions[first + side_count].y};
        for (std::size_t side = 0; side < 2; ++side) {
            const std::span<const glm::vec3> through = std::span<const glm::vec3>{positions}.subspan(first + (side * side_count), side_count);
            if (!std::ranges::all_of(through, [&through](const glm::vec3& point) { return point.y == through.front().y; })) {
                return fmt::format("The points {} to {} of the {}, counted from 0, are not at one height", first + (side * side_count), first + ((side + 1) * side_count) - 1, name);
            }
            const auto get_plan = [](const glm::vec3& point) { return glm::vec2{point.x, point.z}; };
            opening.jambs[side] = Kit_wall_jamb{
                .outer  = get_plan(through.front()),
                .inner  = get_plan(through.back()),
                .throat = (side_count == 3) ? std::optional<glm::vec2>{get_plan(through[1])} : std::nullopt
            };
        }
        out_openings.push_back(opening);
    }
    return {};
}

void Ring_wall_part_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<const Kit_profile> outer = get_input(c_wall_outer_slot).get_profile();
    const std::shared_ptr<const Kit_profile> inner = get_input(c_wall_inner_slot).get_profile();
    const glm::mat4                          frame = get_input(c_wall_frame_slot).get_mat4();
    std::vector<Kit_wall_opening>            openings;
    std::string refusal = !outer ? std::string{"The wall has no outer outline"} : (!inner ? std::string{"The wall has no inner outline"} : std::string{});
    for (const std::size_t slot : {c_wall_openings_slot, c_wall_splayed_slot}) {
        if (refusal.empty()) {
            refusal = read_openings(slot, openings);
        }
    }
    if (refusal.empty() && !is_kit_part_transform(frame)) {
        refusal = "The frame mirrors or flattens";
    }
    std::shared_ptr<const Kit_ring_wall_part> block;
    if (refusal.empty()) {
        block   = std::make_shared<const Kit_ring_wall_part>(outer, inner, std::move(openings), get_wall());
        refusal = check_kit_ring_wall(block->get_wall());
    }
    set_output(0, make_part_payload(std::move(refusal), std::move(block), frame, m_slot));
}

void Ring_wall_part_node::make_shown(Shown& out) const
{
    out.inputs.resize(c_wall_splayed_slot + 1);
    out.inputs[c_wall_frame_slot] = is_linked(get_input_pins()[c_wall_frame_slot]) ? "linked" : "identity";
    for (const std::size_t slot : {c_wall_outer_slot, c_wall_inner_slot}) {
        out.inputs[slot] = get_point_text(get_input(slot).get_profile(), "none");
    }
    for (const std::size_t slot : {c_wall_openings_slot, c_wall_splayed_slot}) {
        out.inputs[slot] = get_point_text(std::shared_ptr<const Point_cloud>{get_input(slot).get_points()}, "none");
    }
    add_part_refusal(get_output(0).get_part(), out.warnings);
}

void Ring_wall_part_node::imgui()
{
    show_input_text(c_wall_frame_slot);
    show_input_text(c_wall_outer_slot);
    ImGui::SetItemTooltip("%s", "Points (x, z) of the frame around its y, counter-clockwise seen from above");
    show_input_text(c_wall_inner_slot);
    ImGui::SetItemTooltip("%s", "A point for each point of the outer outline, in the same order");
    const Kit_ring_wall wall = get_wall();
    bool is_changed = graph_input_row(get_input_pins()[c_wall_low_y_slot], "low y", m_low_y, wall.low_y);
    is_changed = graph_input_row(get_input_pins()[c_wall_high_y_slot], "high y", m_high_y, wall.high_y) || is_changed;
    show_input_text(c_wall_openings_slot);
    ImGui::SetItemTooltip(
        "%s",
        "Four points each: the first side from the outer face to the inner one at the opening's low height, then the second side at its\n"
        "high one. The second side is counter-clockwise from the first, seen from above"
    );
    show_input_text(c_wall_splayed_slot);
    ImGui::SetItemTooltip("%s", "Six points each: a side goes by way of a point inside the wall. No point of the outlines stays in them");
    graph_parameter_row("Clearance");
    is_changed = ImGui::DragFloat("##clearance", &m_clearance, 0.005f, 0.0f, 1.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp) || is_changed;
    ImGui::SetItemTooltip("%s", "Points of the outlines nearer to the side of an opening than this are left out");
    is_changed = slot_imgui("Slot", m_slot, 0) || is_changed;
    if (is_changed) {
        mark_dirty();
    }
    graph_show_warnings(get_shown().warnings);
}

void Ring_wall_part_node::write_parameters(nlohmann::json& out) const
{
    out["low_y"]     = m_low_y;
    out["high_y"]    = m_high_y;
    out["clearance"] = m_clearance;
    out["slot"]      = m_slot;
}

auto Ring_wall_part_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Ring_wall_part_node read;
    return read.read_fields(in);
}

auto Ring_wall_part_node::read_fields(const nlohmann::json& in) -> std::string
{
    float            low_y     = m_low_y;
    float            high_y    = m_high_y;
    float            clearance = m_clearance;
    int              slot      = m_slot;
    Kit_field_reader reader{in};
    reader.read_float ("low_y",     low_y);
    reader.read_float ("high_y",    high_y);
    reader.read_float ("clearance", clearance);
    reader.read_int_in("slot",      0, c_last_kit_part_slot, slot);
    if (std::string refusal = reader.finish(); !refusal.empty()) {
        return refusal;
    }
    m_low_y     = low_y;
    m_high_y    = high_y;
    m_clearance = clearance;
    m_slot      = slot;
    return {};
}

void Ring_wall_part_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

}
