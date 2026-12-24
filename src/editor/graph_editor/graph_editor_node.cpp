#include "graph_editor/graph_editor_node.hpp"
#include "editor_log.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_pin_filter.hpp"

#include "erhe_defer/defer.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_imgui/imgui_node_editor.h"
#include "erhe_property/property_string.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h> // ClearActiveID
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <type_traits>
#include <utility>
#include <variant>

namespace editor {

namespace {

using erhe::property::Dependency_object;
using erhe::property::Property;
using erhe::property::Property_bridge;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;
using erhe::property::Property_value;

constexpr std::string_view c_layout_group = "Node Layout";

constexpr erhe::property::Enum_entry c_pin_edge_entries[] = {
    {"Left",  static_cast<int32_t>(Graph_editor_node::Pin_edge::left)},
    {"Right", static_cast<int32_t>(Graph_editor_node::Pin_edge::right)}
};
const erhe::property::Enum_info c_pin_edge_enum_info{"Pin_edge", c_pin_edge_entries};

} // anonymous namespace

const Property<glm::vec2> Graph_editor_node::canvas_position_property = Property<glm::vec2>::register_property(
    "canvas_position", Graph_editor_node::property_owner_type(),
    Property_metadata{
        .default_value = glm::vec2{0.0f, 0.0f},
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{
            .step         = 1.0f,
            .group        = c_layout_group,
            .tooltip      = "Position of the node on the canvas, in canvas units",
            .label        = "Position",
            // The rendergraph viewer's nodes have their position on its canvas only.
            .visible_when = [](const Dependency_object& object) -> bool { return static_cast<const Graph_editor_node&>(object).has_canvas_position(); }
        },
        .bridge        = Property_bridge{
            .get = [](const Dependency_object& object) -> Property_value {
                const Graph_editor_node& node = static_cast<const Graph_editor_node&>(object);
                return glm::vec2{node.get_canvas_x(), node.get_canvas_y()};
            },
            .set = [](Dependency_object& object, const Property_value& value) {
                const glm::vec2 position = std::get<glm::vec2>(value);
                static_cast<Graph_editor_node&>(object).set_canvas_position(position.x, position.y);
            }
        }
    }
);

const Property<glm::vec2> Graph_editor_node::node_size_property = Property<glm::vec2>::register_property(
    "node_size", Graph_editor_node::property_owner_type(),
    Property_metadata{
        .default_value = glm::vec2{0.0f, 0.0f},
        .flags         = erhe::property::Property_flags::none, // the graph JSON is the serializer
        .ui            = Property_ui{
            .min     = 0.0f,
            .max     = 4096.0f,
            .step    = 1.0f,
            .group   = c_layout_group,
            .tooltip = "Requested node width and height in canvas units; 0 is automatic, and content larger than the request wins. The content is not scaled.",
            .label   = "Size"
        },
        .bridge        = Property_bridge{
            .get = [](const Dependency_object& object) -> Property_value {
                const Graph_editor_node& node = static_cast<const Graph_editor_node&>(object);
                return glm::vec2{node.get_ui_width(), node.get_ui_height()};
            },
            .set = [](Dependency_object& object, const Property_value& value) {
                const glm::vec2 size = std::get<glm::vec2>(value);
                static_cast<Graph_editor_node&>(object).set_ui_size(size.x, size.y);
            }
        }
    }
);

// A slider: the setter takes a width below min_pin_label_width as 0, which a drag field could not leave.
const Property<float> Graph_editor_node::pin_label_width_property = Property<float>::register_property(
    "pin_label_width", Graph_editor_node::property_owner_type(),
    Property_metadata{
        .default_value = Graph_editor_node::default_pin_label_width,
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{
            .min          = 0.0f,
            .max          = Graph_editor_node::max_pin_label_width,
            .presentation = Property_ui::Presentation::slider,
            .group        = c_layout_group,
            .tooltip      = "Width of the pin label columns in canvas units; wider labels clip. 0 shows the labels of a node edge while one of its pins is hovered.",
            .label        = "Pin labels"
        },
        .bridge        = Property_bridge{
            .get = [](const Dependency_object& object) -> Property_value {
                return static_cast<const Graph_editor_node&>(object).get_pin_label_width();
            },
            .set = [](Dependency_object& object, const Property_value& value) {
                static_cast<Graph_editor_node&>(object).set_pin_label_width(std::get<float>(value));
            }
        }
    }
);

const Property<Graph_editor_node::Pin_edge> Graph_editor_node::input_pin_edge_property = Property<Graph_editor_node::Pin_edge>::register_property(
    "input_pin_edge", Graph_editor_node::property_owner_type(), c_pin_edge_enum_info,
    Property_metadata{
        .default_value = erhe::property::make_value(Pin_edge::left),
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.group = c_layout_group, .tooltip = "The node edge the input pins are on", .label = "Inputs"},
        .bridge        = Property_bridge{
            .get = [](const Dependency_object& object) -> Property_value {
                return erhe::property::make_value(static_cast<Pin_edge>(static_cast<const Graph_editor_node&>(object).get_input_pin_edge()));
            },
            .set = [](Dependency_object& object, const Property_value& value) {
                static_cast<Graph_editor_node&>(object).set_input_pin_edge(static_cast<int>(erhe::property::get_as<Pin_edge>(value)));
            }
        }
    }
);

