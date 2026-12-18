#include "game/map_presenter.hpp"

#include "game/ui_style.hpp"
#include "attack_odds.hpp"
#include "game_state.hpp"
#include "map_view_source.hpp"
#include "map_window.hpp"
#include "player_view.hpp"
#include "tile_renderer.hpp"
#include "tiles.hpp"

#include <imgui/imgui.h>

#include <array>
#include <cmath>
#include <optional>
#include <span>

namespace hextiles {

namespace {

constexpr double   blinks_per_second = 1.5;
constexpr int      no_unit_tile      = 7;           // special unit tile
constexpr uint32_t selection_color   = 0xff00ffffu; // 0xAABBGGRR
constexpr uint32_t move_color        = 0xff40ff40u;
constexpr uint32_t attack_color      = 0xff3030ffu;
constexpr uint32_t path_color        = 0xffffffffu;

}

Map_presenter::Map_presenter(Map_window& map_window, Map_view_source& source, const Tile_renderer& tile_renderer, const Tiles& tiles)
    : m_map_window   {map_window}
    , m_source       {&source}
    , m_tile_renderer{tile_renderer}
    , m_tiles        {tiles}
{
}

void Map_presenter::set_source(Map_view_source& source)
{
    m_source      = &source;
    m_is_blinking = false;
}

void Map_presenter::start()
{
    const Map& terrain = m_source->get_view()->known_terrain.terrain;
    m_unit_tiles.reset(terrain.width(), terrain.height(), m_tile_renderer.get_special_unit_tile(Special_unit_tiles::fog_of_war));
    m_is_blinking = false;
    m_map_window.set_map(&terrain, &m_unit_tiles);
}

void Map_presenter::update_view()
{
    const Player_view& view      = *m_source->get_view();
    const unit_tile_t  fog       = m_tile_renderer.get_special_unit_tile(Special_unit_tiles::fog_of_war);
    const unit_tile_t  half_fog  = m_tile_renderer.get_special_unit_tile(Special_unit_tiles::half_fog_of_war);
    const unit_tile_t  no_unit   = m_tile_renderer.get_special_unit_tile(no_unit_tile);
    view.known_terrain.terrain.for_each_tile(
        [this, &view, fog, half_fog, no_unit](const Tile_coordinate position) -> void {
            const bool is_known = view.known_terrain.is_known(position);
            m_unit_tiles.set_unit_tile(position, view.is_visible(position) ? no_unit : (is_known ? half_fog : fog));
        }
    );
    for (const Unit& unit : view.own_units) {
        m_unit_tiles.set_unit_tile(unit.location, get_unit_tile(unit.location, no_unit_id));
    }
    for (const Enemy_unit& unit : view.enemy_units) {
        m_unit_tiles.set_unit_tile(unit.location, get_unit_tile(unit.location, no_unit_id));
    }
    m_is_blinking = false;
    update_selection();
}

void Map_presenter::update_selection()
{
    restore_blink();
    draw_selected_unit();
    update_markers();
}

void Map_presenter::update_blink(const double time_s)
{
    const bool shows_unit = std::fmod(time_s * blinks_per_second, 1.0) < 0.6;
    if (shows_unit != m_shows_unit) {
        m_shows_unit = shows_unit;
        draw_selected_unit();
    }
}

void Map_presenter::odds_imgui(const Attack_odds& odds, const glm::vec2 center, const float half_height)
{
    constexpr float gap = 6.0f;

    // Beside the hex, on the side with more room
    const bool is_above = center.y > (0.5f * ImGui::GetIO().DisplaySize.y);
    ImGui::SetNextWindowPos(
        ImVec2{center.x, is_above ? (center.y - half_height - gap) : (center.y + half_height + gap)},
        ImGuiCond_Always,
        ImVec2{0.5f, is_above ? 1.0f : 0.0f}
    );
    if (ImGui::BeginTooltip()) {
        ImGui::TextUnformatted(odds.chance_text.c_str());
        ImGui::TextUnformatted(odds.left_text.c_str());
        ImGui::TextDisabled("%s", odds.assumption_text.c_str());
        if (!odds.notes.empty()) {
            ImGui::TextColored(warning_color, "%s", odds.notes.front().c_str());
        }
        ImGui::EndTooltip();
    }
}

void Map_presenter::restore_blink()
{
    if (m_is_blinking) {
        m_unit_tiles.set_unit_tile(m_blink_position, get_unit_tile(m_blink_position, no_unit_id));
        m_is_blinking = false;
    }
}

void Map_presenter::draw_selected_unit()
{
    const Unit* const unit = m_source->get_selected_unit();
    if (unit == nullptr) {
        return;
    }
    m_unit_tiles.set_unit_tile(
        unit->location,
        m_shows_unit ? m_tile_renderer.get_single_unit_tile(unit->player, unit->type) : get_unit_tile(unit->location, unit->id)
    );
    m_blink_position = unit->location;
    m_is_blinking    = true;
}

void Map_presenter::update_markers()
{
    m_markers.clear();
    for (const Neighbor_hex& neighbor : m_source->get_neighbors()) {
        const uint32_t color = (neighbor.use == Neighbor_use::attack) ? attack_color : move_color;
        m_markers.push_back(Map_marker{.position = neighbor.position, .color = color});
        m_markers.push_back(Map_marker{.position = neighbor.position, .shape = Map_marker_shape::dot, .color = color});
    }
    const std::span<const Tile_coordinate> path = m_source->get_move_to_path();
    for (const Tile_coordinate position : path) {
        m_markers.push_back(Map_marker{.position = position, .shape = Map_marker_shape::dot, .color = path_color});
    }
    if (!path.empty()) {
        m_markers.push_back(Map_marker{.position = path.back(), .color = path_color});
    }
    const std::optional<Tile_coordinate> selected_hex = m_source->get_selected_hex();
    if (selected_hex.has_value()) {
        m_markers.push_back(Map_marker{.position = selected_hex.value(), .color = selection_color});
    }
    m_map_window.set_markers(m_markers);
}

// The city when there is one, the unit when it is alone, and otherwise what kinds of units are there
auto Map_presenter::get_unit_tile(const Tile_coordinate position, const unit_id_t ignored_unit) const -> unit_tile_t
{
    const Player_view&                      view = *m_source->get_view();
    int                                     unit_count  {0};
    int                                     first_player{0};
    unit_t                                  first_type  {Unit_none};
    std::optional<unit_tile_t>              city_tile;
    std::array<int, Battle_type::bit_count> battle_type_players{}; // 0 is no player

    const auto visit = [&](const int player, const unit_t type) -> void {
        const Unit_type& unit_type = m_tiles.get_unit_type(type);
        if (unit_type.city_size > 0) {
            city_tile = m_tile_renderer.get_single_unit_tile(player, type);
        }
        battle_type_players[unit_type.battle_type] = player + 1;
        if (unit_count == 0) {
            first_player = player;
            first_type   = type;
        }
        ++unit_count;
    };
    for (const Unit& unit : view.own_units) {
        if ((unit.location == position) && (unit.id != ignored_unit) && (unit.carrier == no_unit_id)) {
            visit(unit.player, unit.type);
        }
    }
    for (const Enemy_unit& unit : view.enemy_units) {
        if (unit.location == position) {
            visit(unit.player, unit.type);
        }
    }

    if (city_tile.has_value()) {
        return city_tile.value();
    }
    if (unit_count == 0) {
        return m_tile_renderer.get_special_unit_tile(no_unit_tile);
    }
    if (unit_count == 1) {
        return m_tile_renderer.get_single_unit_tile(first_player, first_type);
    }
    return m_tile_renderer.get_multi_unit_tile(battle_type_players);
}

} // namespace hextiles
