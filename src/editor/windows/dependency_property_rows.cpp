#include "windows/dependency_property_rows.hpp"

#include "erhe_item/scope.hpp"
#include "windows/attached_property_listing.hpp"
#include "windows/item_reference.hpp"
#include "windows/property_editor.hpp"
#include "windows/property_origin.hpp"

#include "animation/animation_keying.hpp"
#include "animation/scene_animation.hpp"
#include "animation/animation_window.hpp"
#include "animation/pose_adoption.hpp"
#include "app_context.hpp"
#include "app_settings.hpp"
#include "brushes/brush_placement.hpp"
#include "content_library/content_library.hpp"
#include "editor_log.hpp"
#include "level/kit_layout.hpp"
#include "level/kit_piece.hpp"
#include "level/level_kits.hpp"
#include "operations/compound_operation.hpp"
#include "operations/operation_stack.hpp"
#include "operations/play_gate_scope.hpp"
#include "operations/pose_adoption_operation.hpp"
#include "operations/property_set_operation.hpp"
#include "operations/style_set_operation.hpp"
#include "scene/item_lookup.hpp"
#include "scene/scene_root.hpp"
#include "tools/clipboard.hpp"

#include "erhe_defer/defer.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_item/item.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_property/enum_info.hpp"
#include "erhe_property/expression.hpp"
#include "erhe_property/property_metadata.hpp"
#include "erhe_property/property_set.hpp"
#include "erhe_property/property_style.hpp"
#include "erhe_property/property_string.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_edit.hpp"
#include "erhe_scene/node.hpp"

#include <fmt/format.h>
#include <glm/gtc/quaternion.hpp>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h> // ImGuiItemFlags_MixedValue (mixed checkbox), the text input state
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <unordered_map>
#include <cctype>
#include <cmath>
#include <string_view>

namespace editor {

using erhe::property::Dependency_property;
using erhe::property::Property_metadata;
using erhe::property::Property_type;
using erhe::property::Property_object_ui;
using erhe::property::Property_ui;
using erhe::property::Property_value;
using erhe::property::Value_source;

namespace {

// Label hue per value source (D12). A member-backed (bridged, D18)
// property always reports Value_source::local, so it gets its own hue.
[[nodiscard]] auto label_color(const Value_source source, const bool bridged) -> uint32_t
{
    if (bridged) {
        return IM_COL32(200, 224, 255, 255); // blue: member-backed
    }
    switch (source) {
        case Value_source::default_value: return IM_COL32(205, 205, 205, 255); // gray: the metadata default
        case Value_source::local:         return IM_COL32(190, 235, 190, 255); // green: set on this object
        case Value_source::expression:    return IM_COL32(170, 240, 240, 255); // cyan: driven by a formula
        case Value_source::style:         return IM_COL32(255, 225, 170, 255); // orange: from the style
        case Value_source::inherited:     return IM_COL32(225, 195, 255, 255); // purple: from an ancestor
        case Value_source::computed:      return IM_COL32(165, 165, 165, 255); // dim gray: computed, read-only
        case Value_source::reference:     return IM_COL32(255, 190, 215, 255); // pink: from the reference counterpart (D33)
        case Value_source::animated:      return IM_COL32(250, 250, 160, 255); // yellow: a playback pose (D5)
    }
    return IM_COL32(255, 255, 255, 255);
}

// Mixed values across a multi-selection are tracked per component: bit c
// of the mask is set when the items disagree on component c. A scalar,
// string, enumeration, object or quaternion value is one component.
[[nodiscard]] auto component_count(const Property_type type) -> int
{
    switch (type) {
        case Property_type::vec2:  return 2;
        case Property_type::ivec2: return 2;
        case Property_type::vec3:  return 3;
        case Property_type::ivec3: return 3;
        case Property_type::vec4:  return 4;
        case Property_type::ivec4: return 4;
        default:                   return 1;
    }
}

template <typename V>
[[nodiscard]] auto vector_mixed_mask(const V& first, const V& other) -> uint32_t
{
    uint32_t mask = 0;
    for (int c = 0; c < V::length(); ++c) {
        if (!(first[c] == other[c])) {
            mask |= (1u << c);
        }
    }
    return mask;
}

// The mixed mask of an array row whose items do not even agree on the
// number of elements: no element of it lines up, so the row stays the
// read-only summary. The per-element masks never reach this value, as the
// row draws at most c_max_array_elements fields.
constexpr uint32_t c_array_size_mismatch = 0xffffffffu;
constexpr std::size_t c_max_array_elements = 16;

template <typename T>
[[nodiscard]] auto array_mixed_mask(const std::vector<T>& first, const std::vector<T>& other) -> uint32_t
{
    if (first.size() != other.size()) {
        return c_array_size_mismatch;
    }
    uint32_t mask = 0u;
    for (std::size_t k = 0, end = std::min(first.size(), c_max_array_elements); k < end; ++k) {
        if (!(first[k] == other[k])) {
            mask |= (1u << k);
        }
    }
    return mask;
}

[[nodiscard]] auto mixed_mask(const Property_value& first, const Property_value& other) -> uint32_t
{
    if (first.index() != other.index()) {
        return 1u;
    }
    switch (static_cast<Property_type>(first.index())) {
        case Property_type::float_array: return array_mixed_mask(std::get<std::vector<float>>(first), std::get<std::vector<float>>(other));
        case Property_type::int_array:   return array_mixed_mask(std::get<std::vector<int  >>(first), std::get<std::vector<int  >>(other));
        case Property_type::string_array: return array_mixed_mask(std::get<std::vector<std::string>>(first), std::get<std::vector<std::string>>(other));
        case Property_type::vec2:  return vector_mixed_mask(std::get<glm::vec2 >(first), std::get<glm::vec2 >(other));
        case Property_type::vec3:  return vector_mixed_mask(std::get<glm::vec3 >(first), std::get<glm::vec3 >(other));
        case Property_type::vec4:  return vector_mixed_mask(std::get<glm::vec4 >(first), std::get<glm::vec4 >(other));
        case Property_type::ivec2: return vector_mixed_mask(std::get<glm::ivec2>(first), std::get<glm::ivec2>(other));
        case Property_type::ivec3: return vector_mixed_mask(std::get<glm::ivec3>(first), std::get<glm::ivec3>(other));
        case Property_type::ivec4: return vector_mixed_mask(std::get<glm::ivec4>(first), std::get<glm::ivec4>(other));
        default:                   return (first == other) ? 0u : 1u;
    }
}

// The value item i receives when the widget turned `original` (the first
// item's value) into `edited`: the components the user changed, over the
// item's own value for the rest - so adjusting one component of a mixed
// vector leaves the other components of every item alone.
template <typename V>
[[nodiscard]] auto merge_vector_components(const V& item, const V& original, const V& edited, const uint32_t entered) -> V
{
    V result = item;
    for (int c = 0; c < V::length(); ++c) {
        if (!(edited[c] == original[c]) || ((entered & (1u << c)) != 0u)) {
            result[c] = edited[c];
        }
    }
    return result;
}

// The array counterpart of merge_vector_components (D34): the whole list is
// the value, so lists of different lengths across the selection take the
// edited list as a whole; lists of the same length take only the elements
// the user moved.
template <typename T>
[[nodiscard]] auto merge_array_elements(const std::vector<T>& item, const std::vector<T>& original, const std::vector<T>& edited, const uint32_t entered) -> std::vector<T>
{
    if ((item.size() != original.size()) || (original.size() != edited.size())) {
        return edited;
    }
    std::vector<T> result = item;
    for (std::size_t k = 0, end = result.size(); k < end; ++k) {
        if (!(edited[k] == original[k]) || ((k < 32) && ((entered & (1u << k)) != 0u))) {
            result[k] = edited[k];
        }
    }
    return result;
}

// `entered`: the components a typed value was committed for, which can be the first item's own.
[[nodiscard]] auto merge_components(const Property_value& item, const Property_value& original, const Property_value& edited, const uint32_t entered) -> Property_value
{
    if ((item.index() != edited.index()) || (original.index() != edited.index())) {
        return edited;
    }
    switch (static_cast<Property_type>(edited.index())) {
        case Property_type::vec2:  return merge_vector_components(std::get<glm::vec2 >(item), std::get<glm::vec2 >(original), std::get<glm::vec2 >(edited), entered);
        case Property_type::vec3:  return merge_vector_components(std::get<glm::vec3 >(item), std::get<glm::vec3 >(original), std::get<glm::vec3 >(edited), entered);
        case Property_type::vec4:  return merge_vector_components(std::get<glm::vec4 >(item), std::get<glm::vec4 >(original), std::get<glm::vec4 >(edited), entered);
        case Property_type::ivec2: return merge_vector_components(std::get<glm::ivec2>(item), std::get<glm::ivec2>(original), std::get<glm::ivec2>(edited), entered);
        case Property_type::ivec3: return merge_vector_components(std::get<glm::ivec3>(item), std::get<glm::ivec3>(original), std::get<glm::ivec3>(edited), entered);
        case Property_type::ivec4: return merge_vector_components(std::get<glm::ivec4>(item), std::get<glm::ivec4>(original), std::get<glm::ivec4>(edited), entered);
        case Property_type::float_array: return Property_value{merge_array_elements(std::get<std::vector<float>>(item), std::get<std::vector<float>>(original), std::get<std::vector<float>>(edited), entered)};
        case Property_type::int_array:   return Property_value{merge_array_elements(std::get<std::vector<int  >>(item), std::get<std::vector<int  >>(original), std::get<std::vector<int  >>(edited), entered)};
        case Property_type::string_array: return Property_value{merge_array_elements(std::get<std::vector<std::string>>(item), std::get<std::vector<std::string>>(original), std::get<std::vector<std::string>>(edited), entered)};
        default:                   return edited;
    }
}

[[nodiscard]] auto array_element_count(const Property_value& value) -> std::size_t
{
    switch (erhe::property::type_of(value)) {
        case Property_type::float_array:  return std::get<std::vector<float>      >(value).size();
        case Property_type::int_array:    return std::get<std::vector<int>        >(value).size();
        case Property_type::string_array: return std::get<std::vector<std::string>>(value).size();
        default:                          return 0;
    }
}

template <typename T>
[[nodiscard]] auto array_head(const Property_value& value, const std::size_t shown) -> Property_value
{
    const std::vector<T>& v = std::get<std::vector<T>>(value);
    return Property_value{std::vector<T>{v.begin(), v.begin() + static_cast<std::ptrdiff_t>(shown)}};
}

// What an array row shows (M6): how many values the array holds, then the
// first few of them in the D16 text form, so a long primvar stays one line.
[[nodiscard]] auto array_summary(const Property_value& value) -> std::string
{
    constexpr std::size_t max_shown = 4;
    const std::size_t count = array_element_count(value);
    std::string text = std::to_string(count) + ((count == 1) ? " value" : " values");
    if (count == 0) {
        return text;
    }
    const std::size_t shown = std::min(count, max_shown);
    const Property_type  type = erhe::property::type_of(value);
    const Property_value head =
        (type == Property_type::float_array)  ? array_head<float>      (value, shown) :
        (type == Property_type::int_array)    ? array_head<int>        (value, shown) :
                                                array_head<std::string>(value, shown);
    text += ": " + erhe::property::to_string(head);
    if (shown < count) {
        text += " ...";
    }
    return text;
}

// Tells whether a drag or slider widget commits typed text in this frame. Made right before the widget, under its ID stack.
class Text_commit
{
public:
    Text_commit()
        : m_id           {ImGui::GetID("##")}
        , m_is_active    {ImGui::TempInputIsActive(m_id)}
        , m_is_left      {ImGui::GetCurrentContext()->InputTextDeactivatedState.ID == m_id} // edited, then Tab or a click elsewhere
        , m_text         {ImGui::GetInputTextState(m_id)}
        , m_was_edited   {(m_text != nullptr) && m_text->EditedBefore} // Enter clears it
    {
    }