const Property<Graph_editor_node::Pin_edge> Graph_editor_node::output_pin_edge_property = Property<Graph_editor_node::Pin_edge>::register_property(
    "output_pin_edge", Graph_editor_node::property_owner_type(), c_pin_edge_enum_info,
    Property_metadata{
        .default_value = erhe::property::make_value(Pin_edge::right),
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.group = c_layout_group, .tooltip = "The node edge the output pins are on", .label = "Outputs"},
        .bridge        = Property_bridge{
            .get = [](const Dependency_object& object) -> Property_value {
                return erhe::property::make_value(static_cast<Pin_edge>(static_cast<const Graph_editor_node&>(object).get_output_pin_edge()));
            },
            .set = [](Dependency_object& object, const Property_value& value) {
                static_cast<Graph_editor_node&>(object).set_output_pin_edge(static_cast<int>(erhe::property::get_as<Pin_edge>(value)));
            }
        }
    }
);

Graph_editor_node::Graph_editor_node(const char* label)
    : erhe::graph::Node{label}
{
}

auto Graph_editor_node::is_dirty() const -> bool
{
    return m_dirty;
}

void Graph_editor_node::mark_dirty()
{
    on_dirty();
    invalidate_expression_readers();
}

void Graph_editor_node::mark_dirty_by_property_write()
{
    on_dirty();
}

void Graph_editor_node::note_layout_changed()
{
}

void Graph_editor_node::note_layout_built()
{
}

void Graph_editor_node::on_dirty()
{
    m_dirty = true;
    ++m_dirty_mark_count;
}

auto Graph_editor_node::get_dirty_mark_count() const -> std::uint64_t
{
    return m_dirty_mark_count;
}

void Graph_editor_node::invalidate_expression_readers() const
{
    // Shadow evaluation clones never have dependents: the worker-thread path is one null check.
    if (has_dependents()) {
        invalidate_dependents();
    }
}

void Graph_editor_node::clear_dirty()
{
    m_dirty = false;
}

void Graph_editor_node::restore_dirty()
{
    m_dirty = true;
}

void Graph_editor_node::imgui()
{
}

auto Graph_editor_node::has_unregistered_parameters() const -> bool
{
    return false;
}

void Graph_editor_node::unregistered_parameters_imgui(App_context&)
{
}

auto Graph_editor_node::check_property_value(const erhe::property::Dependency_property& property, const erhe::property::Property_value& value) const -> std::string
{
    const bool is_accepted = std::visit(
        [](const auto& v) {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_floating_point_v<T>) {
                return std::isfinite(v);
            } else if constexpr (std::is_same_v<T, glm::vec2> || std::is_same_v<T, glm::vec3> || std::is_same_v<T, glm::vec4> || std::is_same_v<T, glm::quat>) {
                for (glm::length_t i = 0; i < T::length(); ++i) {
                    if (!std::isfinite(v[i])) {
                        return false;
                    }
                }
                return true;
            } else {
                return true;
            }
        },
        value
    );
    return is_accepted ? std::string{} : fmt::format("{} is not finite, and a graph keeps finite numbers alone", erhe::property::to_string(property, value));
}

namespace {

[[nodiscard]] auto has_finite_numbers(const nlohmann::json& value) -> bool
{
    if (value.is_structured()) {
        return std::ranges::all_of(value, [](const nlohmann::json& entry) { return has_finite_numbers(entry); });
    }
    return !value.is_number_float() || std::isfinite(value.get<double>());
}

} // anonymous namespace

auto Graph_editor_node::has_finite_parameters() const -> bool
{
    nlohmann::json parameters = nlohmann::json::object();
    write_parameters(parameters);
    return has_finite_numbers(parameters);
}

void Graph_editor_node::on_property_changed(const erhe::property::Property_changed_args& args)
{
    // Only the node's own parameter properties (registered for the node
    // kind's owner type) feed the JSON parameter dump; a write during a
    // canvas gesture is the gesture itself and commits through
    // commit_parameter_edit().
    if (m_parameter_edit_in_progress) {
        return;
    }
    const erhe::property::Property_registry& registry = erhe::property::Property_registry::get();
    erhe::property::Owner_type               type     = get_property_owner_type();
    do { // a kind may share the properties of a class it derives from
        if (args.property.get_owner_type() == type) {
            m_committed_parameters = dump_parameters();
            return;
        }
        type = registry.get_owner_parent(type);
    } while ((type != property_owner_type()) && (type != erhe::property::root_owner_type));
}

void Graph_editor_node::properties_imgui(App_context& app_context)
{
    edit_in_properties(app_context, [this]() {
        graph_parameter_rows_begin();
        properties_widgets();
        graph_parameter_rows_end();
    });
}

void Graph_editor_node::extra_properties_imgui(App_context& app_context)
{
    edit_in_properties(app_context, [this, &app_context]() {
        unregistered_parameters_imgui(app_context);
    });
}

