#include "game/unit_list.hpp"

#include "game/ui_style.hpp"
#include "game_state.hpp"
#include "page_window.hpp"
#include "player_view.hpp"
#include "touch_ui.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdarg>
#include <utility>

namespace power_deluxe {

Unit_list::Unit_list(Filter filter, Compare compare)
    : m_filter {std::move(filter)}
    , m_compare{std::move(compare)}
{
}

void Unit_list::on_change()
{
    m_is_old = true;
}

void Unit_list::update(const Player_view& view)
{
    ImGuiTableSortSpecs* const specs = ImGui::TableGetSortSpecs();
    if (!m_is_old && ((specs == nullptr) || !specs->SpecsDirty)) {
        return;
    }
    m_is_old = false;
    m_ids.clear();
    for (const Unit& unit : view.own_units) {
        if (m_filter(unit)) {
            m_ids.push_back(unit.id);
        }
    }
    if (specs == nullptr) {
        return;
    }
    specs->SpecsDirty = false;
    if (specs->SpecsCount == 0) {
        return;
    }
    const ImGuiTableColumnSortSpecs& spec = specs->Specs[0];
    std::sort(
        m_ids.begin(), m_ids.end(),
        [this, &view, &spec](const unit_id_t a, const unit_id_t b) -> bool {
            const int order = m_compare(*view.find_own_unit(a), *view.find_own_unit(b), static_cast<int>(spec.ColumnUserID));
            if (order == 0) {
                return a < b;
            }
            return (spec.SortDirection == ImGuiSortDirection_Descending) ? (order > 0) : (order < 0);
        }
    );
}

auto Unit_list::get_ids() const -> const std::vector<unit_id_t>&
{
    return m_ids;
}

namespace {

constexpr std::size_t max_touch_column_count = 16;

[[nodiscard]] auto get_cell_padding() -> float
{
    return dp(6.0f);
}

constexpr float back_size  = 56.0f;
constexpr float back_room  = back_size + 8.0f;
constexpr float least_name = 80.0f; // of the first header beside Back, wide enough for a finger

// Back goes first, since the header item behind it covers its whole cell
void header_row(Page_window& page)
{
    const float height = dp(back_size);
    next_header_row(height);
    for (int column = 0, end = ImGui::TableGetColumnCount(); column < end; ++column) {
        if (!ImGui::TableSetColumnIndex(column)) {
            continue;
        }
        if (column == 0) {
            ImGuiWindow* const window = ImGui::GetCurrentWindow();
            const ImVec2       cursor = ImGui::GetCursorScreenPos();
            const ImVec2       extent = window->DC.CursorMaxPos;
            Touch_place        place{Dp_rectangle{}};
            place.min = ImVec2{cursor.x, cursor.y - (0.5f * (height - ImGui::GetTextLineHeight()))};
            place.max = ImVec2{place.min.x + height, place.min.y + height};
            page.back_button(place);
            window->DC.CursorMaxPos = extent; // the row does not grow by it
            ImGui::SetCursorScreenPos(ImVec2{cursor.x + dp(back_room), cursor.y});
        }
        ImGui::PushID(column);
        ImGui::TableHeader(ImGui::TableGetColumnName(column));
        ImGui::PopID();
    }
}

}

auto get_touch_row_height() -> float
{
    return std::max(dp(52.0f), ImGui::GetFrameHeight());
}

auto begin_touch_list(Page_window& page, const char* const name, const std::span<const Touch_column> columns, const float first_column_width) -> int
{
    const float padding   = get_cell_padding();
    const float available = ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ScrollbarSize;
    const float arrow     = ImGui::GetFontSize(); // of the sort, beside the name in the header
    std::array<float, max_touch_column_count> widths{};
    float       used      = 2.0f * padding; // the outer sides of the table
    int         count     = 0;
    for (std::size_t i = 0; (i < columns.size()) && (i < widths.size()); ++i) {
        const float header = ImGui::CalcTextSize(columns[i].name).x + arrow;
        const float width  = std::ceil(
            (i == 0)
                ? std::max(first_column_width, dp(back_room) + std::max(dp(least_name), header))
                : std::max({dp(56.0f), ImGui::CalcTextSize(columns[i].widest).x, header})
        );
        used += width + (2.0f * padding) + 1.0f;
        if ((i > 1) && (used > available)) { // the second one takes the room that there is: a list of names alone tells too little
            break;
        }
        widths[i] = width;
        ++count;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2{padding, 0.0f});
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, 0.0f);
    const ImGuiTableFlags flags =
        ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_PadOuterX | ImGuiTableFlags_ScrollY |
        ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings;
    ImGui::PushID(count); // the columns of a table do not change
    if (!ImGui::BeginTable(name, count, flags)) {
        ImGui::PopID();
        ImGui::PopStyleVar(2);
        return 0;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    for (int i = 0; i < count; ++i) {
        const std::size_t column = static_cast<std::size_t>(i);
        const bool        is_last = (i + 1) == count; // it takes the rest of the width
        ImGui::TableSetupColumn(
            columns[column].name,
            is_last ? ImGuiTableColumnFlags_WidthStretch : ImGuiTableColumnFlags_WidthFixed,
            is_last ? 0.0f : widths[column],
            static_cast<ImGuiID>(columns[column].id)
        );
    }
    header_row(page);
    return count;
}

void end_touch_list()
{
    ImGui::EndTable();
    ImGui::PopID();
    ImGui::PopStyleVar(2);
}

auto touch_list_row(const std::string_view label, const bool is_selected) -> bool
{
    ImGui::TableNextRow(ImGuiTableRowFlags_None, get_touch_row_height());
    ImGui::TableNextColumn();
    const ImVec2 start      = ImGui::GetCursorScreenPos();
    const bool   is_pressed = ImGui::Selectable("##row", is_selected, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap, ImVec2{0.0f, get_touch_row_height()});
    erhe::imgui::set_item_debug_label(label);
    ImGui::SetCursorScreenPos(start);
    return is_pressed;
}

void touch_list_cell(const float item_height)
{
    ImGui::TableNextColumn();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::floor(0.5f * (get_touch_row_height() - item_height)));
}

void touch_list_text(const ImVec4& color, const char* const format, ...)
{
    touch_list_cell(ImGui::GetTextLineHeight());
    va_list arguments;
    va_start(arguments, format);
    ImGui::TextColoredV(color, format, arguments);
    va_end(arguments);
}

} // namespace power_deluxe
