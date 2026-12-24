#include "geometry_graph/nodes/faces_nodes.hpp"

#include "geometry_graph/nodes/shape_rows.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_field_reader.hpp"
#include "level/kit_profile.hpp"

#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace editor {

namespace {

constexpr std::size_t c_frame_slot          = 0;
constexpr std::size_t c_points_slot         = 1;
constexpr std::size_t c_texture_points_slot = 2;
constexpr std::size_t c_texture_frame_slot  = 3;
constexpr std::size_t c_s_period_slot       = 4;
constexpr std::size_t c_t_period_slot       = 5;
constexpr std::size_t c_count_slot          = 6;
constexpr std::size_t c_around_slot         = 7;
constexpr std::size_t c_over_slot           = 8;

constexpr Named_pin c_own_inputs[] = {
    {.name = "frame",          .key = Geometry_pin_key::mat4_value},
    {.name = "points",         .key = Geometry_pin_key::points},
    {.name = "texture points", .key = Geometry_pin_key::points},
    {.name = "texture frame",  .key = Geometry_pin_key::mat4_value},
    {.name = "s period",       .key = Geometry_pin_key::float_value},
    {.name = "t period",       .key = Geometry_pin_key::float_value},
    {.name = "count",          .key = Geometry_pin_key::int_value},
    {.name = "around",         .key = Geometry_pin_key::int_value},
    {.name = "over",           .key = Geometry_pin_key::profile}
};
constexpr Named_pin c_indices[] = {
    {.name = "i", .key = Geometry_pin_key::int_value},
    {.name = "n", .key = Geometry_pin_key::int_value},
    {.name = "j", .key = Geometry_pin_key::int_value},
    {.name = "m", .key = Geometry_pin_key::int_value},
    {.name = "p", .key = Geometry_pin_key::vec3_value}
};
// "hard", then the maps in the order of Kit_faces_map.
constexpr Formula_row_word c_words[] = {
    {.name = "hard",       .least_count = 2},
    {.name = "planar",     .least_count = 3},
    {.name = "projected",  .least_count = 3},
    {.name = "unrolled",   .least_count = 3},
    {.name = "first_edge", .least_count = 3},
    {.name = "given",      .least_count = 3}
};
constexpr std::size_t c_hard_word      = 1;
constexpr std::size_t c_first_map_word = 2;

constexpr Formula_rows_form c_form{
    .title            = "Faces",
    .list             = "a part",
    .item             = "facets",
    .row_form         = "'a; b; c', the points of a facet, 'slot 1: a; b; c', 'planar a; b; c' or 'hard a; b', a hard edge",
    .new_rows         = {"0; 1; 2", "0; 2; 3"},
    .coordinate_count = 3,
    .most_formulas    = 64,
    .slot             = Formula_rows_slot::before,
    .max_points       = c_max_kit_points,
    .words            = c_words,
    .own_inputs       = c_own_inputs,
    .indices          = c_indices,
    .output           = {.name = "part", .key = Geometry_pin_key::part}
};

} // anonymous namespace

Faces_part_node::Faces_part_node()
    : Formula_rows_node{c_form}
{
}

auto Faces_part_node::get_count() const -> int
{
    const std::shared_ptr<const Kit_profile> over = get_input(c_over_slot).get_profile();
    return over ? static_cast<int>(over->points.size()) : get_input(c_count_slot).get_int(m_count);
}

auto Faces_part_node::get_shape() const -> Kit_faces_shape
{
    Kit_faces_shape shape{
        .map       = m_fields.map,
        .edges     = m_fields.edges,
        .map_space = m_fields.map_space,
        .s_period  = get_input(c_s_period_slot).get_float(m_fields.s_period),
        .t_period  = get_input(c_t_period_slot).get_float(m_fields.t_period)
    };
    if (get_input(c_texture_frame_slot).has_value()) {
        const Kit_frame frame = make_kit_frame(get_input(c_texture_frame_slot).get_mat4());
        shape.texture_frame = Kit_texture_frame{.origin = frame.origin, .x_axis = frame.x, .up_axis = frame.y};
    }
    return shape;
}

void Faces_part_node::begin_rows(std::size_t)
{
    m_facets = std::make_shared<Kit_facet_list>();
}

