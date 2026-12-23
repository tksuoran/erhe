#include "schematic/schematic_piece_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_shape.hpp"
#include "schematic/schematic_properties.hpp"

#include "erhe_graph/pin.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_verify/verify.hpp"

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <vector>

namespace editor {

namespace {

[[nodiscard]] auto get_pin_key(const Kit_parameter& parameter) -> std::size_t
{
    return (parameter.type == Kit_parameter_type::float_value) ? Geometry_pin_key::float_value : Geometry_pin_key::int_value;
}

} // anonymous namespace

auto c_str(const Schematic_piece_state state) -> const char*
{
    switch (state) {
        case Schematic_piece_state::active:    return "active";
        case Schematic_piece_state::absent:    return "absent";
        case Schematic_piece_state::ambiguous: return "ambiguous";
        case Schematic_piece_state::hidden:    return "hidden";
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
    ImGui::EndDisabled();
    if (has_input_link()) {
        graph_wrapped_text(ImVec4{1.0f, 0.75f, 0.3f, 1.0f}, "Links do not set values yet");
    }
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
    // imgui() has a line for a link into the piece, which no call here reports.
    return Canvas_content{
        .version    = (2 * m_canvas_version) + (has_input_link() ? 1 : 0),
        .line_count = static_cast<int>(1 + m_input_pins.size()) + (is_dormant() ? 1 : 0) + (m_problem.empty() ? 0 : 2)
    };
}

auto Schematic_piece_node::has_input_link() const -> bool
{
    return std::ranges::any_of(m_input_pins, [](const erhe::graph::Pin& pin) { return !pin.get_links().empty(); });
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
    const bool is_shown = (m_state == Schematic_piece_state::active) || (m_state == Schematic_piece_state::ambiguous);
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
        m_state = state;
        ++m_canvas_version;
    }
}

auto Schematic_piece_node::get_state() const -> Schematic_piece_state
{
    return m_state;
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
        if ((m_input_pins[i].get_key() != get_pin_key(parameter)) || (m_input_pins[i].get_name() != parameter.name)) {
            return false;
        }
    }
    return true;
}

void Schematic_piece_node::make_pins(const Kit_shape_definition* const shape)
{
    clear_pins();
    ++m_canvas_version;
    if (shape == nullptr) {
        return;
    }
    static_assert(c_schematic_piece_pin_limit == erhe::graph::max_pin_count);
    ERHE_VERIFY(shape->parameters.size() <= c_schematic_piece_pin_limit);
    for (const Kit_parameter& parameter : shape->parameters) {
        make_input_pin (get_pin_key(parameter), parameter.name);
        make_output_pin(get_pin_key(parameter), parameter.name);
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
    const std::vector<Kit_parameter>&       parameters = values.get_shape()->parameters;
    const std::vector<Kit_parameter_value>& shown      = values.get_values();
    bool changed = false;
    for (std::size_t i = 0, end = parameters.size(); i < end; ++i) {
        const Geometry_payload payload = (parameters[i].type == Kit_parameter_type::float_value)
            ? Geometry_payload{.value = shown[i].float_value}
            : Geometry_payload{.value = shown[i].int_value};
        if (get_output(i) != payload) {
            set_output(i, payload);
            changed = true;
        }
    }
    if (changed) {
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

auto Schematic_piece_node::has_layout_edit() const -> bool
{
    return get_graph_node_layout(*this) != m_built_layout;
}

} // namespace editor