    // After the widget.
    [[nodiscard]] auto is_committed() const -> bool
    {
        const bool is_validated = (m_text != nullptr) && m_text->ValidatedThisFrame && (m_was_edited || m_text->EditedThisFrame);
        return m_is_active && (m_is_left || is_validated);
    }

private:
    ImGuiID                    m_id;
    bool                       m_is_active;
    bool                       m_is_left;
    const ImGuiInputTextState* m_text;
    bool                       m_was_edited;
};

} // anonymous namespace

auto drag_components(
    const ImGuiDataType data_type,
    void* const         values,
    const int           count,
    const uint32_t      mixed,
    const float         speed,
    const void* const   min,
    const void* const   max,
    const char* const   format,
    const uint32_t      linked,
    uint32_t* const     entered
) -> bool
{
    const std::size_t stride  = (data_type == ImGuiDataType_Float) ? sizeof(float) : sizeof(int);
    const float       spacing = ImGui::GetStyle().ItemInnerSpacing.x;
    const float       width   = std::max(1.0f, (ImGui::CalcItemWidth() - spacing * static_cast<float>(count - 1)) / static_cast<float>(count));
    bool changed = false;
    ImGui::BeginGroup(); // one item for the caller's IsItemActivated / IsItemDeactivatedAfterEdit, as DragScalarN
    ImGui::PushID("components");
    for (int c = 0; c < count; ++c) {
        if (c > 0) {
            ImGui::SameLine(0.0f, spacing);
        }
        const bool component_mixed = ((mixed & (1u << c)) != 0u);
        if (component_mixed) {
            ImGui::PushStyleColor(ImGuiCol_FrameBg, c_mixed_frame_color);
        }
        ImGui::PushID(c);
        ImGui::SetNextItemWidth(width);
        void* const value = static_cast<char*>(values) + (static_cast<std::size_t>(c) * stride);
        const Text_commit text_commit;
        ImGui::BeginDisabled((linked & (1u << c)) != 0u);
        changed = ImGui::DragScalar("##", data_type, value, speed, min, max, component_mixed ? c_mixed_format : format) || changed;
        if ((entered != nullptr) && text_commit.is_committed()) {
            *entered |= (1u << c);
        }
        ImGui::EndDisabled();
        if (component_mixed && ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Mixed values across the selection; editing sets this component on every item");
        }
        ImGui::PopID();
        if (component_mixed) {
            ImGui::PopStyleColor();
        }
    }
    ImGui::PopID();
    ImGui::EndGroup();
    return changed;
}

namespace {

// One drag field per array element (D34), wrapped into lines of four so a
// list of up to c_max_array_elements stays readable, all in one group so
// the caller's IsItemActivated / IsItemDeactivatedAfterEdit see the whole
// list as one edit session.
[[nodiscard]] auto drag_array_elements(
    const ImGuiDataType data_type,
    void* const         values,
    const int           count,
    const uint32_t      mixed,
    const float         speed,
    const void* const   min,
    const void* const   max,
    const char* const   format,
    uint32_t&           entered
) -> bool
{
    constexpr int     per_line = 4;
    const std::size_t stride   = (data_type == ImGuiDataType_Float) ? sizeof(float) : sizeof(int);
    const float       spacing  = ImGui::GetStyle().ItemInnerSpacing.x;
    const int         columns  = std::min(count, per_line);
    const float       width    = std::max(1.0f, (ImGui::CalcItemWidth() - (spacing * static_cast<float>(columns - 1))) / static_cast<float>(columns));
    bool changed = false;
    ImGui::BeginGroup();
    ImGui::PushID("elements");
    for (int k = 0; k < count; ++k) {
        if ((k % per_line) != 0) {
            ImGui::SameLine(0.0f, spacing);
        }
        const bool element_mixed = ((mixed & (1u << k)) != 0u);
        if (element_mixed) {
            ImGui::PushStyleColor(ImGuiCol_FrameBg, c_mixed_frame_color);
        }
        ImGui::PushID(k);
        ImGui::SetNextItemWidth(width);
        void* const value = static_cast<char*>(values) + (static_cast<std::size_t>(k) * stride);
        const Text_commit text_commit;
        changed = ImGui::DragScalar("##", data_type, value, speed, min, max, element_mixed ? c_mixed_format : format) || changed;
        if ((k < 32) && text_commit.is_committed()) {
            entered |= (1u << k);
        }
        if (element_mixed && ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Mixed values across the selection; editing sets this element on every item");
        }
        ImGui::PopID();
        if (element_mixed) {
            ImGui::PopStyleColor();
        }
    }
    ImGui::PopID();
    ImGui::EndGroup();
    return changed;
}

void lower_ascii_into(const std::string_view text, std::string& out)
{
    out.clear();
    for (const char c : text) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
}

} // anonymous namespace

Dependency_property_rows::Dependency_property_rows(App_context& context)
    : m_context{context}
{
}

void Dependency_property_rows::add_rows(Property_editor& editor, const std::vector<std::shared_ptr<erhe::Item_base>>& items)
{
    std::vector<std::shared_ptr<erhe::Item_base>> snapshot;
    for (const std::shared_ptr<erhe::Item_base>& item : items) {
        if (item) {
            snapshot.push_back(item);
        }
    }
    m_items = std::make_shared<const std::vector<std::shared_ptr<erhe::Item_base>>>(std::move(snapshot));
    m_sub_object.reset();
    ERHE_DEFER( m_items.reset(); ); // the snapshot lives in the row lambdas, not in this object (scene-close leak class)
    if (m_items->empty()) {
        return;
    }
    draw_rows(editor, Property_row_headers::shown);
}

void Dependency_property_rows::add_sub_object_rows(
    Property_editor&                        editor,
    const std::shared_ptr<erhe::Item_base>& item,
    const std::size_t                       sub_object,
    const Property_row_headers              headers
)
{
    if (!item || (item->get_property_sub_object(sub_object) == nullptr)) {
        return;
    }
    m_items      = std::make_shared<const std::vector<std::shared_ptr<erhe::Item_base>>>(std::vector<std::shared_ptr<erhe::Item_base>>{item});
    m_sub_object = sub_object;
    ERHE_DEFER( m_items.reset(); );
    draw_rows(editor, headers);
}

auto Dependency_property_rows::target(const std::size_t i) const -> erhe::property::Dependency_object*
{
    erhe::Item_base& item = *(*m_items)[i];
    return m_sub_object.has_value() ? item.get_property_sub_object(m_sub_object.value()) : &item;
}

void Dependency_property_rows::draw_rows(Property_editor& editor, const Property_row_headers headers)
{
    m_play_hold = m_context.operation_stack->get_play_hold(); // the rows are drawn disabled while a scene plays
    // Properties common to every selected item's type, in the first item's
    // registration order.
    const erhe::property::Property_registry& registry = erhe::property::Property_registry::get();
    const erhe::property::Owner_type owner_type = target(0)->get_property_owner_type();
    if (m_properties_scratch.size() <= m_draw_depth) {
        m_properties_scratch.resize(m_draw_depth + 1);
    }
    std::vector<const Dependency_property*>& properties = m_properties_scratch[m_draw_depth];
    const erhe::property::Property_list object_properties = registry.get_properties_of_object(owner_type);
    properties.assign(object_properties->begin(), object_properties->end());
    for (std::size_t i = 1; i < m_items->size(); ++i) {
        const erhe::property::Owner_type object_type = target(i)->get_property_owner_type();
        if (object_type == owner_type) {
            continue;
        }
        std::erase_if(
            properties,
            [&registry, object_type](const Dependency_property* property) {
                return registry.find_for_object(object_type, property->get_name()) != property;
            }
        );
    }
    if (!m_context.developer_mode) {
        std::erase_if(properties, [owner_type](const Dependency_property* property) { return property->get_metadata(owner_type).ui.developer_only; });
    }
    // Conditional rows (Property_ui::visible_when): shown while the
    // predicate holds for every selected item.
    std::erase_if(
        properties,
        [this, owner_type](const Dependency_property* property) {
            const Property_ui::Visible_when& visible_when = property->get_metadata(owner_type).ui.visible_when;
            if (!visible_when) {
                return false;
            }
            for (std::size_t i = 0; i < m_items->size(); ++i) {
                if (!visible_when(*target(i))) {
                    return true;
                }
            }
            return false;
        }
    );
    // Attached properties (R7): listed when the D12 listing rule
    // (is_extra_property_listed, which includes the holder-type check)
    // holds for every selected item; the first item's type seeds the
    // candidates, the per-item rule filters the rest.
    const auto add_extra_property = [this, &properties, owner_type](const Dependency_property& property) {
        if (!m_context.developer_mode && property.get_metadata(owner_type).ui.developer_only) {
            return;
        }
        for (std::size_t i = 0; i < m_items->size(); ++i) {
            if (!is_extra_property_listed(*target(i), property)) {
                return;
            }
        }
        properties.push_back(&property);
    };
    const erhe::property::Property_list attached_properties = registry.get_attached_properties_of(owner_type);
    for (const Dependency_property* const property : *attached_properties) {
        add_extra_property(*property);
    }
    // Secondary properties (D30, a content-library folder's category
    // properties): listed when every selected item holds a local value.
    const erhe::property::Property_list secondary_properties = registry.get_secondary_properties(*target(0));
    for (const Dependency_property* const property : *secondary_properties) {
        add_extra_property(*property);
    }
    // Ungrouped rows first, then each group in order of first appearance.
    for (const Dependency_property* property : properties) {
        if (property->get_metadata(owner_type).ui.group.empty() || (headers != Property_row_headers::shown)) {
            row(editor, *property, headers);
        }
    }
    if (headers != Property_row_headers::shown) {
        return;
    }
    // The groups in the user's persisted order (Property_group_states): a
    // group seen for the first time joins the order where it first appears.
    // The property groups first, then the hand-written groups that apply.
    if (m_groups_scratch.size() <= m_draw_depth) {
        m_groups_scratch.resize(m_draw_depth + 1);
    }
    std::vector<std::string_view>& groups = m_groups_scratch[m_draw_depth];
    groups.clear();
    for (const Dependency_property* property : properties) {
        const std::string_view group = property->get_metadata(owner_type).ui.group;
        if (group.empty() || (std::find(groups.begin(), groups.end(), group) != groups.end())) {
            continue;
        }
        groups.push_back(group);
    }
    if (!m_sub_object.has_value()) { // hand-written groups address items, not sub-objects
        for (const Property_group_rows& group_rows : m_group_rows) {
            if (!group_rows.applies || (std::find(groups.begin(), groups.end(), group_rows.group) != groups.end())) {
                continue;
            }
            if (group_rows.applies(*m_items)) {
                groups.push_back(group_rows.group);
            }
        }
    }
    Property_group_states& group_states = m_context.app_settings->property_group_states;
    group_states.order(groups);
    for (const std::string_view group : groups) {
        uint16_t group_id = 0;
        for (const Dependency_property* grouped : properties) {
            const Property_ui& ui = grouped->get_metadata(owner_type).ui;
            if (ui.group == group) {
                group_id = ui.group_id;
                break;
            }
        }
        if (group_id == 0) {
            for (const Property_group_rows& group_rows : m_group_rows) {
                if (group_rows.group == group) {
                    group_id = group_rows.group_id;
                    break;
                }
            }
        }
        editor.push_group(Property_row_key{Property_row_key::Kind::property_group, group_id}, std::string{group}, editor.get_group_indent(), group_states);
        for (const Dependency_property* grouped : properties) {
            if (grouped->get_metadata(owner_type).ui.group == group) {
                row(editor, *grouped, headers);
            }
        }
        if (!m_sub_object.has_value()) {
            for (const Property_group_rows& group_rows : m_group_rows) {
                if (group_rows.group != group) {
                    continue;
                }
                // The rows may draw a sub-object's rows through this object
                // (add_sub_object_rows), which rebinds m_items / m_sub_object
                // and clears them on return: keep this call's binding.
                const std::shared_ptr<const std::vector<std::shared_ptr<erhe::Item_base>>> items = m_items;
                ++m_draw_depth;
                group_rows.add_rows(editor, *items);
                --m_draw_depth;
                m_items = items;
                m_sub_object.reset();
            }
        }
        editor.pop_group();
    }
    if (!m_sub_object.has_value()) { // a sub-object (D29) has no attached properties
        add_property_row(editor);
    }
}

void Dependency_property_rows::add_property_row(Property_editor& editor)
{
    editor.add_entry(
        Property_row_id::add_property,
        "Add Property",
        [this, items = m_items]() {
            m_items = items; // this row's items, bound for this lambda only
            m_sub_object.reset();
            ERHE_DEFER( m_items.reset(); );
            ImGui::PushID(static_cast<int>(m_items->front()->get_id()));
            ERHE_DEFER( ImGui::PopID(); );

            // Candidates (R1, R5): the union over the items, sorted by owner
            // type so the picker can group them, registry order within.
            const Developer_mode developer_mode = m_context.developer_mode ? Developer_mode::shown : Developer_mode::hidden;
            m_add_candidates.clear();
            collect_addable_properties(*target(0), developer_mode, m_add_candidates);
            for (std::size_t i = 1; i < m_items->size(); ++i) {
                m_add_scratch.clear();
                collect_addable_properties(*target(i), developer_mode, m_add_scratch);
                for (const Dependency_property* candidate : m_add_scratch) {
                    if (std::find(m_add_candidates.begin(), m_add_candidates.end(), candidate) == m_add_candidates.end()) {
                        m_add_candidates.push_back(candidate);
                    }
                }
            }
            // A `Scope` offers the classes of the prims below it first: a
            // Materials scope lists `Material.*` above every other class
            // (doc/editor/content_library_folders.md D8).
            m_add_preferred_owner_types.clear();
            if (m_items->size() == 1) {
                const std::shared_ptr<erhe::Scope> scope = std::dynamic_pointer_cast<erhe::Scope>(m_items->front());
                if (scope) {
                    const std::function<void(const erhe::Hierarchy&)> collect_owner_types =
                        [this, &collect_owner_types](const erhe::Hierarchy& prim) -> void {
                            for (const std::shared_ptr<erhe::Hierarchy>& child : prim.get_children()) {
                                const erhe::property::Owner_type owner_type = child->get_property_owner_type();
                                if (
                                    std::find(m_add_preferred_owner_types.begin(), m_add_preferred_owner_types.end(), owner_type) ==
                                    m_add_preferred_owner_types.end()
                                ) {
                                    m_add_preferred_owner_types.push_back(owner_type);
                                }
                                collect_owner_types(*child);
                            }
                        };
                    collect_owner_types(*scope);
                }
            }
            const std::vector<erhe::property::Owner_type>& preferred = m_add_preferred_owner_types;
            const auto rank = [&preferred](const erhe::property::Owner_type owner_type) -> int {
                return (std::find(preferred.begin(), preferred.end(), owner_type) != preferred.end()) ? 0 : 1;
            };
            std::sort(
                m_add_candidates.begin(), m_add_candidates.end(),
                [&rank](const Dependency_property* lhs, const Dependency_property* rhs) {
                    const int lhs_rank = rank(lhs->get_owner_type());
                    const int rhs_rank = rank(rhs->get_owner_type());
                    if (lhs_rank != rhs_rank) {
                        return lhs_rank < rhs_rank;
                    }
                    return (lhs->get_owner_type() != rhs->get_owner_type())
                        ? (lhs->get_owner_type() < rhs->get_owner_type())
                        : (lhs->get_index() < rhs->get_index());
                }
            );

            const bool sealed = m_items->front()->is_sealed(); // D24
            const bool playing = (m_play_hold == Play_hold::playing);
            ImGui::BeginDisabled(sealed || playing || m_add_candidates.empty());
            if (ImGui::Button("Add Property")) {
                m_add_filter.clear();
                m_add_focus_filter = true;
                ImGui::OpenPopup("add_property_popup");
            }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip(
                    "%s",
                    sealed                   ? "Sealed (lock_edit)" :
                    playing                  ? "A scene is playing: stop or revert the play first" :
                    m_add_candidates.empty() ? "Every attached property is already listed" :
                                               "Add an attached property to this item"
                );
            }
            draw_add_property_popup();
        }
    );
}

