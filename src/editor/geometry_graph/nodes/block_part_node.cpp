#include "geometry_graph/nodes/block_part_node.hpp"

#include "geometry_graph/selection_input.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_field_reader.hpp"
#include "level/kit_leaf_arc.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_part_list.hpp"

#include "erhe_geometry/region_2d.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

namespace editor {

namespace {

constexpr std::size_t c_part_output = 0;

[[nodiscard]] auto get_pin_key(const Block_input_type type) -> std::size_t
{
    switch (type) {
        case Block_input_type::frame:   return Geometry_pin_key::mat4_value;
        case Block_input_type::part:    return Geometry_pin_key::part;
        case Block_input_type::profile: return Geometry_pin_key::profile;
        case Block_input_type::points:  return Geometry_pin_key::points;
        case Block_input_type::arc:     return Geometry_pin_key::leaf_arc;
        case Block_input_type::region:
        case Block_input_type::regions: return Geometry_pin_key::region;
        case Block_input_type::selections: return Geometry_pin_key::selection;
        case Block_input_type::number:  return Geometry_pin_key::float_value;
        case Block_input_type::count:   return Geometry_pin_key::int_value;
        default:                        return Geometry_pin_key::vec3_value;
    }
}

} // anonymous namespace

// The rows of the draws are the last two of the inputs.
Block_part_node::Block_part_node(const char* const label, const Block_table& table)
    : Shown_text_node{label}
    , m_table        {table}
{
    for (const Block_input& input : m_table.inputs) {
        make_input_pin(get_pin_key(input.type), input.name, (input.type == Block_input_type::part) || (input.type == Block_input_type::regions) || (input.type == Block_input_type::selections));
        m_fields.values.push_back(input.value);
        m_fields.counts.push_back(static_cast<int>(input.value.x));
    }
    for (const Block_choice& choice : m_table.choices) {
        m_fields.choices.push_back(choice.value);
    }
    for (const Block_output& output : m_table.outputs) {
        make_output_pin(output.key, output.name);
    }
    m_fields.streams.resize(m_table.streams.size());
    for (const Block_text& text : m_table.texts) {
        m_fields.texts.emplace_back(text.value);
    }
    m_fields.part_slots.assign(m_table.part_slots.size(), c_kit_part_own_slot);
    if (makes_draws()) {
        make_input_pin (Geometry_pin_key::int_value, "seed");
        make_input_pin (Geometry_pin_key::int_value, "first draw");
        make_output_pin(Geometry_pin_key::int_value, "next draw");
        m_fields.counts.insert(m_fields.counts.end(), {1, 0});
    }
}

auto describe_region(const erhe::geometry::Region_2d& region) -> std::string
{
    if (region.is_empty()) {
        return "= empty: no area is left";
    }
    const std::span<const erhe::geometry::Region_loop> loops      = region.get_loops();
    const std::ptrdiff_t                               hole_count = std::ranges::count(loops, erhe::geometry::Region_loop_kind::hole, &erhe::geometry::Region_loop::kind);
    return fmt::format("= outlines {}, holes {}, points {}", static_cast<std::ptrdiff_t>(loops.size()) - hole_count, hole_count, region.get_points().size());
}

auto check_region_input(const erhe::graph::Pin& pin, const Geometry_payload& payload) -> std::string
{
    if (payload.region_status != erhe::geometry::Region_status::ok) {
        return fmt::format("The regions of the input {} cannot be united: {}", pin.get_name(), erhe::geometry::c_str(payload.region_status));
    }
    for (const erhe::graph::Link* const link : pin.get_links()) {
        const erhe::graph::Pin&    source_pin = *link->get_source();
        const Geometry_graph_node& source     = static_cast<const Geometry_graph_node&>(*source_pin.get_owner_node());
        if (!source.get_output(source_pin.get_slot()).get_region()) {
            return fmt::format("The input {} is linked to {}, which gives no region", pin.get_name(), source.get_name());
        }
    }
    return {};
}

auto Block_part_node::makes_draws() const -> bool
{
    return m_table.draws == Block_draws::of_a_seed;
}

auto Block_part_node::has_part_output() const -> bool
{
    return m_table.outputs.front().key == Geometry_pin_key::part;
}

auto Block_part_node::get_evaluation_problem() const -> std::string
{
    return m_problem;
}

void Block_part_node::take_evaluation_state(const Geometry_graph_node& from)
{
    const Block_part_node& node = static_cast<const Block_part_node&>(from);
    m_problem  = node.m_problem;
    m_warnings = node.m_warnings;
}

auto Block_part_node::get_number(const std::size_t row) const -> float
{
    return get_input(row).get_float(m_fields.values[row].x);
}

auto Block_part_node::get_count(const std::size_t row) const -> int
{
    return get_input(row).get_int(m_fields.counts[row]);
}

auto Block_part_node::get_vector(const std::size_t row) const -> glm::vec3
{
    return get_input(row).get_vec3(m_fields.values[row]);
}

auto Block_part_node::get_text(const std::size_t row) const -> const std::string&
{
    return m_fields.texts[row];
}

auto Block_part_node::get_part_slot(const std::size_t row) const -> int
{
    return m_fields.part_slots[row];
}

auto Block_part_node::get_random() const -> Kit_random
{
    Kit_random random = make_random(m_fields.stream);
    random.skip(static_cast<uint64_t>(get_count(m_table.inputs.size() + 1)));
    return random;
}

auto Block_part_node::get_random(const std::size_t stream) const -> Kit_random
{
    return make_random(m_fields.streams[stream]);
}

auto Block_part_node::make_random(const std::string& stream) const -> Kit_random
{
    const int seed = get_count(m_table.inputs.size());
    return stream.empty() ? Kit_random{seed} : Kit_random{seed, stream};
}

auto Block_part_node::check_inputs() const -> std::string
{
    for (std::size_t row = 0, end = m_table.inputs.size(); row < end; ++row) {
        const Block_input& input     = m_table.inputs[row];
        const bool         is_vector = input.type == Block_input_type::vector;
        const glm::vec3    value     = is_vector ? get_vector(row) : glm::vec3{(input.type == Block_input_type::number) ? get_number(row) : 0.0f};
        if (!std::isfinite(value.x) || !std::isfinite(value.y) || !std::isfinite(value.z)) {
            return fmt::format("The {} is not finite", input.name);
        }
        if ((input.type == Block_input_type::frame) && !is_kit_part_transform(get_input(row).get_mat4())) {
            return "The frame mirrors or flattens";
        }
        if ((input.type == Block_input_type::region) || (input.type == Block_input_type::regions)) {
            if (std::string refusal = check_region_input(get_input_pins()[row], get_input(row)); !refusal.empty()) {
                return refusal;
            }
        }
        if (input.type == Block_input_type::selections) {
            if (std::string refusal = check_selection_input(get_input_pins()[row]); !refusal.empty()) {
                return refusal;
            }
        }
    }
    if (makes_draws() && (get_count(m_table.inputs.size() + 1) < 0)) {
        return fmt::format("The first draw is {}, and draws count from 0", get_count(m_table.inputs.size() + 1));
    }
    return {};
}

void Block_part_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const bool takes_parts = !m_table.inputs.empty() && (m_table.inputs.front().type == Block_input_type::part);
    m_warnings.clear();
    if (takes_parts && !get_input(0).get_part()) {
        set_output(c_part_output, Geometry_payload{});
        return;
    }
    Made made;
    made.refusal = check_inputs();
    if (made.refusal.empty()) {
        made = make();
    }
    if (made.refusal.empty() && made.block) {
        made.parts = make_kit_part(made.block, make_kit_frame(get_input(0).get_mat4()), static_cast<uint32_t>(m_fields.slot));
    }
    m_warnings = std::move(made.warnings);
    std::size_t output = 0;
    m_problem.clear();
    if (has_part_output()) {
        set_output(output++, Geometry_payload{.value = made.refusal.empty() ? made.parts : make_refused_kit_part(std::move(made.refusal))});
    } else {
        m_problem = std::move(made.refusal);
    }
    made.values.resize(m_table.outputs.size() - output); // none of a refusal
    for (Geometry_payload& value : made.values) {
        set_output(output++, std::move(value));
    }
    if (makes_draws()) {
        const int first = get_count(m_table.inputs.size() + 1);
        const bool has_next = (made.draw_count > 0) && (first <= (std::numeric_limits<int>::max() - made.draw_count));
        set_output(output, has_next ? Geometry_payload{.value = first + made.draw_count} : Geometry_payload{});
    }
}