void Graph_editor_node::edit_in_properties(App_context& app_context, const std::function<void()>& widgets)
{
    // Content-scale-neutral: imgui() widgets size themselves with
    // content_scale(), which on the canvas carries the view zoom. Render
    // at 1 here and restore, so a properties-panel edit does not disturb
    // canvas-derived state (e.g. the preview display size).
    const float saved_content_scale = m_content_scale;
    m_content_scale = 1.0f;
    if (m_committed_parameters.empty()) {
        m_committed_parameters = dump_parameters(); // baseline for parameter undo
    }
    release_widget();
    const std::uint64_t dirty_mark_count = get_dirty_mark_count(); // the flag may wait for an evaluation
    widgets();
    if (get_dirty_mark_count() != dirty_mark_count) {
        note_widget_change();
    }
    m_content_scale = saved_content_scale;
    commit_parameter_edit(app_context);
}

auto Graph_editor_node::get_ui_width() const -> float
{
    return m_ui_width;
}

auto Graph_editor_node::get_ui_height() const -> float
{
    return m_ui_height;
}

void Graph_editor_node::set_ui_size(const float width, const float height)
{
    m_ui_width  = std::clamp(width,  0.0f, 4096.0f);
    m_ui_height = std::clamp(height, 0.0f, 4096.0f);
    note_layout_changed();
}

auto Graph_editor_node::has_canvas_position() const -> bool
{
    return m_has_canvas_position;
}

auto Graph_editor_node::get_canvas_x() const -> float
{
    return m_canvas_x;
}

auto Graph_editor_node::get_canvas_y() const -> float
{
    return m_canvas_y;
}

void Graph_editor_node::set_canvas_position(const float x, const float y)
{
    m_canvas_x = x;
    m_canvas_y = y;
    m_has_canvas_position = true;
    note_layout_changed();
}

auto Graph_editor_node::get_pin_label_width() const -> float
{
    return m_pin_label_width;
}

void Graph_editor_node::set_pin_label_width(const float width)
{
    m_pin_label_width = (width < min_pin_label_width) ? 0.0f : std::min(width, max_pin_label_width);
    note_layout_changed();
}

auto Graph_editor_node::get_input_pin_edge() const -> int
{
    return m_input_pin_edge;
}

auto Graph_editor_node::get_output_pin_edge() const -> int
{
    return m_output_pin_edge;
}

void Graph_editor_node::set_input_pin_edge(const int edge)
{
    // Only left / right are rendered; anything else falls back to the default.
    m_input_pin_edge = (edge == Node_edge::right) ? Node_edge::right : Node_edge::left;
    note_layout_changed();
}

void Graph_editor_node::set_output_pin_edge(const int edge)
{
    m_output_pin_edge = (edge == Node_edge::left) ? Node_edge::left : Node_edge::right;
    note_layout_changed();
}

auto Graph_editor_node::get_factory_type_name() const -> const std::string&
{
    return m_type_name;
}

void Graph_editor_node::set_factory_type_name(const std::string& type_name)
{
    m_type_name = type_name;
}

void Graph_editor_node::write_parameters(nlohmann::json&) const
{
}

void Graph_editor_node::read_parameters(const nlohmann::json&)
{
}

auto Graph_editor_node::dump_parameters() const -> std::string
{
    nlohmann::json parameters = nlohmann::json::object();
    write_parameters(parameters);
    return parameters.dump();
}

auto Graph_editor_node::get_committed_parameters() const -> const std::string&
{
    return m_committed_parameters;
}

void Graph_editor_node::set_committed_parameters(const std::string& parameters)
{
    m_committed_parameters = parameters;
}

void Graph_editor_node::after_node_content(App_context&)
{
}

void Graph_editor_node::commit_parameter_edit(App_context& app_context)
{
    // Commit the parameter edit gesture once its widget deactivates (mouse
    // released on a drag / stepper, text input defocused). One undoable
    // operation per completed gesture. Runs from both the canvas and the
    // Node Properties window; the operation records the new committed state,
    // so a second call in the same frame is a no-op.
    if (!m_parameter_edit_in_progress || (m_gesture_source == Gesture_source::caller)) {
        return;
    }
    m_is_gesture_drawn = true;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        ImGui::ClearActiveID();
        cancel_parameter_gesture(app_context);
        return;
    }
    // A typed number may be out of the range of a float.
    if (m_has_widget_step && !has_finite_parameters()) {
        log_graph_editor->warn("'{}': a number that is not finite was typed; the parameters are as before", get_name());
        ImGui::ClearActiveID();
        cancel_parameter_gesture(app_context);
        return;
    }
    if (!ImGui::IsAnyItemActive()) {
        commit_parameter_gesture(app_context);
    } else if (std::exchange(m_has_widget_step, false)) {
        on_parameter_step(app_context);
    }
}

void Graph_editor_node::note_widget_change()
{
    m_parameter_edit_in_progress = true;
    m_gesture_source             = Gesture_source::widget;
    m_has_widget_step            = true;
}

void Graph_editor_node::release_widget()
{
    if (std::exchange(m_releases_widget, false)) {
        ImGui::ClearActiveID();
    }
}

void Graph_editor_node::on_parameter_step(App_context&)
{
}

void Graph_editor_node::on_parameter_gesture_end(App_context&)
{
}

void Graph_editor_node::begin_parameter_gesture()
{
    take_back_parameters();
    m_committed_parameters       = dump_parameters();
    m_parameter_edit_in_progress = true;
    m_gesture_source             = Gesture_source::caller;
}

