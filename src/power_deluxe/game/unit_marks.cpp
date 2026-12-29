#include "game/unit_marks.hpp"

#include "game_state.hpp"
#include "map_animation.hpp"
#include "player_control.hpp"
#include "player_view.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace power_deluxe {

namespace {

// In texels of a tile. The markers have its outline, which stays free.
constexpr glm::ivec2 bar_position {2, 9};
constexpr glm::ivec2 bar_size     {10, 2};
constexpr glm::ivec2 fill_position{3, 9};
constexpr int        fill_width   {8};
constexpr glm::ivec2 mark_position       {2, 1}; // north west
constexpr glm::ivec2 sentry_mark_position{9, 1}; // north east
constexpr glm::ivec2 mark_size    {3, 3};
constexpr glm::ivec2 dot_size     {2, 2};

// Linear 0xAABBGGRR
constexpr uint32_t back_color = 0xff000000u;
constexpr uint32_t dot_color  = 0xffffff00u; // cyan: no player has it
constexpr uint32_t sentry_color = 0xff373737u; // middle gray in linear light

[[nodiscard]] auto get_health_color(const float health) -> uint32_t
{
    const float    red_share   = std::clamp(2.0f - (2.0f * health), 0.0f, 1.0f);
    const float    green_share = std::clamp(2.0f * health, 0.0f, 1.0f);
    const uint32_t red         = static_cast<uint32_t>(std::lround(255.0f * red_share));
    const uint32_t green       = static_cast<uint32_t>(std::lround(255.0f * green_share * green_share)); // linear light
    return 0xff000000u | (green << 8u) | red;
}

void add_rectangle(
    const Map_place&         place,
    const glm::ivec2         position,
    const glm::ivec2         size,
    const uint32_t           color,
    const float              opacity,
    std::vector<Map_sprite>& out_sprites
)
{
    out_sprites.push_back(
        Map_sprite{
            .position     = place.position,
            .texel_offset = place.texel_offset + glm::vec2{position},
            .size         = size,
            .opacity      = opacity,
            .fill         = color
        }
    );
}

}

void Unit_marks::set_tiles(std::shared_ptr<const Tiles> tiles)
{
    m_tiles = std::move(tiles);
    m_hex_marks   .clear();
    m_moving_units.clear();
    m_sentry_units.clear();
    m_selected_unit          = no_unit_id;
    m_can_others_of_hex_move = false;
}

void Unit_marks::set_settings(const View_settings& settings)
{
    m_settings = settings;
}

auto Unit_marks::get_hex_marks() const -> std::span<const Map_sprite>
{
    return m_hex_marks;
}

auto Unit_marks::get_moving_units() const -> std::span<const unit_id_t>
{
    return m_moving_units;
}

auto Unit_marks::get_health(const unit_t type, const int hit_points) const -> float
{
    return static_cast<float>(hit_points) / static_cast<float>(std::max(1, m_tiles->get_unit_type(type).hit_points));
}

void Unit_marks::add_to_hex(const Player_view& view, const Tile_coordinate position, const unit_t type, const int hit_points, const bool can_move, const bool is_on_sentry)
{
    const float health  = get_health(type, hit_points);
    const bool  is_city = m_tiles->get_unit_type(type).city_size > 0;
    int&        index   = m_hex_indices[view.get_tile_index(position)];
    if (index < 0) {
        index = static_cast<int>(m_hexes.size());
        m_hexes.push_back(Hex{.position = position, .health = health, .has_city = is_city});
    }
    Hex& hex = m_hexes[static_cast<std::size_t>(index)];
    hex.can_move     = hex.can_move     || can_move;
    hex.is_on_sentry = hex.is_on_sentry || is_on_sentry;
    if (is_city || (!hex.has_city && (health < hex.health))) {
        hex.health   = health;
        hex.has_city = is_city;
    }
}