void Dependency_property_rows::draw_add_property_popup()
{
    if (!ImGui::BeginPopup("add_property_popup")) {
        return;
    }
    ERHE_DEFER( ImGui::EndPopup(); );
    if (m_add_focus_filter) {
        ImGui::SetKeyboardFocusHere();
        m_add_focus_filter = false;
    }
    ImGui::SetNextItemWidth(260.0f);
    ImGui::InputTextWithHint("##add_property_filter", "Filter properties...", &m_add_filter);
    lower_ascii_into(m_add_filter, m_add_filter_lower);
    const bool filtering = !m_add_filter_lower.empty();

    if (m_add_candidates.empty()) {
        ImGui::TextDisabled("No properties to add");
        return;
    }
    const erhe::property::Property_registry& registry = erhe::property::Property_registry::get();
    erhe::property::Owner_type header_owner   = erhe::property::Owner_type{0};
    bool                       header_pending = true;
    for (const Dependency_property* candidate : m_add_candidates) {
        if (header_pending || (candidate->get_owner_type() != header_owner)) {
            header_owner   = candidate->get_owner_type();
            header_pending = true;
        }
        const Property_metadata& metadata = candidate->get_metadata(target(0)->get_property_owner_type());
        m_text_scratch = registry.qualified_name(*target(0), *candidate);
        if (!metadata.ui.label.empty()) {
            m_text_scratch += "  (";
            m_text_scratch += metadata.ui.label;
            m_text_scratch += ")";
        }
        if (filtering) {
            lower_ascii_into(m_text_scratch, m_add_label_lower);
            if (m_add_label_lower.find(m_add_filter_lower) == std::string::npos) {
                continue;
            }
        }
        if (header_pending) { // an owner group is shown only with a matching entry
            m_add_owner_scratch = registry.get_owner_name(header_owner);
            ImGui::SeparatorText(m_add_owner_scratch.c_str());
            header_pending = false;
        }
        if (ImGui::Selectable(m_text_scratch.c_str())) {
            queue_add(*candidate);
            ImGui::CloseCurrentPopup();
            return;
        }
        if (!metadata.ui.tooltip.empty() && ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%.*s", static_cast<int>(metadata.ui.tooltip.size()), metadata.ui.tooltip.data());
        }
    }
}

// The add (R4): the value the item has under any pose becomes its local
// value, so nothing changes but the layer and the row appears; undo
// clears it again. Items already holding a local value are skipped.
void Dependency_property_rows::queue_add(const Dependency_property& property)
{
    if (m_context.operation_stack == nullptr) {
        return;
    }
    Compound_operation::Parameters parameters;
    for (std::size_t i = 0; i < m_items->size(); ++i) {
        if (target(i)->has_local_value(property)) {
            continue;
        }
        parameters.operations.push_back(
            std::make_shared<Property_set_operation>(
                (*m_items)[i], m_sub_object, property, std::nullopt, erhe::property::Local_state{target(i)->get_animation_base_value(property)}
            )
        );
    }
    if (parameters.operations.empty()) {
        return;
    }
    if (parameters.operations.size() == 1) {
        m_context.operation_stack->queue(parameters.operations.front());
        return;
    }
    m_context.operation_stack->queue(std::make_shared<Compound_operation>(std::move(parameters)));
}

namespace {

// Developer mode: every registration fact of the property and the metadata
// its owner type resolves to, after the per-object lines of the tooltip.
void append_metadata_tooltip(std::string& tooltip, const Dependency_property& property, const Property_metadata& metadata, const Property_object_ui& object_ui)
{
    using erhe::property::Property_flags;
    const auto flag = [&tooltip](const bool value, const char* name) {
        if (value) {
            tooltip += " ";
            tooltip += name;
        }
    };
    tooltip += "\n--- metadata ---";
    tooltip += "\nType: ";
    tooltip += erhe::property::c_str(property.get_type());
    tooltip += "\nOwner type: ";
    tooltip += erhe::property::get_owner_type_name(property.get_owner_type());
    if (property.is_attached()) {
        tooltip += "\nAttached, holder type: ";
        tooltip += erhe::property::get_owner_type_name(property.get_holder_type());
    }
    tooltip += "\nIndex: ";
    tooltip += std::to_string(property.get_index());
    if (property.is_read_only()) {
        tooltip += "\nRead-only";
    }
    if (property.get_enum_info() != nullptr) {
        tooltip += "\nEnum: ";
        tooltip += property.get_enum_info()->get_type_name();
        tooltip += " (";
        tooltip += std::to_string(property.get_enum_info()->get_entries().size());
        tooltip += " entries)";
    }
    tooltip += "\nRegistration default: ";
    tooltip += metadata.default_value.has_value() ? erhe::property::to_string(property, metadata.default_value.value()) : std::string{"(zero / first entry)"};
    tooltip += "\nInherits: ";
    tooltip += metadata.inherits ? "yes" : "no";
    tooltip += "\nFlags:";
    flag(metadata.flags == Property_flags::none,                              "none");
    flag((metadata.flags & Property_flags::affects_transform) != 0,           "affects_transform");
    flag((metadata.flags & Property_flags::affects_draw_list_partition) != 0, "affects_draw_list_partition");
    flag((metadata.flags & Property_flags::affects_shader_variant) != 0,      "affects_shader_variant");
    flag((metadata.flags & Property_flags::serialize) != 0,                   "serialize");
    flag((metadata.flags & Property_flags::writable_when_sealed) != 0,        "writable_when_sealed");
    flag((metadata.flags & Property_flags::native_gltf) != 0,                 "native_gltf");
    flag((metadata.flags & Property_flags::animatable) != 0,                  "animatable");
    tooltip += "\nCallbacks:";
    flag(static_cast<bool>(metadata.property_changed), "property_changed");
    flag(static_cast<bool>(metadata.coerce),           "coerce");
    flag(metadata.bridge.is_bound(),                   "bridge");
    flag(metadata.is_computed(),                       "compute");
    flag(metadata.is_computed_writable(),              "compute_set");
    flag(metadata.has_computed_default(),              "compute_default");
    flag(static_cast<bool>(metadata.ui.visible_when),  "visible_when");
    flag(static_cast<bool>(metadata.ui.object_ui),     "object_ui");
    tooltip += "\nUI:";
    if (!metadata.ui.group.empty()) {
        tooltip += " group=\"";
        tooltip += metadata.ui.group;
        tooltip += "\"";
    }
    if (object_ui.min.has_value()) {
        tooltip += fmt::format(" min={}", object_ui.min.value());
    }
    if (object_ui.max.has_value()) {
        tooltip += fmt::format(" max={}", object_ui.max.value());
    }
    if (object_ui.step.has_value()) {
        tooltip += fmt::format(" step={}", object_ui.step.value());
    }
    switch (metadata.ui.presentation) {
        case Property_ui::Presentation::plain:         break;
        case Property_ui::Presentation::color:         tooltip += " color"; break;
        case Property_ui::Presentation::angle_degrees: tooltip += " angle_degrees"; break;
        case Property_ui::Presentation::slider:        tooltip += " slider"; break;
    }
    flag(metadata.ui.logarithmic,                                     "logarithmic");
    flag(metadata.ui.developer_only,                                  "developer_only");
    flag(metadata.ui.array_size == Property_ui::Array_size::editable, "editable_array");
    flag(!metadata.ui.show_clear_button,                              "no_clear_button");
    if (metadata.ui.reference_item_types != 0) {
        tooltip += fmt::format(" reference_item_types=0x{:x}", metadata.ui.reference_item_types);
    }
}

[[nodiscard]] auto make_property_tooltip(
    const erhe::Item_base&                   item,
    const erhe::property::Dependency_object& object, // the item, or its sub-object
    const Dependency_property&               property,
    const Developer_mode                     developer_mode
) -> std::string
{
    const Property_metadata&              metadata   = property.get_metadata(object.get_property_owner_type());
    const std::optional<std::string_view> expression = object.get_expression(property);
    const Property_object_ui              object_ui  = metadata.ui.get_object_ui(object);
    std::string                           tooltip;
    for (const std::string_view text : {object_ui.description, metadata.ui.tooltip}) {
        if (!text.empty()) {
            tooltip += text;
            tooltip += "\n";
        }
    }
    tooltip += "Property: ";
    tooltip += erhe::property::Property_registry::get().qualified_name(object, property);
    tooltip += "\nSource: ";
    tooltip += erhe::property::c_str(object.get_value_source(property));
    if (metadata.bridge.is_bound()) {
        tooltip += " (member-backed)";
    }
    if (object.is_coerced(property)) {
        tooltip += " (coerced)";
    }
    if (object.get_value_source(property) == Value_source::style) {
        tooltip += " (";
        tooltip += object.get_style()->get_reference_path();
        tooltip += ")";
    }
    if (item.is_sealed()) {
        tooltip += "\nSealed (lock_edit)";
    }
    if (expression.has_value()) {
        tooltip += "\nValue: ";
        tooltip += erhe::property::to_string(property, object.get_value(property));
        if (const std::string_view error = object.get_expression_error(property); !error.empty()) {
            tooltip += "\nExpression error: ";
            tooltip += error;
        }
    }
    if (!metadata.is_computed()) { // D26: a computed property has no default layer
        tooltip += "\nDefault: ";
        tooltip += erhe::property::to_string(property, object.get_default_value(property)); // D31: the inspected object's own default
    } else if (metadata.is_computed_writable()) {
        tooltip += "\nWrites: ";
        tooltip += metadata.compute_writes->get_name();
    }
    if (property.get_type() == Property_type::quat) {
        tooltip += "\nx y z w: ";
        tooltip += erhe::property::to_string(property, object.get_value(property));
    }

    if (developer_mode == Developer_mode::shown) {
        append_metadata_tooltip(tooltip, property, metadata, object_ui);
    }
    return tooltip;
}

} // anonymous namespace