auto Faces_part_node::take_row(const Row_result& result) -> std::string
{
    const Kit_facet_source source{.row = static_cast<uint32_t>(result.row), .i = static_cast<uint32_t>(result.i), .j = static_cast<uint32_t>(result.j)};
    const uint32_t         first_corner = static_cast<uint32_t>(m_facets->corners.size());
    const auto             take_point   = [](const double value) -> std::optional<uint32_t> {
        const double point = std::round(value);
        const bool   fits  = (point >= 0.0) && (point < static_cast<double>(c_max_kit_points));
        return fits ? std::optional<uint32_t>{static_cast<uint32_t>(point)} : std::nullopt;
    };
    for (const double value : result.values) {
        const std::optional<uint32_t> point = take_point(value);
        if (!point.has_value()) {
            return fmt::format("the row {} gives the point {}", result.row + 1, value);
        }
        if (result.word != c_hard_word) {
            m_facets->corners.push_back(point.value());
        }
    }
    if (result.word == c_hard_word) {
        for (std::size_t k = 0; (k + 1) < result.values.size(); ++k) {
            m_facets->hard_edges.push_back(Kit_hard_edge{.a = take_point(result.values[k]).value(), .b = take_point(result.values[k + 1]).value(), .source = source});
        }
        return {};
    }
    Kit_facet facet{.first_corner = first_corner, .corner_count = static_cast<uint32_t>(result.values.size()), .source = source};
    if (result.slot.has_value()) {
        if (std::string problem = read_slot(result.row, result.slot.value(), facet.slot); !problem.empty()) {
            return problem;
        }
    }
    if (result.word >= c_first_map_word) {
        facet.map = static_cast<Kit_faces_map>(result.word - c_first_map_word);
    }
    m_facets->facets.push_back(facet);
    return {};
}

auto Faces_part_node::make_facets(const Kit_faces_shape& shape) -> std::string
{
    const std::shared_ptr<const Point_cloud> points         = get_input(c_points_slot).get_points();
    const std::shared_ptr<const Point_cloud> texture_points = get_input(c_texture_points_slot).get_points();
    const std::shared_ptr<const Kit_profile> over           = get_input(c_over_slot).get_profile();
    if (!points) {
        return "The faces have no points";
    }
    if (!over && is_linked(get_input_pins()[c_over_slot])) {
        return "The profile of 'over' has no output";
    }
    if (std::string problem = run_rows(get_count(), get_input(c_around_slot).get_int(m_around), over); !problem.empty()) {
        return problem;
    }
    if (std::string problem = check_kit_faces(points->positions, texture_points ? &texture_points->positions : nullptr, *m_facets, shape); !problem.empty()) {
        return problem;
    }
    for (const std::size_t slot : {c_frame_slot, c_texture_frame_slot}) {
        if (!is_kit_part_transform(get_input(slot).get_mat4())) {
            return fmt::format("The {} mirrors or flattens", c_own_inputs[slot].name);
        }
    }
    return check_kit_texture_frame(get_input(c_texture_frame_slot).get_mat4());
}

void Faces_part_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const Kit_faces_shape shape = get_shape();
    if (std::string refusal = make_facets(shape); !refusal.empty()) {
        set_output(0, Geometry_payload{.value = make_refused_kit_part(std::move(refusal))});
        return;
    }
    const auto get_positions = [this](const std::size_t slot) {
        const std::shared_ptr<const Point_cloud> points = get_input(slot).get_points();
        return points ? std::shared_ptr<const std::vector<glm::vec3>>{points, &points->positions} : std::shared_ptr<const std::vector<glm::vec3>>{};
    };
    const bool is_given = (shape.map == Kit_faces_map::given) || std::ranges::any_of(m_facets->facets, [](const Kit_facet& facet) { return facet.map == Kit_faces_map::given; });
    const std::shared_ptr<const Kit_part_block> block = std::make_shared<const Kit_faces_part>(
        get_positions(c_points_slot), is_given ? get_positions(c_texture_points_slot) : nullptr, m_facets, shape
    );
    set_output(0, Geometry_payload{.value = make_kit_part(block, make_kit_frame(get_input(c_frame_slot).get_mat4()), static_cast<uint32_t>(m_fields.slot))});
}

