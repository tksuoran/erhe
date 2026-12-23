#include "schematic/schematic_piece_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_shape.hpp"
#include "schematic/schematic_properties.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_verify/verify.hpp"

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

namespace editor {

auto get_schematic_pin_key(const Kit_parameter& parameter) -> std::size_t
{
    return (parameter.type == Kit_parameter_type::float_value) ? Geometry_pin_key::float_value : Geometry_pin_key::int_value;
}

auto is_schematic_source_active(const erhe::graph::Pin& source_pin) -> bool
{
    const Geometry_graph_node&        node  = static_cast<const Geometry_graph_node&>(*source_pin.get_owner_node());
    const Schematic_piece_node* const piece = dynamic_cast<const Schematic_piece_node*>(&node);
    if ((piece != nullptr) && piece->is_dormant()) {
        return false;
    }
    return node.is_dirty() || node.get_output(source_pin.get_slot()).has_value();
}

void write_schematic_pin_name(const erhe::graph::Pin& pin, std::string& out)
{
    const Schematic_piece_node* const piece = dynamic_cast<const Schematic_piece_node*>(pin.get_owner_node());
    out.assign((piece != nullptr) ? std::string_view{piece->get_title()} : std::string_view{pin.get_owner_node()->get_name()});
    out.append(".");
    out.append(pin.get_name());
}

auto c_str(const Schematic_piece_state state) -> const char*
{
    switch (state) {
        case Schematic_piece_state::active:    return "active";
        case Schematic_piece_state::absent:    return "absent";
        case Schematic_piece_state::ambiguous: return "ambiguous";
        default:                               return "?";
    }
}

Schematic_piece_node::Schematic_piece_node(ISchematic_piece_services& services)
    : Geometry_graph_node{"Piece"}
    , m_services         {services}
    , m_built_layout     {get_graph_node_layout(*this)}
{
    set_factory_type_name(std::string{c_schematic_piece_type_name});
}

Schematic_piece_node::~Schematic_piece_node() noexcept = default;

void Schematic_piece_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    int driven_count = 0;
    for (std::size_t i = 0, end = m_input_pins.size(); i < end; ++i) {
        driven_count += (get_driver(i) != nullptr) ? 1 : 0;
    }
    if (std::exchange(m_driven_count, driven_count) != driven_count) {
        ++m_canvas_version;
    }
    if (is_dormant() || (m_values.get_shape() == nullptr)) {
        for (std::size_t i = 0, end = m_output_pins.size(); i < end; ++i) {
            set_output(i, Geometry_payload{});
        }
        return;
    }
    take_linked_values();
    const std::vector<Kit_parameter>&       parameters = m_linked_values.get_shape()->parameters;
    const std::vector<Kit_parameter_value>& values     = m_linked_values.get_values();
    for (std::size_t i = 0, end = m_output_pins.size(); i < end; ++i) {
        set_output(
            i,
            (parameters[i].type == Kit_parameter_type::float_value) ? Geometry_payload{.value = values[i].float_value} : Geometry_payload{.value = values[i].int_value}
        );
    }
}