void Graph_editor_node::step_parameter_gesture(App_context& context)
{
    if (m_parameter_edit_in_progress) {
        on_parameter_step(context);
    }
}

void Graph_editor_node::commit_parameter_gesture(App_context& context)
{
    if (!std::exchange(m_parameter_edit_in_progress, false)) {
        return;
    }
    m_gesture_source  = Gesture_source::widget; // node kinds begin a widget edit with the flag alone
    m_has_widget_step = false;
    std::string after_parameters = dump_parameters();
    if (after_parameters == m_committed_parameters) {
        on_parameter_gesture_end(context);
        return;
    }
    std::string before_parameters = m_committed_parameters;
    commit_parameter_operation(context, std::move(before_parameters), std::move(after_parameters));
}

void Graph_editor_node::release_parameter_gesture(App_context& context)
{
    if (!std::exchange(m_parameter_edit_in_progress, false)) {
        return;
    }
    m_gesture_source = Gesture_source::widget;
    on_parameter_gesture_end(context);
    m_committed_parameters = dump_parameters();
}

void Graph_editor_node::cancel_parameter_gesture(App_context& context)
{
    if (!m_parameter_edit_in_progress) {
        return;
    }
    take_back_parameters();
    m_releases_widget = false; // the caller knows
    on_parameter_gesture_end(context);
}

auto Graph_editor_node::is_parameter_gesture_live() const -> bool
{
    return m_parameter_edit_in_progress;
}

void Graph_editor_node::take_back_parameters()
{
    if (!std::exchange(m_parameter_edit_in_progress, false)) {
        return;
    }
    const Gesture_source source = std::exchange(m_gesture_source, Gesture_source::widget);
    m_releases_widget = (source == Gesture_source::widget);
    m_has_widget_step = false;
    if (dump_parameters() != m_committed_parameters) {
        const std::string parameters = m_committed_parameters; // a property write below refreshes them
        read_parameters(nlohmann::json::parse(parameters));
        m_committed_parameters = parameters;
    }
}

auto Graph_editor_node::take_lost_widget() -> bool
{
    return m_parameter_edit_in_progress && (m_gesture_source == Gesture_source::widget) && !std::exchange(m_is_gesture_drawn, false);
}

namespace {

[[nodiscard]] auto has_pin(
    const etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins,
    const ax::NodeEditor::PinId                                      pin_id
) -> bool
{
    for (const erhe::graph::Pin& pin : pins) {
        if (ax::NodeEditor::PinId{&pin} == pin_id) {
            return true;
        }
    }
    return false;
}

} // anonymous namespace

namespace {

// Text drawn at a layout position snapped to whole pixels, so glyphs stay crisp
// while the layout itself stays proportional to the zoom.
void add_snapped_text(ImDrawList& draw_list, const float font_size, const ImVec2 position, const ImU32 color, const char* text, const ImVec4* clip_rect)
{
    const ImVec2 snapped{std::floor(position.x + 0.5f), std::floor(position.y + 0.5f)};
    draw_list.AddText(ImGui::GetFont(), font_size, snapped, color, text, nullptr, 0.0f, clip_rect);
}

} // anonymous namespace