void Faces_part_node::make_shown(Shown& out) const
{
    const auto get_point_text = [this](const std::size_t slot) {
        const std::shared_ptr<const Point_cloud> points = get_input(slot).get_points();
        return points ? fmt::format("{} points", points->positions.size()) : std::string{"none"};
    };
    const std::shared_ptr<const Kit_profile>   over = get_input (c_over_slot).get_profile();
    const std::shared_ptr<const Kit_part_list> part = get_output(0).get_part();
    out.inputs.resize(c_over_slot + 1);
    out.inputs[c_frame_slot]          = is_linked(get_input_pins()[c_frame_slot])         ? "linked" : "identity";
    out.inputs[c_texture_frame_slot]  = is_linked(get_input_pins()[c_texture_frame_slot]) ? "linked" : "not set";
    out.inputs[c_points_slot]         = get_point_text(c_points_slot);
    out.inputs[c_texture_points_slot] = get_point_text(c_texture_points_slot);
    out.inputs[c_over_slot]           = over ? fmt::format("{} points", over->points.size()) : std::string{"none"};
    out.title = "no part";
    if (!part) {
        return;
    }
    if (part->get_refusal() != nullptr) {
        out.warnings.push_back(*part->get_refusal());
    } else if (const Kit_part_list::Part* const content = std::get_if<Kit_part_list::Part>(&part->get_content()); content != nullptr) {
        // From the output, as evaluate() ran on a copy of this node.
        const Kit_facet_list& facets = static_cast<const Kit_faces_part&>(*content->block).get_facets();
        out.title = fmt::format("= {} facets, {} hard edges", facets.facets.size(), facets.hard_edges.size());
    }
}

void Faces_part_node::imgui()
{
    constexpr const char* c_maps  [] = {"Planar", "Projected", "Unrolled", "First edge", "Given"};
    constexpr const char* c_edges [] = {"By angle", "Around faces", "Named"};
    constexpr const char* c_spaces[] = {"Part", "Piece"};
    show_input_text(c_frame_slot);
    show_input_text(c_points_slot);
    ImGui::SetItemTooltip("%s", "The points the rows number, from 0; those of a facet run counter-clockwise seen from outside");
    bool is_changed = graph_enum_row("Texture map", m_fields.map, c_maps, content_scale());
    ImGui::SetItemTooltip(
        "%s",
        "Of the rows that name no other:\n"
        "planar - each facet in its own plane from the texture frame\n"
        "projected - along the axis of the texture frame it faces most, x first where two are equal\n"
        "unrolled - as planar, each facet going on from the one before it\n"
        "first_edge - u along the first edge of each facet\n"
        "given - the texture points"
    );
    show_input_text(c_texture_points_slot);
    ImGui::SetItemTooltip("%s", "A point for each point: x is u and y is v, in metres; for the map 'given'");
    show_input_text(c_texture_frame_slot);
    is_changed = graph_enum_row("Map space", m_fields.map_space, c_spaces, content_scale()) || is_changed;
    for (const auto& [slot, value, tooltip] : {
        std::tuple{c_s_period_slot, &m_fields.s_period, "The length after which u repeats, where the facets go around; 0: none. For the map 'given'"},
        std::tuple{c_t_period_slot, &m_fields.t_period, "The length after which v repeats; 0: none. For the map 'given'"}
    }) {
        const erhe::graph::Pin& pin = get_input_pins()[slot];
        is_changed = graph_input_row(pin, pin.get_name().data(), *value, get_input(slot).get_float(*value), Graph_drag{.speed = 0.01f, .min_value = 0.0f, .max_value = 1.0e6f}) || is_changed;
        ImGui::SetItemTooltip("%s", tooltip);
    }
    is_changed = graph_enum_row("Hard edges", m_fields.edges, c_edges, content_scale()) || is_changed;
    ImGui::SetItemTooltip(
        "%s",
        "Besides the rows 'hard a; b':\n"
        "by_angle - the edges sharper than the shape's hard edge angle that reach a hard one\n"
        "around_faces - also all around each flat face, where another part goes on too\n"
        "named - none: an edge that is not named shades smooth where it reaches a hard one"
    );
    graph_parameter_row("Slot");
    is_changed = ImGui::DragInt("##slot", &m_fields.slot, 0.05f, 0, c_last_kit_part_slot, "%d", ImGuiSliderFlags_AlwaysClamp) || is_changed;
    ImGui::SetItemTooltip("%s", "The index of the material slot; a row 'slot 1: a; b; c' has one of its own");
    if (is_changed) {
        mark_dirty();
    }
    show_input_text(c_over_slot);
    const bool is_over = is_linked(get_input_pins()[c_over_slot]);
    ImGui::BeginDisabled(is_over); // the profile has the count
    count_imgui(c_count_slot,  "count",  m_count,  get_count(), "How often the rows run; i counts from 0 and n is the count, that of the points of 'over' where one is linked");
    ImGui::EndDisabled();
    count_imgui(c_around_slot, "around", m_around, get_input(c_around_slot).get_int(m_around), "How often each row of a facet runs at an index; j counts from 0 and m is this number");
    lists_imgui();
    result_imgui();
}