void Schematic_piece_node::take_linked_values()
{
    m_linked_values = m_values;
    for (std::string& refusal : m_refusals) {
        refusal.clear();
    }
    const std::shared_ptr<erhe::scene::Node> scene_node = m_scene_node.lock();
    const std::vector<Kit_parameter>&        parameters = m_values.get_shape()->parameters;
    const auto set_from_link = [this, &parameters](Kit_parameter_values& values, const std::size_t i) {
        Kit_parameter_value value = values.get_values()[i];
        if (parameters[i].type == Kit_parameter_type::float_value) {
            value.float_value = get_input(i).get_float();
        } else {
            value.int_value = get_input(i).get_int();
        }
        values.set_value(i, value);
        values.set_value_source(i, Kit_value_source::explicit_value);
    };
    m_asked_values = m_values;
    for (std::size_t i = 0, end = m_input_pins.size(); i < end; ++i) {
        if (get_input(i).has_value()) {
            set_from_link(m_asked_values, i);
        }
    }
    if (!m_kept_refusal.empty() && !(m_asked_values == m_kept_asked)) {
        m_kept_refusal.clear();
    }
    Kit_parameter_values trial = m_values;
    if (scene_node && (m_accepted_values.get_shape() == m_values.get_shape())) {
        for (std::size_t i = 0, end = m_input_pins.size(); i < end; ++i) {
            if (get_input(i).has_value()) {
                trial.set_value(i, m_accepted_values.get_values()[i]);
                trial.set_value_source(i, m_accepted_values.get_value_source(i));
            }
        }
        if (!(trial == m_values) && m_services.settle_values(*scene_node, trial).empty()) {
            m_linked_values = trial;
        }
        trial = m_linked_values;
    }
    std::array<bool, c_schematic_piece_pin_limit> waits{};
    for (std::size_t i = 0, end = m_input_pins.size(); i < end; ++i) {
        if (get_input(i).has_value()) { // else no link, or its source is dormant
            const Kit_parameter_values before = trial;
            set_from_link(trial, i);
            waits[i] = !(trial == before);
        }
    }
    if (!scene_node || (trial == m_linked_values)) {
        return;
    }
    if (m_kept_refusal.empty() && m_services.settle_values(*scene_node, trial).empty()) {
        m_linked_values = std::move(trial);
        return;
    }
    // Not all of them at once: each that can, in any order.
    for (bool has_progress = m_kept_refusal.empty(); has_progress;) {
        has_progress = false;
        for (std::size_t i = 0, end = m_input_pins.size(); i < end; ++i) {
            if (!waits[i]) {
                continue;
            }
            trial = m_linked_values;
            set_from_link(trial, i);
            m_refusals[i] = m_services.settle_values(*scene_node, trial);
            if (m_refusals[i].empty()) {
                m_linked_values = trial;
                waits[i]        = false;
                has_progress    = true;
            }
        }
    }
    if (!m_kept_refusal.empty()) {
        for (std::size_t i = 0, end = m_input_pins.size(); i < end; ++i) {
            if (waits[i]) {
                m_refusals[i] = m_kept_refusal;
            }
        }
    }
}

auto Schematic_piece_node::get_linked_values() const -> const Kit_parameter_values&
{
    return m_linked_values;
}

auto Schematic_piece_node::is_asked_for_other_values() const -> bool
{
    return !is_dormant() && !(m_linked_values == m_values);
}

void Schematic_piece_node::keep_values(const std::string_view refusal)
{
    if (!m_kept_refusal.empty()) { // the last accepted values are refused too
        m_accepted_values = Kit_parameter_values{};
    }
    m_kept_refusal = refusal;
    m_kept_asked   = m_asked_values;
    mark_dirty();
}

void Schematic_piece_node::accept_linked_values()
{
    if (has_link()) {
        m_accepted_values = m_linked_values;
    }
}

void Schematic_piece_node::forget_accepted_values()
{
    if (m_accepted_values.get_shape() != nullptr) {
        m_accepted_values = Kit_parameter_values{};
        mark_dirty();
    }
}

auto Schematic_piece_node::get_refusal(const std::size_t parameter_index) const -> const std::string&
{
    static const std::string s_none{};
    return (!is_dormant() && (parameter_index < m_refusals.size())) ? m_refusals[parameter_index] : s_none;
}

auto Schematic_piece_node::get_driver(const std::size_t parameter_index) const -> const erhe::graph::Pin*
{
    if ((parameter_index >= m_input_pins.size()) || m_input_pins[parameter_index].get_links().empty()) {
        return nullptr;
    }
    const erhe::graph::Pin* const source_pin = m_input_pins[parameter_index].get_links().front()->get_source();
    return is_schematic_source_active(*source_pin) ? source_pin : nullptr;
}

auto Schematic_piece_node::find_input(const Kit_parameter& parameter) const -> std::optional<std::size_t>
{
    for (std::size_t i = 0, end = m_input_pins.size(); i < end; ++i) {
        if ((m_input_pins[i].get_name() == parameter.name) && (m_input_pins[i].get_key() == get_schematic_pin_key(parameter))) {
            return i;
        }
    }
    return {};
}

void Schematic_piece_node::find_links_without_pin(
    const Kit_shape_definition&            shape,
    std::vector<const erhe::graph::Link*>& io_links,
    std::vector<std::string>&              out_texts
) const
{
    for (const auto* const pins : {&m_input_pins, &m_output_pins}) {
        for (const erhe::graph::Pin& pin : *pins) {
            const bool stays = std::ranges::any_of(
                shape.parameters, [&pin](const Kit_parameter& parameter) { return (parameter.name == pin.get_name()) && (get_schematic_pin_key(parameter) == pin.get_key()); }
            );
            for (const erhe::graph::Link* const link : pin.get_links()) {
                if (stays || (std::ranges::find(io_links, link) != io_links.end())) {
                    continue;
                }
                io_links.push_back(link);
                const auto name = [](const erhe::graph::Pin& end) {
                    return fmt::format("{}.{}", static_cast<const Graph_editor_node&>(*end.get_owner_node()).get_title(), end.get_name());
                };
                out_texts.push_back(fmt::format("{} -> {}", name(*link->get_source()), name(*link->get_sink())));
            }
        }
    }
}