void Block_part_node::make_shown(Shown& out) const
{
    for (std::size_t row = 0, end = m_table.inputs.size(); row < end; ++row) {
        std::string& text = out.inputs.emplace_back();
        switch (m_table.inputs[row].type) {
            case Block_input_type::frame: {
                text = is_linked(get_input_pins()[row]) ? "linked" : "identity";
                break;
            }
            case Block_input_type::part: {
                const std::shared_ptr<const Kit_part_list> part = get_input(row).get_part();
                text = part ? fmt::format("{} parts", part->get_part_count()) : std::string{"none"};
                break;
            }
            case Block_input_type::profile: {
                const std::shared_ptr<const Kit_profile> profile = get_input(row).get_profile();
                text = profile ? fmt::format("{} points", profile->points.size()) : std::string{"none"};
                break;
            }
            case Block_input_type::points: {
                const std::shared_ptr<Point_cloud> points = get_input(row).get_points();
                text = points ? fmt::format("{} points", points->positions.size()) : std::string{"none"};
                break;
            }
            case Block_input_type::arc: {
                const std::shared_ptr<const Kit_leaf_arc> arc = get_input(row).get_leaf_arc();
                text = arc ? fmt::format("{:.3g} m", arc->length) : std::string{"none"};
                break;
            }
            case Block_input_type::region:
            case Block_input_type::regions: {
                const std::shared_ptr<const erhe::geometry::Region_2d> region = get_input(row).get_region();
                text = region ? fmt::format("{} points", region->get_points().size()) : std::string{"none"};
                break;
            }
            case Block_input_type::selections: {
                text = describe_selection_input(get_input(row));
                break;
            }
            default: {
                break; // the row shows the value
            }
        }
    }
    if (!m_problem.empty()) {
        out.warnings.push_back(fmt::format("No output: {}", m_problem));
    }
    out.warnings.insert(out.warnings.end(), m_warnings.begin(), m_warnings.end());
    if (const std::shared_ptr<const erhe::geometry::Region_2d> region = get_output(c_part_output).get_region(); region) {
        out.title = describe_region(*region);
    }
    if (get_output(c_part_output).get_selection()) {
        out.title = fmt::format("= {}", describe_selection_input(get_output(c_part_output)));
    }
    add_part_refusal(get_output(c_part_output).get_part(), out.warnings);
}

