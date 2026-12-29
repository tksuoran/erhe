#include "game/product_combo.hpp"

#include "game/ui_style.hpp"
#include "game_rules.hpp"
#include "game_state.hpp"
#include "player_control.hpp"
#include "tile_renderer.hpp"
#include "tiles.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

#include <imgui/imgui.h>

#include <algorithm>

namespace power_deluxe {

namespace {

constexpr int image_scale = 2;

}

auto get_product_state(const Player_view& view, const Tiles& tiles, const Unit& city, const unit_t type) -> Product_state
{
    Product_state state{.type = type, .kept = get_kept_progress(tiles, city, type)};
    if (type == Unit_none) {
        return state;
    }
    const Unit_type& unit_type = tiles.get_unit_type(type);
    state.tech_level = unit_type.tech_level;
    state.time       = get_production_time(tiles, view.known_terrain.terrain, city, type, view.parameters.production_factor);
    if (!can_be_produced_at(tiles, view.known_terrain.terrain, unit_type, city.location)) {
        state.block = Product_block::no_way_out;
    } else if (unit_type.tech_level > get_usable_technology(view.technology, view.parameters.technology_factor)) {
        state.block = Product_block::technology;
    }
    return state;
}

void get_product_states(const Player_view& view, const Tiles& tiles, const Unit& city, std::vector<Product_state>& out_states)
{
    out_states.clear();
    out_states.push_back(get_product_state(view, tiles, city, Unit_none));
    const unit_t end = static_cast<unit_t>(tiles.get_unit_type_count());
    for (unit_t type = Unit_none + 1; type < end; ++type) {
        if (can_be_produced(tiles.get_unit_type(type))) {
            out_states.push_back(get_product_state(view, tiles, city, type));
        }
    }
    std::sort(out_states.begin() + 1, out_states.end(), [](const Product_state& a, const Product_state& b) -> bool {
        const bool is_a_open = a.block == Product_block::none;
        const bool is_b_open = b.block == Product_block::none;
        return (is_a_open != is_b_open) ? is_a_open : (a.type < b.type);
    });
}

void product_list(Player_control& control, const Player_view& view, const Tiles& tiles, Tile_renderer& tile_renderer, const Unit& city)
{
    const bool is_idle = city.production == Unit_none;
    if (row_selectable("None", is_idle)) {
        control.set_production(city.id, Unit_none);
    }
    const int kept_by_none = get_kept_progress(tiles, city, Unit_none);
    if (kept_by_none != city.production_progress) {
        same_line_at(scaled(180.0f));
        ImGui::TextDisabled("keeps %d of %d", kept_by_none, city.production_progress);
    }
    const unit_t end = static_cast<unit_t>(tiles.get_unit_type_count());
    for (unit_t type = Unit_none + 1; type < end; ++type) {
        const Unit_type& unit_type = tiles.get_unit_type(type);
        if (!can_be_produced(unit_type)) {
            continue;
        }
        const Product_state state        = get_product_state(view, tiles, city, type);
        const bool          is_available = state.block == Product_block::none;
        ImGui::PushID(type);
        begin_row_image(Tile_renderer::get_image_size(image_scale).y);
        tile_renderer.unit_image(tile_renderer.get_single_unit_tile(city.player, type), image_scale);
        end_row_image();
        ImGui::BeginDisabled(!is_available);
        if (row_selectable(unit_type.name.c_str(), type == city.production)) {
            control.set_production(city.id, type);
        }
        ImGui::EndDisabled();
        same_line_at(scaled(180.0f));
        if (is_available) {
            const int kept = state.kept;
            const int time = state.time;
            if (kept == city.production_progress) {
                ImGui::TextDisabled("%d turn%s", time, (time == 1) ? "" : "s");
            } else {
                ImGui::TextDisabled("%d turn%s, keeps %d of %d", time, (time == 1) ? "" : "s", kept, city.production_progress);
            }
        } else if (state.block == Product_block::no_way_out) {
            ImGui::TextDisabled("no way out of the city");
        } else {
            ImGui::TextDisabled("technology %d", unit_type.tech_level);
        }
        ImGui::PopID();
    }
}

void product_combo(
    Player_control&    control,
    const Player_view& view,
    const Tiles&       tiles,
    Tile_renderer&     tile_renderer,
    const Unit&        city,
    const char* const  label,
    const char* const  debug_label,
    const float        width
)
{
    const bool is_idle     = city.production == Unit_none;
    const char* const name = is_idle ? "None" : tiles.get_unit_type(city.production).name.c_str();

    ImGui::BeginDisabled(!control.is_own_turn());
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo(label, name, ImGuiComboFlags_HeightLargest)) {
        product_list(control, view, tiles, tile_renderer, city);
        ImGui::EndCombo();
    } else {
        erhe::imgui::set_item_debug_label(debug_label);
    }
    ImGui::EndDisabled();
}

} // namespace power_deluxe
