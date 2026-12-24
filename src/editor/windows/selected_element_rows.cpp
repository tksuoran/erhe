#include "windows/selected_element_rows.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "editor_log.hpp"
#include "operations/async_raytrace_kickoff_operation.hpp"
#include "operations/corner_frame_edit.hpp"
#include "operations/live_edit.hpp"
#include "operations/operation_stack.hpp"
#include "tools/mesh_component_selection.hpp"
#include "transform/transform_tool.hpp"
#include "windows/dependency_property_rows.hpp"
#include "windows/property_editor.hpp"
#include "windows/property_row_id.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/mesh.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h> // ClearActiveID

#include <algorithm>
#include <cmath>
#include <iterator>

namespace editor {

namespace {

// Values that differ by less show as one, so that rounding of the stored vectors is not "mixed".
constexpr float c_same_value = 1.0e-5f;

[[nodiscard]] auto mixed_components(const glm::vec3& first, const GEO::vec3f& other) -> std::uint32_t
{
    return
        ((std::abs(first.x - other.x) > c_same_value) ? 1u : 0u) |
        ((std::abs(first.y - other.y) > c_same_value) ? 2u : 0u) |
        ((std::abs(first.z - other.z) > c_same_value) ? 4u : 0u);
}

void record_vector(const std::size_t first_item, const glm::vec3& value, const std::uint32_t mixed)
{
    std::string text;
    for (int c = 0; c < 3; ++c) {
        const char* const separator = (c == 0) ? "" : " ";
        if ((mixed & (1u << c)) != 0u) {
            fmt::format_to(std::back_inserter(text), "{}{}", separator, c_mixed_format);
        } else {
            fmt::format_to(std::back_inserter(text), "{}{:.6f}", separator, value[c]);
        }
    }
    erhe::imgui::set_recorded_item_value(first_item, text);
}

[[nodiscard]] auto to_text(const Frame_values_refusal refusal) -> const char*
{
    switch (refusal) {
        case Frame_values_refusal::normal:  return "Refused: a normal would be zero or not finite";
        case Frame_values_refusal::tangent: return "Refused: a tangent would be zero, not finite or along its normal";
        case Frame_values_refusal::none:
        default:                            return nullptr;
    }
}

} // anonymous namespace

Selected_element_rows::Selected_element_rows(App_context& context, App_message_bus& app_message_bus)
    : m_context{context}
{
    m_mode_subscription = app_message_bus.mesh_component_mode_changed.subscribe(
        [this](Mesh_component_mode_changed_message&) {
            m_refusal_text = nullptr;
            mark_stale();
        }
    );
    m_selection_subscription = app_message_bus.mesh_component_selection_changed.subscribe(
        [this](Mesh_component_selection_changed_message&) {
            mark_stale();
        }
    );
    m_geometry_subscription = app_message_bus.mesh_geometry_changed.subscribe(
        [this](Mesh_geometry_changed_message&) {
            mark_stale();
        }
    );
    m_frames_subscription = app_message_bus.corner_frames_edited.subscribe(
        [this](Corner_frames_edited_message&) {
            mark_stale();
        }
    );
}

void Selected_element_rows::mark_stale()
{
    m_stale = true;
}

// A scene change can end or revive an entry without a message; a component lock sends none either.
auto Selected_element_rows::are_parts_live() const -> bool
{
    const Mesh_component_selection& selection = *m_context.mesh_component_selection;
    std::size_t                     i         = 0;
    for (const Mesh_component_entry& entry : selection.get_entries()) {
        if (!selection.is_live(entry)) {
            continue;
        }
        if (i >= m_parts.size()) {
            return false;
        }
        const Part&                              part = m_parts[i];
        const std::shared_ptr<erhe::scene::Mesh> mesh = entry.mesh.lock();
        if (
            (part.primitive_index != entry.primitive_index)  ||
            (part.mesh.lock()     != mesh)                   ||
            (part.geometry.lock() != entry.geometry.lock())  ||
            (part.block           != get_component_edit_block(*mesh))
        ) {
            return false;
        }
        ++i;
    }
    return i == m_parts.size();
}

void Selected_element_rows::refresh()
{
    ERHE_PROFILE_FUNCTION();

    m_stale = false;
    m_parts.clear();
    m_summary.clear();

    const Mesh_component_selection& selection     = *m_context.mesh_component_selection;
    const Mesh_component_mode       mode          = selection.get_mode();
    std::size_t                     corner_count  = 0;
    std::size_t                     element_count = 0;
    std::size_t                     mesh_count    = 0;
    std::size_t                     value_count   = 0;
    std::size_t                     refused_count = 0;
    const erhe::scene::Mesh*        last_mesh     = nullptr;
    std::uint64_t            corner_key    = 0;
    m_editable = false;

    for (const Mesh_component_entry& entry : selection.get_entries()) {
        if (!selection.is_live(entry)) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Mesh>        mesh     = entry.mesh.lock();
        const std::shared_ptr<erhe::geometry::Geometry> geometry = entry.geometry.lock();
        Part& part = m_parts.emplace_back();
        part.mesh            = mesh;
        part.primitive_index = entry.primitive_index;
        part.geometry        = geometry;
        part.block           = get_component_edit_block(*mesh);
        if (!geometry->has_connectivity()) {
            continue;
        }
        selection.get_selected_corners(entry, m_corner_scratch);
        if (m_corner_scratch.empty()) {
            continue;
        }
        const GEO::Mesh& geo_mesh = geometry->get_mesh();
        corner_count += m_corner_scratch.size();
        corner_key = combine_property_row_scope(corner_key, mesh->get_id());
        for (const GEO::index_t corner : m_corner_scratch) {
            corner_key = combine_property_row_scope(corner_key, corner);
        }
        if (mesh.get() != last_mesh) {
            last_mesh = mesh.get();
            ++mesh_count;
        }
        switch (mode) {
            case Mesh_component_mode::vertex: element_count += entry.vertices.size(); break;
            case Mesh_component_mode::edge:   element_count += entry.edges.size();    break;
            case Mesh_component_mode::face:   element_count += entry.facets.size();   break;
            default: {
                m_vertex_scratch.clear();
                for (const GEO::index_t corner : m_corner_scratch) {
                    m_vertex_scratch.push_back(geo_mesh.facet_corners.vertex(corner));
                }
                std::sort(m_vertex_scratch.begin(), m_vertex_scratch.end());
                element_count += static_cast<std::size_t>(std::unique(m_vertex_scratch.begin(), m_vertex_scratch.end()) - m_vertex_scratch.begin());
                break;
            }
        }
        if (!get_corner_frame_edit_refusal(*mesh, entry.primitive_index).empty()) {
            refused_count += m_corner_scratch.size();
            continue;
        }
        const erhe::primitive::Primitive_render_shape& render_shape = *mesh->get_primitives()[entry.primitive_index].primitive->render_shape;
        if (render_shape.is_base_deferred()) {
            request_deferred_base_build(m_context, mesh, Deferred_base_build::full); // an edit leaves such a mesh out
        }
        m_editable = true;
    }

    // The values are those of the corners an edit reaches; with none, of all of them, shown read only.
    for (const Mesh_component_entry& entry : selection.get_entries()) {
        if (!selection.is_live(entry) || !entry.geometry.lock()->has_connectivity()) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Mesh> mesh = entry.mesh.lock();
        selection.get_selected_corners(entry, m_corner_scratch);
        if (m_corner_scratch.empty() || (m_editable && !get_corner_frame_edit_refusal(*mesh, entry.primitive_index).empty())) {
            continue;
        }
        const erhe::geometry::Geometry&    geometry     = *entry.geometry.lock();
        const erhe::geometry::Normal_style normal_style = mesh->get_primitives()[entry.primitive_index].primitive->render_shape->get_normal_style();
        for (const GEO::index_t corner : m_corner_scratch) {
            const erhe::geometry::Corner_frame frame = erhe::geometry::resolve_corner_frame(geometry, corner, normal_style);
            if (value_count == 0) {
                m_normal           = Shown_vector{.value = glm::vec3{frame.normal.x,  frame.normal.y,  frame.normal.z}};
                m_tangent          = Shown_vector{.value = glm::vec3{frame.tangent.x, frame.tangent.y, frame.tangent.z}};
                m_handedness       = frame.handedness;
                m_handedness_mixed = false;
            } else {
                m_normal .mixed    |= mixed_components(m_normal .value, frame.normal);
                m_tangent.mixed    |= mixed_components(m_tangent.value, frame.tangent);
                m_handedness_mixed  = m_handedness_mixed || (frame.handedness != m_handedness);
            }
            ++value_count;
        }
    }

    m_corner_count = corner_count;
    // A refusal is about these corners; a cancelled edit also announces a selection change that keeps them.
    if (corner_key != m_corner_key) {
        m_corner_key   = corner_key;
        m_refusal_text = nullptr;
    }
    const char* const element_name =
        (mode == Mesh_component_mode::edge) ? "edge" :
        (mode == Mesh_component_mode::face) ? "face" : "point";
    fmt::format_to(std::back_inserter(m_summary), "{} of {} {}{}", corner_count, element_count, element_name, (element_count == 1) ? "" : "s");
    if (mesh_count > 1) {
        fmt::format_to(std::back_inserter(m_summary), " in {} meshes", mesh_count);
    }
    if (refused_count > 0) {
        fmt::format_to(std::back_inserter(m_summary), ", {} not editable", refused_count);
    }
}

void Selected_element_rows::add_rows(Property_editor& editor, const float indent)
{
    ERHE_PROFILE_FUNCTION();

    const Mesh_component_selection* const selection = m_context.mesh_component_selection;
    if ((selection == nullptr) || (m_context.transform_tool == nullptr)) {
        return;
    }
    // Escape first: ImGui has deactivated the widget by now, which would commit.
    if ((m_field != Field::none) && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        m_escape_frame = ImGui::GetFrameCount();
        cancel_edit();
        ImGui::ClearActiveID();
    }
    // Ended by the transform tool: a selection or mode change, a removed item, MCP cancel_component_edit.
    if ((m_field != Field::none) && !m_context.transform_tool->is_frame_value_edit_active(m_serial)) {
        drop_edit();
        ImGui::ClearActiveID();
    }
    if (!is_mesh_component_mode(selection->get_mode())) {
        m_parts.clear();
        m_stale = true;
        return;
    }
    if (m_stale || !are_parts_live()) {
        refresh();
    }
    if (m_corner_count == 0) {
        return;
    }

    editor.push_group(Property_row_id::properties_selected_elements, "Selected Elements", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Framed, indent);
    editor.add_entry(Property_row_id::properties_selected_corners, "Corners", [this]() { summary_row(); });
    editor.add_entry(Property_row_id::properties_selected_normal, "Normal", [this]() { vector_row(Field::normal); }, "Normal of the selected corners, in the mesh's space");
    editor.add_entry(Property_row_id::properties_selected_tangent, "Tangent", [this]() { vector_row(Field::tangent); }, "Tangent of the selected corners, in the mesh's space");
    editor.add_entry(Property_row_id::properties_selected_handedness, "Handedness", [this]() { handedness_row(); }, "The sign of the bitangent: cross(normal, tangent) times this");
    if (m_refusal_text != nullptr) {
        editor.add_entry(Property_row_id::properties_selected_refusal, "Problem", [this]() { refusal_row(); });
    }
    editor.pop_group();
}

void Selected_element_rows::summary_row()
{
    erhe::imgui::recorded_text(m_summary, erhe::imgui::Recorded_text_name::widget_and_text);
}

void Selected_element_rows::refusal_row()
{
    if (m_refusal_text == nullptr) {
        return;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{1.0f, 0.45f, 0.35f, 1.0f});
    ImGui::PushTextWrapPos(0.0f);
    erhe::imgui::recorded_text(m_refusal_text, erhe::imgui::Recorded_text_name::widget_and_text);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

void Selected_element_rows::vector_row(const Field field)
{
    const bool          is_edited = (m_field == field);
    const Shown_vector& shown     = (field == Field::normal) ? m_normal : m_tangent;
    if (is_edited) {
        m_seen_frame = ImGui::GetFrameCount();
    }
    // While the row is edited it holds what was typed or dragged, not the normalized result.
    glm::vec3     value = is_edited ? m_held : shown.value;
    std::uint32_t mixed = shown.mixed;
    if (is_edited) {
        mixed = m_begin.mixed & ~get_edited_components();
    }

    const bool        naming     = erhe::imgui::is_item_recording();
    const std::size_t first_item = naming ? erhe::imgui::get_recorded_item_count() : 0;
    ImGui::BeginDisabled(!m_editable || (m_context.operation_stack->get_play_hold() == Play_hold::playing));
    const glm::vec3 before  = value;
    std::uint32_t   entered = 0;
    const bool is_changed = drag_components(ImGuiDataType_Float, &value.x, 3, mixed, 0.01f, nullptr, nullptr, "%.3f", 0u, &entered);
    for (int c = 0; c < 3; ++c) {
        entered |= (value[c] != before[c]) ? (1u << c) : 0u;
    }
    entered &= mixed; // elsewhere the same value is no edit
    const bool changed = is_changed || (entered != 0u);
    ImGui::EndDisabled();
    const bool active = ImGui::IsItemActive();
    if (naming) {
        record_vector(first_item, value, mixed);
    }

    if (m_ignored_field == field) {
        if (!active) {
            m_ignored_field = Field::none;
        }
        return;
    }
    if (changed && (m_escape_frame != ImGui::GetFrameCount())) {
        if (m_field != field) {
            end_edit(); // another row's
            if (!begin_edit()) {
                return;
            }
            m_field      = field;
            m_begin      = shown;
            m_entered    = 0;
            m_seen_frame = ImGui::GetFrameCount();
        }
        m_held     = value;
        m_entered |= entered;
        Frame_values        values{};
        const std::uint32_t mask = get_edited_components();
        if (field == Field::normal) {
            values.normal      = m_held;
            values.normal_mask = mask;
        } else {
            values.tangent      = m_held;
            values.tangent_mask = mask;
        }
        apply(values);
    }
    // The row stays active while Tab moves between its components: one edit, normalized as a whole.
    if ((m_field == field) && !active) {
        end_edit();
    }
}

void Selected_element_rows::handedness_row()
{
    const bool        naming     = erhe::imgui::is_item_recording();
    const std::size_t first_item = naming ? erhe::imgui::get_recorded_item_count() : 0;
    const char* const preview    = m_handedness_mixed ? c_mixed_format : ((m_handedness < 0.0f) ? "-1" : "+1");
    float             chosen     = 0.0f;

    ImGui::BeginDisabled(!m_editable || (m_context.operation_stack->get_play_hold() == Play_hold::playing));
    if (m_handedness_mixed) {
        ImGui::PushStyleColor(ImGuiCol_FrameBg, c_mixed_frame_color);
    }
    const bool open = ImGui::BeginCombo("##", preview);
    if (naming) {
        erhe::imgui::set_recorded_item_value(first_item, preview);
    }
    if (open) {
        if (ImGui::Selectable("+1")) {
            chosen = 1.0f;
        }
        if (ImGui::Selectable("-1")) {
            chosen = -1.0f;
        }
        ImGui::EndCombo();
    }
    if (m_handedness_mixed) {
        ImGui::PopStyleColor();
    }
    ImGui::EndDisabled();

    if (chosen != 0.0f) {
        end_edit();
        if (begin_edit()) {
            apply(Frame_values{.handedness = chosen});
            m_context.transform_tool->commit_component_edit(); // a value every corner has records nothing
        }
    }
}

auto Selected_element_rows::get_edited_components() const -> std::uint32_t
{
    std::uint32_t mask = m_entered;
    for (int c = 0; c < 3; ++c) {
        mask |= (m_held[c] != m_begin.value[c]) ? (1u << c) : 0u;
    }
    return mask;
}

auto Selected_element_rows::begin_edit() -> bool
{
    m_refusal      = Frame_values_refusal::none;
    m_refusal_text = nullptr;
    m_serial       = m_context.transform_tool->begin_frame_value_edit();
    return m_serial != 0;
}

void Selected_element_rows::apply(const Frame_values& values)
{
    m_refusal      = m_context.transform_tool->apply_frame_values(values);
    m_refusal_text = to_text(m_refusal);
}

void Selected_element_rows::end_edit()
{
    if (m_field == Field::none) {
        return;
    }
    if (m_refusal != Frame_values_refusal::none) {
        log_trs_tool->info("Frame values {}", to_text(m_refusal));
    }
    if (m_context.transform_tool->is_frame_value_edit_active(m_serial)) {
        m_context.transform_tool->commit_component_edit(); // a refused edit has nothing to commit and is taken back
    }
    m_field = Field::none;
}

void Selected_element_rows::cancel_edit()
{
    if ((m_field != Field::none) && m_context.transform_tool->is_frame_value_edit_active(m_serial)) {
        m_context.transform_tool->cancel_component_edit();
    }
    drop_edit();
}

void Selected_element_rows::drop_edit()
{
    m_ignored_field = m_field;
    m_field         = Field::none;
    m_refusal       = Frame_values_refusal::none;
    m_refusal_text  = nullptr;
}

void Selected_element_rows::end_lost_edit()
{
    if ((m_field != Field::none) && (m_seen_frame != ImGui::GetFrameCount())) {
        cancel_edit();
        m_ignored_field = Field::none;
    }
}

void Selected_element_rows::abandon_edit()
{
    cancel_edit();
    m_ignored_field = Field::none;
}

} // namespace editor