void Dependency_property_rows::row(Property_editor& editor, const Dependency_property& property, const Property_row_headers headers)
{
    const erhe::Item_base&                    first_item = *m_items->front();
    const erhe::property::Dependency_object&  first      = *target(0);
    const Property_metadata&                  metadata   = property.get_metadata(first.get_property_owner_type());

    // Label: Property_ui::label or the property name; "*" marks a local
    // value that differs from the default, "=" a property driven by an
    // expression (D22).
    const std::optional<std::string_view> expression = first.get_expression(property);
    const bool             differs_from_default = first.has_local_value(property) && !(first.get_value(property) == first.get_default_value(property));
    const std::string      sub_object_label     = (headers == Property_row_headers::sub_object) ? first_item.get_property_sub_object_label(m_sub_object.value()) : std::string{};
    const std::string      qualified            = (sub_object_label.empty() && metadata.ui.label.empty())
        ? erhe::property::Property_registry::get().qualified_name(first, property)
        : std::string{};
    const std::string_view label_text           =
        !sub_object_label.empty() ? std::string_view{sub_object_label} :
        metadata.ui.label.empty() ? std::string_view{qualified}        : metadata.ui.label;
    std::string label = expression.has_value()
        ? std::string{"= "} + std::string{label_text}
        : differs_from_default ? std::string{"* "} + std::string{label_text} : std::string{label_text};

    const bool sealed = first_item.is_write_sealed(property); // D24: a sealed item's rows are read-only (lock_edit stays writable)
    // Tinted label (D12): one hue per value source, so a registered
    // property is told apart from a hand-written row and its layer is
    // read at a glance - the tooltip names the source in words.
    const uint32_t c_property_row_label_color = label_color(first.get_value_source(property), metadata.bridge.is_bound());
    editor.add_entry(
        Property_row_key{Property_row_key::Kind::property, property.get_index(), m_sub_object.has_value() ? (m_sub_object.value() + 1) : 0}, // sub-objects have equal properties
        std::move(label),
        [this, items = m_items, sub_object = m_sub_object, &property, &metadata, sealed]() {
            m_items      = items; // this row's items, bound for this lambda only
            m_sub_object = sub_object;
            ERHE_DEFER( m_items.reset(); );
            if (target(0) == nullptr) {
                return; // the sub-object is gone (primitive list rebuilt)
            }
            const std::optional<Linked_property_value> linked = (m_linked_value_source && (m_items->size() == 1) && !m_sub_object.has_value())
                ? m_linked_value_source(*m_items->front(), property)
                : std::nullopt;
            const std::size_t first_recorded_item = erhe::imgui::get_recorded_item_count();
            if (linked.has_value()) {
                const uint32_t all_components = (1u << component_count(property.get_type())) - 1u;
                if ((linked->components & all_components) == all_components) {
                    Property_value shown     = linked->value;
                    bool           immediate = false;
                    uint32_t       entered   = 0u;
                    ImGui::BeginDisabled();
                    static_cast<void>(draw_widget(property, metadata.ui, metadata.ui.get_object_ui(*target(0)), shown, 0u, 0u, immediate, entered));
                    ImGui::EndDisabled();
                    if (erhe::imgui::is_item_recording()) {
                        erhe::imgui::set_recorded_item_value(first_recorded_item, erhe::property::to_string(property, shown));
                    }
                    return;
                }
            }
            const bool playing       = (m_play_hold == Play_hold::playing);
            const bool inline_remove = !sealed && !playing && inline_remove_offered(property, metadata);
            if (inline_remove) { // leave room for the "x" after the widget
                ImGui::SetNextItemWidth(std::max(1.0f, ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemInnerSpacing.x));
            }
            if (const std::optional<std::string_view> text = target(0)->get_expression(property); text.has_value()) {
                draw_expression(property, text.value());
                context_menu(property, metadata);
                if (inline_remove) {
                    draw_inline_remove(property);
                }
                return;
            }
            // The first item's value seeds the widget; `mixed` marks the
            // components the items disagree on (shown as "mixed", no
            // preview value). A write applies only the components the
            // widget changed, over each item's own value.
            const Property_value original = linked.has_value() ? linked->value : (is_session_row(property) ? get_edited_value(0, property) : target(0)->get_value(property));
            Property_value       value    = original;
            uint32_t             mixed    = 0u;
            for (std::size_t i = 1; i < m_items->size(); ++i) {
                mixed |= mixed_mask(original, is_session_row(property) ? get_edited_value(i, property) : target(i)->get_value(property));
            }
            const bool hold = (metadata.ui.commit == Property_ui::Commit::on_release);
            if (hold && is_session_row(property) && m_edit_held.has_value()) {
                value = m_edit_held.value();
                mixed = 0u;
            }
            const bool read_only = property.is_read_only() || sealed || playing;
            ImGui::BeginDisabled(read_only);
            bool immediate = false;
            uint32_t   entered    = 0u;
            const bool is_changed = draw_widget(property, metadata.ui, metadata.ui.get_object_ui(*target(0)), value, mixed, linked.has_value() ? linked->components : 0u, immediate, entered);
            entered &= mixed; // elsewhere the same value is no edit
            const bool changed = is_changed || (entered != 0u);
            ImGui::EndDisabled();
            if (linked.has_value() && erhe::imgui::is_item_recording()) {
                erhe::imgui::set_recorded_item_value(first_recorded_item, erhe::property::to_string(property, original));
            }
            if (read_only) {
                if (playing && !sealed && !property.is_read_only()) { // the menu opens during a play: its edits are disabled with the play's text
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_AllowWhenBlockedByPopup) && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
                        ImGui::OpenPopup("property_row_context"); // BeginPopupContextItem() skips a disabled item
                    }
                    context_menu(property, metadata);
                }
                return;
            }
            if (immediate) {
                if (changed) {
                    begin_edit(property);
                    queue_set(property, value);
                    clear_edit_session();
                }
            } else {
                // A session whose row skipped a frame stays unstamped, so end_lost_edit() gives it up.
                if (is_session_row(property) && (m_edit_seen_frame >= (ImGui::GetFrameCount() - 1))) {
                    m_edit_seen_frame = ImGui::GetFrameCount();
                }
                if (changed && hold) {
                    if (!is_session_row(property)) {
                        begin_edit(property);
                    }
                    m_edit_held = value;
                } else if (changed) {
                    if (!is_session_row(property)) {
                        begin_edit(property); // keyboard edits can change without a separate activation frame
                    }
                    for (const Property_edit_hook& hook : m_edit_hooks) {
                        if (m_edit_hooks_begun && hook.before_write) {
                            hook.before_write();
                        } else if (!m_edit_hooks_begun && hook.before_first_write) {
                            hook.before_first_write(*m_items);
                        }
                    }
                    for (std::size_t i = 0; i < m_items->size(); ++i) {
                        adopt_shown_value(i);
                        target(i)->set_value(property, merge_components(get_edited_value(i, property), original, value, entered));
                    }
                    m_edit_written = true;
                    step_edit_hooks(property);
                }
                m_edit_entered = m_edit_entered || ((entered != 0u) && is_session_row(property));
                // Before the activation: Tab to the next component of a row ends one edit and begins the next in one frame.
                // ImGui takes the first item's own value, typed, for no edit.
                if (ImGui::IsItemDeactivatedAfterEdit() || (is_session_row(property) && m_edit_entered && ImGui::IsItemDeactivated())) {
                    if (hold) {
                        end_held_edit(property);
                    } else {
                        end_edit(property);
                    }
                } else if (is_session_row(property) && ImGui::IsItemDeactivated()) {
                    abandon_edit(); // activated, never edited
                }
                if (ImGui::IsItemActivated() && !is_session_row(property)) {
                    begin_edit(property);
                }
            }
            context_menu(property, metadata);
            if (inline_remove) {
                draw_inline_remove(property);
            }
        },
        {},
        c_property_row_label_color
    );
    // The tooltip is made only while the row is hovered: it formats strings
    // and walks the item's ancestors for the composition origin
    // (doc/erhe/usd_compatibility_design.md X5), which no frame should pay per
    // row. The item is captured by weak reference so a hovered row cannot keep
    // the content of a closed scene alive. A sub-object row (D29) reads the
    // sub-object's own layers, which no file spells as a prim of its own, so
    // it gets no origin.
    // While a scene plays the tooltip also names the refusal of the disabled row.
    const bool playing_row = (m_play_hold == Play_hold::playing);
    const Key_mark mark = get_key_mark(property);
    editor.set_entry_label_mark(
        (mark == Key_mark::key)     ? Property_editor::Label_mark::filled :
        (mark == Key_mark::channel) ? Property_editor::Label_mark::hollow :
                                      Property_editor::Label_mark::none
    );
    editor.set_entry_tooltip_extra(
        [this, item = std::weak_ptr<erhe::Item_base>{m_items->front()}, &property, playing_row, sub_object = m_sub_object, mark]() -> std::string {
            const std::shared_ptr<erhe::Item_base>         locked = item.lock();
            const erhe::property::Dependency_object* const object =
                !locked                ? nullptr :
                sub_object.has_value() ? locked->get_property_sub_object(sub_object.value()) : locked.get();
            if (object == nullptr) {
                return {};
            }
            std::string text = make_property_tooltip(*locked, *object, property, m_context.developer_mode ? Developer_mode::shown : Developer_mode::hidden);
            if (playing_row) {
                text += "\n" + m_context.operation_stack->get_play_refusal("Edit");
            }
            if (sub_object.has_value()) {
                return text;
            }
            if (locked->has_animated_value(property)) {
                text += "\nAuthored: " + erhe::property::to_string(property, locked->get_animation_base_value(property));
            }
            if (mark != Key_mark::none) {
                text += (mark == Key_mark::key) ? "\nKey: at the playhead" : "\nKey: none at the playhead";
            }
            text += property_origin_tooltip(describe_property_origin(m_context, *locked.get(), property));
            return text;
        }
    );

    for (const Property_row_action& action : m_row_actions) {
        if (action.property != &property) {
            continue;
        }
        editor.add_entry(
            Property_row_key{Property_row_key::Kind::property_action, static_cast<uint32_t>(&action - m_row_actions.data())},
            std::string{action.label},
            [items = m_items, &action, sealed, playing = (m_play_hold == Play_hold::playing)]() {
                ImGui::BeginDisabled(sealed || playing);
                if (ImGui::Button(action.button_text.c_str(), ImVec2{-FLT_MIN, 0.0f})) {
                    action.execute(*items);
                }
                ImGui::EndDisabled();
            },
            std::string{action.tooltip}
        );
    }
}

void Dependency_property_rows::add_row_action(Property_row_action action)
{
    m_row_actions.push_back(std::move(action));
}

void Dependency_property_rows::add_edit_hook(Property_edit_hook hook)
{
    m_edit_hooks.push_back(std::move(hook));
}

void Dependency_property_rows::set_linked_value_source(Linked_value_source source)
{
    m_linked_value_source = std::move(source);
}

void Dependency_property_rows::step_edit_hooks(const Dependency_property& property)
{
    if (!m_edit_hooks_begun) {
        m_edit_hooks_begun = true;
        const Dependency_property& recorded = recorded_property(property);
        for (const Property_edit_hook& hook : m_edit_hooks) {
            if (hook.begin) {
                hook.begin(*m_items, recorded);
            }
        }
    }
    for (const Property_edit_hook& hook : m_edit_hooks) {
        if (hook.step) {
            hook.step();
        }
    }
}

void Dependency_property_rows::end_edit_hooks()
{
    if (!m_edit_hooks_begun) {
        return;
    }
    m_edit_hooks_begun = false;
    for (const Property_edit_hook& hook : m_edit_hooks) {
        if (hook.end) {
            hook.end();
        }
    }
}

void Dependency_property_rows::add_group_rows(Property_group_rows rows)
{
    rows.group_id = erhe::property::Property_registry::get().get_group_id(rows.group);
    m_group_rows.push_back(std::move(rows));
}

auto Dependency_property_rows::inline_remove_offered(const Dependency_property& property, const Property_metadata& metadata) const -> bool
{
    if (property.is_read_only()) {
        return false;
    }
    if (!property.is_attached()) {
        // A secondary property (D30) is listed because of its own value;
        // the "x" clears a local one. Its visible_when is never evaluated
        // on this object.
        return erhe::property::Property_registry::get().is_secondary_property(*target(0), property) && target(0)->has_local_value(property);
    }
    const Property_ui::Visible_when& visible_when = metadata.ui.visible_when;
    return !(visible_when && visible_when(*target(0)));
}

void Dependency_property_rows::draw_inline_remove(const Dependency_property& property)
{
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::PushID(&property);
    if (ImGui::Button("x", ImVec2{ImGui::GetFrameHeight(), ImGui::GetFrameHeight()})) {
        remove_property(property);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Remove this property from the item (undoable)");
    }
    ImGui::PopID();
}

void Dependency_property_rows::remove_property(const Dependency_property& property)
{
    reset_to_default(property);
}