auto Schematic_piece_node::get_pin_color(const erhe::graph::Pin& pin) const -> ImU32
{
    return (!pin.is_source() && !get_refusal(pin.get_slot()).empty()) ? c_refused_color : Geometry_graph_node::get_pin_color(pin);
}

void Schematic_piece_node::imgui()
{
    if (is_dormant()) {
        graph_wrapped_text(
            ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled),
            (m_state == Schematic_piece_state::ambiguous) ? "More than one node has its uid" : "Not in the scene"
        );
    }
    ImGui::BeginDisabled(is_dormant());
    if (!m_rows) {
        m_rows = m_services.make_rows();
    }
    if (m_rows) {
        m_rows->imgui(*this);
    }
    m_connector_rows.imgui(*this);
    ImGui::EndDisabled();
}

void Schematic_piece_node::write_parameters(nlohmann::json& out) const
{
    out["node"] = m_uid;
    if (!m_shape_id.empty()) {
        out["shape"] = m_shape_id;
    }
}

void Schematic_piece_node::read_parameters(const nlohmann::json& in)
{
    ERHE_VERIFY(m_scene_node.expired()); // refuse_parameters(): only a load reads them
    m_uid      = in.value("node",  std::string{});
    m_shape_id = in.value("shape", std::string{});
    make_pins(m_services.find_shape(m_shape_id));
    mark_dirty();
}

auto Schematic_piece_node::refuse_parameters(const nlohmann::json&) const -> std::string
{
    return "a piece node has the values of its scene node; edit those";
}

auto Schematic_piece_node::get_referenced_scene_node() const -> std::shared_ptr<erhe::scene::Node>
{
    return is_dormant() ? std::shared_ptr<erhe::scene::Node>{} : m_scene_node.lock();
}

auto Schematic_piece_node::get_title() const -> const std::string&
{
    const std::shared_ptr<erhe::scene::Node> node = get_referenced_scene_node();
    return node ? node->get_name() : get_name(); // a node of the scene is held by the scene
}

void Schematic_piece_node::note_layout_built()
{
    m_built_layout = get_graph_node_layout(*this);
    Geometry_graph_node::note_layout_built();
}

void Schematic_piece_node::note_layout_changed()
{
    ++m_canvas_version;
    Geometry_graph_node::note_layout_changed();
}

auto Schematic_piece_node::get_canvas_content() const -> std::optional<Canvas_content>
{
    return Canvas_content{
        .version    = (2 * m_canvas_version) + (m_connector_rows.is_drawn_for_drag() ? 1 : 0), // the rows of a drag go with it
        .line_count = static_cast<int>(1 + m_input_pins.size()) + m_driven_count + (is_dormant() ? 1 : 0) + (m_problem.empty() ? 0 : 2) + m_connector_rows.get_line_count(),
        .needs_pins = !m_connector_rows.get_ends().empty()
    };
}

auto Schematic_piece_node::has_input_link() const -> bool
{
    return std::ranges::any_of(m_input_pins, [](const erhe::graph::Pin& pin) { return !pin.get_links().empty(); });
}

auto Schematic_piece_node::has_link() const -> bool
{
    const auto is_linked = [](const erhe::graph::Pin& pin) { return !pin.get_links().empty(); };
    return std::ranges::any_of(m_input_pins, is_linked) || std::ranges::any_of(m_output_pins, is_linked);
}

void Schematic_piece_node::set_scene_node(const std::shared_ptr<erhe::scene::Node>& node)
{
    m_scene_node = node;
    m_uid        = node->get_gltf_uid();
    if (get_name() != node->get_name()) {
        set_name(node->get_name());
    }
}

auto Schematic_piece_node::get_shown_scene_node() const -> std::shared_ptr<erhe::scene::Node>
{
    const bool is_shown = (m_state != Schematic_piece_state::absent) && !is_hidden();
    return is_shown ? m_scene_node.lock() : std::shared_ptr<erhe::scene::Node>{};
}

