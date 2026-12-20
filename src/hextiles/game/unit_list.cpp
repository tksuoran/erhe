#include "game/unit_list.hpp"

#include "game_state.hpp"
#include "player_view.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <utility>

namespace hextiles {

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

} // namespace hextiles