auto Dependency_property_rows::draw_widget(
    const Dependency_property& property,
    const Property_ui&         ui,
    const Property_object_ui&  object_ui,
    Property_value&            value,
    const uint32_t             mixed,
    const uint32_t             linked,
    bool&                      immediate,
    uint32_t&                  entered
) -> bool
{
    const float speed = object_ui.step.value_or(0.01f);
    const float min   = object_ui.min.value_or(0.0f);
    const float max   = object_ui.max.value_or(0.0f);
    const bool  has_range = object_ui.min.has_value() && object_ui.max.has_value();
    const bool  slider    = has_range && (ui.presentation == Property_ui::Presentation::slider);
    const bool  degrees   = (ui.presentation == Property_ui::Presentation::angle_degrees);
    const bool  color     = (ui.presentation == Property_ui::Presentation::color);
    const bool  any_mixed = (mixed != 0u);
    const int   imin      = static_cast<int>(min);
    const int   imax      = static_cast<int>(max);
    const int   ispeed    = static_cast<int>(std::max(speed, 1.0f));
    immediate = false;
    entered   = 0u;
    constexpr uint32_t whole_value = ~0u;

    // One-component widgets show "mixed" in place of the value; vectors
    // go through drag_components, which marks each mixed component.
    if (any_mixed) {
        ImGui::PushStyleColor(ImGuiCol_FrameBg, c_mixed_frame_color);
    }
    ERHE_DEFER( if (any_mixed) { ImGui::PopStyleColor(); } );

    switch (property.get_type()) {
        case Property_type::boolean: {
            bool v = std::get<bool>(value);
            if (any_mixed) {
                ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, true);
            }
            const bool changed = ImGui::Checkbox("##", &v);
            if (any_mixed) {
                ImGui::PopItemFlag();
            }
            if (changed) {
                value = v;
            }
            return changed;
        }
        case Property_type::integer: {
            int v = std::get<int>(value);
            if (!object_ui.value_labels.empty()) {
                immediate = true;
                const bool  is_named = !any_mixed && (v >= 0) && (static_cast<std::size_t>(v) < object_ui.value_labels.size());
                const char* preview  = any_mixed ? c_mixed_format : (is_named ? object_ui.value_labels[static_cast<std::size_t>(v)].c_str() : "?");
                bool        changed  = false;
                if (ImGui::BeginCombo("##", preview)) {
                    for (int i = 0, end = static_cast<int>(object_ui.value_labels.size()); i < end; ++i) {
                        const bool is_selected = is_named && (i == v);
                        if (ImGui::Selectable(object_ui.value_labels[static_cast<std::size_t>(i)].c_str(), is_selected) && !is_selected) {
                            value   = i;
                            changed = true;
                        }
                    }
                    ImGui::EndCombo();
                }
                return changed;
            }
            const char* const format = any_mixed ? c_mixed_format : "%d";
            const Text_commit text_commit;
            const bool changed = slider
                ? ImGui::SliderInt("##", &v, imin, imax, format)
                : ImGui::DragInt("##", &v, std::max(speed, 1.0f), has_range ? imin : 0, has_range ? imax : 0, format);
            entered = text_commit.is_committed() ? whole_value : 0u;
            if (changed) {
                value = v;
            }
            return changed;
        }
        case Property_type::floating: {
            float v = std::get<float>(value);
            bool changed = false;
            const Text_commit text_commit;
            if (degrees) {
                float d = glm::degrees(v);
                changed = ImGui::DragFloat("##", &d, object_ui.step.value_or(0.5f), has_range ? glm::degrees(min) : 0.0f, has_range ? glm::degrees(max) : 0.0f, any_mixed ? c_mixed_format : "%.2f\xc2\xb0");
                v = glm::radians(d);
            } else if (slider && ui.logarithmic) {
                changed = ImGui::SliderFloat("##", &v, min, max, any_mixed ? c_mixed_format : "%.4f", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_NoRoundToFormat);
            } else if (slider) {
                changed = ImGui::SliderFloat("##", &v, min, max, any_mixed ? c_mixed_format : "%.3f");
            } else {
                char format[32] = "%.3f";
                if (!object_ui.unit.empty()) {
                    fmt::format_to_n(format, sizeof(format) - 1, "%.3f {:.20}", object_ui.unit).out[0] = '\0';
                }
                changed = ImGui::DragFloat("##", &v, speed, has_range ? min : 0.0f, has_range ? max : 0.0f, any_mixed ? c_mixed_format : format);
            }
            entered = text_commit.is_committed() ? whole_value : 0u;
            if (changed) {
                value = v;
            }
            return changed;
        }
        case Property_type::vec2: {
            glm::vec2 v = std::get<glm::vec2>(value);
            const bool changed = drag_components(ImGuiDataType_Float, &v.x, 2, mixed, speed, has_range ? &min : nullptr, has_range ? &max : nullptr, "%.3f", linked, &entered);
            if (changed) {
                value = v;
            }
            return changed;
        }
        case Property_type::vec3: {
            glm::vec3 v = std::get<glm::vec3>(value);
            bool changed = false;
            if (color && !any_mixed) {
                changed = ImGui::ColorEdit3("##", &v.x, ImGuiColorEditFlags_Float);
            } else if (degrees) {
                glm::vec3 d = glm::degrees(v);
                changed = drag_components(ImGuiDataType_Float, &d.x, 3, mixed, object_ui.step.value_or(0.5f), nullptr, nullptr, "%.2f\xc2\xb0", 0u, &entered);
                v = glm::radians(d);
            } else {
                // A mixed color edits as three components (the picker has no
                // per-channel mixed state).
                changed = drag_components(ImGuiDataType_Float, &v.x, 3, mixed, speed, has_range ? &min : nullptr, has_range ? &max : nullptr, "%.3f", linked, &entered);
            }
            if (changed) {
                value = v;
            }
            return changed;
        }
        case Property_type::vec4: {
            glm::vec4 v = std::get<glm::vec4>(value);
            const bool changed = (color && !any_mixed)
                ? ImGui::ColorEdit4("##", &v.x, ImGuiColorEditFlags_Float)
                : drag_components(ImGuiDataType_Float, &v.x, 4, mixed, speed, has_range ? &min : nullptr, has_range ? &max : nullptr, "%.3f", 0u, &entered);
            if (changed) {
                value = v;
            }
            return changed;
        }
        case Property_type::quat: {
            // Edited as Euler degrees; the session keeps its own Euler
            // vector so a drag does not re-derive (and jitter) from the
            // quaternion every frame. Mixed as a whole (the Euler
            // components of different rotations are not comparable).
            const glm::quat q = std::get<glm::quat>(value);
            if (m_edit_property != &property) {
                m_edit_euler_degrees = glm::degrees(glm::eulerAngles(q));
            }
            glm::vec3 d = m_edit_euler_degrees;
            const bool changed = drag_components(ImGuiDataType_Float, &d.x, 3, any_mixed ? 0x7u : 0u, object_ui.step.value_or(0.5f), nullptr, nullptr, "%.2f\xc2\xb0", 0u, &entered);
            entered = (entered != 0u) ? whole_value : 0u;
            if (changed) {
                m_edit_euler_degrees = d;
                value = glm::normalize(glm::quat{glm::radians(d)});
            }
            return changed;
        }
        case Property_type::string: {
            if (ui.reference_item_types != 0) { // the name of an item: picked, and dropped, as an object property is
                immediate = true;
                const std::string current_name = any_mixed ? std::string{} : std::get<std::string>(value);
                collect_reference_candidates(m_context, *m_items->front(), ui.reference_item_types, m_reference_candidates);
                const std::vector<std::shared_ptr<erhe::Item_base>>::const_iterator named = std::find_if(
                    m_reference_candidates.begin(), m_reference_candidates.end(),
                    [&current_name](const std::shared_ptr<erhe::Item_base>& item) { return item->get_name() == current_name; }
                );
                std::shared_ptr<erhe::Item_base> current = (named != m_reference_candidates.end()) ? *named : std::shared_ptr<erhe::Item_base>{};
                m_text_scratch = current_name.empty() ? std::string{"(none)"} : fmt::format("(unresolved: {})", current_name);
                Item_reference_options options;
                options.candidates        = m_reference_candidates;
                options.show_clear_button = ui.show_clear_button;
                options.none_text         = any_mixed ? "(mixed)" : m_text_scratch.c_str();
                const bool changed = item_reference_imgui(m_context, "##", current, ui.reference_item_types, options);
                m_reference_candidates.clear(); // strong references must not outlive the draw
                if (changed) {
                    value = current ? current->get_name() : std::string{};
                }
                return changed;
            }
            if (any_mixed && (m_edit_property != &property)) {
                m_text_scratch.clear();
            } else if (!any_mixed) {
                m_text_scratch = std::get<std::string>(value);
            }
            const bool changed = any_mixed
                ? ImGui::InputTextWithHint("##", c_mixed_format, &m_text_scratch)
                : ImGui::InputText("##", &m_text_scratch);
            if (changed) {
                value = m_text_scratch;
            }
            return changed;
        }
        case Property_type::object:
        case Property_type::weak_object: {
            // D28: a drop target / picker for an item; commits on selection.
            // Both reference kinds take the same row.
            immediate = true;
            std::shared_ptr<erhe::Item_base> current = any_mixed
                ? std::shared_ptr<erhe::Item_base>{}
                : std::dynamic_pointer_cast<erhe::Item_base>(erhe::property::get_referenced_object(value));
            const uint64_t allowed_types = (ui.reference_item_types != 0) ? ui.reference_item_types : ~uint64_t{0};
            collect_reference_candidates(m_context, *m_items->front(), allowed_types, m_reference_candidates);
            Item_reference_options options;
            options.candidates                  = m_reference_candidates;
            options.show_clear_button           = ui.show_clear_button;
            if (any_mixed) {
                options.none_text = "(mixed)";
            }
            const bool changed = item_reference_imgui(m_context, "##", current, allowed_types, options);
            m_reference_candidates.clear(); // strong references must not outlive the draw
            if (changed) {
                value = erhe::property::make_object_reference(property.get_type(), std::move(current));
            }
            return changed;
        }
        case Property_type::ivec2: {
            glm::ivec2 v = std::get<glm::ivec2>(value);
            const bool changed = drag_components(ImGuiDataType_S32, &v.x, 2, mixed, static_cast<float>(ispeed), has_range ? &imin : nullptr, has_range ? &imax : nullptr, "%d", 0u, &entered);
            if (changed) {
                value = v;
            }
            return changed;
        }
        case Property_type::ivec3: {
            glm::ivec3 v = std::get<glm::ivec3>(value);
            const bool changed = drag_components(ImGuiDataType_S32, &v.x, 3, mixed, static_cast<float>(ispeed), has_range ? &imin : nullptr, has_range ? &imax : nullptr, "%d", 0u, &entered);
            if (changed) {
                value = v;
            }
            return changed;
        }
        case Property_type::ivec4: {
            glm::ivec4 v = std::get<glm::ivec4>(value);
            const bool changed = drag_components(ImGuiDataType_S32, &v.x, 4, mixed, static_cast<float>(ispeed), has_range ? &imin : nullptr, has_range ? &imax : nullptr, "%d", 0u, &entered);
            if (changed) {
                value = v;
            }
            return changed;
        }
        case Property_type::double_floating: {
            // USD `double` (transforms, time codes): the float row's range
            // and speed metadata, at double precision.
            double       v    = std::get<double>(value);
            const double dmin = static_cast<double>(min);
            const double dmax = static_cast<double>(max);
            const char* const format = any_mixed ? c_mixed_format : "%.6f";
            const Text_commit text_commit;
            const bool changed = slider
                ? ImGui::SliderScalar("##", ImGuiDataType_Double, &v, &dmin, &dmax, format)
                : ImGui::DragScalar("##", ImGuiDataType_Double, &v, speed, has_range ? &dmin : nullptr, has_range ? &dmax : nullptr, format);
            entered = text_commit.is_committed() ? whole_value : 0u;
            if (changed) {
                value = v;
            }
            return changed;
        }
        case Property_type::mat4: {
            // One DragFloat4 row per column, in glm storage order. Edited as
            // a whole value: a matrix mixed across the selection has no
            // meaningful per-component merge.
            glm::mat4 m = std::get<glm::mat4>(value);
            const uint32_t column_mixed = any_mixed ? 0xfu : 0u;
            bool changed = false;
            ImGui::BeginGroup();
            for (int column = 0; column < 4; ++column) {
                ImGui::PushID(column);
                changed = drag_components(ImGuiDataType_Float, &m[column].x, 4, column_mixed, speed, nullptr, nullptr, "%.3f", 0u, &entered) || changed;
                ImGui::PopID();
            }
            ImGui::EndGroup();
            entered = (entered != 0u) ? whole_value : 0u;
            if (changed) {
                value = m;
            }
            return changed;
        }
        case Property_type::asset_path: {
            // The path as text. An asset path is authored by an import or by
            // the file it came from; there is no file dialog here.
            if (any_mixed && (m_edit_property != &property)) {
                m_text_scratch.clear();
            } else if (!any_mixed) {
                m_text_scratch = std::get<erhe::property::Asset_path>(value).path;
            }
            const bool changed = any_mixed
                ? ImGui::InputTextWithHint("##", c_mixed_format, &m_text_scratch)
                : ImGui::InputText("##", &m_text_scratch);
            if (changed) {
                value = erhe::property::Asset_path{m_text_scratch};
            }
            return changed;
        }
        case Property_type::float_array:
        case Property_type::int_array: {
            // D34: the whole list is the value and an edit of one element is a
            // set of the whole list. The summary line names the element count
            // and the head of the list; below it one drag field per element,
            // for a short, writable list whose length the selection agrees on
            // (a long list, a read-only one and a length the items disagree on
            // stay the summary alone).
            const bool        is_float = (property.get_type() == Property_type::float_array);
            const std::size_t count    = array_element_count(value);
            const std::string text = any_mixed ? std::string{c_mixed_format} : array_summary(value);
            const bool summary_only = property.is_read_only() ||
                                      (mixed == c_array_size_mismatch) ||
                                      (count == 0) ||
                                      (count > c_max_array_elements);
            if (summary_only) {
                ImGui::TextUnformatted(text.c_str());
                return false;
            }
            bool changed = false;
            ImGui::BeginGroup();
            ImGui::TextUnformatted(text.c_str());
            if (is_float) {
                // A persistent scratch buffer the widgets write into: cleared
                // and refilled per frame, so the capacity reaches its high
                // water mark and the steady frame allocates nothing.
                const std::vector<float>& current = std::get<std::vector<float>>(value);
                m_float_array_scratch.clear();
                m_float_array_scratch.insert(m_float_array_scratch.end(), current.begin(), current.end());
                changed = drag_array_elements(
                    ImGuiDataType_Float, m_float_array_scratch.data(), static_cast<int>(count), mixed,
                    speed, has_range ? &min : nullptr, has_range ? &max : nullptr, "%.3f", entered
                );
                if (changed) {
                    value = m_float_array_scratch;
                }
            } else {
                const std::vector<int>& current = std::get<std::vector<int>>(value);
                m_int_array_scratch.clear();
                m_int_array_scratch.insert(m_int_array_scratch.end(), current.begin(), current.end());
                changed = drag_array_elements(
                    ImGuiDataType_S32, m_int_array_scratch.data(), static_cast<int>(count), mixed,
                    static_cast<float>(ispeed), has_range ? &imin : nullptr, has_range ? &imax : nullptr, "%d", entered
                );
                if (changed) {
                    value = m_int_array_scratch;
                }
            }
            ImGui::EndGroup();
            return changed;
        }
        case Property_type::string_array: {
            // D34 / D35: the whole list is the value. One text field per
            // element, committed when the field is deactivated after an
            // edit, and - where the metadata says the count is the user's
            // (Array_size::editable) - a "-" per element and an "Add"
            // button, each of which is one completed set of the whole list.
            // A read-only list, a long one and a selection whose lists
            // differ stay the summary line alone.
            const std::vector<std::string>& current  = std::get<std::vector<std::string>>(value);
            const std::size_t               count    = current.size();
            const bool                      editable = (ui.array_size == Property_ui::Array_size::editable);
            const bool summary_only = property.is_read_only() ||
                                      any_mixed ||
                                      (count > c_max_array_elements) ||
                                      (!editable && (count == 0));
            if (summary_only) {
                const std::string text = any_mixed ? std::string{c_mixed_format} : array_summary(value);
                ImGui::TextUnformatted(text.c_str());
                return false;
            }
            // A persistent scratch the fields write into, refilled from the
            // row's value each frame so no steady frame allocates.
            m_string_array_scratch.clear();
            m_string_array_scratch.insert(m_string_array_scratch.end(), current.begin(), current.end());
            bool        changed       = false;
            bool        size_changed  = false;
            std::size_t remove_index  = count; // count = nothing removed
            ImGui::BeginGroup();
            ImGui::PushID("elements");
            const float button_width = ImGui::GetFrameHeight();
            const float spacing      = ImGui::GetStyle().ItemInnerSpacing.x;
            for (std::size_t k = 0; k < count; ++k) {
                ImGui::PushID(static_cast<int>(k));
                if (editable) {
                    if (ImGui::Button("-", ImVec2{button_width, button_width})) {
                        remove_index = k;
                    }
                    ImGui::SameLine(0.0f, spacing);
                }
                ImGui::SetNextItemWidth(std::max(1.0f, ImGui::CalcItemWidth() - (editable ? (button_width + spacing) : 0.0f)));
                changed = ImGui::InputText("##", &m_string_array_scratch[k]) || changed;
                ImGui::PopID();
            }
            if (editable && ImGui::Button("Add", ImVec2{-FLT_MIN, 0.0f})) {
                m_string_array_scratch.emplace_back();
                size_changed = true;
            }
            ImGui::PopID();
            ImGui::EndGroup();
            if (remove_index < count) {
                m_string_array_scratch.erase(m_string_array_scratch.begin() + static_cast<std::ptrdiff_t>(remove_index));
                size_changed = true;
            }
            if (size_changed) {
                // Add and remove are complete edits of their own: they record
                // one operation right away instead of waiting for a field to
                // be deactivated.
                immediate = true;
                value     = m_string_array_scratch;
                return true;
            }
            if (changed) {
                value = m_string_array_scratch;
            }
            return changed;
        }
        case Property_type::enumeration: {
            immediate = true;
            const erhe::property::Enum_info* info = property.get_enum_info();
            const int32_t current = std::get<erhe::property::Enum_value>(value).value;
            const std::string_view current_label = any_mixed ? std::string_view{c_mixed_format} : (info != nullptr) ? info->label_for(current) : std::string_view{};
            bool changed = false;
            if (ImGui::BeginCombo("##", std::string{current_label}.c_str())) {
                if (info != nullptr) {
                    for (const erhe::property::Enum_entry& entry : info->get_entries()) {
                        const bool  selected = !any_mixed && (entry.value == current);
                        std::string refusal; // an entry this object cannot take is listed disabled
                        const bool  allowed  = selected || target(0)->validate_value(property, erhe::property::Enum_value{entry.value}, refusal);
                        if (ImGui::Selectable(std::string{entry.label}.c_str(), selected, allowed ? ImGuiSelectableFlags_None : ImGuiSelectableFlags_Disabled) && !selected) {
                            value   = erhe::property::Enum_value{entry.value};
                            changed = true;
                        }
                        if (selected) {
                            ImGui::SetItemDefaultFocus();
                        }
                    }
                }
                ImGui::EndCombo();
            }
            return changed;
        }
    }
    return false;
}