void Unit_marks::update(const Player_view& view, const Player_control* const control, const Map_animation& animation, const unit_id_t selected_unit)
{
    const Map&        map       = view.known_terrain.terrain;
    const bool        is_moving = (m_settings.move_marks == Mark_display::on) && (control != nullptr) && control->is_own_turn();
    const Unit* const selected  = view.find_own_unit(selected_unit);
    m_hex_indices.assign(static_cast<std::size_t>(map.width()) * static_cast<std::size_t>(map.height()), -1);
    m_hexes       .clear();
    m_hex_marks   .clear();
    m_moving_units.clear();
    m_sentry_units.clear();
    m_selected_unit          = selected_unit;
    m_can_others_of_hex_move = false;
    for (const Unit& unit : view.own_units) {
        if (unit.carrier != no_unit_id) {
            continue;
        }
        const bool can_move = is_moving && control->get_orders().can_move(unit.id);
        if (can_move) {
            m_moving_units.push_back(unit.id);
        }
        const bool is_on_sentry = (control != nullptr) && control->get_orders().is_on_sentry(unit.id);
        if (is_on_sentry) {
            m_sentry_units.push_back(unit.id);
        }
        if ((unit.id == selected_unit) || animation.is_sliding(unit.id)) {
            continue;
        }
        add_to_hex(view, unit.location, unit.type, unit.hit_points, can_move, is_on_sentry);
    }
    for (const Enemy_unit& unit : view.enemy_units) {
        if (unit.hit_points.has_value() && !animation.is_sliding(unit.id)) {
            add_to_hex(view, unit.location, unit.type, unit.hit_points.value(), false, false);
        }
    }
    for (const Hex& hex : m_hexes) {
        const Map_place place{.position = hex.position};
        add_health_bar(hex.health, place, 1.0f, m_hex_marks);
        if (hex.can_move) {
            add_move_mark(place, 1.0f, m_hex_marks);
            m_can_others_of_hex_move = m_can_others_of_hex_move || ((selected != nullptr) && (selected->location == hex.position));
        }
        if (hex.is_on_sentry) {
            add_sentry_mark(place, 1.0f, m_hex_marks);
        }
    }
}

void Unit_marks::add_unit_marks(const Unit& unit, const Map_place& place, const float opacity, std::vector<Map_sprite>& out_sprites) const
{
    add_health_bar(get_health(unit.type, unit.hit_points), place, opacity, out_sprites);
    const bool is_on_others = (unit.id == m_selected_unit) && m_can_others_of_hex_move && (place.position == unit.location) && (place.texel_offset == glm::vec2{0.0f, 0.0f});
    if (is_on_others) {
        add_move_mark(place, 1.0f, out_sprites);
    } else if (std::binary_search(m_moving_units.begin(), m_moving_units.end(), unit.id)) {
        add_move_mark(place, opacity, out_sprites);
    }
    if (std::binary_search(m_sentry_units.begin(), m_sentry_units.end(), unit.id)) {
        add_sentry_mark(place, opacity, out_sprites);
    }
}

void Unit_marks::add_enemy_marks(const Enemy_unit& unit, const Map_place& place, std::vector<Map_sprite>& out_sprites) const
{
    if (unit.hit_points.has_value()) {
        add_health_bar(get_health(unit.type, unit.hit_points.value()), place, 1.0f, out_sprites);
    }
}

void Unit_marks::add_health_bar(const float health, const Map_place& place, const float opacity, std::vector<Map_sprite>& out_sprites) const
{
    if (m_settings.health_bars == Mark_display::off) {
        return;
    }
    // Any damage and any hit point that is left can be seen
    const int width = (health >= 1.0f) ? fill_width : std::clamp(static_cast<int>(std::ceil(health * fill_width)), 1, fill_width - 1);
    add_rectangle(place, bar_position,  bar_size,                                back_color,               opacity, out_sprites);
    add_rectangle(place, fill_position, glm::ivec2{width, bar_size.y}, get_health_color(health), opacity, out_sprites);
}

void Unit_marks::add_move_mark(const Map_place& place, const float opacity, std::vector<Map_sprite>& out_sprites) const
{
    add_mark(place, mark_position, dot_color, Marker_icon::unit_mark_north_west, opacity, out_sprites);
}

void Unit_marks::add_sentry_mark(const Map_place& place, const float opacity, std::vector<Map_sprite>& out_sprites) const
{
    add_mark(place, sentry_mark_position, sentry_color, Marker_icon::unit_mark_north_east, opacity, out_sprites);
}

void Unit_marks::add_mark(
    const Map_place&         place,
    const glm::ivec2         position,
    const uint32_t           color,
    const Marker_icon        marker,
    const float              opacity,
    std::vector<Map_sprite>& out_sprites
) const
{
    if (m_settings.svg_icons == Mark_display::on) {
        out_sprites.push_back(Map_sprite{.position = place.position, .texel_offset = place.texel_offset, .opacity = opacity, .fill = color, .marker = marker});
        return;
    }
    // The dot in the corner of the box that is nearer to the edge of the hex
    const glm::ivec2 dot_position = (marker == Marker_icon::unit_mark_north_east) ? (position + glm::ivec2{mark_size.x - dot_size.x, 0}) : position;
    add_rectangle(place, position,     mark_size, back_color, opacity, out_sprites);
    add_rectangle(place, dot_position, dot_size,  color,      opacity, out_sprites);
}

} // namespace power_deluxe