void Graph_editor_node::node_editor(App_context& app_context, ax::NodeEditor::EditorContext& node_editor, const ImU32 header_color)
{
    ImGui::PushID(static_cast<int>(get_id()));
    ERHE_DEFER( ImGui::PopID(); );

    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2{0.0f, 0.0f});
    ERHE_DEFER( ImGui::PopStyleVar(1); );

    // The node frame, title and pins are laid out here in canvas units and
    // mapped to screen with the view transform, so they scale exactly with the
    // zoom; only the parameter widgets use ImGui layout, inside the content
    // area (doc/editor/graph_editor.md "Node layout").
    const float zoom = node_editor.GetCurrentZoom();
    m_content_scale = zoom;

    // Canvas-unit metrics, read before BeginNode pushes the zoomed font and style.
    const ImGuiStyle& style          = ImGui::GetStyle();
    const float       font_size      = style.FontSizeBase;
    const float       spacing_y      = style.ItemSpacing.y;
    const float       pin_font_size  = 0.85f * font_size;
    const ImVec4      node_padding   = node_editor.GetStyle().NodePadding; // left, top, right, bottom
    const float       frame_padding_y = style.FramePadding.y;
    const ImVec2      item_spacing    = style.ItemSpacing;

    Node_layout layout{};
    layout.zoom             = zoom;
    layout.position         = node_editor.GetNodePosition(ax::NodeEditor::NodeId{get_id()});
    layout.padding_left     = node_padding.x;
    layout.padding_right    = node_padding.z;
    layout.pin_column_width = (m_pin_label_width > 0.0f) ? m_pin_label_width : 4.0f;
    layout.pin_font_size    = pin_font_size;
    layout.pin_pitch        = pin_font_size + spacing_y;
    layout.body_top         = node_padding.y + font_size + spacing_y;

    const float center_width = get_center_width(node_padding.x + node_padding.z + (2.0f * layout.pin_column_width));
    layout.width = node_padding.x + (2.0f * layout.pin_column_width) + center_width + node_padding.z;

    const ax::NodeEditor::NodeId node_id{get_id()};
    m_is_hovered = (node_editor.GetHoveredNode() == node_id);
    m_is_drawn   = true;
    node_editor.BeginNode(node_id);

    // Content: every line placed by the graph content layout (canvas units);
    // the one-column table only bounds the widgets' width.
    const ImVec2 content_origin = layout.to_screen(node_editor, ImVec2{node_padding.x + layout.pin_column_width, layout.body_top});
    ImGui::SetCursorScreenPos(ImVec2{std::floor(content_origin.x + 0.5f), std::floor(content_origin.y + 0.5f)});
    if (m_committed_parameters.empty()) {
        m_committed_parameters = dump_parameters(); // baseline for parameter undo
    }
    ImGui::BeginTable("##NodeContent", 1, ImGuiTableFlags_None, ImVec2{center_width * zoom, 0.0f});
    ImGui::TableSetupColumn("center", ImGuiTableColumnFlags_WidthFixed, center_width * zoom);
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImVec2 canvas_min{};
    ImVec2 canvas_max{};
    node_editor.GetCanvasScreenRect(canvas_min, canvas_max);
    graph_content_begin(
        Graph_content_frame{
            .origin          = content_origin,
            .zoom            = zoom,
            .width           = center_width,
            .bottom          = (m_ui_height > 0.0f) ? (m_ui_height - node_padding.w - layout.body_top) : 0.0f,
            .font_size       = font_size,
            .frame_padding_y = frame_padding_y,
            .item_spacing    = item_spacing,
            .canvas_min      = canvas_min,
            .canvas_max      = canvas_max,
            .pin_filter      = m_pin_filter
        }
    );
    release_widget();
    const std::uint64_t dirty_mark_count = get_dirty_mark_count(); // the flag may wait for an evaluation
    graph_parameter_rows_begin();
    imgui();
    graph_parameter_rows_end();
    if (get_dirty_mark_count() != dirty_mark_count) {
        note_widget_change();
    }
    after_node_content(app_context);
    const Pin_layout pin_layout = layout_pins(layout);
    const float content_bottom = layout.position.y + layout.body_top + graph_content_end();
    ImGui::EndTable();

    // Node height: content or pins, whichever is taller, at least the request.
    float height = std::max(pin_layout.bottom, content_bottom - layout.position.y) + node_padding.w;
    height = std::ceil(std::max(height, m_ui_height));
    node_editor.NodeLayoutSize(ImVec2{layout.width, height});
    if (const std::optional<Canvas_content> content = get_canvas_content(); content.has_value()) {
        m_drawn_content_version = get_shown_content_version(content.value());
        node_editor.NodeContentVersion(m_drawn_content_version);
    }

    // Hidden labels of a whole edge show while one of its pins is hovered.
    const ax::NodeEditor::PinId hovered_pin = node_editor.GetHoveredPin();
    const auto edge_label_display = [&](const int edge) -> Pin_label_display {
        if (m_pin_label_width > 0.0f) {
            return Pin_label_display::column;
        }
        const bool hovered =
            ((m_input_pin_edge  == edge) && has_pin(get_input_pins(),  hovered_pin)) ||
            ((m_output_pin_edge == edge) && has_pin(get_output_pins(), hovered_pin));
        return hovered ? Pin_label_display::overlay : Pin_label_display::hidden;
    };

    ImDrawList& draw_list = *ImGui::GetWindowDrawList();
    for (const int edge : {Node_edge::left, Node_edge::right}) {
        const Pin_label_display label_display = edge_label_display(edge);
        const bool left = (edge == Node_edge::left);
        if (m_input_pin_edge == edge) {
            node_editor.PushStyleVar(ax::NodeEditor::StyleVar_SourceDirection, ImVec2{left ?  1.0f : 1.0f, 0.0});
            node_editor.PushStyleVar(ax::NodeEditor::StyleVar_TargetDirection, ImVec2{left ? -1.0f : 1.0f, 0.0});
            node_editor.PushStyleVar(ax::NodeEditor::StyleVar_PivotAlignment,  ImVec2{left ? -0.75f : 1.75f, 0.5f});
            show_pins(node_editor, draw_list, layout, get_input_pins(), pin_layout.input, edge, label_display);
            node_editor.PopStyleVar(3);
        }
        if (m_output_pin_edge == edge) {
            node_editor.PushStyleVar(ax::NodeEditor::StyleVar_SourceDirection, ImVec2{left ? -1.0f : 1.0f, 0.0});
            node_editor.PushStyleVar(ax::NodeEditor::StyleVar_TargetDirection, ImVec2{left ?  1.0f : 1.0f, 0.0});
            node_editor.PushStyleVar(ax::NodeEditor::StyleVar_PinArrowSize,  0.0f);
            node_editor.PushStyleVar(ax::NodeEditor::StyleVar_PinArrowWidth, 0.0f);
            show_pins(node_editor, draw_list, layout, get_output_pins(), pin_layout.output, edge, label_display);
            node_editor.PopStyleVar(4);
        }
    }

    show_canvas_pins(node_editor, draw_list, layout);

    // Title, with a drop shadow, clipped to the header.
    const float  header_bottom = node_padding.y + font_size + (0.5f * spacing_y);
    const ImVec2 title_pos     = layout.to_screen(node_editor, ImVec2{node_padding.x + layout.pin_column_width, node_padding.y});
    const ImVec2 header_min    = layout.to_screen(node_editor, ImVec2{0.0f, 0.0f});
    const ImVec2 header_max    = layout.to_screen(node_editor, ImVec2{layout.width - node_padding.z, header_bottom});
    const ImVec4 title_clip{header_min.x, header_min.y, header_max.x, header_max.y};
    const float  shadow_offset = std::max(1.0f, std::round(1.5f * zoom));
    add_snapped_text(draw_list, font_size * zoom, ImVec2{title_pos.x + shadow_offset, title_pos.y + shadow_offset}, IM_COL32(0, 0, 0, 200), get_title().c_str(), &title_clip);
    add_snapped_text(draw_list, font_size * zoom, title_pos, ImGui::GetColorU32(ImGuiCol_Text), get_title().c_str(), &title_clip);

    node_editor.EndNode();

    // Title row fill, behind the content and under the node border.
    if (header_color != 0) {
        ImDrawList* background = node_editor.GetNodeBackgroundDrawList(node_id);
        if (background != nullptr) {
            const ImVec2 fill_max = layout.to_screen(node_editor, ImVec2{layout.width, header_bottom});
            const float  rounding = node_editor.GetStyle().NodeRounding * zoom;
            background->AddRectFilled(header_min, fill_max, header_color, rounding, ImDrawFlags_RoundTop);
        }
    }

    commit_parameter_edit(app_context);

    // Issue #252: node selection lives purely in the ax::NodeEditor canvas.
    // The node is deliberately NOT synced into the global selection - doing so
    // put the containing graph asset and the node in the selection together, so
    // a single Delete deleted both the node (canvas handle_deletions) and the
    // whole graph asset (Selection::delete_selection). Canvas Delete is now the
    // only path that removes a node here.
}