void Dependency_property_rows::draw_expression(const Dependency_property& property, const std::string_view text)
{
    const std::string_view error   = target(0)->get_expression_error(property);
    const bool             editing = is_session_row(property);
    if (editing) {
        m_edit_seen_frame = ImGui::GetFrameCount();
    }
    // The row mirrors the item's formula until the field is activated;
    // from then on the typed text lives in m_expression_scratch (rows of
    // other driven properties keep mirroring their own text).
    std::string  mirror{text};
    std::string& buffer = editing ? m_expression_scratch : mirror;
    if (!error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4{0.55f, 0.15f, 0.15f, 0.6f});
    }
    ImGui::BeginDisabled(property.is_read_only() || (m_play_hold == Play_hold::playing));
    const bool entered = ImGui::InputText("##", &buffer, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::EndDisabled();
    if (!error.empty()) {
        ImGui::PopStyleColor();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", error.empty() ? "Expression: {[object/]property[.x|.y|.z|.w]}, one formula per component separated by commas" : std::string{error}.c_str());
    }
    if (ImGui::IsItemActivated() && !editing) {
        begin_edit(property);
        m_expression_scratch = mirror;
        return;
    }
    if (!editing) {
        return;
    }
    if (entered || ImGui::IsItemDeactivatedAfterEdit()) {
        std::string compile_error;
        if (m_expression_scratch == text) {
            // unchanged
        } else if (!erhe::property::validate_expression_text(property, m_expression_scratch, compile_error)) {
            log_operations->warn("expression '{}' for '{}' rejected: {}", m_expression_scratch, property.get_name(), compile_error);
        } else {
            queue_set(property, erhe::property::Local_state{erhe::property::Expression_text{m_expression_scratch}});
        }
        clear_edit_session();
    } else if (ImGui::IsItemDeactivated()) {
        clear_edit_session(); // escaped
    }
}

auto Dependency_property_rows::recorded_property(const Dependency_property& property) const -> const Dependency_property&
{
    const Property_metadata& metadata = property.get_metadata(target(0)->get_property_owner_type());
    return metadata.is_computed_writable() ? *metadata.compute_writes : property;
}

void Dependency_property_rows::begin_edit(const Dependency_property& property)
{
    const Dependency_property& recorded = recorded_property(property);
    abandon_edit(); // a session the previous widget left open
    m_edit_property   = &property;
    m_edit_recorded   = &recorded;
    m_edit_items      = m_items;
    m_edit_sub_object = m_sub_object;
    m_edit_seen_frame = ImGui::GetFrameCount();
    m_edit_written    = false;
    m_edit_entered    = false;
    m_edit_before.clear();
    for (std::size_t i = 0; i < m_items->size(); ++i) {
        m_edit_before.push_back(target(i)->read_local_state(recorded));
    }
    m_edit_adopted.assign(m_items->size(), std::nullopt);
}

void Dependency_property_rows::clear_edit_session()
{
    m_edit_property   = nullptr;
    m_edit_recorded   = nullptr;
    m_edit_held.reset();
    m_edit_items.reset();
    m_edit_sub_object.reset();
    m_edit_seen_frame = 0;
    m_edit_written    = false;
    m_edit_entered    = false;
    m_edit_abandoned  = false;
}

void Dependency_property_rows::abandon_edit()
{
    if (m_edit_property == nullptr) {
        return;
    }
    end_edit_hooks();
    if (m_edit_written) {
        restore_edit_values();
    }
    clear_edit_session();
}

void Dependency_property_rows::restore_edit_values()
{
    if (!m_edit_items || (m_edit_before.size() != m_edit_items->size())) {
        return;
    }
    for (std::size_t i = 0; i < m_edit_items->size(); ++i) {
        restore_edit_value(i);
    }
}

void Dependency_property_rows::restore_edit_value(const std::size_t i)
{
    erhe::Item_base& item = *(*m_edit_items)[i];
    erhe::property::Dependency_object* const object = m_edit_sub_object.has_value() ? item.get_property_sub_object(m_edit_sub_object.value()) : &item;
    if ((object != nullptr) && (object->read_local_state(*m_edit_recorded) != m_edit_before[i])) {
        static_cast<void>(apply_item_property(m_context, item, *object, *m_edit_recorded, m_edit_before[i]));
    }
    if (m_edit_adopted[i].has_value()) {
        m_edit_adopted[i].reset();
        Pose_adoption{(*m_edit_items)[i], {m_edit_recorded}}.show(m_context);
    }
}

void Dependency_property_rows::adopt_shown_value(const std::size_t i)
{
    if (m_edit_sub_object.has_value()) {
        return; // no channel drives a sub-object
    }
    erhe::Item_base& item = *(*m_edit_items)[i];
    if (!item.has_animated_value(*m_edit_recorded) || !can_adopt_playback_pose(m_context, item)) {
        return;
    }
    const Property_value shown = item.get_value(*m_edit_recorded);
    if (adopt_playback_value(item, *m_edit_recorded) && !m_edit_adopted[i].has_value()) {
        m_edit_adopted[i] = shown;
    }
}

auto Dependency_property_rows::get_edited_value(const std::size_t i, const Dependency_property& property) const -> Property_value
{
    const erhe::property::Dependency_object& object = *target(i);
    return (object.has_animated_value(property) && !can_adopt_playback_pose(m_context, *(*m_items)[i])) ? object.get_animation_base_value(property) : object.get_value(property);
}

auto Dependency_property_rows::is_autokeyed(const erhe::Item_base& item, const Dependency_property& property) const -> bool
{
    if (m_sub_object.has_value() || (m_context.animation_window == nullptr) || (m_context.animation_window->get_autokey_mode() == Autokey_mode::off)) {
        return false;
    }
    const Scene_animation* const playback = find_scene_animation(m_context, item);
    return (playback != nullptr) && playback->get_edit_animation() && erhe::scene::is_animatable(item, property);
}

auto Dependency_property_rows::is_written_before_queue(const Dependency_property& property, const std::vector<Item_write>& writes) const -> bool
{
    const auto is_expression = [](const std::optional<erhe::property::Local_state>& state) -> bool {
        return state.has_value() && std::holds_alternative<erhe::property::Expression_text>(state.value());
    };
    if (m_sub_object.has_value()) {
        return false;
    }
    for (const Item_write& write : writes) {
        const erhe::Item_base& item = *(*m_items)[write.index];
        if (!is_expression(write.after) && !is_expression(m_edit_before[write.index]) && (item.has_animated_value(property) || is_autokeyed(item, property))) {
            return true;
        }
    }
    return false;
}

auto Dependency_property_rows::is_session_row(const Dependency_property& property) const -> bool
{
    return
        (m_edit_property == &property) && (m_sub_object == m_edit_sub_object) &&
        m_items && m_edit_items && (*m_items == *m_edit_items);
}

void Dependency_property_rows::end_lost_edit()
{
    // ImGui reports no deactivation of a widget that stops being drawn (selection change, collapsed group, clipped row).
    if ((m_edit_property != nullptr) && (m_edit_abandoned || (m_edit_seen_frame != ImGui::GetFrameCount()))) {
        abandon_edit();
    }
}

void Dependency_property_rows::release_edit_items(const std::function<bool(const erhe::Item_base&)>& gone)
{
    if (!m_edit_items) {
        return;
    }
    bool any_gone = false;
    for (const std::shared_ptr<erhe::Item_base>& item : *m_edit_items) {
        any_gone = any_gone || gone(*item);
    }
    if (!any_gone) {
        return;
    }
    // The gone items leave the session now; the rest get their values back where every abandoned edit ends, out of the
    // message's dispatch (end_lost_edit()).
    std::shared_ptr<std::vector<std::shared_ptr<erhe::Item_base>>> remaining = std::make_shared<std::vector<std::shared_ptr<erhe::Item_base>>>();
    std::vector<std::optional<erhe::property::Local_state>>         before;
    std::vector<std::optional<Property_value>>                      adopted;
    for (std::size_t i = 0; i < m_edit_items->size(); ++i) {
        if (!gone(*(*m_edit_items)[i]) && (i < m_edit_before.size())) {
            remaining->push_back((*m_edit_items)[i]);
            before.push_back(m_edit_before[i]);
            adopted.push_back(m_edit_adopted[i]);
        }
    }
    m_edit_items     = std::move(remaining);
    m_edit_before    = std::move(before);
    m_edit_adopted   = std::move(adopted);
    m_edit_abandoned = true;
}

void Dependency_property_rows::end_held_edit(const Dependency_property& property)
{
    if (is_session_row(property) && m_edit_held.has_value()) {
        const Property_value value = m_edit_held.value();
        bool        differs = false;
        std::string refusal;
        for (std::size_t i = 0; (i < m_items->size()) && refusal.empty(); ++i) {
            differs = differs || !(target(i)->get_value(property) == value);
            static_cast<void>(target(i)->validate_value(property, value, refusal));
        }
        if (!refusal.empty()) {
            log_operations->info("property '{}' edit refused: {}", property.get_name(), refusal);
        } else if (differs) {
            queue_set(property, value);
        }
    }
    clear_edit_session();
}

void Dependency_property_rows::end_edit(const Dependency_property& property)
{
    if (!is_session_row(property)) {
        return;
    }
    end_edit_hooks();
    if (m_context.operation_stack == nullptr) {
        clear_edit_session();
        return;
    }
    // Live edits already wrote the local value (of the recorded property:
    // a writable computed row's setter wrote the stored property it
    // derives from, D26); the operation records the session's before /
    // after and re-applies after (idempotent) so the consequence hook runs
    // once per completed edit.
    const Dependency_property& recorded = recorded_property(property);
    std::vector<std::shared_ptr<Operation>> operations;
    for (std::size_t i = 0; i < m_items->size(); ++i) {
        const std::optional<erhe::property::Local_state> after = target(i)->read_local_state(recorded);
        if (m_edit_adopted[i].has_value() && (after == erhe::property::Local_state{m_edit_adopted[i].value()})) {
            restore_edit_value(i); // the edit ended at the pose it began with
            continue;
        }
        // From a pose back to the authored value is no property change, but a key for autokey.
        const bool keyed_alone = m_edit_adopted[i].has_value() && is_autokeyed(*(*m_items)[i], recorded);
        if ((after == m_edit_before[i]) && !keyed_alone) {
            continue; // the object refused the value, or the edit ended where it began
        }
        if (refuse_kit_write(i, recorded, after)) {
            continue;
        }
        operations.push_back(std::make_shared<Property_set_operation>((*m_items)[i], m_sub_object, recorded, m_edit_before[i], after));
    }
    const std::size_t write_count = operations.size();
    if (write_count > 0) {
        for (const Property_edit_hook& hook : m_edit_hooks) {
            if (hook.commit) {
                hook.commit(*m_items, recorded, operations);
            }
        }
    }
    if (operations.size() > write_count) {
        // The hooks' operations are the edit's follow-ups, made once for every item.
        for (std::size_t i = 0; i < write_count; ++i) {
            std::static_pointer_cast<Property_set_operation>(operations[i])->set_follow_ups(Property_set_follow_ups::none);
        }
    }
    queue_edit(recorded, std::move(operations));
    clear_edit_session();
}