void Block_part_node::imgui()
{
    bool is_changed = false;
    for (std::size_t row = 0, end = m_table.inputs.size(); row < end; ++row) {
        const Block_input&      input = m_table.inputs[row];
        const erhe::graph::Pin& pin   = get_input_pins()[row];
        if (!is_pin_shown(pin)) {
            continue;
        }
        switch (input.type) {
            case Block_input_type::number: is_changed = graph_input_row(pin, input.name, m_fields.values[row].x, get_number(row), Graph_drag{.speed = input.drag_speed, .format = input.format}) || is_changed; break;
            case Block_input_type::count:  is_changed = graph_input_row(pin, input.name, m_fields.counts[row],   get_count (row)) || is_changed; break;
            case Block_input_type::vector: is_changed = graph_input_row(pin, input.name, m_fields.values[row],   get_vector(row)) || is_changed; break;
            default:                       show_input_text(row); break;
        }
        ImGui::SetItemTooltip("%s", input.tooltip);
    }
    if (makes_draws()) {
        const std::size_t row = m_table.inputs.size();
        is_changed = graph_input_row(get_input_pins()[row], "seed", m_fields.counts[row], get_count(row)) || is_changed;
        is_changed = graph_input_row(get_input_pins()[row + 1], "first draw", m_fields.counts[row + 1], get_count(row + 1), Graph_drag{.speed = 0.1f, .max_value = 1000000.0f}) || is_changed;
        ImGui::SetItemTooltip("%s", "The number of the first draw of the seed that the node takes; next draw is the one after its last");
        graph_parameter_row("Stream");
        is_changed = ImGui::InputText("##stream", &m_fields.stream) || is_changed;
        ImGui::SetItemTooltip("%s", "Names another row of draws of the seed; empty: the one draw() has in a formula");
        for (std::size_t i = 0; i < m_table.streams.size(); ++i) {
            const Block_stream& stream = m_table.streams[i];
            graph_parameter_row(stream.label);
            ImGui::PushID(stream.key);
            is_changed = ImGui::InputText("##stream", &m_fields.streams[i]) || is_changed;
            ImGui::PopID();
            ImGui::SetItemTooltip("%s", stream.tooltip);
        }
    }
    for (std::size_t i = 0; i < m_table.choices.size(); ++i) {
        const Block_choice& choice = m_table.choices[i];
        graph_parameter_row(choice.label);
        is_changed = imgui_enum_combo(choice.key, m_fields.choices[i], choice.names.data(), static_cast<int>(choice.names.size()), content_scale()) || is_changed;
        ImGui::SetItemTooltip("%s", choice.tooltip);
    }
    for (std::size_t i = 0; i < m_table.texts.size(); ++i) {
        const Block_text& text = m_table.texts[i];
        graph_parameter_row(text.label);
        ImGui::PushID(text.key);
        is_changed = ImGui::InputText("##text", &m_fields.texts[i]) || is_changed;
        ImGui::PopID();
        ImGui::SetItemTooltip("%s", text.tooltip);
    }
    if (m_table.slot == Block_slot::own) {
        graph_parameter_row("Slot");
        is_changed = ImGui::DragInt("##slot", &m_fields.slot, 0.05f, 0, c_last_kit_part_slot, "%d", ImGuiSliderFlags_AlwaysClamp) || is_changed;
        ImGui::SetItemTooltip("%s", "The index of the material slot");
    }
    for (std::size_t i = 0; i < m_table.part_slots.size(); ++i) {
        const Block_part_slot& part_slot = m_table.part_slots[i];
        int&                   value     = m_fields.part_slots[i];
        graph_parameter_row(part_slot.label);
        ImGui::PushID(part_slot.key);
        is_changed = ImGui::DragInt("##part_slot", &value, 0.05f, c_kit_part_own_slot, c_last_kit_part_slot, (value == c_kit_part_own_slot) ? "as Slot" : "%d", ImGuiSliderFlags_AlwaysClamp) || is_changed;
        ImGui::PopID();
        ImGui::SetItemTooltip("%s", part_slot.tooltip);
    }
    if (is_changed) {
        mark_dirty();
    }
    const Shown& shown = get_shown();
    if (!shown.title.empty()) {
        graph_text_line();
        ImGui::TextUnformatted(shown.title.c_str());
        ImGui::SetItemTooltip("%s", shown.title.c_str()); // the node may cut it off
    }
    graph_show_warnings(shown.warnings);
}

