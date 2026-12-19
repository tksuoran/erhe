#include "game/map_presenter.hpp"

#include "game/ui_style.hpp"
#include "attack_odds.hpp"
#include "game_state.hpp"
#include "map_view_source.hpp"
#include "map_window.hpp"
#include "player_control.hpp"
#include "player_view.hpp"
#include "tile_renderer.hpp"
#include "tile_shape.hpp"
#include "tiles.hpp"

#include <imgui/imgui.h>

#include <array>
#include <optional>
#include <span>

namespace hextiles {

namespace {

constexpr int      no_unit_tile      = 7;           // special unit tile
constexpr uint32_t selection_color   = 0xff00ffffu; // 0xAABBGGRR
constexpr uint32_t move_color        = 0xff40ff40u;
constexpr uint32_t attack_color      = 0xff3030ffu;
constexpr uint32_t path_color        = 0xffffffffu;
constexpr uint32_t range_color       = 0xffff10ffu; // of the border of the range and of the hexes with enemies in it

}

Map_presenter::Map_presenter(
    Map_window&          map_window,
    Player_control&      control,
    const Tile_renderer& tile_renderer,
    ISound_output&       sound_output
)
    : m_map_window   {map_window}
    , m_source       {&control}
    , m_control      {&control}
    , m_tile_renderer{tile_renderer}
    , m_animation    {}
    , m_sounds       {nullptr, sound_output}
{
}

void Map_presenter::set_source(Map_view_source& source, const Player_control* const control)
{
    m_source        = &source;
    m_control       = control;
    m_selected_unit = no_unit_id;
    m_animation.clear();
    m_animation.set_tiles(nullptr);
    m_sounds   .start((control != nullptr) ? Listener::player : Listener::observer);
    m_sounds   .set_tiles(nullptr);
}

void Map_presenter::set_settings(const View_settings& settings)
{
    m_animation.set_settings(settings);
    m_sounds   .set_settings(settings);
}

void Map_presenter::start()
{
    const Map& terrain = m_source->get_view()->known_terrain.terrain;
    m_unit_tiles.reset(terrain.width(), terrain.height(), m_tile_renderer.get_special_unit_tile(Special_unit_tiles::fog_of_war));
    m_animation.set_tiles(m_source->get_tiles());
    m_sounds   .set_tiles(m_source->get_tiles());
    m_selected_unit   = no_unit_id;
    m_are_sprites_old = true;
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
    follow_selection();
    for (const Unit& unit : view.own_units) {
        m_unit_tiles.set_unit_tile(unit.location, get_unit_tile(unit.location));
    }
    for (const Enemy_unit& unit : view.enemy_units) {
        m_unit_tiles.set_unit_tile(unit.location, get_unit_tile(unit.location));
    }
    update_markers();
}

void Map_presenter::update_selection()
{
    const unit_id_t       old_unit     = m_selected_unit;
    const Tile_coordinate old_position = m_selected_position;
    follow_selection();
    if (old_unit != no_unit_id) {
        update_unit_tile(old_position);
    }
    if (m_selected_unit != no_unit_id) {
        update_unit_tile(m_selected_position);
    }
    update_markers();
}

void Map_presenter::follow_selection()
{
    const Unit* const unit = m_source->get_selected_unit();
    m_selected_unit     = (unit != nullptr) ? unit->id : no_unit_id;
    m_selected_position = (unit != nullptr) ? unit->location : Tile_coordinate{0, 0};
    m_animation.select(m_selected_unit);
    m_sounds   .select(((m_control != nullptr) && m_control->is_own_turn()) ? unit : nullptr); // also while a command is on its way
    m_are_sprites_old = true;
}

void Map_presenter::update_unit_tile(const Tile_coordinate position)
{
    if (m_source->get_view()->is_visible(position)) {
        m_unit_tiles.set_unit_tile(position, get_unit_tile(position));
    }
}

void Map_presenter::set_time(const double time_s)
{
    m_animation.set_time(time_s);
    m_sounds   .set_time(time_s);
}

void Map_presenter::add_step(const View_step& step, const Step_kind kind)
{
    m_animation.add_step(step, kind);
}

auto Map_presenter::get_animation() -> Map_animation&
{
    return m_animation;
}

auto Map_presenter::get_sounds() const -> const Map_sounds&
{
    return m_sounds;
}

void Map_presenter::update_sprites()
{
    // A unit that has come to its hex is a tile again
    for (const Animation_moment& moment : m_animation.get_moments()) {
        if (moment.kind == Moment_kind::move_end) {
            update_unit_tile(moment.position);
        }
        m_are_sprites_old = true;
    }
    m_sounds.update(m_animation);
    m_animation.clear_moments();

    const Unit* const unit        = m_source->get_selected_unit();
    const bool        has_sprite  = (unit != nullptr) && is_standing(*unit);
    const float       opacity     = has_sprite ? m_animation.get_selection_opacity() : 1.0f;
    const bool        is_changing = m_animation.is_running() || (opacity != m_shown_opacity);
    if (!is_changing && !m_are_sprites_old) {
        return;
    }
    m_are_sprites_old = m_animation.is_running(); // once more after the last one ended
    m_shown_opacity   = opacity;

    m_sprites.clear();
    if (has_sprite && (opacity > 0.0f)) {
        add_unit_sprite(unit->player, unit->type, unit->mode, unit->location, glm::vec2{0.0f, 0.0f}, opacity);
    }
    m_animation.get_sprites(m_unit_sprites, m_explosion_sprites);
    for (const Unit_sprite& sprite : m_unit_sprites) {
        add_unit_sprite(sprite.player, sprite.type, sprite.mode, sprite.position, sprite.texel_offset, 1.0f);
    }
    constexpr glm::ivec2 explosion_size{2 * Tile_shape::full_width, 2 * Tile_shape::height};
    for (const Explosion_sprite& sprite : m_explosion_sprites) {
        m_sprites.push_back(
            Map_sprite{
                .position     = sprite.position,
                .texel_offset = -0.25f * glm::vec2{explosion_size}, // its center is that of the hex
                .shape        = m_tile_renderer.get_explosion_shape(sprite.frame),
                .size         = explosion_size
            }
        );
    }
    m_map_window.set_sprites(m_sprites);
}

void Map_presenter::add_unit_sprite(
    const int             player,
    const unit_t          type,
    const Unit_mode       mode,
    const Tile_coordinate position,
    const glm::vec2       texel_offset,
    const float           opacity
)
{
    m_sprites.push_back(
        Map_sprite{
            .position     = position,
            .texel_offset = texel_offset,
            .shape        = m_tile_renderer.get_unit_shape(m_tile_renderer.get_single_unit_tile(*m_source->get_tiles(), player, type, mode)),
            .opacity      = opacity
        }
    );
}

auto Map_presenter::is_standing(const Unit& unit) const -> bool
{
    const Player_view& view = *m_source->get_view();
    for (const Unit* i = &unit; i != nullptr; i = view.find_own_unit(i->carrier)) {
        if (m_animation.is_sliding(i->id)) {
            return false;
        }
    }
    return true;
}

namespace {

// Beside the hex, on the side with more room
void set_tooltip_position(const glm::vec2 center, const float half_height)
{
    constexpr float gap      = 6.0f;
    const bool      is_above = center.y > (0.5f * ImGui::GetIO().DisplaySize.y);
    ImGui::SetNextWindowPos(
        ImVec2{center.x, is_above ? (center.y - half_height - gap) : (center.y + half_height + gap)},
        ImGuiCond_Always,
        ImVec2{0.5f, is_above ? 1.0f : 0.0f}
    );
}

}

void Map_presenter::terrain_odds_imgui(const Terrain_odds& odds, const glm::vec2 center, const float half_height)
{
    set_tooltip_position(center, half_height);
    if (ImGui::BeginTooltip()) {
        ImGui::TextUnformatted(odds.chance_text.c_str());
        ImGui::TextUnformatted(odds.shots_text.c_str());
        if (odds.now != Command_result::ok) {
            ImGui::TextColored(warning_color, "%s", odds.note.c_str());
        } else {
            ImGui::TextDisabled("%s", odds.note.c_str());
        }
        ImGui::EndTooltip();
    }
}

void Map_presenter::odds_imgui(const Attack_odds& odds, const glm::vec2 center, const float half_height)
{
    set_tooltip_position(center, half_height);
    if (ImGui::BeginTooltip()) {
        ImGui::TextUnformatted(odds.chance_text.c_str());
        ImGui::TextUnformatted(odds.left_text.c_str());
        for (const std::string* const text : {&odds.loss_text, &odds.shots_text}) {
            if (!text->empty()) {
                ImGui::TextUnformatted(text->c_str());
            }
        }
        ImGui::TextDisabled("%s", odds.assumption_text.c_str());
        if (!odds.notes.empty()) {
            ImGui::TextColored(warning_color, "%s", odds.notes.front().c_str());
        }
        ImGui::EndTooltip();
    }
}

void Map_presenter::update_markers()
{
    m_markers.clear();
    add_range_markers();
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

void Map_presenter::add_range_markers()
{
    const Fire_range* const range = m_source->get_fire_range();
    if (range == nullptr) {
        return;
    }
    const Map& map = m_source->get_view()->known_terrain.terrain;
    map.hex_circle(
        range->center, range->distance, range->distance,
        [this, range, &map](const Tile_coordinate position) -> void {
            for (direction_t side = direction_first; side <= direction_last; ++side) {
                if (map.distance(range->center, map.neighbor(position, side)) > range->distance) {
                    m_markers.push_back(Map_marker{.position = position, .shape = Map_marker_shape::edge, .color = range_color, .side = side});
                }
            }
        }
    );
    for (const Tile_coordinate target : range->targets) {
        for (direction_t side = direction_first; side <= direction_last; ++side) {
            m_markers.push_back(Map_marker{.position = target, .shape = Map_marker_shape::edge, .color = range_color, .side = side});
        }
        m_markers.push_back(Map_marker{.position = target, .shape = Map_marker_shape::dot, .color = range_color});
    }
    for (const Tile_coordinate position : range->other_hexes) {
        m_markers.push_back(Map_marker{.position = position, .shape = Map_marker_shape::dot, .color = range_color});
    }
}

// The city when there is one, the unit when it is alone, and otherwise what kinds of units are there
auto Map_presenter::get_unit_tile(const Tile_coordinate position) const -> unit_tile_t
{
    const Player_view&                      view  = *m_source->get_view();
    const Tiles&                            tiles = *m_source->get_tiles();
    int                                     unit_count  {0};
    int                                     first_player{0};
    unit_t                                  first_type  {Unit_none};
    Unit_mode                               first_mode  {Unit_mode::normal};
    std::optional<unit_tile_t>              city_tile;
    std::array<int, Battle_type::bit_count> battle_type_players{}; // 0 is no player

    const auto visit = [&](const int player, const unit_t type, const Unit_mode mode) -> void {
        const Unit_type& unit_type = tiles.get_unit_type(type);
        if (unit_type.city_size > 0) {
            city_tile = m_tile_renderer.get_single_unit_tile(player, type);
        }
        battle_type_players[unit_type.battle_type] = player + 1;
        if (unit_count == 0) {
            first_player = player;
            first_type   = type;
            first_mode   = mode;
        }
        ++unit_count;
    };
    for (const Unit& unit : view.own_units) {
        if ((unit.location == position) && (unit.carrier == no_unit_id) && (unit.id != m_selected_unit) && !m_animation.is_sliding(unit.id)) {
            visit(unit.player, unit.type, unit.mode);
        }
    }
    for (const Enemy_unit& unit : view.enemy_units) {
        if ((unit.location == position) && !m_animation.is_sliding(unit.id)) {
            visit(unit.player, unit.type, unit.mode);
        }
    }

    if (city_tile.has_value()) {
        return city_tile.value();
    }
    if (unit_count == 0) {
        return m_tile_renderer.get_special_unit_tile(no_unit_tile);
    }
    if (unit_count == 1) {
        return m_tile_renderer.get_single_unit_tile(tiles, first_player, first_type, first_mode);
    }
    return m_tile_renderer.get_multi_unit_tile(battle_type_players);
}

} // namespace hextiles