auto Graph_editor_node::get_center_width(const float fixed_width) const -> float
{
    // Node Properties "Size": a requested width stretches the center column.
    return (m_ui_width > 0.0f) ? std::max(m_ui_width - fixed_width, 50.0f) : 180.0f;
}

void Graph_editor_node::set_pin_filter(const Graph_pin_filter* const pin_filter)
{
    m_pin_filter = pin_filter;
}

auto Graph_editor_node::uses_pin(const erhe::graph::Pin&) const -> bool
{
    return true;
}

auto Graph_editor_node::is_pin_shown(const erhe::graph::Pin& pin) const -> bool
{
    const bool is_filtered = (m_pin_filter != nullptr) && m_pin_filter->is_hidden(pin.get_key());
    return !is_filtered && (!pin.get_links().empty() || uses_pin(pin));
}

// The pins of the canvas are part of what the node shows.
auto Graph_editor_node::get_shown_content_version(const Canvas_content& content) const -> std::uint64_t
{
    const std::uint64_t filter_revision = (m_pin_filter != nullptr) ? m_pin_filter->get_revision() : 0;
    return content.version + (filter_revision << 40u);
}

auto Graph_editor_node::keep_out_of_view(ax::NodeEditor::EditorContext& node_editor) -> bool
{
    const std::optional<Canvas_content> content = get_canvas_content();
    // A widget in use, which may be one of this node, needs its node drawn in every frame.
    if (!content.has_value() || (m_is_drawn && ImGui::IsAnyItemActive())) {
        return false;
    }
    const auto has_link = [](const etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins) -> bool {
        return std::any_of(pins.begin(), pins.end(), [](const erhe::graph::Pin& pin) { return !pin.get_links().empty(); });
    };
    ImVec2     estimated_size{0.0f, 0.0f}; // none: the canvas has the size, or a link needs the places of the pins
    const std::uint64_t version     = get_shown_content_version(content.value());
    const bool          is_measured = m_drawn_content_version == version;
    if (!is_measured && !content->needs_pins && !has_link(get_input_pins()) && !has_link(get_output_pins())) {
        const ImGuiStyle& style       = ImGui::GetStyle();
        const ImVec4      padding     = node_editor.GetStyle().NodePadding;
        const float       fixed_width = padding.x + padding.z + (2.0f * ((m_pin_label_width > 0.0f) ? m_pin_label_width : 4.0f));
        const float       line_height = style.FontSizeBase + (2.0f * style.FramePadding.y) + style.ItemSpacing.y;
        estimated_size.x = fixed_width + get_center_width(fixed_width);
        estimated_size.y = std::max(padding.y + padding.w + (static_cast<float>(content->line_count + 1) * line_height), m_ui_height);
    }
    if (!node_editor.KeepNode(ax::NodeEditor::NodeId{get_id()}, version, estimated_size)) {
        return false;
    }
    m_is_drawn   = false;
    m_is_hovered = false;
    return true;
}

auto Graph_editor_node::Node_layout::to_screen(ax::NodeEditor::EditorContext& node_editor, const ImVec2 offset) const -> ImVec2
{
    return node_editor.CanvasToScreen(ImVec2{position.x + offset.x, position.y + offset.y});
}