void Block_part_node::write_parameters(nlohmann::json& out) const
{
    for (std::size_t row = 0, end = m_table.inputs.size(); row < end; ++row) {
        const Block_input& input = m_table.inputs[row];
        switch (input.type) {
            case Block_input_type::number: out[input.key] = m_fields.values[row].x;          break;
            case Block_input_type::count:  out[input.key] = m_fields.counts[row];            break;
            case Block_input_type::vector: write_vec3(out, input.key, m_fields.values[row]); break;
            default:                       break;
        }
    }
    for (std::size_t i = 0; i < m_table.choices.size(); ++i) {
        out[m_table.choices[i].key] = m_table.choices[i].names[static_cast<std::size_t>(m_fields.choices[i])];
    }
    if (makes_draws()) {
        out["seed"]       = m_fields.counts[m_table.inputs.size()];
        out["first_draw"] = m_fields.counts[m_table.inputs.size() + 1];
        out["stream"]     = m_fields.stream;
        for (std::size_t i = 0; i < m_table.streams.size(); ++i) {
            out[m_table.streams[i].key] = m_fields.streams[i];
        }
    }
    for (std::size_t i = 0; i < m_table.texts.size(); ++i) {
        out[m_table.texts[i].key] = m_fields.texts[i];
    }
    if (m_table.slot == Block_slot::own) {
        out["slot"] = m_fields.slot;
    }
    for (std::size_t i = 0; i < m_table.part_slots.size(); ++i) {
        out[m_table.part_slots[i].key] = m_fields.part_slots[i];
    }
}