void Dependency_property_rows::queue_edit(const Dependency_property& recorded, std::vector<std::shared_ptr<Operation>>&& operations)
{
    if (operations.empty()) {
        return;
    }
    std::vector<Keying_request> edits;
    std::vector<Pose_adoption>  adoptions;
    for (const std::shared_ptr<Operation>& operation : operations) {
        const std::shared_ptr<Property_set_operation> write = std::dynamic_pointer_cast<Property_set_operation>(operation);
        const std::vector<std::shared_ptr<erhe::Item_base>>::const_iterator i =
            write ? std::find(m_items->begin(), m_items->end(), write->get_item()) : m_items->end();
        const bool is_edited = (i != m_items->end()) && (&write->get_property() == &recorded);
        if (is_edited && m_edit_adopted[static_cast<std::size_t>(std::distance(m_items->begin(), i))].has_value()) {
            adoptions.emplace_back(write->get_item(), std::vector<const Dependency_property*>{&recorded});
        }
        if (!is_edited || !is_autokeyed(*write->get_item(), recorded)) {
            continue; // a hook's write on another item is no edit of the row
        }
        edits.push_back(Keying_request{.item = write->get_item(), .properties = {&recorded}});
    }
    const std::shared_ptr<Operation> keying = edits.empty() ? std::shared_ptr<Operation>{} : make_autokey_operation(m_context, std::move(edits));
    if (keying) {
        operations.push_back(keying);
    }
    if (!adoptions.empty()) {
        // Before all: its undo comes last, when the authored values are back under the pose.
        operations.insert(operations.begin(), std::make_shared<Pose_adoption_operation>(std::move(adoptions)));
    }
    const Operation_outcome outcome = (operations.size() == 1)
        ? m_context.operation_stack->queue(operations.front())
        : m_context.operation_stack->queue(std::make_shared<Compound_operation>(Compound_operation::Parameters{.operations = std::move(operations)}));
    if (outcome == Operation_outcome::refused) {
        restore_edit_values();
    }
}

void Dependency_property_rows::queue_set(const Dependency_property& property, const std::optional<erhe::property::Local_state>& after)
{
    std::vector<Item_write> writes;
    for (std::size_t i = 0; i < m_items->size(); ++i) {
        writes.push_back(Item_write{.index = i, .after = after});
    }
    queue_writes(property, writes);
}

// Queues the writes as one entry, with the before values captured by
// begin_edit(). For a writable computed property (D26) `after` is a value
// of that property: it goes through the setter now, and the operation
// records the stored property the setter wrote.
void Dependency_property_rows::queue_writes(const Dependency_property& property, const std::vector<Item_write>& writes)
{
    if ((m_context.operation_stack == nullptr) || (m_edit_before.size() != m_items->size())) {
        return;
    }
    const Dependency_property& recorded = recorded_property(property);
    const bool computed = (&recorded != &property);
    if (computed || is_written_before_queue(property, writes)) {
        std::vector<std::shared_ptr<Operation>> operations;
        for (const Item_write& write : writes) {
            const std::size_t i = write.index;
            const erhe::property::Property_value* value = write.after.has_value() ? std::get_if<erhe::property::Property_value>(&write.after.value()) : nullptr;
            if (computed && (value == nullptr)) {
                continue; // no local layer to clear, no expression can drive it
            }
            if (!computed && refuse_kit_write(i, property, write.after)) {
                continue;
            }
            adopt_shown_value(i);
            if (computed ? target(i)->set_value(property, *value) : target(i)->apply_local_state(property, write.after)) {
                operations.push_back(std::make_shared<Property_set_operation>((*m_items)[i], m_sub_object, recorded, m_edit_before[i], target(i)->read_local_state(recorded)));
            } else {
                restore_edit_value(i);
            }
        }
        queue_edit(recorded, std::move(operations));
        return;
    }
    Compound_operation::Parameters parameters;
    for (const Item_write& write : writes) {
        if (!refuse_kit_write(write.index, property, write.after)) {
            parameters.operations.push_back(
                std::make_shared<Property_set_operation>((*m_items)[write.index], m_sub_object, property, m_edit_before[write.index], write.after)
            );
        }
    }
    if (parameters.operations.empty()) {
        return;
    }
    if (m_items->size() == 1) {
        m_context.operation_stack->queue(parameters.operations.front());
        return;
    }
    m_context.operation_stack->queue(std::make_shared<Compound_operation>(std::move(parameters)));
}

auto Dependency_property_rows::refuse_kit_write(
    const std::size_t                                 i,
    const Dependency_property&                        property,
    const std::optional<erhe::property::Local_state>& after
) -> bool
{
    erhe::Item_base& item = *(*m_items)[i];
    const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(&item);
    if (!m_sub_object.has_value() && (m_context.level_kits != nullptr) && is_connector_switch_property(property)) {
        const erhe::property::Property_value* const value = after.has_value() ? std::get_if<erhe::property::Property_value>(&after.value()) : nullptr;
        const std::string refusal = (value != nullptr) ? m_context.level_kits->check_connector_switch_write(item, property, *value) : std::string{};
        if (refusal.empty()) {
            return false;
        }
        // The row's live edit already wrote the value: it is taken back, and no undo entry is recorded.
        log_operations->warn("Kit piece value '{}' of '{}' not set: {}", property.get_name(), item.get_name(), refusal);
        static_cast<void>(apply_item_property(m_context, item, *target(i), property, m_edit_before[i]));
        return true;
    }
    if (m_sub_object.has_value() || (m_context.level_kits == nullptr) || !is_kit_layout_property(property) || (node == nullptr) || !carries_kit_layout(*node)) {
        return false;
    }
    const erhe::property::Property_value* const value = after.has_value() ? std::get_if<erhe::property::Property_value>(&after.value()) : nullptr;
    const std::string refusal = (value != nullptr)
        ? m_context.level_kits->check_layout_value_write(item, property, *value)
        : std::string{"a kit layout value is neither cleared nor driven by an expression"};
    if (refusal.empty()) {
        return false;
    }
    // The row's live edit already wrote the value: it is taken back, and no undo entry is recorded.
    log_operations->warn("Kit layout value '{}' of '{}' not set: {}", property.get_name(), item.get_name(), refusal);
    static_cast<void>(apply_item_property(m_context, item, *target(i), property, m_edit_before[i]));
    return true;
}

void Dependency_property_rows::context_menu(const Dependency_property& property, const Property_metadata& metadata)
{
    if (!ImGui::BeginPopupContextItem("property_row_context")) {
        return;
    }
    bool any_local = false;
    for (std::size_t i = 0; i < m_items->size(); ++i) {
        any_local = any_local || target(i)->has_local_value(property);
    }
    const bool playing  = (m_play_hold == Play_hold::playing);
    const bool writable = !property.is_read_only() && !m_items->front()->is_write_sealed(property) && !playing; // D24
    if (ImGui::MenuItem("Reset to default", nullptr, false, any_local && writable)) {
        reset_to_default(property);
    }
    const bool removable = property.is_attached() || erhe::property::Property_registry::get().is_secondary_property(*target(0), property);
    if (removable && ImGui::MenuItem("Remove Property", nullptr, false, any_local && writable)) {
        remove_property(property);
    }
    const bool driven      = target(0)->get_expression(property).has_value();
    // A type with no components (string, object, mat4, asset path, array)
    // is the one Expression::compile refuses.
    const bool can_drive   = !driven && writable && !metadata.is_computed() && (erhe::property::Expression::component_count(property.get_type()) > 0);
    if (ImGui::MenuItem("Edit as expression", nullptr, false, can_drive)) {
        edit_as_expression(property);
    }
    if (ImGui::MenuItem("Remove expression", nullptr, false, driven && writable)) {
        remove_expression(property);
    }
    if (m_sub_object.has_value()) {
        ImGui::EndPopup(); // the entries below act on the item, not its sub-object
        return;
    }
    ImGui::Separator();
    key_menu(property);
    ImGui::Separator();
    if (ImGui::MenuItem("Copy Properties", nullptr, false, (m_items->size() == 1) && (m_context.clipboard != nullptr))) {
        copy_properties();
    }
    const bool can_paste = (m_context.clipboard != nullptr) && m_context.clipboard->has_property_contents() && !m_items->front()->is_sealed() && !playing;
    if (ImGui::MenuItem("Paste Properties", nullptr, false, can_paste)) {
        paste_properties();
    }
    // Style layer (D25): the clipboard bag as the selection's style, named
    // after the item it was copied from; local values stay on top of it.
    if (ImGui::MenuItem("Paste Properties as Style", nullptr, false, can_paste)) {
        paste_properties_as_style();
    }
    bool any_style = false;
    for (const std::shared_ptr<erhe::Item_base>& item : *m_items) {
        any_style = any_style || static_cast<bool>(item->get_style());
    }
    if (ImGui::MenuItem("Clear Style", nullptr, false, any_style && !m_items->front()->is_sealed() && !playing)) {
        clear_style();
    }
    ImGui::EndPopup();
}

auto Dependency_property_rows::get_key_mark(const Dependency_property& property) const -> Key_mark
{
    if (m_sub_object.has_value()) {
        return Key_mark::none;
    }
    // A selection shows a key when every item has one there, a channel when any item has one.
    Key_mark lowest  = Key_mark::key;
    Key_mark highest = Key_mark::none;
    for (const std::shared_ptr<erhe::Item_base>& item : *m_items) {
        Scene_animation* const playback = find_scene_animation(m_context, *item);
        const Key_mark         mark     = (playback != nullptr) ? playback->get_key_mark(*item, property) : Key_mark::none;
        lowest  = std::min(lowest, mark);
        highest = std::max(highest, mark);
    }
    return (lowest == Key_mark::key) ? Key_mark::key : std::min(highest, Key_mark::channel);
}

auto Dependency_property_rows::make_keying_requests(const Dependency_property& property) const -> std::vector<Keying_request>
{
    std::vector<Keying_request> requests;
    for (const std::shared_ptr<erhe::Item_base>& item : *m_items) {
        requests.push_back(Keying_request{.item = item, .properties = {&property}});
    }
    return requests;
}

void Dependency_property_rows::open_key_menu(const Dependency_property& property)
{
    const std::vector<Keying_request> requests = make_keying_requests(property);
    const Insert_key_offer offer = get_insert_key_offer(m_context, requests);
    m_key_refusal              = get_keying_refusal(m_context, nullptr, requests);
    m_key_removable_body_count = offer.removable_body_count;
    m_key_menu_mark            = Key_mark::none;
    m_key_removable            = false;
    m_key_menu_hold            = m_context.operation_stack->get_play_hold(); // asked once, with the rest of the menu
    for (const std::shared_ptr<erhe::Item_base>& item : *m_items) {
        Scene_animation* const playback = find_scene_animation(m_context, *item);
        const std::shared_ptr<erhe::scene::Animation> animation = (playback != nullptr) ? playback->get_edit_animation() : std::shared_ptr<erhe::scene::Animation>{};
        if (!animation) {
            continue;
        }
        const Key_mark mark = playback->get_key_mark(*item, property);
        m_key_menu_mark = std::max(m_key_menu_mark, mark);
        std::size_t channel_index = 0;
        if ((mark == Key_mark::key) && erhe::scene::find_channel(*animation, item.get(), &property, channel_index)) {
            m_key_removable = m_key_removable || (animation->samplers.at(animation->channels.at(channel_index).sampler_index).timestamps.size() > 1);
        }
    }
}

void Dependency_property_rows::key_menu(const Dependency_property& property)
{
    if (ImGui::IsWindowAppearing()) {
        open_key_menu(property);
    }
    const bool is_playing = (m_key_menu_hold == Play_hold::playing); // a play refuses every key entry
    const bool choose_animation = ImGui::BeginMenu("Insert Key", m_key_refusal.empty() && !is_playing);
    if (is_playing) {
        play_gate_tooltip(*m_context.operation_stack, m_key_menu_hold, "Insert Key");
    } else if (!m_key_refusal.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::BeginTooltip();
        erhe::imgui::recorded_text(m_key_refusal); // readable through get_imgui_items
        ImGui::EndTooltip();
    }
    if (choose_animation) {
        const Scene_root* const scene_root = find_scene_root_for_item(m_context, *m_items->front());
        const Content_library* const library = (scene_root != nullptr) ? scene_root->get_content_library().get() : nullptr;
        if (library != nullptr) {
            const std::vector<std::shared_ptr<erhe::scene::Animation>>& animations = library->get_all<erhe::scene::Animation>();
            if (ImGui::IsWindowAppearing()) {
                const std::vector<Keying_request> requests = make_keying_requests(property);
                const std::shared_ptr<erhe::scene::Animation> edit_animation = scene_root->get_scene_animation().get_edit_animation();
                std::unordered_map<std::string_view, std::size_t> name_counts;
                for (const std::shared_ptr<erhe::scene::Animation>& animation : animations) {
                    ++name_counts[animation->get_name()];
                }
                m_key_menu_targets.clear();
                for (const std::shared_ptr<erhe::scene::Animation>& animation : animations) {
                    Insert_key_offer offer = get_insert_key_offer(m_context, requests, {}, Keying_target{animation});
                    m_key_menu_targets.push_back(Key_menu_target{
                        .animation_id = animation->get_id(),
                        .label        = (name_counts.at(animation->get_name()) > 1) ? animation->get_reference_path() : animation->get_name(),
                        .refusal      = std::move(offer.refusal),
                        .selected     = (animation == edit_animation)
                    });
                }
                Insert_key_offer offer = get_insert_key_offer(m_context, requests, {}, Keying_target{std::in_place});
                m_key_menu_targets.push_back(Key_menu_target{.animation_id = {}, .label = "Create New", .refusal = std::move(offer.refusal)});
            }

            for (std::size_t index = 0; index < m_key_menu_targets.size(); ++index) {
                const Key_menu_target& target = m_key_menu_targets[index];
                ImGui::PushID(static_cast<int>(index));
                if (ImGui::MenuItem(target.label.c_str(), nullptr, target.selected, target.refusal.empty())) {
                    Keying_target choice{std::in_place};
                    if (target.animation_id.has_value()) {
                        const std::vector<std::shared_ptr<erhe::scene::Animation>>::const_iterator it = std::find_if(
                            animations.begin(), animations.end(),
                            [&target](const std::shared_ptr<erhe::scene::Animation>& animation) {
                                return animation->get_id() == target.animation_id.value();
                            }
                        );
                        if (it != animations.end()) {
                            choice = *it;
                        } else {
                            choice.reset();
                        }
                    }
                    if (choice.has_value()) {
                        static_cast<void>(insert_keys(m_context, make_keying_requests(property), Insert_keys_parameters{.target = std::move(choice)}));
                    }
                }
                if (!target.refusal.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::BeginTooltip();
                    erhe::imgui::recorded_text(target.refusal);
                    ImGui::EndTooltip();
                }
                ImGui::PopID();
            }
        }
        ImGui::EndMenu();
    }
    if ((m_key_removable_body_count > 0) && ImGui::MenuItem(get_remove_body_label(m_key_removable_body_count).c_str(), nullptr, false, !is_playing)) {
        static_cast<void>(insert_keys(m_context, make_keying_requests(property), Insert_keys_parameters{.bodies = Keying_bodies::removed_by_entry}));
    }
    if ((m_key_removable_body_count > 0) && is_playing) {
        play_gate_tooltip(*m_context.operation_stack, m_key_menu_hold, "Insert Key");
    }
    if (ImGui::MenuItem("Remove Key", nullptr, false, m_key_removable && !is_playing)) {
        remove_key(property);
    }
    if (is_playing) {
        play_gate_tooltip(*m_context.operation_stack, m_key_menu_hold, "Remove Key");
    } else if ((m_key_menu_mark == Key_mark::key) && !m_key_removable && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("The only key of its channel: Remove Channel takes both away");
    }
    const bool has_channel = (m_key_menu_mark != Key_mark::none);
    if (ImGui::MenuItem("Remove Channel", nullptr, false, has_channel && !is_playing)) {
        remove_channel(property);
    }
    play_gate_tooltip(*m_context.operation_stack, m_key_menu_hold, "Remove Channel");
    if (ImGui::MenuItem("Show in Animation Window", nullptr, false, has_channel && (m_context.animation_window != nullptr))) {
        show_in_animation_window(property);
    }
}