auto Graph_editor_node::layout_pins(const Node_layout& layout) const -> Pin_layout
{
    Pin_layout result{.bottom = layout.body_top};
    for (const int edge : {Node_edge::left, Node_edge::right}) {
        std::array<const erhe::graph::Pin*, 2 * erhe::graph::max_pin_count> free_pins{};
        std::size_t free_count = 0;
        float       free_top   = layout.body_top;

        const auto place = [&](const erhe::graph::Pin& pin, const float center_y) {
            Pin_heights& heights = pin.is_source() ? result.output : result.input;
            heights[pin.get_slot()] = center_y;
        };
        // Pins beside a content line; the edge has one place per line, so an output finds it taken by an input there.
        const auto place_beside_lines = [&](const etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins, const bool shares_edge) {
            for (const erhe::graph::Pin& pin : pins) {
                if (!is_pin_shown(pin)) {
                    continue;
                }
                const std::optional<float> line = graph_find_line_pin(pin);
                bool taken = false;
                if (line.has_value() && shares_edge) {
                    for (const erhe::graph::Pin& input : get_input_pins()) {
                        taken = taken || (graph_find_line_pin(input) == line);
                    }
                }
                if (!line.has_value() || taken) {
                    free_pins[free_count++] = &pin;
                    continue;
                }
                const float center_y = layout.body_top + line.value();
                place(pin, center_y);
                free_top = std::max(free_top, center_y + layout.pin_pitch - (0.5f * layout.pin_font_size));
            }
        };
        if (m_input_pin_edge == edge) {
            place_beside_lines(get_input_pins(), false);
        }
        if (m_output_pin_edge == edge) {
            place_beside_lines(get_output_pins(), m_input_pin_edge == edge);
        }

        // The other pins, in rows below them.
        for (std::size_t row = 0; row < free_count; ++row) {
            place(*free_pins[row], free_top + (static_cast<float>(row) * layout.pin_pitch) + (0.5f * layout.pin_font_size));
        }
        if (free_count > 0) {
            result.bottom = std::max(result.bottom, free_top + (static_cast<float>(free_count) * layout.pin_pitch));
        }
    }
    return result;
}

void Graph_editor_node::show_canvas_pins(ax::NodeEditor::EditorContext& node_editor, ImDrawList& draw_list, const Node_layout& layout)
{
    // Diamonds with their center on the node border, in canvas units as the discs of show_pins() are.
    constexpr float c_radius      = 5.0f;
    constexpr float c_half_height = 8.0f;  // hit rect: lines of text height are close
    constexpr float c_stub_length = 14.0f; // within what KeepNode() allows a node to stand out
    if (graph_canvas_pins().empty()) {
        return;
    }
    ImVec2 canvas_min{};
    ImVec2 canvas_max{};
    node_editor.GetCanvasScreenRect(canvas_min, canvas_max);
    draw_list.PushClipRect(canvas_min, canvas_max, false);
    node_editor.PushStyleVar(ax::NodeEditor::StyleVar_PinArrowSize,  0.0f);
    node_editor.PushStyleVar(ax::NodeEditor::StyleVar_PinArrowWidth, 0.0f);
    for (const Graph_canvas_pin& pin : graph_canvas_pins()) {
        const bool   is_right  = (pin.edge == Node_edge::right);
        const float  direction = is_right ? 1.0f : -1.0f;
        const float  center_x  = is_right ? layout.width : 0.0f;
        const float  center_y  = layout.body_top + pin.center_y;
        const ImVec2 position{layout.position.x + center_x, layout.position.y + center_y};
        const bool   is_stub   = pin.form == Graph_canvas_pin_form::stub;
        const float  outside   = is_stub ? (c_radius + c_stub_length) : 9.0f;
        node_editor.PushStyleVar(ax::NodeEditor::StyleVar_SourceDirection, ImVec2{direction, 0.0f});
        node_editor.BeginPin(ax::NodeEditor::PinId{pin.id}, ax::NodeEditor::PinKind::Output);
        node_editor.PinRect(
            ImVec2{position.x - (is_right ? 6.0f : outside), position.y - c_half_height},
            ImVec2{position.x + (is_right ? outside : 6.0f), position.y + c_half_height}
        );
        const ImVec2 pivot{position.x + (direction * c_radius), position.y};
        node_editor.PinPivotRect(pivot, pivot);
        node_editor.EndPin();
        node_editor.PopStyleVar(1);

        if (pin.form == Graph_canvas_pin_form::invisible) {
            continue;
        }
        const bool   is_hollow = pin.form == Graph_canvas_pin_form::hollow;
        const ImVec2 center = layout.to_screen(node_editor, ImVec2{center_x, center_y});
        const float  radius = c_radius * layout.zoom;
        const ImVec2 top   {center.x,          center.y - radius};
        const ImVec2 right {center.x + radius, center.y};
        const ImVec2 bottom{center.x,          center.y + radius};
        const ImVec2 left  {center.x - radius, center.y};
        draw_list.AddQuadFilled(top, right, bottom, left, is_hollow ? IM_COL32(30, 30, 30, 255) : pin.color);
        if (is_hollow) {
            draw_list.AddQuad(top, right, bottom, left, pin.color, 1.5f * layout.zoom);
        }
        if (is_stub) {
            const float thickness = 2.0f * layout.zoom;
            const float end_x     = center.x + (direction * (c_radius + c_stub_length) * layout.zoom);
            draw_list.AddLine(ImVec2{center.x + (direction * radius), center.y}, ImVec2{end_x, center.y}, pin.color, thickness);
            draw_list.AddLine(ImVec2{end_x, center.y - radius}, ImVec2{end_x, center.y + radius}, pin.color, thickness);
        }
    }
    node_editor.PopStyleVar(2);
    draw_list.PopClipRect();
}