auto Block_part_node::read_fields(const nlohmann::json& in, Fields& out_fields) const -> std::string
{
    Fields           fields = m_fields;
    Kit_field_reader reader{in};
    for (std::size_t row = 0, end = m_table.inputs.size(); row < end; ++row) {
        const Block_input& input = m_table.inputs[row];
        switch (input.type) {
            case Block_input_type::number: reader.read_float(input.key, fields.values[row].x); break;
            case Block_input_type::count:  reader.read_int  (input.key, fields.counts[row]);   break;
            case Block_input_type::vector: reader.read_vec3 (input.key, fields.values[row]);   break;
            default:                       break;
        }
    }
    for (std::size_t i = 0; i < m_table.choices.size(); ++i) {
        const Block_choice& choice = m_table.choices[i];
        std::string         name{choice.names[static_cast<std::size_t>(fields.choices[i])]};
        reader.read_text(choice.key, name);
        std::size_t value = 0;
        while ((value < choice.names.size()) && (name != choice.names[value])) {
            ++value;
        }
        if (value < choice.names.size()) {
            fields.choices[i] = static_cast<int>(value);
        } else {
            reader.refuse(choice.key, fmt::format("one of {}", fmt::join(choice.names, ", ")));
        }
    }
    if (makes_draws()) {
        reader.read_int   ("seed", fields.counts[m_table.inputs.size()]);
        reader.read_int_in("first_draw", 0, std::numeric_limits<int>::max(), fields.counts[m_table.inputs.size() + 1]);
        reader.read_text  ("stream", fields.stream);
        for (std::size_t i = 0; i < m_table.streams.size(); ++i) {
            reader.read_text(m_table.streams[i].key, fields.streams[i]);
        }
    }
    for (std::size_t i = 0; i < m_table.texts.size(); ++i) {
        reader.read_text(m_table.texts[i].key, fields.texts[i]);
    }
    if (m_table.slot == Block_slot::own) {
        reader.read_int_in("slot", 0, c_last_kit_part_slot, fields.slot);
    }
    for (std::size_t i = 0; i < m_table.part_slots.size(); ++i) {
        reader.read_int_in(m_table.part_slots[i].key, c_kit_part_own_slot, c_last_kit_part_slot, fields.part_slots[i]);
    }
    const std::string refusal = reader.finish();
    if (refusal.empty()) {
        out_fields = std::move(fields);
    }
    return refusal;
}

auto Block_part_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Fields fields;
    return read_fields(in, fields);
}

void Block_part_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in, m_fields); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

} // namespace editor