void Dependency_property_rows::show_in_animation_window(const Dependency_property& property)
{
    const std::vector<std::shared_ptr<erhe::Item_base>>::const_iterator i = std::find_if(
        m_items->begin(), m_items->end(),
        [this, &property](const std::shared_ptr<erhe::Item_base>& item) -> bool {
            Scene_animation* const playback = find_scene_animation(m_context, *item);
            return (playback != nullptr) && (playback->get_key_mark(*item, property) != Key_mark::none);
        }
    );
    if (i == m_items->end()) {
        return;
    }
    m_context.animation_window->set_animation(find_scene_animation(m_context, **i)->get_edit_animation());
    m_context.animation_window->show_channels(*m_items, property);
}

void Dependency_property_rows::remove_key(const Dependency_property& property)
{
    if (m_context.operation_stack->refuse_during_play("Remove Key")) {
        return;
    }
    std::string                      refusal;
    const std::shared_ptr<Operation> operation = make_delete_keys_operation(m_context, make_keying_requests(property), {}, refusal);
    if (!refusal.empty()) {
        m_context.operation_stack->note_refusal("Remove Key: " + refusal);
    }
    if (operation) {
        static_cast<void>(m_context.operation_stack->queue(operation));
    }
}

void Dependency_property_rows::remove_channel(const Dependency_property& property)
{
    if (m_context.operation_stack->refuse_during_play("Remove Channel")) {
        return;
    }
    std::string                      refusal;
    const std::shared_ptr<Operation> operation = make_remove_channels_operation(m_context, make_keying_requests(property), refusal);
    if (!refusal.empty()) {
        m_context.operation_stack->note_refusal("Remove Channel: " + refusal);
    }
    if (operation) {
        m_context.operation_stack->queue(operation);
    }
}

void Dependency_property_rows::reset_to_default(const Dependency_property& property)
{
    begin_edit(property);
    queue_set(property, std::nullopt);
    clear_edit_session();
}

namespace {

// A value in formula form: components separated by commas, bool as 1 / 0, an
// enumeration as its integer. Empty for a type no expression drives.
[[nodiscard]] auto to_formula(const Property_value& value) -> std::string
{
    std::string text;
    const auto number = [](const float f) { return erhe::property::to_string(Property_value{f}); };
    switch (erhe::property::type_of(value)) {
        case Property_type::boolean:     text = std::get<bool>(value) ? "1" : "0"; break;
        case Property_type::integer:     text = std::to_string(std::get<int>(value)); break;
        case Property_type::floating:    text = number(std::get<float>(value)); break;
        case Property_type::vec2:        { const glm::vec2 v = std::get<glm::vec2>(value); text = number(v.x) + ", " + number(v.y); break; }
        case Property_type::vec3:        { const glm::vec3 v = std::get<glm::vec3>(value); text = number(v.x) + ", " + number(v.y) + ", " + number(v.z); break; }
        case Property_type::vec4:        { const glm::vec4 v = std::get<glm::vec4>(value); text = number(v.x) + ", " + number(v.y) + ", " + number(v.z) + ", " + number(v.w); break; }
        case Property_type::quat:        { const glm::quat q = std::get<glm::quat>(value); text = number(q.x) + ", " + number(q.y) + ", " + number(q.z) + ", " + number(q.w); break; }
        case Property_type::enumeration: text = std::to_string(std::get<erhe::property::Enum_value>(value).value); break;
        case Property_type::ivec2:       { const glm::ivec2 v = std::get<glm::ivec2>(value); text = std::to_string(v.x) + ", " + std::to_string(v.y); break; }
        case Property_type::ivec3:       { const glm::ivec3 v = std::get<glm::ivec3>(value); text = std::to_string(v.x) + ", " + std::to_string(v.y) + ", " + std::to_string(v.z); break; }
        case Property_type::ivec4:       { const glm::ivec4 v = std::get<glm::ivec4>(value); text = std::to_string(v.x) + ", " + std::to_string(v.y) + ", " + std::to_string(v.z) + ", " + std::to_string(v.w); break; }
        case Property_type::double_floating: text = erhe::property::to_string(Property_value{std::get<double>(value)}); break;
        case Property_type::string:      break;
        case Property_type::object:      break;
        case Property_type::weak_object: break;
        case Property_type::mat4:        break; // 16 components: not an expression target
        case Property_type::asset_path:  break;
        case Property_type::float_array: break; // any component count: not an expression target
        case Property_type::int_array:   break;
        case Property_type::string_array: break;
    }
    return text;
}

} // anonymous namespace

// Starts a formula from the authored value of each item that has none, so the
// row turns into an editable expression that evaluates to the same value.
void Dependency_property_rows::edit_as_expression(const Dependency_property& property)
{
    begin_edit(property);
    std::vector<Item_write> writes;
    for (std::size_t i = 0; i < m_items->size(); ++i) {
        std::string text = target(i)->get_expression(property).has_value() ? std::string{} : to_formula(target(i)->get_animation_base_value(property));
        if (!text.empty()) {
            writes.push_back(Item_write{.index = i, .after = erhe::property::Local_state{erhe::property::Expression_text{std::move(text)}}});
        }
    }
    queue_writes(property, writes);
    clear_edit_session();
}

// Bakes the result of each item's expression as its local value.
void Dependency_property_rows::remove_expression(const Dependency_property& property)
{
    begin_edit(property);
    std::vector<Item_write> writes;
    for (std::size_t i = 0; i < m_items->size(); ++i) {
        if (target(i)->get_expression(property).has_value()) {
            writes.push_back(Item_write{.index = i, .after = erhe::property::Local_state{target(i)->get_animation_base_value(property)}});
        }
    }
    queue_writes(property, writes);
    clear_edit_session();
}

void Dependency_property_rows::copy_properties()
{
    if ((m_context.clipboard == nullptr) || (m_items->size() != 1)) {
        return;
    }
    m_context.clipboard->set_property_contents(erhe::property::Property_set::read_local_values(*m_items->front()), m_items->front()->get_name());
}

void Dependency_property_rows::paste_properties_as_style()
{
    if ((m_context.clipboard == nullptr) || !m_context.clipboard->has_property_contents()) {
        return;
    }
    const std::shared_ptr<Compound_operation> compound = make_style_from_values(
        m_context,
        *m_items,
        m_context.clipboard->get_property_contents(),
        m_context.clipboard->get_property_contents_name()
    );
    if (compound) {
        m_context.operation_stack->queue(compound);
    }
}

void Dependency_property_rows::clear_style()
{
    Compound_operation::Parameters parameters;
    for (const std::shared_ptr<erhe::Item_base>& item : *m_items) {
        if (item->is_sealed() || !item->get_style()) {
            continue;
        }
        parameters.operations.push_back(std::make_shared<Style_set_operation>(item, item->get_style(), nullptr));
    }
    if (parameters.operations.empty()) {
        return;
    }
    m_context.operation_stack->queue(std::make_shared<Compound_operation>(std::move(parameters)));
}

namespace {

// The Kit_piece record a paste of the values leaves on the item: the refusal of the record and of its connector switches (U33).
[[nodiscard]] auto check_pasted_kit_record(const Level_kits& level_kits, const erhe::Item_base& item, const erhe::property::Property_set& values) -> std::string
{
    const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(&item);
    std::optional<Kit_piece_data> record = (node != nullptr) ? read_kit_piece(*node) : std::optional<Kit_piece_data>{};
    for (const erhe::property::Property_set::Entry& entry : values.entries()) {
        const std::string* const text = std::get_if<std::string>(&entry.value);
        if (text == nullptr) {
            continue;
        }
        if (entry.property == &Kit_piece::shape_property.get()) {
            record = Kit_piece_data{.shape = *text, .parameters = record.has_value() ? record->parameters : std::string{}};
        } else if ((entry.property == &Kit_piece::parameters_property.get()) && record.has_value()) {
            record->parameters = *text;
        }
    }
    const std::optional<Kit_piece_data> record_before = (node != nullptr) ? read_kit_piece(*node) : std::optional<Kit_piece_data>{};
    if (record_before.has_value() && ((record->shape != record_before->shape) || (record->parameters != record_before->parameters))) {
        const std::string refusal = level_kits.check_record_write(*node, record.value());
        if (!refusal.empty()) {
            return refusal;
        }
    }
    for (const erhe::property::Property_set::Entry& entry : values.entries()) {
        if (!is_connector_switch_property(*entry.property)) {
            continue;
        }
        if (!record.has_value()) {
            return fmt::format("'{}' is not a kit piece", item.get_name());
        }
        const std::string refusal = level_kits.check_connector_switch_write(record.value(), *entry.property, entry.value);
        if (!refusal.empty()) {
            return refusal;
        }
    }
    return {};
}

} // anonymous namespace

void Dependency_property_rows::paste_properties()
{
    if ((m_context.clipboard == nullptr) || (m_context.operation_stack == nullptr)) {
        return;
    }
    const erhe::property::Property_set& source = m_context.clipboard->get_property_contents();
    const erhe::property::Property_registry& registry = erhe::property::Property_registry::get();
    Compound_operation::Parameters parameters;
    for (const std::shared_ptr<erhe::Item_base>& item : *m_items) {
        if (item->is_sealed()) {
            continue; // D24
        }
        // A node that is no kit piece has no mesh of a kit brush for a piece's record.
        const erhe::scene::Node* const node     = dynamic_cast<const erhe::scene::Node*>(item.get());
        const bool                     is_piece = (node != nullptr) && carries_kit_piece(*node);
        // Only the properties this item's type has (by identity, not name).
        erhe::property::Property_set filtered;
        for (const erhe::property::Property_set::Entry& entry : source.entries()) {
            if (entry.property->is_read_only()) {
                continue;
            }
            // Step 41: an attachment belongs to the piece it was made on; a pasted one would name another owner.
            if (entry.property == &Kit_piece::attachment_property.get()) {
                continue;
            }
            // S1.3: a surface attachment belongs to the piece under its support; a pasted one would name another place.
            if (entry.property == &Kit_piece::surface_attachment_property.get()) {
                continue;
            }
            if (!is_piece && is_piece_record_property(*entry.property)) {
                continue;
            }
            // The brush placement names the brush the item's own mesh was made from.
            if (entry.property->get_owner_type() == Brush_placement::property_owner_type()) {
                continue;
            }
            if (registry.find_for_object(item->get_property_owner_type(), registry.qualified_name(*entry.property)) == entry.property) {
                filtered.set(*entry.property, entry.value);
            }
        }
        // The record the paste leaves on a piece and its connector switches (U33) are checked; a refusal pastes nothing.
        if (m_context.level_kits != nullptr) {
            const std::string refusal = check_pasted_kit_record(*m_context.level_kits, *item, filtered);
            if (!refusal.empty()) {
                log_operations->warn("Paste Properties onto '{}' refused, nothing pasted: {}", item->get_name(), refusal);
                return;
            }
        }
        if (!filtered.empty()) {
            parameters.operations.push_back(
                std::make_shared<Property_set_apply_operation>(std::vector<std::shared_ptr<erhe::Item_base>>{item}, std::move(filtered))
            );
        }
    }
    if (parameters.operations.empty()) {
        return;
    }
    if (parameters.operations.size() == 1) {
        m_context.operation_stack->queue(parameters.operations.front());
    } else {
        m_context.operation_stack->queue(std::make_shared<Compound_operation>(std::move(parameters)));
    }
}

}