void Faces_part_node::Fields::read(Kit_field_reader& reader)
{
    reader.read_name  ("map",       Kit_faces_map::given, map);
    reader.read_name  ("edges",     Kit_faces_edges::named, edges);
    reader.read_name  ("map_space", Kit_map_space::piece, map_space);
    reader.read_float ("s_period",  s_period);
    reader.read_float ("t_period",  t_period);
    reader.read_int_in("slot",      0, c_last_kit_part_slot, slot);
}

void Faces_part_node::check_own_fields(Kit_field_reader& reader) const
{
    Fields fields = m_fields;
    fields.read(reader);
}

void Faces_part_node::take_own_fields(Kit_field_reader& reader)
{
    m_fields.read(reader);
}

auto Faces_part_node::get_own_field(const std::size_t slot) const -> nlohmann::json
{
    return (slot == c_s_period_slot) ? nlohmann::json(m_fields.s_period) : ((slot == c_t_period_slot) ? nlohmann::json(m_fields.t_period) : nlohmann::json(nullptr));
}

void Faces_part_node::write_parameters(nlohmann::json& out) const
{
    Formula_rows_node::write_parameters(out);
    out["map"]       = c_str(m_fields.map);
    out["edges"]     = c_str(m_fields.edges);
    out["map_space"] = c_str(m_fields.map_space);
    out["s_period"]  = m_fields.s_period;
    out["t_period"]  = m_fields.t_period;
    out["slot"]      = m_fields.slot;
}

// Weld_part_node

Weld_part_node::Weld_part_node()
    : Shown_text_node{"Weld"}
{
    make_input_pin(Geometry_pin_key::part, "part", true);
    make_output_pin(Geometry_pin_key::part, "part");
}

void Weld_part_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<const Kit_part_list> part = get_input(0).get_part();
    set_output(0, part ? Geometry_payload{.value = weld_kit_parts(part, m_edges)} : Geometry_payload{});
}

void Weld_part_node::make_shown(Shown& out) const
{
    const std::shared_ptr<const Kit_part_list> part = get_input(0).get_part();
    out.inputs.push_back(part ? fmt::format("{} parts", part->get_part_count()) : std::string{"none"});
}

void Weld_part_node::imgui()
{
    show_input_text(0);
    ImGui::SetItemTooltip("%s", "The points of these parts that lie at one place become one, so that parts which meet are one skin");
    constexpr const char* c_edges[] = {"By angle", "Named"};
    if (graph_enum_row("Hard edges", m_edges, c_edges, content_scale())) {
        mark_dirty();
    }
    ImGui::SetItemTooltip(
        "%s",
        "Besides the hard edges of the parts:\n"
        "by_angle - the edges sharper than the shape's hard edge angle that reach one\n"
        "named - none: the others shade smooth where they reach a hard one"
    );
    graph_show_warnings(get_shown().warnings);
}

void Weld_part_node::write_parameters(nlohmann::json& out) const
{
    out["edges"] = c_str(m_edges);
}

auto Weld_part_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Kit_field_reader reader{in};
    Kit_weld_edges   edges = m_edges;
    reader.read_name("edges", Kit_weld_edges::named, edges);
    return reader.finish();
}

void Weld_part_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = refuse_parameters(in); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    Kit_field_reader reader{in};
    reader.read_name("edges", Kit_weld_edges::named, m_edges);
    mark_dirty();
}

} // namespace editor