auto Graph_editor_node::get_pin_color(const erhe::graph::Pin& pin) const -> ImU32
{
    return pin_key_color(pin.get_key());
}

void Graph_editor_node::show_pins(
    ax::NodeEditor::EditorContext&                                  node_editor,
    ImDrawList&                                                     draw_list,
    const Node_layout&                                              layout,
    const etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins,
    const Pin_heights&                                              heights,
    const int                                                       edge,
    const Pin_label_display                                         label_display
)
{
    // Pin rects are canvas units (the editor hit-tests in canvas space); the
    // socket disc center sits 5 canvas units outside the node border.
    const float half_extent = 10.0f; // hit rect
    const float disc_radius = 7.0f;
    const float pin_offset  = 5.0f;
    const bool  right_edge  = (edge == Node_edge::right);
    const float zoom        = layout.zoom;

    // The discs and hover labels lie outside the node, so they are clipped to the canvas explicitly.
    ImVec2 canvas_min{};
    ImVec2 canvas_max{};
    node_editor.GetCanvasScreenRect(canvas_min, canvas_max);

    for (const erhe::graph::Pin& pin : pins) {
        if (!is_pin_shown(pin)) {
            continue;
        }
        const char* const name     = pin.get_name().data();
        const float       center_y = heights[pin.get_slot()];
        const float       center_x = right_edge ? (layout.width + pin_offset) : -pin_offset;

        node_editor.BeginPin(ax::NodeEditor::PinId{&pin}, pin.is_source() ? ax::NodeEditor::PinKind::Output : ax::NodeEditor::PinKind::Input);
        node_editor.PinRect(
            ImVec2{layout.position.x + center_x - half_extent, layout.position.y + center_y - half_extent},
            ImVec2{layout.position.x + center_x + half_extent, layout.position.y + center_y + half_extent}
        );
        node_editor.EndPin();

        const ImVec2 pin_center = layout.to_screen(node_editor, ImVec2{center_x, center_y});
        const float  radius     = disc_radius * zoom;
        const ImVec2 clip_min{std::max(pin_center.x - radius - 1.0f, canvas_min.x), std::max(pin_center.y - radius - 1.0f, canvas_min.y)};
        const ImVec2 clip_max{std::min(pin_center.x + radius + 1.0f, canvas_max.x), std::min(pin_center.y + radius + 1.0f, canvas_max.y)};
        if ((clip_min.x < clip_max.x) && (clip_min.y < clip_max.y)) {
            draw_list.PushClipRect(clip_min, clip_max, false);
            draw_list.AddCircleFilled(pin_center, radius, get_pin_color(pin));
            draw_list.PopClipRect();
        }

        const float  label_font_size = layout.pin_font_size * zoom;
        const ImVec2 text_size       = ImGui::GetFont()->CalcTextSizeA(label_font_size, FLT_MAX, 0.0f, name);
        if (label_display == Pin_label_display::column) {
            // Label column inside the node, beside the content.
            const float  column_min_x = right_edge ? (layout.width - layout.padding_right - layout.pin_column_width) : layout.padding_left;
            const ImVec2 column_min   = layout.to_screen(node_editor, ImVec2{column_min_x, center_y - (0.5f * layout.pin_font_size)});
            const ImVec2 column_max   = layout.to_screen(node_editor, ImVec2{column_min_x + layout.pin_column_width, center_y + (0.5f * layout.pin_font_size)});
            const float  text_x       = right_edge ? (column_max.x - text_size.x) : column_min.x;
            const ImVec4 clip{column_min.x, column_min.y, column_max.x, column_max.y + 1.0f};
            add_snapped_text(draw_list, label_font_size, ImVec2{text_x, pin_center.y - (0.5f * text_size.y)}, ImGui::GetColorU32(ImGuiCol_Text), name, &clip);
        } else if (label_display == Pin_label_display::overlay) {
            // Hover labels sit outside the node, past the socket, above links and other nodes.
            const float  gap    = 4.0f * zoom;
            const float  pad    = 2.0f * zoom;
            const float  extent = half_extent * zoom;
            const float  text_x = right_edge ? (pin_center.x + extent + gap) : (pin_center.x - extent - gap - text_size.x);
            const ImVec2 text_min{text_x, pin_center.y - (0.5f * text_size.y)};
            const ImVec2 text_max{text_min.x + text_size.x, text_min.y + text_size.y};
            ImDrawList& foreground = *ImGui::GetForegroundDrawList();
            foreground.PushClipRect(canvas_min, canvas_max, false);
            foreground.AddRectFilled(ImVec2{text_min.x - pad, text_min.y - pad}, ImVec2{text_max.x + pad, text_max.y + pad}, IM_COL32(20, 20, 20, 220), 3.0f * zoom);
            add_snapped_text(foreground, label_font_size, text_min, ImGui::GetColorU32(ImGuiCol_Text), name, nullptr);
            foreground.PopClipRect();
        }
    }
}

} // namespace editor