auto Schematic_piece_node::is_scene_node_gone() const -> bool
{
    return m_scene_node.expired();
}

auto Schematic_piece_node::get_uid() const -> const std::string&
{
    return m_uid;
}

void Schematic_piece_node::set_state(const Schematic_piece_state state)
{
    if (state != m_state) {
        const bool was_dormant = is_dormant();
        m_state = state;
        ++m_canvas_version;
        if (is_dormant() != was_dormant) {
            mark_dirty();
        }
    }
}

auto Schematic_piece_node::get_state() const -> Schematic_piece_state
{
    return m_state;
}

void Schematic_piece_node::set_visibility(const Schematic_visibility visibility)
{
    m_visibility = visibility;
}

auto Schematic_piece_node::is_hidden() const -> bool
{
    return m_visibility == Schematic_visibility::hidden;
}

auto Schematic_piece_node::is_dormant() const -> bool
{
    return m_state != Schematic_piece_state::active;
}

auto Schematic_piece_node::has_pins_of(const Kit_shape_definition* const shape) const -> bool
{
    const std::size_t count = (shape != nullptr) ? shape->parameters.size() : 0;
    if ((m_input_pins.size() != count) || (m_output_pins.size() != count)) {
        return false;
    }
    for (std::size_t i = 0; i < count; ++i) {
        const Kit_parameter& parameter = shape->parameters[i];
        if ((m_input_pins[i].get_key() != get_schematic_pin_key(parameter)) || (m_input_pins[i].get_name() != parameter.name)) {
            return false;
        }
    }
    return true;
}

void Schematic_piece_node::make_pins(const Kit_shape_definition* const shape)
{
    clear_pins();
    ++m_canvas_version;
    m_values        = Kit_parameter_values{};
    m_linked_values = Kit_parameter_values{};
    m_kept_refusal.clear();
    m_refusals.clear();
    m_refusals.resize((shape != nullptr) ? shape->parameters.size() : 0);
    if (shape == nullptr) {
        return;
    }
    static_assert(c_schematic_piece_pin_limit == erhe::graph::max_pin_count);
    ERHE_VERIFY(shape->parameters.size() <= c_schematic_piece_pin_limit);
    for (const Kit_parameter& parameter : shape->parameters) {
        make_input_pin (get_schematic_pin_key(parameter), parameter.name);
        make_output_pin(get_schematic_pin_key(parameter), parameter.name);
    }
}

void Schematic_piece_node::set_record(const std::string_view shape_id, const std::string_view shape_text, const std::string_view problem)
{
    if ((shape_text != m_shape_text) || (problem != m_problem)) {
        ++m_canvas_version;
    }
    m_shape_id   = shape_id;
    m_shape_text = shape_text;
    m_problem    = problem;
    m_committed_parameters.clear(); // the next draw takes them anew: they are no parameter edit of the canvas
}

void Schematic_piece_node::set_values(const Kit_parameter_values& values)
{
    if (!(values == m_values)) {
        m_values = values;
        mark_dirty();
    }
}

void Schematic_piece_node::mark_rows_dirty()
{
    if (m_rows) {
        m_rows->mark_dirty();
    }
}

auto Schematic_piece_node::get_shape_id() const -> const std::string&
{
    return m_shape_id;
}

auto Schematic_piece_node::get_shape_text() const -> const std::string&
{
    return m_shape_text;
}

auto Schematic_piece_node::get_problem() const -> const std::string&
{
    return m_problem;
}

void Schematic_piece_node::set_connection_ends(const std::vector<Schematic_connection_end>& ends)
{
    // A connector may be new, gone or switched off although no connection changed.
    m_connector_rows.mark_connectors_dirty();
    if ((m_connector_rows.set_ends(ends) == Schematic_connector_rows::Change::changed) || m_connector_rows.is_unfolded()) {
        note_layout_changed();
    }
}

void Schematic_piece_node::set_connector_drag(const std::optional<Kit_connector_types>& types)
{
    m_connector_rows.set_drag(types);
}

auto Schematic_piece_node::get_connector_rows() const -> const Schematic_connector_rows&
{
    return m_connector_rows;
}

auto Schematic_piece_node::get_services() const -> const ISchematic_piece_services&
{
    return m_services;
}

auto Schematic_piece_node::has_layout_edit() const -> bool
{
    return get_graph_node_layout(*this) != m_built_layout;
}

} // namespace editor
